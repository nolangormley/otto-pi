#pragma once

#include <array>
#include <cmath>
#include <string_view>

#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"

#include "state.hpp"
#include "tables.hpp"

namespace otto::engines::wavetable {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_voices_screen(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);

  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "WAVETABLE"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_voices_screen,
  };

  // ---- Shared between audio and graphics ----

  constexpr std::array<std::string_view, 5> lfo_names = {"SINE", "TRI", "RAMP", "SQUARE", "RANDOM"};

  /// Envelope stage length in seconds (same curve as the other engines)
  inline float stage_seconds(float d) noexcept
  {
    return 5 * d * d + 0.001f;
  }
  /// LFO rate in Hz: 0.05 .. ~12
  inline float lfo_hz(float speed) noexcept
  {
    return 0.05f + 12.f * speed * speed;
  }
  /// Unison detune of the second oscillator in cents: 0 .. 40
  inline float detune_cents(float d) noexcept
  {
    return 40.f * d * d;
  }
  /// Filter cutoff in Hz: 30 Hz .. 19 kHz, exponential
  inline float cutoff_hz(float c) noexcept
  {
    return 30.f * std::exp2(c * 9.3f);
  }
  /// LFO waveform at `phase` (0..1), bipolar. `rnd` is the held random value for RANDOM.
  inline float lfo_shape(int type, float phase, float rnd) noexcept
  {
    switch (type) {
      case 0: return std::sin(6.2831853f * phase);
      case 1: return phase < 0.5f ? 4 * phase - 1 : 3 - 4 * phase;
      case 2: return 2 * phase - 1;
      case 3: return phase < 0.5f ? 1.f : -1.f;
      default: return rnd;
    }
  }

} // namespace otto::engines::wavetable
