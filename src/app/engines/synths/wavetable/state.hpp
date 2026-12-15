#pragma once

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::wavetable {

  struct State {
    // Main screen. The bank is picked with the page keys A-D.
    util::StaticallyBounded<int, 0, 3> bank = 0;
    util::StaticallyBounded<float, 0, 1> position = 0.f;
    util::StaticallyBounded<float, 0, 1> detune = 0.15f;
    util::StaticallyBounded<float, 0, 1> cutoff = 1.f;
    util::StaticallyBounded<float, 0, 1> resonance = 0.1f;

    // Volume envelope
    util::StaticallyBounded<float, 0, 1> attack = 0.05f;
    util::StaticallyBounded<float, 0, 1> decay = 0.3f;
    util::StaticallyBounded<float, 0, 1> sustain = 0.8f;
    util::StaticallyBounded<float, 0, 1> release = 0.3f;
    // Wave envelope (moves the wave position)
    util::StaticallyBounded<float, 0, 1> wave_attack = 0.2f;
    util::StaticallyBounded<float, 0, 1> wave_decay = 0.4f;
    util::StaticallyBounded<float, 0, 1> wave_sustain = 0.3f;
    util::StaticallyBounded<float, -1, 1> env_to_wave = 0.f;
    // LFO (shared by all voices, faded in per voice)
    util::StaticallyBounded<float, 0, 1> lfo_speed = 0.25f;
    util::StaticallyBounded<int, 0, 4> lfo_type = 0;
    util::StaticallyBounded<float, 0, 1> lfo_fade = 0.2f;
    util::StaticallyBounded<float, 0, 1> lfo_to_wave = 0.f;
    // More targets
    util::StaticallyBounded<float, -1, 1> env_to_filter = 0.f;
    util::StaticallyBounded<float, 0, 1> lfo_to_filter = 0.f;
    util::StaticallyBounded<float, 0, 1> lfo_to_pitch = 0.f;
    util::StaticallyBounded<float, 0, 1> sub = 0.f;

    int active_idx = 0;
    bool shift = false;

    DECL_VISIT(bank,
               position,
               detune,
               cutoff,
               resonance,
               attack,
               decay,
               sustain,
               release,
               wave_attack,
               wave_decay,
               wave_sustain,
               env_to_wave,
               lfo_speed,
               lfo_type,
               lfo_fade,
               lfo_to_wave,
               env_to_filter,
               lfo_to_filter,
               lfo_to_pitch,
               sub,
               active_idx);
  };

} // namespace otto::engines::wavetable
