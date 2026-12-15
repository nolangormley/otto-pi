#pragma once

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::pluck {

  /// String models, picked with the page keys on the SYNTH screen
  enum struct Model { guitar = 0, harp = 1, kalimba = 2, sitar = 3 };
  constexpr int num_models = 4;

  struct State {
    util::StaticallyBounded<int, 0, num_models - 1> model = 0;

    // SYNTH screen
    /// How long the string rings (see `decay_seconds`)
    util::StaticallyBounded<float, 0, 1> decay = 0.45f;
    /// 0 = dark (the highs die fast), 1 = bright
    util::StaticallyBounded<float, 0, 1> tone = 0.55f;
    /// Where the string is plucked: 0 = by the bridge (thin), 0.5 = the middle (hollow)
    util::StaticallyBounded<float, 0, 1> position = 0.2f;
    /// 0 = soft finger, 1 = hard pick
    util::StaticallyBounded<float, 0, 1> hardness = 0.6f;

    // ENVELOPE screen
    /// How fast the string is damped when the key is let go. 1 = let it ring.
    util::StaticallyBounded<float, 0, 1> mute = 0.4f;
    /// Second string per note, detuned up to 25 cents (12-string chorus). 0 = off (half the CPU).
    util::StaticallyBounded<float, 0, 1> doubled = 0.f;
    /// Vibrato depth, up to half a semitone
    util::StaticallyBounded<float, 0, 1> vibrato = 0.f;
    /// Wooden body resonance
    util::StaticallyBounded<float, 0, 1> body = 0.3f;

    DECL_VISIT(model, decay, tone, position, hardness, mute, doubled, vibrato, body);
  };

} // namespace otto::engines::pluck
