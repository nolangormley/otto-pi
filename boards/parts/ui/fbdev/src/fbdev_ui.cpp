#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <SkCanvas.h>
#include <SkSurface.h>

#include "lib/logging.hpp"

#include "app/drivers/graphics_driver.hpp"

namespace otto::drivers {

  /// Framebuffer graphics driver.
  ///
  /// Environment:
  ///  - OTTO_FBDEV: framebuffer device (default /dev/fb1). Set to "none" for headless.
  ///  - OTTO_FPS: frame rate (default 30 with a framebuffer, 5 when headless).
  ///  - OTTO_SNAPSHOT: if set, a path that the current frame is written to (binary PPM) about once a second.
  ///    Development aid for taking screenshots on a desktop or over SSH.
  ///  - OTTO_FRAME_STATS: if set, log the average and worst time spent drawing + copying a frame every 5 s.
  struct FbdevGraphicsDriver final : IGraphicsDriver {
    static constexpr int width = 320;
    static constexpr int height = 240;

    ~FbdevGraphicsDriver() override
    {
      close_fb();
    }

    void run(std::function<bool(SkCanvas&)> f) override
    {
      open_fb();
      auto surface = SkSurface::MakeRasterN32Premul(width, height);
      auto& canvas = *surface->getCanvas();
      const char* fps_env = std::getenv("OTTO_FPS");
      // Headless still needs a slow loop: it drives UI timelines and the graphics executor.
      int fps = fps_env ? std::max(1, std::atoi(fps_env)) : (fbmem_ != nullptr ? 30 : 5);
      auto frame_time = std::chrono::microseconds(1'000'000 / fps);
      auto next = std::chrono::steady_clock::now();
      const char* snap_path = std::getenv("OTTO_SNAPSHOT");
      int snap_every = std::max(1, fps);
      int frame = 0;
      const bool stats = std::getenv("OTTO_FRAME_STATS") != nullptr;
      double stat_sum = 0, stat_max = 0;
      int stat_n = 0;
      auto stat_since = std::chrono::steady_clock::now();
      bool keep_going = true;
      while (keep_going) {
        auto t0 = std::chrono::steady_clock::now();
        canvas.clear(SK_ColorBLACK);
        keep_going = f(canvas);
        if (fbmem_ != nullptr) {
          SkPixmap pm;
          if (surface->peekPixels(&pm)) blit(pm);
        }
        if (stats) {
          auto t1 = std::chrono::steady_clock::now();
          double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
          stat_sum += ms;
          stat_max = std::max(stat_max, ms);
          stat_n++;
          if (t1 - stat_since > std::chrono::seconds(5)) {
            LOGI("fbdev: frame {:.2f} ms avg, {:.2f} ms max over {} frames ({} fps target)", stat_sum / stat_n, stat_max,
                 stat_n, fps);
            stat_sum = stat_max = 0;
            stat_n = 0;
            stat_since = t1;
          }
        }
        if (snap_path != nullptr && ++frame % snap_every == 0) snapshot(*surface, snap_path);
        next += frame_time;
        auto now = std::chrono::steady_clock::now();
        if (next > now) {
          std::this_thread::sleep_until(next);
        } else {
          next = now; // running behind: don't try to catch up
        }
      }
    }

