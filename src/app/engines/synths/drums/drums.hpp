#pragma once

#include "lib/audio.hpp"
#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"

#include "kit.hpp"
#include "state.hpp"

namespace otto::engines::drums {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_kits_screen(itc::Context&);

  /// Sample-based drum machine. Kits live in data/drums/ (808, ACOUSTIC, BRUSHES ship with BEEPBOOP).
  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "DRUMS"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_kits_screen,
  };

  /// Pad played by a MIDI note
  constexpr int pad_of_note(int note) noexcept
  {
    return note % num_pads;
  }

  /// Exponential decay time constant (seconds) for a pad's DECAY setting below 1
  inline float decay_seconds(float d) noexcept
  {
    return 0.015f + 1.5f * d * d;
  }

  inline const char* note_name(int pad) noexcept
  {
    static constexpr std::array<const char*, num_pads> names = {"C",  "C#", "D",  "D#", "E",  "F",
                                                                "F#", "G",  "G#", "A",  "A#", "B"};
    return names[static_cast<std::size_t>(pad)];
  }

} // namespace otto::engines::drums
