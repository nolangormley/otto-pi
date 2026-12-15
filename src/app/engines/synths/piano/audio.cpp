#include <cmath>
#include <numbers>

#include <Gamma/Domain.h>

#include "lib/util/math.hpp"

#include "app/services/audio.hpp"

#include "piano.hpp"

namespace otto::engines::piano {

  /// One sounding note: linear-interpolated sample playback with a sustain loop and an exponential envelope
  struct Voice {
    const Zone* zone = nullptr;
    double pos = 0;
    float rate = 1;
    float gain = 0;
    /// Envelope level, multiplied by `env_mul` every sample
    float env = 1;
    float env_mul = 1;
    int note = -1;
    /// The key is down
    bool key_down = false;
    /// Fading out (key let go, damped, or stolen)
    bool releasing = false;
    std::uint32_t age = 0;

    [[nodiscard]] bool active() const noexcept
    {
      return zone != nullptr;
    }

    [[nodiscard]] float level() const noexcept
    {
      return gain * env;
    }

    float next() noexcept
    {
      const auto& d = zone->sample.data;
      if (zone->looped() && pos >= static_cast<double>(zone->loop_end)) {
        pos -= static_cast<double>(zone->loop_end - zone->loop_start);
      }
      const auto i = static_cast<std::size_t>(pos);
      if (i + 1 >= d.size() || env < 1e-4f) {
        zone = nullptr;
        return 0;
      }
      const float frac = static_cast<float>(pos - static_cast<double>(i));
      const float a = d[i];
      const float b = d[i + 1];
      const float out = (a + (b - a) * frac) * (gain * env * (1.f / 32768.f));
      pos += rate;
      env *= env_mul;
      return out;
    }
  };

  struct Audio final : AudioDomain,
                       itc::Consumer<State, InstrumentState>,
                       itc::Producer<AudioState>,
                       ISynthAudio {
    /// Plenty for two hands with the pedal down; each voice is a few multiplies per sample
    static constexpr int max_voices = 24;

    Audio(itc::Context& c) : Consumer(c), Producer(c), midi_(*this)
    {
      sample_rate_ = static_cast<float>(gam::Domain::master().spu());
      // The logic loads the instrument before this exists, so pick up the current states now
      inst_ = Consumer::state<InstrumentState>().instrument;
      on_state_change(Consumer::state<State>());
    }

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return midi_;
    }

    void on_state_change(const State& s) noexcept override
    {
      const float hz = tone_hz(s.tone);
      lp_coef_ = hz <= 0 ? 1.f : 1.f - std::exp(-2.f * std::numbers::pi_v<float> * hz / sample_rate_);
      volume_ = s.volume * s.volume * 0.8f;
      held_mul_ = s.decay >= 0.995f ? 1.f : env_mul_for(decay_seconds(s.decay));
      release_mul_ = env_mul_for(release_seconds(s.release));
      // Keys held: follow DECAY changes. Pedal let go: release the notes whose keys are up.
      for (auto& v : voices_) {
        if (!v.active() || v.releasing) continue;
        if (!v.key_down && !s.sustain) {
          release(v);
        } else {
          v.env_mul = held_mul_;
        }
      }
      sustain_ = s.sustain;
    }

    void on_state_change(const InstrumentState& is) noexcept override
    {
      if (is.instrument != inst_) {
        // The old instrument stays loaded, but finish its notes quickly so instruments don't mix
        for (auto& v : voices_) {
          if (v.active()) fade_fast(v);
        }
        inst_ = is.instrument;
      }
    }

    void note_on(int note, float velocity) noexcept
    {
      if (inst_ == nullptr) return;
      const auto& s = Consumer::state<State>();
      const int key = note + s.transpose;
      const float vel = effective_velocity(velocity, s.hardness);
      const int vel127 = std::clamp(static_cast<int>(std::lround(vel * 127.f)), 1, 127);
      const Zone* zone = inst_->find(key, vel127);
      if (zone == nullptr) return;

      // Striking a ringing string again damps the old note
      for (auto& v : voices_) {
        if (v.active() && v.note == note) fade_fast(v);
      }

      Voice& v = pick_voice();
      v.zone = zone;
      v.pos = 0;
      v.rate = std::exp2(static_cast<float>(key - zone->root) / 12.f) * zone->sample.sample_rate / sample_rate_;
      // The soft / hard samples carry most of the dynamics; this adds a gentler slope within each layer
      v.gain = 0.55f + 0.45f * vel;
      v.env = 1;
      v.env_mul = held_mul_;
      v.note = note;
      v.key_down = true;
      v.releasing = false;
      v.age = ++age_;

      last_layer_ = inst_->layer_of(vel127);
      publish_now_ = true;
    }

