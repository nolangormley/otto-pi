#pragma once

#include <filesystem>
#include <string_view>

namespace otto::util {

  /// Write `text` to `path` so that a power cut leaves either the old file or the new file, never a part.
  ///
  /// Writes `path.tmp`, syncs it, renames it over `path` and syncs the directory.
  /// Returns false (and logs) when a step fails. The old file stays when it fails.
  bool write_file_atomically(const std::filesystem::path& path, std::string_view text);

} // namespace otto::util
