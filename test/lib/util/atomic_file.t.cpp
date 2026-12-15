#include "testing.t.hpp"

#include <fstream>
#include <sstream>

#include "lib/util/atomic_file.hpp"

using namespace otto;

namespace {
  std::string read_all(const std::filesystem::path& p)
  {
    std::ifstream f(p);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
  }
} // namespace

TEST_CASE ("write_file_atomically") {
  auto path = test::temp_file("atomic_file.txt");
  auto tmp = path;
  tmp += ".tmp";

  SECTION ("Writes the text and leaves no temp file") {
    REQUIRE(util::write_file_atomically(path, "hello\n"));
    REQUIRE(read_all(path) == "hello\n");
    REQUIRE_FALSE(std::filesystem::exists(tmp));
  }

  SECTION ("Replaces an existing file") {
    REQUIRE(util::write_file_atomically(path, "a long first version\n"));
    REQUIRE(util::write_file_atomically(path, "short\n"));
    REQUIRE(read_all(path) == "short\n");
  }

  SECTION ("Fails without touching anything when the directory is missing") {
    auto missing = path.parent_path() / "no-such-dir" / "file.txt";
    REQUIRE_FALSE(util::write_file_atomically(missing, "x"));
    REQUIRE_FALSE(std::filesystem::exists(missing));
  }
}
