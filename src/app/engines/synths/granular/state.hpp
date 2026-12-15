#pragma once

#include <array>
#include <cstdint>

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::granular {

  /// Most sources listed (built-in sources first, then tape takes)
  constexpr int max_sources = 64;
  /// Grains playing at once, across all notes. This is the CPU cap: each grain costs about the same as one
  /// linear-interpolated sample read per output sample, so 32 grains should be a few % of a Pi 2B core (estimate, not measured on the Pi yet).
  constexpr int max_grains = 32;
  /// Notes held at once. A new note past this steals the oldest.
  constexpr int max_notes = 6;
  /// Points in the waveform overview the screens draw
  constexpr int peak_points = 156;
  constexpr int name_len = 24;

  using Name = std::array<char, name_len>;

  struct State {
    /// Index into the source list (built-in sources, then takes)
    util::StaticallyBounded<int, 0, max_sources - 1> source = 0;
    /// Where in the source the grains are taken from, 0..1
    util::StaticallyBounded<float, 0, 1> position = 0.3f;
    /// Grain length, see `grain_seconds`
    util::StaticallyBounded<float, 0, 1> size = 0.55f;
    /// Grains per second per note, see `density_hz`
    util::StaticallyBounded<float, 0, 1> density = 0.6f;
    /// Random offset of each grain's start around `position`
    util::StaticallyBounded<float, 0, 1> spray = 0.3f;

    /// Note envelope, see `attack_seconds` / `release_seconds`
    util::StaticallyBounded<float, 0, 1> attack = 0.25f;
    util::StaticallyBounded<float, 0, 1> release = 0.45f;
    /// How fast held notes move through the source: 0.5 = stand still, above = forwards, below = backwards
    util::StaticallyBounded<float, 0, 1> scan = 0.5f;
    /// Random pitch of each grain, see `spread_semitones`
    util::StaticallyBounded<float, 0, 1> spread = 0.1f;

    /// Bumped by the source screen so the logic looks for new takes. Not saved.
    int rescan = 0;

    DECL_VISIT(source, position, size, density, spray, attack, release, scan, spread);
  };

  struct Source;

  /// The sources found. Written by the logic thread, read by the screens.
  struct SourceListState {
    std::array<Name, max_sources> names = {};
    /// 1 for a tape take, 0 for a built-in source
    std::array<std::uint8_t, max_sources> is_take = {};
    int count = 0;
    int takes = 0;
  };

  /// The loaded source. Written by the logic thread once a source is loaded.
  /// The screens only use the copied name and peaks; only the audio thread reads `source`.
  struct SourceState {
    const Source* source = nullptr;
    int index = -1;
    Name name = {};
    float seconds = 0;
    /// Peak level per slice of the source, 0..255
    std::array<std::uint8_t, peak_points> peaks = {};
    bool failed = false;
  };

  /// Written by the audio thread every few buffers, for the screens and so the logic knows which
  /// sources it may free.
  struct AudioState {
    /// The sources grains are still reading. The logic frees any other source.
    const Source* current = nullptr;
    const Source* fading = nullptr;
    /// Where each playing grain is reading, 0..65535 over the source, and its level 0..255
    std::array<std::uint16_t, max_grains> grain_pos = {};
    std::array<std::uint8_t, max_grains> grain_level = {};
    int grains = 0;
    /// Scan offset of the newest held note, -1..1 (fraction of the source), for the position marker
    float scan_offset = 0;
    int notes = 0;
  };

} // namespace otto::engines::granular
