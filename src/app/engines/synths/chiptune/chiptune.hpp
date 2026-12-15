#pragma once

#include "lib/audio.hpp"
#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"
#include "lib/midi.hpp"

#include "app/services/graphics.hpp"

#include "state.hpp"

namespace otto::engines::chiptune {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_voices_screen(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);

  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "CHIPTUNE"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_voices_screen,
  };

} // namespace otto::engines::chiptune
