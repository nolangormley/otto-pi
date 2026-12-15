#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <Gamma/Domain.h>

#include "lib/dsp/soft_limit.hpp"
#include "lib/voices/voice_manager.hpp"

#include "app/services/audio.hpp"

#include "organ.hpp"

namespace otto::engines::organ {

  namespace {
    constexpr float two_pi = 2.f * std::numbers::pi_v<float>;

    /// 1024-point sine table with a guard point, shared by the tonewheels and the modulators.
    /// A 32-bit phase indexes it with its top 10 bits; the next bits interpolate.
    struct SineTable {
      static constexpr int bits = 10;
      static constexpr int size = 1 << bits;
      std::array<float, size + 1> t = {};

      SineTable() noexcept
      {
        for (int i = 0; i <= size; i++) {
          t[static_cast<std::size_t>(i)] = std::sin(two_pi * static_cast<float>(i) / static_cast<float>(size));
        }
      }

      [[nodiscard]] float operator()(std::uint32_t phase) const noexcept
      {
        constexpr int shift = 32 - bits;
        const auto i = phase >> shift;
        const float frac = static_cast<float>(phase & ((1u << shift) - 1u)) * (1.f / static_cast<float>(1u << shift));
        const float a = t[i];
        return a + (t[i + 1] - a) * frac;
      }

      /// Sine of a 0..1 phase
      [[nodiscard]] float unit(float phase01) const noexcept
      {
        return (*this)(static_cast<std::uint32_t>(phase01 * 4294967296.f));
      }
    };

    const SineTable& sine() noexcept
    {
      static const SineTable table;
      return table;
    }

    /// Fractional delay line, power-of-two size
    template<int N>
    struct Delay {
      static_assert((N & (N - 1)) == 0);
      std::array<float, N> buf = {};
      int w = 0;

      void push(float x) noexcept
      {
        w = (w + 1) & (N - 1);
        buf[static_cast<std::size_t>(w)] = x;
      }

      /// `d` samples ago, 0 <= d < N - 1
      [[nodiscard]] float tap(float d) const noexcept
      {
        const int di = static_cast<int>(d);
        const float frac = d - static_cast<float>(di);
        const float a = buf[static_cast<std::size_t>((w - di) & (N - 1))];
        const float b = buf[static_cast<std::size_t>((w - di - 1) & (N - 1))];
        return a + (b - a) * frac;
      }
    };

    float one_pole_coef(float hz, float sr) noexcept
    {
      return 1.f - std::exp(-two_pi * hz / sr);
    }

    float time_coef(float seconds, float sr) noexcept
    {
      return 1.f - std::exp(-1.f / (seconds * sr));
    }
  } // namespace

  /// Settings every voice reads, computed once per state change by the audio engine
  struct Shared {
    float sample_rate = 48000;
    std::array<float, num_drawbars> amp = {};
    /// Bumped whenever `amp` changes, so the voices refresh their own copy
    int version = 0;
    int perc_bar = -1;
    float perc_amp = 0;
    float perc_mul = 0.999f;
    float click = 0;
    float attack_coef = 0.1f;
    float release_coef = 0.01f;
    float click_mul = 0.99f;
  };

  /// One key: nine tonewheels mixed by the drawbars, plus percussion and key click.
  ///
  /// The wheels are plain table-lookup sines on 32-bit phase accumulators, and drawbars at 0 are skipped, so a
  /// voice costs a few multiply-adds per drawbar pulled out.
  struct Voice : voices::VoiceBase<Voice> {
    explicit Voice(const Shared& sh) noexcept : sh_(sh)
    {
      // Tonewheels run freely and are not in phase with each other, like a real organ. Spread the start phases.
      static std::uint32_t seed = 0x9e3779b9u;
      for (auto& p : phase_) {
        seed = seed * 1664525u + 1013904223u;
        p = seed;
      }
      noise_ = seed | 1u;
    }

    void on_note_on() noexcept
    {
      gate_ = true;
      perc_env_ = 1.f;
      click_env_ = sh_.click;
    }

