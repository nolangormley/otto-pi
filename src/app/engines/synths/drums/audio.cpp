#include <cmath>
#include <numbers>

#include <Gamma/Domain.h>

#include "lib/util/math.hpp"

#include "app/services/audio.hpp"

#include "drums.hpp"

namespace otto::engines::drums {

  /// One playing sample. Plain linear-interpolated playback with a gain envelope, so 16 of these cost far less
  /// than one voice of the synths.
  struct Voice {
    const Sample* sample = nullptr;
    double pos = 0;
    float rate = 1;
    float gain = 0;
    /// Multiplied into `gain` every sample: 1 for the natural decay, < 1 for a shortened decay or a choke
    float env_mul = 1;
    int pad = -1;
    int choke = 0;
    std::uint32_t age = 0;

    [[nodiscard]] bool active() const noexcept
    {
      return sample != nullptr;
    }

    float next() noexcept
    {
      const auto& d = sample->data;
      const auto i = static_cast<std::size_t>(pos);
      if (i + 1 >= d.size() || gain < 1e-4f) {
        sample = nullptr;
        return 0;
      }
      const float frac = static_cast<float>(pos - static_cast<double>(i));
      const float a = d[i];
      const float b = d[i + 1];
      const float out = (a + (b - a) * frac) * (gain * (1.f / 32768.f));
      pos += rate;
      gain *= env_mul;
      return out;
    }
  };

  struct Audio final : AudioDomain, itc::Consumer<State, KitState>, itc::Producer<AudioState>, ISynthAudio {
    static constexpr int max_voices = 16;

    Audio(itc::Context& c) : Consumer(c), Producer(c), midi_(*this)
    {
      sample_rate_ = static_cast<float>(gam::Domain::master().spu());
      // The logic loads the kit before this exists, so pick up the current states now
      kit_ = Consumer::state<KitState>().kit;
      on_state_change(Consumer::state<State>());
    }

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return midi_;
    }

    void on_state_change(const State& s) noexcept override
    {
      // Tone: one-pole low-pass below the middle, one-pole high-pass above it
      const float t = s.tone;
      float lp_hz = 20000.f;
      float hp_hz = 0.f;
      if (t < 0.48f) lp_hz = 500.f * std::pow(40.f, t / 0.48f);
      if (t > 0.52f) hp_hz = 20.f * std::pow(40.f, (t - 0.52f) / 0.48f);
      lp_coef_ = lp_hz >= 20000.f ? 1.f : 1.f - std::exp(-2.f * std::numbers::pi_v<float> * lp_hz / sample_rate_);
      hp_coef_ = hp_hz > 0 ? 1.f - std::exp(-2.f * std::numbers::pi_v<float> * hp_hz / sample_rate_) : 0.f;
      drive_ = s.drive;
      volume_ = s.volume * s.volume * 1.4f;
    }

    void on_state_change(const KitState& ks) noexcept override
    {
      if (ks.kit != kit_) {
        // The old kit's samples stay loaded, but finish its voices quickly so kits don't mix
        for (auto& v : voices_) {
          if (v.active()) v.env_mul = fast_fade();
        }
        kit_ = ks.kit;
      }
    }

    void note_on(int note, float velocity) noexcept
    {
      if (kit_ == nullptr) return;
      const int p = pad_of_note(note);
      const Pad& pad = kit_->pads[static_cast<std::size_t>(p)];
      if (pad.layers.empty()) return;
      const auto& ps = Consumer::state<State>().pads[static_cast<std::size_t>(p)];

      const auto nl = pad.layers.size();
      const auto layer = std::min(nl - 1, static_cast<std::size_t>(velocity * static_cast<float>(nl)));
      const auto& takes = pad.layers[layer];
      const Sample& sample = takes[round_robin_[static_cast<std::size_t>(p)]++ % takes.size()];

      if (pad.choke != 0) {
        for (auto& v : voices_) {
          if (v.active() && v.choke == pad.choke) v.env_mul = fast_fade();
        }
      }

      // Free voice, or steal the oldest
      Voice* voice = &voices_[0];
      for (auto& v : voices_) {
        if (!v.active()) {
          voice = &v;
          break;
        }
        if (v.age < voice->age) voice = &v;
      }
      voice->sample = &sample;
      voice->pos = 0;
      voice->rate = std::exp2(static_cast<float>(ps.tune)) * sample.sample_rate / sample_rate_;
      // Keys send velocity 0.5, which plays at the pad's level
      voice->gain = ps.level * 1.25f * (0.6f + 0.8f * velocity);
      voice->env_mul = ps.decay >= 0.995f ? 1.f : std::exp(-1.f / (decay_seconds(ps.decay) * sample_rate_));
      voice->pad = p;
      voice->choke = pad.choke;
      voice->age = ++age_;

      hit_ = true;
      last_pad_ = p;
      hits_[static_cast<std::size_t>(p)]++;
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      for (float& out : buf) {
        float x = 0;
        for (auto& v : voices_) {
          if (v.active()) x += v.next();
        }
        x *= volume_;
        // Tone
        lp_ += lp_coef_ * (x - lp_);
        x = lp_;
        if (hp_coef_ > 0) {
          hp_lp_ += hp_coef_ * (x - hp_lp_);
          x -= hp_lp_;
        }
        // Drive: cheap soft clip, gain-compensated so it doesn't just get louder
        if (drive_ > 0.01f) {
          const float g = 1.f + drive_ * 6.f;
          const float y = x * g;
          x = y / (1.f + std::abs(y)) * (1.f + drive_ * 0.8f);
        }
        // Safety: round off peaks above 0.75 instead of clipping hard (kick + crash on the same beat)
        if (const float ax = std::abs(x); ax > 0.75f) {
          x = std::copysign(0.75f + 0.25f * std::tanh((ax - 0.75f) * 4.f), x);
        }
        out = x;
      }
      if (hit_) {
        hit_ = false;
        Producer::commit([&](AudioState& a) {
          a.last_pad = last_pad_;
          a.hits = hits_;
          a.total_hits++;
        });
      }
      return buf;
    }

  private:
    struct Midi final : midi::MidiHandler {
      Midi(Audio& a) : audio(a) {}
      void handle(midi::NoteOn e) noexcept override
      {
        audio.note_on(e.note, static_cast<float>(e.velocity));
      }
      Audio& audio;
    };

    float fast_fade() const noexcept
    {
      // ~4 ms to silence: short enough to sound like a choke, long enough not to click
      return std::exp(-1.f / (0.0015f * sample_rate_));
    }

    Midi midi_;
    std::array<Voice, max_voices> voices_ = {};
    std::array<std::uint32_t, num_pads> round_robin_ = {};
    std::array<std::uint16_t, num_pads> hits_ = {};
    const Kit* kit_ = nullptr;
    std::uint32_t age_ = 0;
    bool hit_ = false;
    int last_pad_ = -1;

    float sample_rate_ = 48000;
    float volume_ = 1;
    float lp_coef_ = 1;
    float hp_coef_ = 0;
    float lp_ = 0;
    float hp_lp_ = 0;
    float drive_ = 0;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& c)
  {
    return std::make_unique<Audio>(c);
  }

} // namespace otto::engines::drums
