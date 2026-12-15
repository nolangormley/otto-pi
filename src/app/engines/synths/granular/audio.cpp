#include <array>
#include <cmath>
#include <numbers>

#include <Gamma/Domain.h>

#include "app/services/audio.hpp"

#include "granular.hpp"

namespace otto::engines::granular {

  namespace {
    /// Same curve as the other synths' output limiter (PR 18's dsp::soft_limit): untouched below 0.75, then bent
    /// smoothly towards 1 so stacked grains saturate instead of clipping at the DAC.
    inline float soft_limit(float x) noexcept
    {
      const float ax = std::abs(x);
      if (ax <= 0.75f) return x;
      return std::copysign(0.75f + 0.25f * std::tanh((ax - 0.75f) * 4.f), x);
    }

    constexpr int window_size = 1024;

    /// Hann window, with one guard point so `phase * window_size` can read index `window_size`
    const std::array<float, window_size + 1>& hann() noexcept
    {
      static const auto table = [] {
        std::array<float, window_size + 1> t = {};
        for (int i = 0; i <= window_size; i++) {
          t[static_cast<std::size_t>(i)] =
            0.5f - 0.5f * std::cos(2.f * std::numbers::pi_v<float> * static_cast<float>(i) / window_size);
        }
        return t;
      }();
      return table;
    }

    /// Matches the voice managers' per-voice level since PR 18: three voices reach full scale
    constexpr float voice_gain = 1.f / 3.f;
  } // namespace

  struct Grain {
    const Source* src = nullptr;
    /// Start of the grain in the source, in source samples
    std::uint32_t base = 0;
    /// Read offset from `base`, in source samples
    float off = 0;
    float rate = 1;
    /// 0..1 through the window
    float phase = 0;
    float dphase = 0;
    float amp = 0;
    /// The note the grain follows the envelope of, or -1 once it is fading out on its own
    int slot = -1;
    /// Multiplied into `amp` every sample while fading out on its own
    float fade_mul = 1;

    [[nodiscard]] bool active() const noexcept
    {
      return src != nullptr;
    }
  };

  struct Note {
    int note = -1;
    bool gate = false;
    float env = 0;
    float velocity = 1;
    /// How far this note has scanned through the source, 0..1
    float scan = 0;
    /// Samples until the next grain
    float timer = 0;
    std::uint32_t age = 0;

    [[nodiscard]] bool sounding() const noexcept
    {
      return gate || env > 0;
    }
  };

  struct Audio final : AudioDomain,
                       itc::Consumer<State, SourceState>,
                       itc::Producer<AudioState>,
                       ISynthAudio {
    Audio(itc::Context& c) : Consumer(c), Producer(c), midi_(*this)
    {
      sample_rate_ = static_cast<float>(gam::Domain::master().spu());
      fast_fade_ = std::exp(-1.f / (0.004f * sample_rate_));
      (void) hann();
      // The logic loads the source before this exists, so pick up the current states now
      src_ = Consumer::state<SourceState>().source;
      on_state_change(Consumer::state<State>());
    }

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return midi_;
    }

    void on_state_change(const State& s) noexcept override
    {
      attack_inc_ = 1.f / (attack_seconds(s.attack) * sample_rate_);
      release_mul_ = std::exp(-6.9f / (release_seconds(s.release) * sample_rate_)); // -60 dB over the release
      grain_len_ = std::max(32.f, grain_seconds(s.size) * sample_rate_);
      const float hz = density_hz(s.density);
      grain_interval_ = sample_rate_ / hz;
      const float overlap = hz * grain_seconds(s.size);
      // Uncorrelated grains add up by power: a Hann window has a mean square of 0.375
      density_gain_ = std::min(1.f, 1.f / std::sqrt(overlap * 0.375f));
      position_ = s.position;
      spray_ = spray_fraction(s.spray);
      scan_speed_ = scan_speed(s.scan);
      spread_ = spread_semitones(s.spread);
    }

    void on_state_change(const SourceState& ss) noexcept override
    {
      if (ss.source == src_) return;
      for (auto& g : grains_) {
        if (!g.active()) continue;
        if (g.src == fading_) {
          // A source two switches back: stop it now, so at most two sources are ever read
          g.src = nullptr;
        } else {
          orphan(g);
        }
      }
      fading_ = src_;
      src_ = ss.source;
      for (auto& n : notes_) n.scan = 0;
    }

