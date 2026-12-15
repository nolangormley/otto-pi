#include "atomic_file.hpp"

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

#include "lib/logging.hpp"

namespace otto::util {

  namespace {
    bool write_all(int fd, std::string_view text)
    {
      const char* p = text.data();
      std::size_t n = text.size();
      while (n > 0) {
        auto written = ::write(fd, p, n);
        if (written < 0) {
          if (errno == EINTR) continue;
          return false;
        }
        p += written;
        n -= static_cast<std::size_t>(written);
      }
      return true;
    }

    void sync_dir(const std::filesystem::path& dir)
    {
      int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY | O_DIRECTORY);
      if (fd < 0) return;
      ::fsync(fd);
      ::close(fd);
    }
  } // namespace

  bool write_file_atomically(const std::filesystem::path& path, std::string_view text)
  {
    auto tmp = path;
    tmp += ".tmp";
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
      LOGE("Cannot open {}: {}", tmp.string(), std::strerror(errno));
      return false;
    }
    bool ok = write_all(fd, text) && ::fsync(fd) == 0;
    int err = errno;
    ::close(fd);
    if (!ok) {
      LOGE("Writing {} failed: {}", tmp.string(), std::strerror(err));
      ::unlink(tmp.c_str());
      return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
      LOGE("Rename to {} failed: {}", path.string(), ec.message());
      ::unlink(tmp.c_str());
      return false;
    }
    sync_dir(path.parent_path());
    return true;
  }

} // namespace otto::util
