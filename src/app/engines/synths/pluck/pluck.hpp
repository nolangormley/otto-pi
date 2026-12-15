#pragma once

#include <algorithm>
#include <array>

#include "lib/audio.hpp"
#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"

#include "state.hpp"

namespace otto::engines::pluck {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_voices_screen(itc::Context&);

  /// Karplus-Strong plucked strings: guitar, harp, kalimba and sitar. See docs/PLUCK.md.
  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "PLUCK"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_voices_screen,
  };

  // Shared between the screens and the audio

  inline constexpr std::array<const char*, num_models> model_names = {"GUITAR", "HARP", "KALIMBA", "SITAR"};

  /// Ring time (60 dB) in seconds for the DECAY setting, before the model's own scaling
  inline float decay_seconds(float d) noexcept
  {
    return 0.15f + 9.85f * d * d;
  }

  /// How much longer (or shorter) each model rings than a guitar
  inline constexpr std::array<float, num_models> model_decay = {1.f, 1.8f, 0.6f, 1.3f};

  /// Ring time after the key is let go for the MUTE setting. Above 0.99 the string rings on.
  inline float mute_seconds(float m) noexcept
  {
    return 0.03f + 2.f * m * m;
  }
  inline bool mute_rings(float m) noexcept
  {
    return m > 0.99f;
  }

  /// Loop filter coefficient for TONE: 0.5 = the classic Karplus-Strong average (dark), 0.05 = bright
  inline float tone_coef(float tone) noexcept
  {
    return 0.5f - 0.45f * std::clamp(tone, 0.f, 1.f);
  }

  /// Detune of the second string in cents
  inline float double_cents(float d) noexcept
  {
    return 25.f * d;
  }

  /// Vibrato depth in semitones
  inline float vibrato_semitones(float v) noexcept
  {
    return 0.5f * v * v;
  }

} // namespace otto::engines::pluck
