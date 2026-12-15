#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "state.hpp"

namespace otto::engines::drums {

  /// A mono one-shot, stored as 16-bit to keep memory down
  struct Sample {
    std::vector<std::int16_t> data;
    float sample_rate = 48000;
  };

  struct Pad {
    std::string name;
    /// Velocity layers, soft to hard. Each layer holds one or more round-robin takes.
    std::vector<std::vector<Sample>> layers;
    /// Pads with the same non-zero group cut each other off (closed hat stops the open hat)
    int choke = 0;
  };

  struct Kit {
    std::string name;
    std::string license;
    std::string source;
    std::array<Pad, num_pads> pads;
    std::size_t bytes = 0;
  };

  /// Read a WAV file (PCM 8/16/24/32-bit or 32-bit float, any channel count) as mono. Throws on errors.
  Sample load_wav(const std::filesystem::path& path);

  /// The drum kits in `<data dir>/drums/`. Each kit is a folder with a `kit.json` and its WAV files.
  ///
  /// Kits are found once, and loaded the first time they are selected. A loaded kit stays in memory until
  /// OTTO exits, so pointers to it stay valid for the audio thread.
  struct KitLibrary {
    struct Entry {
      std::string name;
      std::filesystem::path dir;
    };

    static KitLibrary& instance();

    /// The kits found, in display order. Fixed after the first call.
    const std::vector<Entry>& entries() const noexcept
    {
      return entries_;
    }

    /// Load (or return the already loaded) kit at `index`. Returns nullptr when it can't be loaded.
    /// Call from the logic thread: loading reads files.
    const Kit* get(int index);

  private:
    KitLibrary();
    std::vector<Entry> entries_;
    std::vector<std::unique_ptr<Kit>> loaded_;
    std::mutex mutex_;
  };

} // namespace otto::engines::drums
