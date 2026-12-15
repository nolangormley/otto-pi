#include "app/services/audio.hpp"

#include <cmath>
#include <cstdint>

#include <Gamma/Envelope.h>

#include "lib/voices/voice_manager.hpp"

#include "wavetable.hpp"

namespace otto::engines::wavetable {

  namespace {
    /// Modulation (wave position, mip level, filter coefficients, LFO) is recomputed every 16 samples
    /// (0.33 ms at 48 kHz). In between, a voice only reads tables and runs its filter.
    constexpr int control_rate = 16;

    /// Per-voice level before the voice manager's per-voice volume. Tables are normalised to RMS 0.5, and with
    /// this gain a held note at the default sound comes out at about the same RMS as an OTTOFM note.
    constexpr float output_gain = 1.4f;

    /// Same curve as the other synths' output limiter: untouched below 0.75, bends smoothly towards 1 above,
    /// so chords saturate instead of hard-clipping.
    inline float soft_limit(float x) noexcept
    {
      const float ax = std::abs(x);
      if (ax <= 0.75f) return x;
      return std::copysign(0.75f + 0.25f * std::tanh((ax - 0.75f) * 4.f), x);
    }

    /// Cheap random numbers for the LFO and oscillator start phases (not used for anything that matters)
    struct Rng {
      std::uint32_t s = 0x1234567;
      std::uint32_t next() noexcept
      {
        s = s * 1664525u + 1013904223u;
        return s;
      }
      float bipolar() noexcept
      {
        return static_cast<float>(next() >> 8) / 8388608.f - 1.f;
      }
    };

    /// Phase accumulator: the top 10 bits index the table, the low 22 are the interpolation fraction
    constexpr int frac_bits = 32 - tables::size_bits;
    constexpr float frac_scale = 1.f / static_cast<float>(1u << frac_bits);
    constexpr float cycle = 4294967296.f; // 2^32

    inline float read(const float* t, std::uint32_t phase) noexcept
    {
      const std::uint32_t i = phase >> frac_bits;
      const float f = static_cast<float>(phase & ((1u << frac_bits) - 1)) * frac_scale;
      return t[i] + f * (t[i + 1] - t[i]);
    }
  } // namespace

  /// The LFO is shared by all voices (each voice fades it in on its own)
  struct SharedLfo {
    float value = 0;
  };

  struct Voice : voices::VoiceBase<Voice> {
    Voice(const State& s, const SharedLfo& lfo, Rng& rng) noexcept : state_(s), lfo_(lfo), rng_(rng)
    {
      env_.finish();
    }

    [[nodiscard]] bool is_silent() const noexcept
    {
      return env_.done();
    }

    /// Wave position with modulation, in frames (0 .. frames-1)
    [[nodiscard]] float position() const noexcept
    {
      return static_cast<float>(frame_) + mix_target_;
    }

    void on_note_on() noexcept
    {
      env_.resetSoft();
      wave_stage_ = 0;
      lfo_fade_ = 0;
      countdown_ = 0;
      phase_b_ = rng_.next();
      first_tick_ = true;
    }

    void on_note_off() noexcept
    {
      env_.release();
      wave_stage_ = 3;
    }

    void on_state_change(const State& s) noexcept
    {
      env_.attack(stage_seconds(s.attack));
      env_.decay(stage_seconds(s.decay));
      env_.sustain(s.sustain);
      env_.release(stage_seconds(s.release));
      const float blocks_per_s = 48000.f / control_rate;
      wave_attack_step_ = 1.f / (stage_seconds(s.wave_attack) * blocks_per_s);
      wave_decay_coef_ = std::exp(-4.f / (stage_seconds(s.wave_decay) * blocks_per_s));
      wave_release_coef_ = std::exp(-4.f / (stage_seconds(s.release) * blocks_per_s));
      lfo_fade_step_ = 1.f / (stage_seconds(s.lfo_fade) * blocks_per_s);
      detune_ratio_ = std::exp2(detune_cents(s.detune) / 1200.f);
      unison_ = s.detune > 0.001f;
      // TPT state variable filter: damping 2 (no resonance) down to 0.06 (rings but stays stable)
      k_ = 2.f - 1.94f * s.resonance;
      bank_ = s.bank;
    }

    float operator()() noexcept
    {
      if (countdown_-- <= 0) control();

      // Morph between two neighbouring frames; the morph amount glides across the block
      mix_ += mix_step_;
      float a = read(t0_, phase_a_);
      a += mix_ * (read(t1_, phase_a_) - a);
      phase_a_ += inc_a_;
      if (unison_) {
        float b = read(t0_, phase_b_);
        b += mix_ * (read(t1_, phase_b_) - b);
        phase_b_ += inc_b_;
        a = 0.62f * (a + b);
      }
      if (sub_ > 0) {
        a += sub_ * read(sine_, phase_s_);
        phase_s_ += inc_a_ >> 1;
      }

      // Lowpass (TPT SVF, Zavalishin)
      const float v3 = a - ic2_;
      const float v1 = a1_ * ic1_ + a2_ * v3;
      const float v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
      ic1_ = 2 * v1 - ic1_;
      ic2_ = 2 * v2 - ic2_;

      return v2 * env_() * output_gain;
    }

