#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "state.hpp"

namespace otto::engines::granular {

  /// A mono sound to take grains from, stored as 16-bit to keep memory down
  struct Source {
    std::string name;
    std::filesystem::path path;
    std::vector<std::int16_t> data;
    float sample_rate = 48000;
    /// Brings every source to the same loudness, so quiet takes play as loud as the built-in sources
    float gain = 1;
  };

  /// Longest part of a file that is loaded. Takes can be minutes long; a minute is 5.8 MB at 48 kHz.
  constexpr float max_source_seconds = 60;

  /// Read a WAV file (PCM 8/16/24/32-bit or 32-bit float, any channel count) as mono, at most `max_seconds` of
  /// it. Throws on errors.
  std::unique_ptr<Source> load_source(const std::filesystem::path& path, float max_seconds = max_source_seconds);

  /// Display name of a source file: "01_vox.wav" -> "VOX", "take007.wav" -> "TAKE 7"
  std::string source_name(const std::filesystem::path& path);

  struct SourceEntry {
    std::string name;
    std::filesystem::path path;
    bool is_take = false;
  };

  /// The built-in sources (`<data>/granular/*.wav`, by file name) followed by the tape takes
  /// (`<data>/tape/takes/*.wav`, oldest first). Reads the directories, so call it off the audio thread.
  std::vector<SourceEntry> find_sources();

} // namespace otto::engines::granular