  private:
    /// Write the frame as a binary PPM (no encoder dependency in our Skia build).
    static void snapshot(SkSurface& surface, const char* path)
    {
      SkPixmap pm;
      if (!surface.peekPixels(&pm)) return;
      const bool bgra = pm.colorType() == kBGRA_8888_SkColorType;
      std::string tmp = std::string(path) + ".tmp";
      std::FILE* f = std::fopen(tmp.c_str(), "wb");
      if (f == nullptr) return;
      std::fprintf(f, "P6\n%d %d\n255\n", width, height);
      std::array<std::uint8_t, width * 3> row{};
      for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
          auto px = *pm.addr32(x, y);
          row[x * 3 + 0] = bgra ? (px >> 16) & 0xff : px & 0xff;
          row[x * 3 + 1] = (px >> 8) & 0xff;
          row[x * 3 + 2] = bgra ? px & 0xff : (px >> 16) & 0xff;
        }
        std::fwrite(row.data(), 1, row.size(), f);
      }
      std::fclose(f);
      std::rename(tmp.c_str(), path);
    }

    void open_fb()
    {
      const char* dev = std::getenv("OTTO_FBDEV");
      if (dev == nullptr) dev = "/dev/fb1";
      if (std::strcmp(dev, "none") == 0) {
        LOGI("fbdev: headless (OTTO_FBDEV=none)");
        return;
      }
      fd_ = ::open(dev, O_RDWR);
      if (fd_ < 0) {
        LOGW("fbdev: can't open {} ({}). Running headless.", dev, std::strerror(errno));
        return;
      }
      if (::ioctl(fd_, FBIOGET_VSCREENINFO, &vinfo_) != 0 || ::ioctl(fd_, FBIOGET_FSCREENINFO, &finfo_) != 0) {
        LOGW("fbdev: ioctl failed on {}. Running headless.", dev);
        close_fb();
        return;
      }
      if (vinfo_.bits_per_pixel != 16 && vinfo_.bits_per_pixel != 32) {
        LOGW("fbdev: unsupported {} bpp on {}. Running headless.", vinfo_.bits_per_pixel, dev);
        close_fb();
        return;
      }
      fblen_ = finfo_.line_length * vinfo_.yres;
      void* mem = ::mmap(nullptr, fblen_, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, 0);
      if (mem == MAP_FAILED) {
        LOGW("fbdev: mmap failed on {}. Running headless.", dev);
        close_fb();
        return;
      }
      fbmem_ = static_cast<std::uint8_t*>(mem);
      portrait_ = vinfo_.xres < vinfo_.yres;
      LOGI("fbdev: {} {}x{} {}bpp{}", dev, vinfo_.xres, vinfo_.yres, vinfo_.bits_per_pixel,
           portrait_ ? " (portrait, rotating)" : "");
    }

    void close_fb()
    {
      if (fbmem_ != nullptr) ::munmap(fbmem_, fblen_);
      fbmem_ = nullptr;
      if (fd_ >= 0) ::close(fd_);
      fd_ = -1;
    }

    /// Copy a 320x240 N32 pixmap into the framebuffer, converting format and
    /// rotating 90 degrees if the framebuffer is portrait (240x320).
    void blit(const SkPixmap& pm)
    {
      const int fw = static_cast<int>(vinfo_.xres);
      const int fh = static_cast<int>(vinfo_.yres);
      const bool bgra = pm.colorType() == kBGRA_8888_SkColorType;
      for (int fy = 0; fy < fh; fy++) {
        std::uint8_t* row = fbmem_ + fy * finfo_.line_length;
        for (int fx = 0; fx < fw; fx++) {
          int sx = portrait_ ? fy : fx;
          int sy = portrait_ ? (height - 1 - fx) : fy;
          std::uint32_t r = 0, g = 0, b = 0;
          if (sx < width && sy >= 0 && sy < height) {
            auto px = *pm.addr32(sx, sy);
            r = bgra ? (px >> 16) & 0xff : px & 0xff;
            g = (px >> 8) & 0xff;
            b = bgra ? px & 0xff : (px >> 16) & 0xff;
          }
          if (vinfo_.bits_per_pixel == 16) {
            auto v = static_cast<std::uint16_t>(((r >> 3) << vinfo_.red.offset) | ((g >> 2) << vinfo_.green.offset) |
                                                ((b >> 3) << vinfo_.blue.offset));
            std::memcpy(row + fx * 2, &v, 2);
          } else {
            std::uint32_t v = (r << vinfo_.red.offset) | (g << vinfo_.green.offset) | (b << vinfo_.blue.offset);
            std::memcpy(row + fx * 4, &v, 4);
          }
        }
      }
    }

    int fd_ = -1;
    fb_var_screeninfo vinfo_{};
    fb_fix_screeninfo finfo_{};
    std::uint8_t* fbmem_ = nullptr;
    std::size_t fblen_ = 0;
    bool portrait_ = false;
  };

  std::unique_ptr<IGraphicsDriver> IGraphicsDriver::make_default()
  {
    return std::make_unique<FbdevGraphicsDriver>();
  }

} // namespace otto::drivers
