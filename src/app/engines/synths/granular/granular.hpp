#pragma once

#include <cmath>

#include "lib/audio.hpp"
#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"

#include "source.hpp"
#include "state.hpp"

namespace otto::engines::granular {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_sources_screen(itc::Context&);

  /// Granular synth. Plays short windowed grains of a source (a built-in sound from data/granular/ or a tape take
  /// from data/tape/takes/), pitched by the keys. See docs/GRANULAR.md.
  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "GRAIN"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_sources_screen,
  };

  // Parameter curves, shared by the audio and the screens

  /// 10 ms .. 800 ms
  inline float grain_seconds(float s) noexcept
  {
    return 0.01f * std::pow(80.f, s);
  }

  /// 2 .. 80 grains per second per note
  inline float density_hz(float d) noexcept
  {
    return 2.f * std::pow(40.f, d);
  }

  /// Half-width of the random start offset, as a fraction of the source (0 .. 0.5)
  inline float spray_fraction(float s) noexcept
  {
    return 0.5f * s * s;
  }

  inline float attack_seconds(float a) noexcept
  {
    return 0.002f + 4.f * a * a;
  }

  inline float release_seconds(float r) noexcept
  {
    return 0.01f + 8.f * r * r;
  }

  /// Scan speed as a multiple of real time: -2 .. 2, with 0 in the middle
  inline float scan_speed(float s) noexcept
  {
    const float v = (s - 0.5f) * 2.f;
    return 2.f * v * std::abs(v);
  }

  /// Largest random pitch offset of a grain, in semitones (0 .. 12)
  inline float spread_semitones(float s) noexcept
  {
    return 12.f * s * s;
  }

} // namespace otto::engines::granular
