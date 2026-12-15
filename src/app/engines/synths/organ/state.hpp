#pragma once

#include <array>

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::organ {

  /// Drawbars, left to right: 16' 5 1/3' 8' 4' 2 2/3' 2' 1 3/5' 1 1/3' 1'
  constexpr int num_drawbars = 9;

  /// Percussion: off, on the 4' (2nd harmonic) or on the 2 2/3' (3rd harmonic)
  enum class Perc { off, second, third };
  /// Scanner vibrato / chorus settings
  enum class Vibrato { off, v1, v2, v3, c1, c2, c3 };
  /// Rotary speaker: bypassed, slow (chorale) or fast (tremolo)
  enum class Rotary { off, slow, fast };

  using Drawbar = util::StaticallyBounded<int, 0, 8>;

  struct State {
    std::array<Drawbar, num_drawbars> drawbars = {8, 8, 8, 0, 0, 0, 0, 0, 0};
    /// The drawbar the LEVEL encoder changes
    util::StaticallyBounded<int, 0, num_drawbars - 1> bar = 2;
    /// Last registration picked with the PRESET encoder
    util::StaticallyBounded<int, 0, 7> preset = 0;
    util::StaticallyBounded<int, 0, 2> rotary = 1;

    // ENVELOPE screen, page A: percussion
    util::StaticallyBounded<int, 0, 2> perc = 0;
    util::StaticallyBounded<float, 0, 1> perc_decay = 0.3f;
    util::StaticallyBounded<float, 0, 1> perc_level = 0.6f;
    util::StaticallyBounded<float, 0, 1> click = 0.3f;

    // ENVELOPE screen, page B: tone
    util::StaticallyBounded<int, 0, 6> vibrato = 0;
    util::StaticallyBounded<float, 0, 1> drive = 0.15f;
    /// How much the rotary speaker moves the sound (doppler + amplitude)
    util::StaticallyBounded<float, 0, 1> rotary_depth = 0.7f;
    util::StaticallyBounded<float, 0, 1> volume = 0.8f;

    /// ENVELOPE screen page, 0 = PERC, 1 = TONE
    util::StaticallyBounded<int, 0, 1> page = 0;

    DECL_VISIT(drawbars,
               bar,
               preset,
               rotary,
               perc,
               perc_decay,
               perc_level,
               click,
               vibrato,
               drive,
               rotary_depth,
               volume,
               page);
  };

  /// Written by the audio thread for the screens: the rotors' current speed and angle
  struct AudioState {
    float horn_hz = 0;
    float drum_hz = 0;
    /// 0..1, one turn
    float horn_angle = 0;
    float drum_angle = 0;
  };

} // namespace otto::engines::organ
