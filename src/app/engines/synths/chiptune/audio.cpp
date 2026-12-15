#include "app/services/audio.hpp"

#include <cmath>
#include <cstdint>

#include <Gamma/Domain.h>

#include "lib/dsp/soft_limit.hpp"
#include "lib/voices/voice_manager.hpp"

#include "chiptune.hpp"

namespace otto::engines::chiptune {

  namespace {
    /// Two-sample polynomial band-limited step. Takes the edge off the pulse waves' aliasing at high notes
    /// for two multiplies per edge, without losing the hard square sound.
    inline float poly_blep(float t, float dt) noexcept
    {
      if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.f;
      }
      if (t > 1.f - dt) {
        t = (t - 1.f) / dt;
        return t * t + t + t + 1.f;
      }
      return 0.f;
    }
  } // namespace

  struct Voice : voices::VoiceBase<Voice> {
    /// Pitch, arp, sweep, vibrato and the envelope run once per `control_rate` samples (0.67 ms at 48 kHz),
    /// like a sound chip's register updates. Only the oscillator runs per sample.
    static constexpr int control_rate = 32;

    /// Per-voice level before the voice manager's scaling. A 50% square at this level has an RMS of 0.5, about
    /// the loudness of an OTTOFM or ANALOGUE note at the default sound. The narrower pulses, triangle and noise
    /// get their own trims in `operator()` so switching waves doesn't jump in level.
    static constexpr float output_gain = 0.5f;

    Voice(const State& s) noexcept
    {
      on_state_change(s);
    }

    [[nodiscard]] bool is_silent() const noexcept
    {
      return env_stage_ == EnvStage::off;
    }

    void on_state_change(const State& s) noexcept
    {
      wave_ = static_cast<Wave>(static_cast<int>(s.wave));
      arp_ = &arp_shapes[static_cast<std::size_t>(static_cast<int>(s.arp))];
      arp_hz_ = arp_step_hz(s.arp_speed);
      sweep_rate_ = sweep_semis_per_sec(s.sweep);
      vib_depth_ = vibrato_semis(s.vibrato);
      vib_hz_ = vibrato_hz(s.vib_rate);
      vib_delay_ = vibrato_delay_sec(s.vib_delay);
      pwm_hz_ = pwm_hz(s.pwm);
      attack_ = envelope_stage_duration(s.attack);
      decay_ = envelope_stage_duration(s.decay);
      sustain_ = s.sustain;
      release_ = envelope_stage_duration(s.release);
      switch (wave_) {
        case Wave::pulse12: base_duty_ = 0.125f; break;
        case Wave::pulse25: base_duty_ = 0.25f; break;
        default: base_duty_ = 0.5f; break;
      }
    }

    void on_note_on() noexcept
    {
      ctl_dt_ = static_cast<float>(control_rate) / static_cast<float>(gam::sampleRate());
      arp_idx_ = 0;
      arp_time_ = 0;
      sweep_semis_ = 0;
      note_time_ = 0;
      vib_phase_ = 0;
      env_stage_ = EnvStage::attack;
      // Restart from the current level (no click on retrigger), like a chip's volume register
      ctl_countdown_ = 0;
    }

    void on_note_off() noexcept
    {
      if (env_stage_ != EnvStage::off) env_stage_ = EnvStage::release;
    }

    float operator()() noexcept
    {
      if (ctl_countdown_-- <= 0) {
        ctl_countdown_ = control_rate - 1;
        control_tick();
      }
      if (level_ <= 0.f) return 0.f;

      phase_ += inc_;
      if (phase_ >= 1.f) phase_ -= 1.f;

      float out = 0;
      switch (wave_) {
        case Wave::pulse12:
        case Wave::pulse25:
        case Wave::square: {
          // Band-limited pulse, DC removed so narrow pulses sit around zero like the wide ones
          float v = phase_ < duty_ ? 1.f : -1.f;
          v += poly_blep(phase_, inc_);
          float t2 = phase_ - duty_;
          if (t2 < 0) t2 += 1.f;
          v -= poly_blep(t2, inc_);
          out = (v - (2.f * duty_ - 1.f)) * pulse_trim_;
        } break;
        case Wave::triangle: {
          // 32-step triangle, as the chips stored it: its stair steps are part of the sound
          const int step = static_cast<int>(phase_ * 32.f);
          const int lvl = step < 16 ? step : 31 - step;
          out = (static_cast<float>(lvl) * (2.f / 15.f) - 1.f) * 1.5f;
        } break;
        case Wave::noise:
        case Wave::metal: {
          noise_acc_ += noise_inc_;
          // At most 4 register clocks per sample keeps the top notes cheap
          for (int i = 0; noise_acc_ >= 1.f && i < 4; i++) {
            noise_acc_ -= 1.f;
            const int tap = wave_ == Wave::metal ? 6 : 1;
            const std::uint16_t fb = (lfsr_ ^ (lfsr_ >> tap)) & 1u;
            lfsr_ = static_cast<std::uint16_t>((lfsr_ >> 1) | (fb << 14));
          }
          if (noise_acc_ >= 1.f) noise_acc_ = 0.f;
          out = (lfsr_ & 1u) ? -0.8f : 0.8f;
        } break;
      }
      return out * level_ * output_gain;
    }

  private:
    enum class EnvStage { off, attack, decay, sustain, release };

    void control_tick() noexcept
    {
      // Envelope: linear stages, output quantized to 16 volume steps like a 4-bit volume register
      switch (env_stage_) {
        case EnvStage::attack:
          env_ += ctl_dt_ / attack_;
          if (env_ >= 1.f) {
            env_ = 1.f;
            env_stage_ = EnvStage::decay;
          }
          break;
        case EnvStage::decay:
          env_ -= ctl_dt_ / decay_ * (1.f - sustain_ + 0.001f);
          if (env_ <= sustain_) {
            env_ = sustain_;
            env_stage_ = EnvStage::sustain;
          }
          break;
        case EnvStage::sustain: env_ = sustain_; break;
        case EnvStage::release:
          env_ -= ctl_dt_ / release_;
          if (env_ <= 0.f) {
            env_ = 0.f;
            env_stage_ = EnvStage::off;
          }
          break;
        case EnvStage::off: env_ = 0; break;
      }
      level_ = std::floor(env_ * 15.f + 0.5f) / 15.f;
      if (env_stage_ == EnvStage::off) {
        level_ = 0;
        return;
      }

      // Arpeggio
      arp_time_ += ctl_dt_ * arp_hz_;
      if (arp_time_ >= 1.f) {
        arp_time_ -= 1.f;
        arp_idx_ = (arp_idx_ + 1) % arp_->length;
      }
      if (arp_idx_ >= arp_->length) arp_idx_ = 0;

      // Pitch sweep
      sweep_semis_ = std::clamp(sweep_semis_ + sweep_rate_ * ctl_dt_, -60.f, 36.f);

      // Delayed vibrato (triangle)
      note_time_ += ctl_dt_;
      float vib = 0;
      if (vib_depth_ > 0 && note_time_ >= vib_delay_) {
        vib_phase_ += ctl_dt_ * vib_hz_;
        if (vib_phase_ >= 1.f) vib_phase_ -= 1.f;
        const float tri = vib_phase_ < 0.5f ? 4.f * vib_phase_ - 1.f : 3.f - 4.f * vib_phase_;
        vib = tri * vib_depth_;
      }

      const float semis = static_cast<float>(arp_->steps[static_cast<std::size_t>(arp_idx_)]) + sweep_semis_ + vib;
      const float freq = frequency() * std::exp2(semis * (1.f / 12.f));
      const float sr = static_cast<float>(gam::sampleRate());
      inc_ = std::clamp(freq / sr, 0.f, 0.45f);

      // Noise: the register clock follows the key. METAL's 93-step loop then sounds at the played pitch.
      noise_inc_ = freq * (wave_ == Wave::metal ? 93.f : 32.f) / sr;

      // Duty cycle sweep: a triangle between the wave's own duty and a thin 1/16 pulse
      duty_ = base_duty_;
      if (pwm_hz_ > 0 && wave_ != Wave::triangle) {
        pwm_phase_ += ctl_dt_ * pwm_hz_;
        if (pwm_phase_ >= 1.f) pwm_phase_ -= 1.f;
        const float tri = pwm_phase_ < 0.5f ? 2.f * pwm_phase_ : 2.f - 2.f * pwm_phase_;
        duty_ = base_duty_ + (0.0625f - base_duty_) * tri;
      }
      // Narrow pulses have less energy; bring them up towards the square's loudness
      // (a DC-free pulse has an RMS of 2 * sqrt(duty * (1 - duty)), 1 for the square)
      pulse_trim_ = std::min(0.5f / std::sqrt(std::max(0.02f, duty_ * (1.f - duty_))), 1.25f);
    }

    // Settings (from State)
    Wave wave_ = Wave::pulse25;
    const ArpShape* arp_ = &arp_shapes[0];
    float arp_hz_ = 30;
    float sweep_rate_ = 0;
    float vib_depth_ = 0;
    float vib_hz_ = 5;
    float vib_delay_ = 0;
    float pwm_hz_ = 0;
    float attack_ = 0.001f;
    float decay_ = 0.2f;
    float sustain_ = 1.f;
    float release_ = 0.1f;
    float base_duty_ = 0.25f;

    // Running state
    float ctl_dt_ = static_cast<float>(control_rate) / 48000.f;
    int ctl_countdown_ = 0;
    EnvStage env_stage_ = EnvStage::off;
    float env_ = 0;
    float level_ = 0;
    int arp_idx_ = 0;
    float arp_time_ = 0;
    float sweep_semis_ = 0;
    float note_time_ = 0;
    float vib_phase_ = 0;
    float pwm_phase_ = 0;
    float duty_ = 0.25f;
    float pulse_trim_ = 1.f;
    float phase_ = 0;
    float inc_ = 0;
    float noise_acc_ = 0;
    float noise_inc_ = 0;
    std::uint16_t lfsr_ = 1;
  };

  struct Audio final : AudioDomain, itc::Consumer<State>, ISynthAudio {
    Audio(itc::Context& ch) : Consumer(ch), voice_mgr_(ch, Consumer::state()) {}

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return voice_mgr_;
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      for (auto& s : buf) s = dsp::soft_limit(voice_mgr_());
      return buf;
    }

    void on_state_change(const State& s) noexcept override
    {
      for (auto& v : voice_mgr_) v.on_state_change(s);
    }

    voices::VoiceManager<Voice, 6> voice_mgr_;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& chan)
  {
    return std::make_unique<Audio>(chan);
  }

} // namespace otto::engines::chiptune
