#pragma once

#include <array>

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::arp {

  enum struct PlayMode { up, down, updown, downup, updowninc, downupinc, manual, chord, random };
  enum struct OctaveMode { standard, octaveup, doubleoctaveup, octaveupunison, fifthunison, octavedownup, multiply };

  struct Rate {
    const char* name;
    float steps_per_beat;
  };
  inline constexpr std::array<Rate, 6> rates = {{
    {"1/4", 1},
    {"1/8", 2},
    {"1/8T", 3},
    {"1/16", 4},
    {"1/16T", 6},
    {"1/32", 8},
  }};

  struct State {
    util::SelectableEnum<PlayMode, util::bounds_policies::wrap> playmode = {PlayMode::up};
    util::SelectableEnum<OctaveMode, util::bounds_policies::wrap> octavemode = {OctaveMode::standard};
    util::StaticallyBounded<float, 0, 1> note_length = 0.2f;
    /// Quarter notes per minute. (Replaces the old `bpm`, which was really steps per minute.)
    util::StaticallyBounded<int, 40, 300> tempo = 120;
    /// Index into `rates`: how many steps per quarter note
    util::StaticallyBounded<int, 0, 5> rate = 3;
    /// Page B swaps RATE for LENGTH on the red encoder
    int page = 0;
    // This is only untl we have a proper enginedispatcher
    bool active = false;

    DECL_VISIT(playmode, octavemode, note_length, tempo, rate, active);
  };

} // namespace otto::engines::arp
