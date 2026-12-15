#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

/// 16-bit mono WAV helpers shared by the tape and the takes (storage.cpp)
namespace otto::engines::tape::wav {

  /// 44-byte header of a 16-bit mono PCM WAV file
  std::vector<std::uint8_t> wav_header(std::uint32_t frames, std::uint32_t sample_rate);

  /// Write the whole buffer, then fsync and rename over `path`, so a power cut never leaves a half-written file.
  bool write_atomically(const std::filesystem::path& path,
                        const void* header,
                        std::size_t header_size,
                        const void* data,
                        std::size_t data_size);

} // namespace otto::engines::tape::wav
