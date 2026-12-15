#pragma once

#include <cmath>

#include "lib/audio.hpp"
#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"

#include "instrument.hpp"
#include "state.hpp"

namespace otto::engines::piano {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_instruments_screen(itc::Context&);

  /// Multisampled piano (a small sample player). Instruments live in data/instruments/; BEEPBOOP ships the
  /// UPRIGHT piano. See docs/PIANO.md.
  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "PIANO"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_instruments_screen,
  };

  /// Seconds for a note to fade after its key is let go (to -60 dB is about 7x this)
  inline float release_seconds(float r) noexcept
  {
    return 0.02f + 1.5f * r * r;
  }

  /// Extra fade time constant while a key is held, for DECAY settings below 1
  inline float decay_seconds(float d) noexcept
  {
    return 0.05f + 4.f * d * d;
  }

  /// Low-pass corner for a TONE setting, or 0 for open
  inline float tone_hz(float t) noexcept
  {
    return t >= 0.99f ? 0.f : 250.f * std::pow(64.f, t);
  }

  /// Velocity (0..1) a note plays at: the played velocity moved by HARDNESS
  inline float effective_velocity(float velocity, float hardness) noexcept
  {
    return std::clamp(velocity + hardness - 0.5f, 0.01f, 1.f);
  }

} // namespace otto::engines::piano