    void note_on(int note, float velocity) noexcept
    {
      // Free slot, else the quietest released one, else the oldest
      Note* slot = &notes_[0];
      for (auto& n : notes_) {
        if (!n.sounding()) {
          slot = &n;
          break;
        }
        const bool better = (!n.gate && (slot->gate || n.env < slot->env)) || (n.gate && slot->gate && n.age < slot->age);
        if (better) slot = &n;
      }
      const int idx = static_cast<int>(slot - notes_.data());
      if (slot->sounding()) {
        for (auto& g : grains_) {
          if (g.active() && g.slot == idx) orphan(g);
        }
      }
      slot->note = note;
      slot->gate = true;
      slot->env = 0;
      slot->velocity = 0.6f + 0.8f * velocity;
      slot->scan = 0;
      slot->timer = 0;
      slot->age = ++age_;
    }

    void note_off(int note) noexcept
    {
      for (auto& n : notes_) {
        if (n.gate && n.note == note) n.gate = false;
      }
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      const auto& win = hann();
      const float frames = static_cast<float>(buf.size());

      // Grains are started at buffer resolution (5 ms at 256 frames), with the timers carried over, so the average
      // density is exact
      if (src_ != nullptr) {
        const float n_src = static_cast<float>(src_->data.size());
        const float scan_step = scan_speed_ * frames * (src_->sample_rate / sample_rate_) / n_src;
        for (std::size_t i = 0; i < notes_.size(); i++) {
          auto& n = notes_[i];
          if (!n.sounding()) continue;
          n.scan += scan_step;
          n.scan -= std::floor(n.scan);
          n.timer -= frames;
          while (n.timer <= 0) {
            // Randomize the spacing a little, so dense settings don't buzz at the grain rate
            n.timer += grain_interval_ * (0.7f + 0.6f * random());
            spawn(static_cast<int>(i));
          }
        }
      }

      std::array<float, max_notes> env = {};
      for (float& out : buf) {
        for (std::size_t i = 0; i < notes_.size(); i++) {
          auto& n = notes_[i];
          if (n.gate) {
            n.env = std::min(1.f, n.env + attack_inc_);
          } else if (n.env > 0) {
            n.env *= release_mul_;
            if (n.env < 1e-4f) n.env = 0;
          }
          env[i] = n.env;
        }

        float x = 0;
        for (auto& g : grains_) {
          if (!g.active()) continue;
          const auto& d = g.src->data;
          const auto size = static_cast<std::uint32_t>(d.size());
          const auto ioff = static_cast<std::uint32_t>(g.off);
          const float frac = g.off - static_cast<float>(ioff);
          std::uint32_t p = g.base + ioff;
          while (p >= size) p -= size;
          const std::uint32_t p1 = p + 1 >= size ? 0 : p + 1;
          const float a = d[p];
          const float s = a + (static_cast<float>(d[p1]) - a) * frac;
          const float w = win[static_cast<std::size_t>(g.phase * window_size)];
          float level;
          if (g.slot >= 0) {
            level = g.amp * env[static_cast<std::size_t>(g.slot)];
          } else {
            g.amp *= g.fade_mul;
            level = g.amp;
          }
          x += s * w * level;
          g.off += g.rate;
          g.phase += g.dphase;
          if (g.phase >= 1.f || (g.slot < 0 && g.amp < 1e-6f)) g.src = nullptr;
        }
        out = soft_limit(x);
      }

      // Notes whose envelope finished stop their grains
      for (auto& g : grains_) {
        if (g.active() && g.slot >= 0 && !notes_[static_cast<std::size_t>(g.slot)].sounding()) g.src = nullptr;
      }

      if (fading_ != nullptr && std::ranges::none_of(grains_, [&](const Grain& g) { return g.src == fading_; })) {
        fading_ = nullptr;
      }
      if (++report_ >= 4 || src_ != reported_src_ || fading_ != reported_fading_) {
        report_ = 0;
        report();
      }
      return buf;
    }

