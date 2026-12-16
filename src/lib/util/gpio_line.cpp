#include "gpio_line.hpp"

#include <cerrno>
#include <cstring>
#include <utility>

#include <fcntl.h>
#include <unistd.h>

#if __has_include(<linux/gpio.h>)
#include <linux/gpio.h>
#include <sys/ioctl.h>
#define OTTO_HAS_GPIO_CDEV 1
#endif

#include "lib/logging.hpp"

namespace otto::util {

#ifdef OTTO_HAS_GPIO_CDEV
  namespace {
    gpio_v2_line_config line_config(bool low)
    {
      gpio_v2_line_config cfg = {};
      if (low) {
        cfg.flags = GPIO_V2_LINE_FLAG_OUTPUT;
        cfg.num_attrs = 1;
        cfg.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
        cfg.attrs[0].attr.values = 0;
        cfg.attrs[0].mask = 1;
      } else {
        cfg.flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_BIAS_DISABLED;
      }
      return cfg;
    }
  } // namespace

  GpioLine::GpioLine(const std::filesystem::path& chip, int line)
  {
    int chip_fd = ::open(chip.c_str(), O_RDWR | O_CLOEXEC);
    if (chip_fd < 0) {
      LOGW("gpio: cannot open {}: {}", chip.string(), std::strerror(errno));
      return;
    }
    gpio_v2_line_request req = {};
    req.offsets[0] = static_cast<std::uint32_t>(line);
    req.num_lines = 1;
    std::strncpy(req.consumer, "otto", sizeof(req.consumer) - 1);
    req.config = line_config(false);
    if (::ioctl(chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
      LOGW("gpio: cannot get line {} of {}: {}", line, chip.string(), std::strerror(errno));
    } else {
      fd_ = req.fd;
    }
    ::close(chip_fd);
  }

  void GpioLine::pull_low(bool low) noexcept
  {
    if (fd_ < 0) return;
    auto cfg = line_config(low);
    if (::ioctl(fd_, GPIO_V2_LINE_SET_CONFIG_IOCTL, &cfg) < 0) {
      LOGW("gpio: cannot set the line: {}", std::strerror(errno));
    }
  }
#else
  GpioLine::GpioLine(const std::filesystem::path& chip, int)
  {
    LOGW("gpio: not supported on this platform, {} not used", chip.string());
  }

  void GpioLine::pull_low(bool) noexcept {}
#endif

  GpioLine::~GpioLine()
  {
    if (fd_ >= 0) ::close(fd_);
  }

  GpioLine::GpioLine(GpioLine&& rhs) noexcept : fd_(std::exchange(rhs.fd_, -1)) {}

  GpioLine& GpioLine::operator=(GpioLine&& rhs) noexcept
  {
    std::swap(fd_, rhs.fd_);
    return *this;
  }

} // namespace otto::util
