#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "app/engines/synths/drums/kit.hpp"

#include "state.hpp"

namespace otto::engines::piano {

  /// Mono 16-bit sample, same as the drum kits use
  using Sample = drums::Sample;

  /// One sample and the notes / velocities it plays (like an SFZ region)
  struct Zone {
    Sample sample;
    int lokey = 0;
    int hikey = 127;
    /// The note the sample was recorded at
    int root = 60;
    /// MIDI velocity range, 0..127
    int lovel = 0;
    int hivel = 127;
    /// Sustain loop in sample frames, or -1 for a one-shot that plays to its end
    std::int64_t loop_start = -1;
    std::int64_t loop_end = -1;

    [[nodiscard]] bool looped() const noexcept
    {
      return loop_end > loop_start && loop_start >= 0;
    }
  };

  /// A multisampled instrument: a folder in `<data dir>/instruments/` with an instrument.json and WAV files
  struct Instrument {
    std::string name;
    std::string license;
    std::string source;
    std::vector<Zone> zones;
    /// Number of distinct velocity ranges (for the screen)
    int layers = 1;
    std::size_t bytes = 0;

    /// The zone for a note at a MIDI velocity (0..127). Notes outside every zone's key range use the nearest
    /// zone, transposed. Returns nullptr only for an empty instrument.
    [[nodiscard]] const Zone* find(int note, int velocity) const noexcept;
    /// Which velocity layer (0 = softest) a MIDI velocity plays
    [[nodiscard]] int layer_of(int velocity) const noexcept;

    std::vector<int> layer_tops;
  };

  /// The instruments in `<data dir>/instruments/`, found once. An instrument is loaded the first time it is
  /// selected and then stays in memory until OTTO exits, so the audio thread's pointers stay valid.
  struct InstrumentLibrary {
    struct Entry {
      std::string name;
      std::filesystem::path dir;
    };

    static InstrumentLibrary& instance();

    const std::vector<Entry>& entries() const noexcept
    {
      return entries_;
    }

    /// Load (or return the already loaded) instrument at `index`. nullptr if it can't be loaded.
    /// Call from the logic thread: loading reads files.
    const Instrument* get(int index);

  private:
    InstrumentLibrary();
    std::vector<Entry> entries_;
    std::vector<std::unique_ptr<Instrument>> loaded_;
    std::mutex mutex_;
  };

} // namespace otto::engines::piano
