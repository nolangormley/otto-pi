#pragma once

#include <filesystem>

namespace otto::util {

  /// One GPIO line on Linux (character device API), used as an open-drain style switch:
  /// `pull_low(true)` drives the line low, `pull_low(false)` makes it an input (high impedance).
  ///
  /// Without a GPIO chip (desktop, or the line is busy) it logs once and does nothing.
  struct GpioLine {
    GpioLine() = default;
    GpioLine(const std::filesystem::path& chip, int line);
    ~GpioLine();

    GpioLine(const GpioLine&) = delete;
    GpioLine& operator=(const GpioLine&) = delete;
    GpioLine(GpioLine&& rhs) noexcept;
    GpioLine& operator=(GpioLine&& rhs) noexcept;

    [[nodiscard]] bool valid() const noexcept
    {
      return fd_ >= 0;
    }

    void pull_low(bool low) noexcept;

  private:
    int fd_ = -1;
  };

} // namespace otto::util