    void on_note_off() noexcept
    {
      gate_ = false;
      // Key contacts click on release too, more softly
      click_env_ = std::max(click_env_, sh_.click * 0.4f);
    }

    [[nodiscard]] bool is_silent() const noexcept
    {
      return !gate_ && env_ < 1e-4f && click_env_ < 1e-4f;
    }

    float operator()() noexcept
    {
      if (frequency() != freq_ || version_ != sh_.version) refresh();

      // Gate envelope: a few ms either way, like a key contact
      env_ += ((gate_ ? 1.f : 0.f) - env_) * (gate_ ? sh_.attack_coef : sh_.release_coef);

      const auto& tab = sine();
      float sum = 0;
      for (int i = 0; i < num_drawbars; i++) {
        const auto ui = static_cast<std::size_t>(i);
        float a = amp_[ui];
        if (i == perc_bar_) a += sh_.perc_amp * perc_env_;
        phase_[ui] += inc_[ui];
        if (a != 0.f) sum += a * tab(phase_[ui]);
      }
      perc_env_ *= sh_.perc_mul;

      float out = sum * env_;

      if (click_env_ > 1e-4f) {
        // High-passed white noise, a couple of ms long
        noise_ = noise_ * 1664525u + 1013904223u;
        const float n = static_cast<float>(static_cast<std::int32_t>(noise_)) * (1.f / 2147483648.f);
        click_lp_ += (n - click_lp_) * 0.25f;
        out += (n - click_lp_) * click_env_;
        click_env_ *= sh_.click_mul;
      }
      return out;
    }

  private:
    /// New pitch or new drawbars: recompute the wheel increments and drop wheels above 16 kHz
    void refresh() noexcept
    {
      freq_ = frequency();
      version_ = sh_.version;
      perc_bar_ = sh_.perc_bar;
      const double to_inc = 4294967296.0 / static_cast<double>(sh_.sample_rate);
      const float limit = std::min(16000.f, 0.45f * sh_.sample_rate);
      for (std::size_t i = 0; i < num_drawbars; i++) {
        const float f = freq_ * drawbar_ratio[i];
        inc_[i] = static_cast<std::uint32_t>(static_cast<double>(f) * to_inc);
        amp_[i] = f < limit ? sh_.amp[i] : 0.f;
      }
      if (perc_bar_ >= 0 && freq_ * drawbar_ratio[static_cast<std::size_t>(perc_bar_)] >= limit) perc_bar_ = -1;
    }

    const Shared& sh_;
    std::array<std::uint32_t, num_drawbars> phase_ = {};
    std::array<std::uint32_t, num_drawbars> inc_ = {};
    std::array<float, num_drawbars> amp_ = {};
    float freq_ = -1;
    int version_ = -1;
    int perc_bar_ = -1;
    bool gate_ = false;
    float env_ = 0;
    float perc_env_ = 0;
    float click_env_ = 0;
    float click_lp_ = 0;
    std::uint32_t noise_ = 1;
  };

  /// The voices, then the effects chain on their mono sum: vibrato / chorus -> overdrive -> rotary speaker
  struct Audio final : AudioDomain, itc::Consumer<State>, itc::Producer<AudioState>, ISynthAudio {
    /// Per-voice level, before the voice manager's own scaling. Set by ear-level RMS: at 0.6 a held JAZZ note at
    /// the default volume measures about the same RMS per voice as an OTTOFM note (0.52).
    static constexpr float output_gain = 0.6f;

    Audio(itc::Context& c) : Consumer(c), Producer(c), voice_mgr_(c, shared_)
    {
      sr_ = static_cast<float>(gam::Domain::master().spu());
      shared_.sample_rate = sr_;
      xover_coef_ = one_pole_coef(800.f, sr_);
      (void) sine(); // build the table here, not on the audio thread
      on_state_change(Consumer::state());
    }

    midi::IMidiHandler& midi_handler() noexcept override
    {
      return voice_mgr_;
    }

