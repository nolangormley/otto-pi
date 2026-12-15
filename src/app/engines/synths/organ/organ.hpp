#pragma once

#include <array>
#include <cmath>
#include <string_view>

#include "lib/audio.hpp"
#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"

#include "state.hpp"

namespace otto::engines::organ {

  std::unique_ptr<ILogic> make_logic(itc::Context&);
  std::unique_ptr<ISynthAudio> make_audio(itc::Context&);
  ScreenWithHandler make_main_screen(itc::Context&);
  ScreenWithHandler make_mod_screen(itc::Context&);
  ScreenWithHandler make_voices_screen(itc::Context&);

  /// Drawbar (tonewheel) organ: 9 sine drawbars, percussion, key click, scanner vibrato / chorus, overdrive and
  /// a rotary speaker. See docs/ORGAN.md.
  // NOLINTNEXTLINE
  inline SynthEngineFactory factory = {
    ._metadata = {.name = "ORGAN"},
    .make_logic = make_logic,
    .make_audio = make_audio,
    .make_mod_screen = make_mod_screen,
    .make_main_screen = make_main_screen,
    .make_voices_screen = make_voices_screen,
  };

  /// Pitch of each drawbar relative to the played note (8' = the note itself)
  constexpr std::array<float, num_drawbars> drawbar_ratio = {0.5f, 1.5f, 1.f, 2.f, 3.f, 4.f, 5.f, 6.f, 8.f};
  /// Footage written on each drawbar
  constexpr std::array<std::string_view, num_drawbars> drawbar_name = {"16", "5 1/3", "8",     "4", "2 2/3",
                                                                       "2",  "1 3/5", "1 1/3", "1"};
  /// Drawbar of the 2nd and 3rd harmonic percussion (4' and 2 2/3')
  constexpr int perc_drawbar_second = 3;
  constexpr int perc_drawbar_third = 4;

  /// Amplitude of a drawbar position: each step is about 3 dB, 8 = full
  inline float drawbar_amp(int level) noexcept
  {
    if (level <= 0) return 0.f;
    return std::pow(10.f, -3.f * static_cast<float>(8 - level) / 20.f);
  }

  struct Registration {
    std::string_view name;
    std::array<int, num_drawbars> bars;
  };

  /// Classic drawbar settings the PRESET encoder steps through
  constexpr std::array<Registration, 8> registrations = {{
    {"JAZZ", {8, 8, 8, 0, 0, 0, 0, 0, 0}},
    {"BALLAD", {8, 3, 8, 0, 0, 0, 0, 0, 0}},
    {"GOSPEL", {8, 8, 8, 8, 0, 0, 0, 0, 0}},
    {"ROCK", {8, 8, 8, 6, 0, 0, 0, 0, 8}},
    {"FULL", {8, 8, 8, 8, 8, 8, 8, 8, 8}},
    {"FLUTE", {0, 0, 8, 0, 0, 0, 0, 0, 0}},
    {"REED", {0, 0, 8, 0, 6, 0, 4, 0, 0}},
    {"CHURCH", {8, 6, 8, 8, 6, 8, 0, 0, 6}},
  }};

  /// The registration that matches the drawbars, or -1 for a custom setting
  inline int matching_registration(const State& s) noexcept
  {
    for (std::size_t r = 0; r < registrations.size(); r++) {
      bool same = true;
      for (std::size_t i = 0; i < num_drawbars; i++) {
        if (static_cast<int>(s.drawbars[i]) != registrations[r].bars[i]) same = false;
      }
      if (same) return static_cast<int>(r);
    }
    return -1;
  }

  /// Percussion decay time constant in seconds for PERC DECAY 0..1 (about 0.2 s is "fast", 1 s "slow")
  inline float perc_seconds(float d) noexcept
  {
    return 0.08f + 1.4f * d * d;
  }

  constexpr std::array<std::string_view, 3> perc_names = {"OFF", "2ND", "3RD"};
  constexpr std::array<std::string_view, 7> vibrato_names = {"OFF", "V1", "V2", "V3", "C1", "C2", "C3"};
  constexpr std::array<std::string_view, 3> rotary_names = {"OFF", "SLOW", "FAST"};

} // namespace otto::engines::organ