  private:
    void control() noexcept
    {
      countdown_ = control_rate - 1;
      const auto& s = state_;
      const float wave_env = tick_wave_env();
      lfo_fade_ = std::min(1.f, lfo_fade_ + lfo_fade_step_);
      const float lfo = lfo_.value * lfo_fade_;

      // Pitch (glide from the voice manager, plus vibrato up to 2 semitones)
      float freq = frequency();
      if (s.lfo_to_pitch > 0) freq *= std::exp2(lfo * s.lfo_to_pitch * (2.f / 12.f));
      const float inc = std::min(freq / 48000.f, 0.49f);
      inc_a_ = static_cast<std::uint32_t>(inc * cycle);
      inc_b_ = static_cast<std::uint32_t>(std::min(inc * detune_ratio_, 0.49f) * cycle);
      const int mip = Tables::mip_for(unison_ ? inc * detune_ratio_ : inc);

      // Wave position
      constexpr float last = tables::frames - 1;
      float pos = s.position * last + wave_env * s.env_to_wave * last + lfo * s.lfo_to_wave * last * 0.5f;
      pos = std::clamp(pos, 0.f, last);
      int frame = std::min(static_cast<int>(pos), tables::frames - 2);
      const float mix = pos - static_cast<float>(frame);
      if (frame != frame_ || first_tick_) {
        // New pair of frames: jump (the frames meet at the boundary, so it's a small step)
        frame_ = frame;
        mix_ = mix;
        mix_step_ = 0;
      } else {
        mix_step_ = (mix - mix_) / control_rate;
      }
      mix_target_ = mix;
      const auto& t = get_tables();
      t0_ = t.frame(bank_, frame_, mip);
      t1_ = t.frame(bank_, frame_ + 1, mip);
      sine_ = t.frame(0, 0, tables::mips - 1);
      sub_ = s.sub * 0.8f;

      // Filter
      float fc = cutoff_hz(s.cutoff) * std::exp2(wave_env * s.env_to_filter * 7.f + lfo * s.lfo_to_filter * 2.f);
      fc = std::clamp(fc, 20.f, 0.45f * 48000.f);
      const float g = std::tan(3.14159265f * fc / 48000.f);
      a1_ = 1.f / (1.f + g * (g + k_));
      a2_ = g * a1_;
      a3_ = g * a2_;
      first_tick_ = false;
    }

    /// Wave envelope at control rate: linear attack, exponential decay to sustain, release with the amp release
    float tick_wave_env() noexcept
    {
      switch (wave_stage_) {
        case 0:
          wave_env_ += wave_attack_step_;
          if (wave_env_ >= 1) wave_env_ = 1, wave_stage_ = 1;
          break;
        case 1: wave_env_ = state_.wave_sustain + (wave_env_ - state_.wave_sustain) * wave_decay_coef_; break;
        case 3: wave_env_ *= wave_release_coef_; break;
        default: break;
      }
      return wave_env_;
    }

    const State& state_;
    const SharedLfo& lfo_;
    Rng& rng_;

    gam::ADSR<> env_;
    int wave_stage_ = 3;
    float wave_env_ = 0;
    float wave_attack_step_ = 0.01f;
    float wave_decay_coef_ = 0.99f;
    float wave_release_coef_ = 0.99f;
    float lfo_fade_ = 0;
    float lfo_fade_step_ = 0.01f;

    int countdown_ = 0;
    bool first_tick_ = true;
    int bank_ = 0;
    int frame_ = 0;
    float mix_ = 0;
    float mix_step_ = 0;
    float mix_target_ = 0;
    const float* t0_ = nullptr;
    const float* t1_ = nullptr;
    const float* sine_ = nullptr;

    std::uint32_t phase_a_ = 0;
    std::uint32_t phase_b_ = 0;
    std::uint32_t phase_s_ = 0;
    std::uint32_t inc_a_ = 0;
    std::uint32_t inc_b_ = 0;
    float detune_ratio_ = 1;
    bool unison_ = false;
    float sub_ = 0;

    float k_ = 2;
    float a1_ = 1, a2_ = 0, a3_ = 0;
    float ic1_ = 0, ic2_ = 0;
  };

  struct Audio final : AudioDomain, itc::Consumer<State>, ISynthAudio {
    Audio(itc::Context& ch) : Consumer(ch), voice_mgr_(ch, Consumer::state(), lfo_, rng_) {}

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return voice_mgr_;
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      int n = 0;
      for (auto& s : buf) {
        if (n-- <= 0) {
          n = control_rate - 1;
          tick_lfo();
        }
        s = soft_limit(voice_mgr_());
      }
      auto& v = voice_mgr_.last_triggered_voice();
      live_position().store(v.is_triggered() || !v.is_silent() ? v.position() : -1.f, std::memory_order_relaxed);
      return buf;
    }

    void on_state_change(const State& s) noexcept override
    {
      lfo_inc_ = lfo_hz(s.lfo_speed) * control_rate / 48000.f;
      lfo_type_ = s.lfo_type;
      for (auto& v : voice_mgr_) v.on_state_change(s);
    }

  private:
    void tick_lfo() noexcept
    {
      lfo_phase_ += lfo_inc_;
      if (lfo_phase_ >= 1) {
        lfo_phase_ -= 1;
        lfo_rnd_ = rng_.bipolar();
      }
      lfo_.value = lfo_shape(lfo_type_, lfo_phase_, lfo_rnd_);
    }

    SharedLfo lfo_;
    Rng rng_;
    float lfo_phase_ = 0;
    float lfo_inc_ = 0;
    float lfo_rnd_ = 0;
    int lfo_type_ = 0;

    voices::VoiceManager<Voice, 6> voice_mgr_;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& chan)
  {
    get_tables(); // build the tables here, not on the audio thread
    return std::make_unique<Audio>(chan);
  }

} // namespace otto::engines::wavetable