    void note_off(int note) noexcept
    {
      for (auto& v : voices_) {
        if (!v.active() || v.note != note || !v.key_down) continue;
        v.key_down = false;
        if (!sustain_ && !v.releasing) release(v);
      }
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      bool any = false;
      for (auto& v : voices_) any |= v.active();
      if (!any) {
        std::ranges::fill(buf, 0.f);
        lp_ = 0;
      } else {
        for (float& out : buf) {
          float x = 0;
          for (auto& v : voices_) {
            if (v.active()) x += v.next();
          }
          x *= volume_;
          lp_ += lp_coef_ * (x - lp_);
          x = lp_;
          // Safety: round off peaks above 0.75 instead of clipping hard (big chords with the pedal down)
          if (const float ax = std::abs(x); ax > 0.75f) {
            x = std::copysign(0.75f + 0.25f * std::tanh((ax - 0.75f) * 4.f), x);
          }
          out = x;
        }
      }
      publish(static_cast<int>(buf.size()), any);
      return buf;
    }

  private:
    struct Midi final : midi::MidiHandler {
      Midi(Audio& a) : audio(a) {}
      void handle(midi::NoteOn e) noexcept override
      {
        if (static_cast<float>(e.velocity) <= 0.f) {
          audio.note_off(e.note);
        } else {
          audio.note_on(e.note, static_cast<float>(e.velocity));
        }
      }
      void handle(midi::NoteOff e) noexcept override
      {
        audio.note_off(e.note);
      }
      Audio& audio;
    };

    /// Per-sample multiplier that fades to -60 dB in `seconds`
    [[nodiscard]] float env_mul_for(float seconds) const noexcept
    {
      return std::exp(-6.9f / (seconds * sample_rate_));
    }

    void release(Voice& v) noexcept
    {
      v.releasing = true;
      v.env_mul = release_mul_;
    }

    void fade_fast(Voice& v) noexcept
    {
      // ~10 ms: quick, but not a click
      v.releasing = true;
      v.key_down = false;
      v.env_mul = env_mul_for(0.06f);
      v.note = -1;
    }

    /// A free voice, else the quietest fading one, else the oldest
    Voice& pick_voice() noexcept
    {
      Voice* best = nullptr;
      for (auto& v : voices_) {
        if (!v.active()) return v;
        if (v.releasing && (best == nullptr || v.level() < best->level())) best = &v;
      }
      if (best != nullptr) return *best;
      best = &voices_[0];
      for (auto& v : voices_) {
        if (v.age < best->age) best = &v;
      }
      return *best;
    }

    /// Send the note levels to the screens about every 20 ms while anything sounds, and once more when it stops
    void publish(int frames, bool any) noexcept
    {
      frames_since_publish_ += frames;
      if (!publish_now_ && (!any && !was_sounding_)) return;
      if (!publish_now_ && frames_since_publish_ < static_cast<int>(sample_rate_ / 50)) return;
      frames_since_publish_ = 0;
      publish_now_ = false;
      was_sounding_ = any;
      Producer::commit([&](AudioState& a) {
        a.level.fill(0);
        int count = 0;
        for (auto& v : voices_) {
          if (!v.active() || v.note < 0) continue;
          count++;
          const auto l = static_cast<std::uint8_t>(std::clamp(v.level() * 255.f, 0.f, 255.f));
          auto& slot = a.level[static_cast<std::size_t>(v.note)];
          slot = std::max(slot, l);
        }
        a.voices = count;
        a.last_layer = last_layer_;
        a.layers = inst_ != nullptr ? inst_->layers : 1;
      });
    }

    Midi midi_;
    std::array<Voice, max_voices> voices_ = {};
    const Instrument* inst_ = nullptr;
    std::uint32_t age_ = 0;
    bool sustain_ = false;
    int last_layer_ = 0;
    bool publish_now_ = false;
    bool was_sounding_ = false;
    int frames_since_publish_ = 0;

    float sample_rate_ = 48000;
    float volume_ = 1;
    float held_mul_ = 1;
    float release_mul_ = 1;
    float lp_coef_ = 1;
    float lp_ = 0;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& c)
  {
    return std::make_unique<Audio>(c);
  }

} // namespace otto::engines::piano
