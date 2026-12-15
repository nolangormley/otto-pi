#include "json.hpp"

#include <fstream>

#include "lib/util/atomic_file.hpp"

namespace otto::json {

  value parse_file(const std::filesystem::path& path)
  {
    std::ifstream f(path);
    return value::parse(f, nullptr, true, true);
  }

  void write_to_file(const value& v, const std::filesystem::path& path)
  {
    util::write_file_atomically(path, v.dump(4) + "\n");
  }

} // namespace otto::json
