#pragma once

#include <array>
#include <cstdint>

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::piano {

  constexpr int max_instruments = 32;

  struct State {
    /// Index into InstrumentLibrary::entries()
    util::StaticallyBounded<int, 0, max_instruments - 1> instrument = 0;
    /// Added to each note's velocity (0.5 = as played). The keys always play at velocity 0.5, so this is how
    /// hard they hit: below ~0.63 plays the soft samples, above it the hard ones.
    util::StaticallyBounded<float, 0, 1> hardness = 0.5f;
    /// How long a note rings after its key is let go (see release_seconds)
    util::StaticallyBounded<float, 0, 1> release = 0.43f;
    /// 1 = notes ring out naturally while held, lower = they die away sooner (see decay_seconds)
    util::StaticallyBounded<float, 0, 1> decay = 1.f;
    /// Low-pass brightness. 1 = open
    util::StaticallyBounded<float, 0, 1> tone = 1.f;
    util::StaticallyBounded<float, 0, 1> volume = 0.8f;
    /// Semitones
    util::StaticallyBounded<int, -24, 24> transpose = 0;
    /// Sustain pedal: while on, letting go of a key doesn't stop the note
    bool sustain = false;

    DECL_VISIT(instrument, hardness, release, decay, tone, volume, transpose, sustain);
  };

  struct Instrument;

  /// Written by the logic thread once an instrument is loaded. Not saved: the index in `State` is.
  struct InstrumentState {
    const Instrument* instrument = nullptr;
    int index = -1;
  };

  /// Written by the audio thread about 50 times a second while notes sound, for the keyboard on the screens
  struct AudioState {
    /// Loudness of each MIDI note now, 0..255
    std::array<std::uint8_t, 128> level = {};
    /// The velocity layer the last note played (0 = softest)
    int last_layer = 0;
    int layers = 1;
    int voices = 0;
  };

} // namespace otto::engines::piano