    void on_state_change(const State& s) noexcept override
    {
      // Drawbars. More drawbars get louder, but less than the plain sum would, so FULL doesn't blow up.
      float sum = 0;
      for (std::size_t i = 0; i < num_drawbars; i++) {
        shared_.amp[i] = drawbar_amp(s.drawbars[i]);
        sum += shared_.amp[i];
      }
      const float norm = output_gain / std::pow(std::max(1.f, sum), 0.35f);
      for (auto& a : shared_.amp) a *= norm;
      shared_.version++;

      // Percussion
      const auto perc = static_cast<Perc>(static_cast<int>(s.perc));
      shared_.perc_bar = perc == Perc::second ? perc_drawbar_second : perc == Perc::third ? perc_drawbar_third : -1;
      shared_.perc_amp = shared_.perc_bar >= 0 ? s.perc_level * 1.2f * norm : 0.f;
      shared_.perc_mul = std::exp(-1.f / (perc_seconds(s.perc_decay) * sr_));

      // Key click and the gate envelope. Without click the keys still start in 1.5 ms instead of 0.3 ms.
      shared_.click = s.click * s.click * 0.5f;
      shared_.attack_coef = time_coef(0.0015f - 0.0012f * s.click, sr_);
      shared_.release_coef = time_coef(0.008f, sr_);
      shared_.click_mul = std::exp(-1.f / (0.0025f * sr_));

      // Vibrato / chorus: a delay swept at 6.9 Hz. Depth is the pitch swing: V1 0.3 %, V2 0.6 %, V3 1.1 %.
      const auto vib = static_cast<Vibrato>(static_cast<int>(s.vibrato));
      static constexpr std::array<float, 7> swing = {0, 0.003f, 0.006f, 0.011f, 0.003f, 0.006f, 0.011f};
      vib_on_ = vib != Vibrato::off;
      vib_chorus_ = vib >= Vibrato::c1;
      vib_depth_ = swing[static_cast<std::size_t>(vib)] * sr_ / (two_pi * vib_hz);
      vib_inc_ = vib_hz / sr_;

      // Overdrive: gain into a soft clipper, with part of the gain taken back off afterwards
      drive_ = s.drive;
      drive_gain_ = 1.f + 14.f * s.drive * s.drive;
      drive_makeup_ = 1.f / std::sqrt(drive_gain_);

      // Rotary speaker
      const auto rot = static_cast<Rotary>(static_cast<int>(s.rotary));
      rot_target_mix_ = rot == Rotary::off ? 0.f : 1.f;
      horn_target_ = rot == Rotary::fast ? 6.8f : rot == Rotary::slow ? 0.8f : 0.f;
      drum_target_ = rot == Rotary::fast ? 5.9f : rot == Rotary::slow ? 0.67f : 0.f;
      rot_depth_ = s.rotary_depth;

      volume_ = s.volume * s.volume * 1.5f;
    }

