#include "app/services/audio.hpp"

#include <Gamma/Domain.h>

#include "lib/dsp/soft_limit.hpp"
#include "lib/voices/voice_manager.hpp"

#include "dsp.hpp"
#include "pluck.hpp"

namespace otto::engines::pluck {

  /// Things every voice reads, owned by `Audio`
  struct Shared {
    float sample_rate = 48000;
    /// Vibrato LFO, -1..1, updated at control rate
    float lfo = 0;
    dsp::Noise noise;
    /// Room to build a pluck's burst in. Voices are only plucked from the audio thread, one at a time.
    std::array<float, dsp::String::size> scratch = {};
  };

  struct Voice : voices::VoiceBase<Voice> {
    Voice(const State& s, Shared& sh) noexcept : state_(s), shared_(sh) {}

    /// Loop delay, gain and filter are recomputed every `control_rate` samples (they need pow/cos).
    /// The delay glides between control points.
    static constexpr int control_rate = 16;

    /// Per-voice level before the voice manager's 1/3. A pluck starts at a peak of about 1 and dies away,
    /// so it would sound quieter than a held OTTOFM note. At 1.4 the first quarter second of a default
    /// GUITAR note has the same RMS as a held default OTTOFM note (measured on the desktop build).
    static constexpr float output_gain = 1.4f;

    /// The string has died away (below about -80 dB). VoiceManager skips silent voices.
    [[nodiscard]] bool is_silent() const noexcept
    {
      return asleep_;
    }

    void on_note_on() noexcept
    {
      released_ = false;
      update(true);
      const auto& s = state_;
      const Model m = model();
      // Harp: always a soft round finger; kalimba: a thumb on a tine, which is mostly the tine
      float hard = s.hardness;
      float pos = s.position;
      if (m == Model::harp) hard *= 0.5f;
      if (m == Model::kalimba) {
        hard = 0.2f + 0.6f * hard;
        pos = 0.5f * pos;
      }
      const float carry = 0.3f;
      string1_.pluck(period1_, pos, hard, shared_.noise, carry, shared_.scratch);
      if (doubled_) string2_.pluck(period2_, pos * 0.9f + 0.02f, hard, shared_.noise, carry, shared_.scratch);
      else string2_.clear();
      if (m == Model::kalimba) {
        tine1_.strike(0.9f);
        tine2_.strike(0.35f + 0.4f * s.tone);
      }
      asleep_ = false;
    }

    void on_note_off() noexcept
    {
      released_ = true;
      countdown_ = 0;
    }

    float operator()() noexcept
    {
      if (asleep_) return 0;
      if (--countdown_ <= 0) {
        countdown_ = control_rate;
        update(false);
      }
      float out = string1_();
      if (doubled_) out = 0.7f * (out + string2_());
      if (model() == Model::kalimba) out = 0.45f * out + tine1_() + 0.5f * tine2_();
      return out * output_gain;
    }

  private:
    Model model() const noexcept
    {
      return static_cast<Model>(static_cast<int>(state_.model));
    }

    /// Recompute the loop from the state, the note's frequency and the vibrato
    void update(bool now) noexcept
    {
      const auto& s = state_;
      const float sr = shared_.sample_rate;
      const Model m = model();
      const auto mi = static_cast<std::size_t>(m);

      float freq = frequency();
      const float vib = vibrato_semitones(s.vibrato);
      if (vib > 0) freq *= std::exp2(vib * shared_.lfo / 12.f);

      float coef = tone_coef(s.tone);
      if (m == Model::harp) coef = std::min(0.5f, coef + 0.1f);
      if (m == Model::kalimba) coef = 0.5f;
      float t60 = decay_seconds(s.decay) * model_decay[mi];
      if (released_ && !mute_rings(s.mute)) t60 = std::min(t60, mute_seconds(s.mute));
      // The kalimba's string part is only the thump of the tine: keep it short
      const float string_t60 = m == Model::kalimba ? std::min(t60, 0.25f) : t60;
      const float buzz_amount = m == Model::sitar ? 0.012f : 0.f;

      const float d1 = dsp::String::delay_for(freq, sr, coef);
      period1_ = d1 + coef;
      string1_.set(d1, now ? 0 : control_rate, dsp::loop_gain(freq, string_t60, coef, sr), coef, buzz_amount * d1);

      doubled_ = s.doubled > 0.005f;
      if (doubled_) {
        const float f2 = freq * std::exp2(double_cents(s.doubled) / 1200.f);
        const float d2 = dsp::String::delay_for(f2, sr, coef);
        period2_ = d2 + coef;
        string2_.set(d2, now ? 0 : control_rate, dsp::loop_gain(f2, string_t60, coef, sr), coef, buzz_amount * d2);
      }

      if (m == Model::kalimba) {
        tine1_.set(freq, t60, sr);
        // A kalimba tine's first overtone is about 5.9 times the fundamental, and dies much faster
        tine2_.set(freq * 5.9f, t60 * 0.12f, sr);
      }

      // Go to sleep once everything has died away (about -80 dB), so the voice costs nothing
      if (!now) {
        float level = string1_.level();
        if (doubled_) level = std::max(level, string2_.level());
        if (m == Model::kalimba) level = std::max({level, tine1_.level(), tine2_.level()});
        asleep_ = level < 1e-4f;
      }
    }

    const State& state_;
    Shared& shared_;
    dsp::String string1_;
    dsp::String string2_;
    dsp::Tine tine1_;
    dsp::Tine tine2_;
    float period1_ = 100;
    float period2_ = 100;
    int countdown_ = 0;
    bool released_ = true;
    bool doubled_ = false;
    bool asleep_ = true;
  };

  struct Audio final : AudioDomain, itc::Consumer<State>, ISynthAudio {
    Audio(itc::Context& c) : Consumer(c), voice_mgr_(c, Consumer::state(), shared_)
    {
      shared_.sample_rate = static_cast<float>(gam::Domain::master().spu());
      on_state_change(Consumer::state());
    }

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return voice_mgr_;
    }

    void on_state_change(const State& s) noexcept override
    {
      body_amount_ = s.body;
      const float sr = shared_.sample_rate;
      // A small acoustic body: air resonance, top plate, and a broad presence bump
      body_[0].set(110, 6, sr);
      body_[1].set(230, 5, sr);
      body_[2].set(2800, 1.2f, sr);
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      const float lfo_inc = 5.5f / shared_.sample_rate;
      for (auto& out : buf) {
        // Vibrato LFO: the voices read it at their control rate
        lfo_phase_ += lfo_inc;
        if (lfo_phase_ >= 1) lfo_phase_ -= 1;
        if (--lfo_countdown_ <= 0) {
          lfo_countdown_ = Voice::control_rate;
          shared_.lfo = std::sin(2 * std::numbers::pi_v<float> * lfo_phase_);
        }
        float x = voice_mgr_();
        if (body_amount_ > 0.005f) {
          x += body_amount_ * (1.6f * body_[0](x) + 1.2f * body_[1](x) + 0.5f * body_[2](x));
        }
        out = otto::dsp::soft_limit(x);
      }
      return buf;
    }

  private:
    Shared shared_;
    float lfo_phase_ = 0;
    int lfo_countdown_ = 0;
    float body_amount_ = 0;
    std::array<dsp::BandPass, 3> body_;
    voices::VoiceManager<Voice, 6> voice_mgr_;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& c)
  {
    return std::make_unique<Audio>(c);
  }

} // namespace otto::engines::pluck