  private:
    struct Midi final : midi::MidiHandler {
      Midi(Audio& a) : audio(a) {}
      void handle(midi::NoteOn e) noexcept override
      {
        const auto v = static_cast<float>(e.velocity);
        if (v <= 0) {
          audio.note_off(e.note);
        } else {
          audio.note_on(e.note, v);
        }
      }
      void handle(midi::NoteOff e) noexcept override
      {
        audio.note_off(e.note);
      }
      Audio& audio;
    };

    /// 0..1
    float random() noexcept
    {
      rng_ ^= rng_ << 13;
      rng_ ^= rng_ >> 17;
      rng_ ^= rng_ << 5;
      return static_cast<float>(rng_ >> 8) * (1.f / 16777216.f);
    }

    /// Let a grain finish on its own with a quick fade, keeping its current level
    void orphan(Grain& g) noexcept
    {
      if (g.slot >= 0) {
        g.amp *= notes_[static_cast<std::size_t>(g.slot)].env;
        g.slot = -1;
      }
      g.fade_mul = fast_fade_;
    }

    void spawn(int slot) noexcept
    {
      Grain* g = nullptr;
      for (auto& gr : grains_) {
        if (!gr.active()) {
          g = &gr;
          break;
        }
      }
      // All grains busy: skip this one. This is what keeps the CPU use bounded.
      if (g == nullptr) return;

      const auto& n = notes_[static_cast<std::size_t>(slot)];
      const float n_src = static_cast<float>(src_->data.size());
      const float semis = static_cast<float>(n.note - 60) + spread_ * (2.f * random() - 1.f);
      const float rate = std::exp2(semis / 12.f) * src_->sample_rate / sample_rate_;
      float center = position_ + n.scan + spray_ * (2.f * random() - 1.f);
      center -= std::floor(center);
      // Centre the grain on the chosen spot
      float start = center * n_src - 0.5f * grain_len_ * rate;
      start -= std::floor(start / n_src) * n_src;

      g->src = src_;
      g->base = std::min(static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(n_src) - 1);
      g->off = 0;
      g->rate = rate;
      g->phase = 0;
      g->dphase = 1.f / grain_len_;
      g->amp = src_->gain * (1.f / 32768.f) * density_gain_ * n.velocity * voice_gain;
      g->slot = slot;
      g->fade_mul = 1;
    }

    void report() noexcept
    {
      reported_src_ = src_;
      reported_fading_ = fading_;
      Producer::commit([&](AudioState& a) {
        a.current = src_;
        a.fading = fading_;
        a.grains = 0;
        for (const auto& g : grains_) {
          if (!g.active() || g.src != src_) continue;
          const auto size = static_cast<float>(g.src->data.size());
          float pos = (static_cast<float>(g.base) + g.off) / size;
          pos -= std::floor(pos);
          const float env = g.slot >= 0 ? notes_[static_cast<std::size_t>(g.slot)].env : 0.3f;
          const auto i = static_cast<std::size_t>(a.grains++);
          a.grain_pos[i] = static_cast<std::uint16_t>(pos * 65535.f);
          a.grain_level[i] = static_cast<std::uint8_t>(255.f * env * hann()[static_cast<std::size_t>(g.phase * window_size)]);
        }
        a.notes = 0;
        const Note* newest = nullptr;
        for (const auto& n : notes_) {
          if (!n.sounding()) continue;
          a.notes++;
          if (newest == nullptr || n.age > newest->age) newest = &n;
        }
        a.scan_offset = newest != nullptr ? newest->scan : 0.f;
      });
    }

    Midi midi_;
    std::array<Grain, max_grains> grains_ = {};
    std::array<Note, max_notes> notes_ = {};
    const Source* src_ = nullptr;
    const Source* fading_ = nullptr;
    const Source* reported_src_ = nullptr;
    const Source* reported_fading_ = nullptr;
    int report_ = 0;
    std::uint32_t age_ = 0;
    std::uint32_t rng_ = 0x9E3779B9u;

    float sample_rate_ = 48000;
    float fast_fade_ = 0.99f;
    float attack_inc_ = 1;
    float release_mul_ = 0.999f;
    float grain_len_ = 4800;
    float grain_interval_ = 4800;
    float density_gain_ = 1;
    float position_ = 0;
    float spray_ = 0;
    float scan_speed_ = 0;
    float spread_ = 0;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& c)
  {
    return std::make_unique<Audio>(c);
  }

} // namespace otto::engines::granular