    util::audio_buffer process() noexcept override
    {
      auto buf = buffer_pool().allocate();
      publish_every_ = std::max(1, static_cast<int>(0.02f * sr_) / std::max<int>(1, static_cast<int>(buf.size())));
      const auto& tab = sine();
      const float scale = sr_ / 48000.f;
      // Rotor inertia: the horn gets up to speed in about a second, the heavy drum takes several
      const float horn_up = time_coef(0.7f, sr_);
      const float horn_down = time_coef(0.9f, sr_);
      const float drum_up = time_coef(3.f, sr_);
      const float drum_down = time_coef(4.f, sr_);
      const float mix_coef = time_coef(0.05f, sr_);
      const float horn_doppler = rot_depth_ * 14.f * scale;
      const float drum_doppler = rot_depth_ * 5.f * scale;
      const float horn_am = rot_depth_ * 0.45f;
      const float drum_am = rot_depth_ * 0.25f;

      for (auto& out : buf) {
        float x = voice_mgr_();

        // Scanner vibrato / chorus
        if (vib_on_) {
          vib_.push(x);
          vib_phase_ += vib_inc_;
          if (vib_phase_ >= 1.f) vib_phase_ -= 1.f;
          const float wet = vib_.tap(1.f + vib_depth_ * (1.f + tab.unit(vib_phase_)));
          x = vib_chorus_ ? 0.5f * (x + wet) : wet;
        }

        // Overdrive
        if (drive_ > 0.001f) {
          float d = std::clamp(x * drive_gain_, -3.f, 3.f);
          d = d * (27.f + d * d) / (27.f + 9.f * d * d);
          x = d * drive_makeup_;
        }

        // Rotary speaker: horn (above 800 Hz) and drum (below), each with doppler from a swept delay and the
        // level change of the speaker turning towards and away from you
        horn_hz_ += (horn_target_ - horn_hz_) * (horn_target_ > horn_hz_ ? horn_up : horn_down);
        drum_hz_ += (drum_target_ - drum_hz_) * (drum_target_ > drum_hz_ ? drum_up : drum_down);
        rot_mix_ += (rot_target_mix_ - rot_mix_) * mix_coef;
        if (rot_mix_ > 1e-3f) {
          horn_phase_ += horn_hz_ / sr_;
          if (horn_phase_ >= 1.f) horn_phase_ -= 1.f;
          drum_phase_ += drum_hz_ / sr_;
          if (drum_phase_ >= 1.f) drum_phase_ -= 1.f;
          xover_lp_ += (x - xover_lp_) * xover_coef_;
          const float lo = xover_lp_;
          const float hi = x - lo;
          horn_.push(hi);
          drum_.push(lo);
          const float hs = tab.unit(horn_phase_);
          const float hc = tab.unit(horn_phase_ + 0.25f < 1.f ? horn_phase_ + 0.25f : horn_phase_ - 0.75f);
          const float ds = tab.unit(drum_phase_);
          const float dc = tab.unit(drum_phase_ + 0.25f < 1.f ? drum_phase_ + 0.25f : drum_phase_ - 0.75f);
          const float h = horn_.tap(16.f * scale + horn_doppler * hs) * (1.f - horn_am * (0.5f + 0.5f * hc));
          const float dr = drum_.tap(16.f * scale + drum_doppler * ds) * (1.f - drum_am * (0.5f + 0.5f * dc));
          // Horn and drum lose some level on average to the AM; give it back so OFF and SLOW sound as loud
          const float rot = (h * (1.f + 0.5f * horn_am) + dr * (1.f + 0.5f * drum_am));
          x = x + (rot - x) * rot_mix_;
        } else {
          // Keep the delay lines fed so switching the rotor on doesn't replay old audio
          horn_.push(0);
          drum_.push(0);
          xover_lp_ = 0;
        }

        out = dsp::soft_limit(x * volume_);
      }

      // The screens only draw the rotors at 30 fps, so publish about every 20 ms
      if (++publish_count_ >= publish_every_) {
        publish_count_ = 0;
        Producer::commit([&](AudioState& a) {
          a.horn_hz = horn_hz_;
          a.drum_hz = drum_hz_;
          a.horn_angle = horn_phase_;
          a.drum_angle = drum_phase_;
        });
      }
      return buf;
    }

  private:
    static constexpr float vib_hz = 6.9f;

    float sr_ = 48000;
    Shared shared_;

    Delay<128> vib_;
    bool vib_on_ = false;
    bool vib_chorus_ = false;
    float vib_depth_ = 0;
    float vib_inc_ = 0;
    float vib_phase_ = 0;

    float drive_ = 0;
    float drive_gain_ = 1;
    float drive_makeup_ = 1;

    Delay<256> horn_;
    Delay<256> drum_;
    float xover_coef_ = 0.1f;
    float xover_lp_ = 0;
    float horn_target_ = 0.8f;
    float drum_target_ = 0.67f;
    float horn_hz_ = 0;
    float drum_hz_ = 0;
    float horn_phase_ = 0;
    float drum_phase_ = 0.37f;
    float rot_target_mix_ = 1;
    float rot_mix_ = 0;
    float rot_depth_ = 0.7f;

    float volume_ = 1;
    int publish_count_ = 0;
    int publish_every_ = 4;

    voices::VoiceManager<Voice, 8> voice_mgr_;
  };

  std::unique_ptr<ISynthAudio> make_audio(itc::Context& c)
  {
    return std::make_unique<Audio>(c);
  }

} // namespace otto::engines::organ
