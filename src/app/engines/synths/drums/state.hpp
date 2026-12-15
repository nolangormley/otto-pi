#pragma once

#include <array>
#include <cstdint>

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::drums {

  /// Pads per kit. A note plays pad `note % 12`, so C is always the kick (like General MIDI's note 36)
  constexpr int num_pads = 12;
  constexpr int max_kits = 32;

  struct PadState {
    /// Semitones / 12, so -1..1 is -12..+12 semitones
    util::StaticallyBounded<float, -1, 1> tune = 0.f;
    /// 1 = the sample's natural length, lower = shorter
    util::StaticallyBounded<float, 0, 1> decay = 1.f;
    util::StaticallyBounded<float, 0, 1> level = 0.8f;
    DECL_VISIT(tune, decay, level);
  };

  struct State {
    util::StaticallyBounded<int, 0, max_kits - 1> kit = 0;
    /// The pad the TUNE / DECAY / LEVEL encoders change. Follows the last pad played.
    util::StaticallyBounded<int, 0, num_pads - 1> pad = 0;
    std::array<PadState, num_pads> pads = {};

    util::StaticallyBounded<float, 0, 1> volume = 0.8f;
    /// 0.5 = flat, lower = darker (low-pass), higher = thinner (high-pass)
    util::StaticallyBounded<float, 0, 1> tone = 0.5f;
    util::StaticallyBounded<float, 0, 1> drive = 0.f;

    DECL_VISIT(kit, pad, pads, volume, tone, drive);
  };

  struct Kit;

  /// Written by the logic thread once a kit is loaded. Not saved: the kit index in `State` is.
  struct KitState {
    const Kit* kit = nullptr;
    int index = -1;
  };

  /// Written by the audio thread when pads are hit, for the screens (and to make the selected pad follow)
  struct AudioState {
    int last_pad = -1;
    /// Counts hits per pad, so the screen can flash a pad each time it is hit
    std::array<std::uint16_t, num_pads> hits = {};
    std::uint32_t total_hits = 0;
  };

} // namespace otto::engines::drums
