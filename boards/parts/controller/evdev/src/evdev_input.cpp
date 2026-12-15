/// Keyboard input via Linux evdev.
///
/// Reads every keyboard-like device under /dev/input (hot-plug aware, rescans every 2 s)
/// and maps keys to OTTO buttons/encoders. The mapping mirrors the desktop emulator
/// (boards/parts/ui/glfw/src/keys.cpp) so the same keys work everywhere, and adds F1-F11
/// for buttons the emulator has no key for. See BUILD.md for the full table (QMK keymap).
///
/// The user running OTTO must be able to read /dev/input/event* (the `input` group).

#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <map>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "lib/logging.hpp"

#include "app/drivers/mcu_port.hpp"

namespace otto::drivers {

  namespace {
    constexpr bool test_bit(const unsigned long* bits, int bit)
    {
      constexpr int n = sizeof(unsigned long) * 8;
      return (bits[bit / n] >> (bit % n)) & 1UL;
    }

    /// A device counts as a keyboard if it reports letter keys
    bool is_keyboard(int fd)
    {
      std::array<unsigned long, (KEY_MAX + 1) / (sizeof(unsigned long) * 8) + 1> keys = {};
      if (::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys.data()) < 0) return false;
      return test_bit(keys.data(), KEY_Q) && test_bit(keys.data(), KEY_A) && test_bit(keys.data(), KEY_Z);
    }
  } // namespace

  struct EvdevMCUPort final : LocalMCUPort {
    EvdevMCUPort()
    {
      thread_ = std::jthread([this](std::stop_token st) { loop(st); });
    }

    ~EvdevMCUPort() override
    {
      thread_.request_stop();
      if (thread_.joinable()) thread_.join();
      for (auto& [path, fd] : devices_) ::close(fd);
    }

  private:
    void loop(const std::stop_token& st)
    {
      log::set_thread_name("evdev");
      auto last_scan = std::chrono::steady_clock::time_point{};
      std::vector<pollfd> fds;
      while (!st.stop_requested()) {
        if (std::chrono::steady_clock::now() - last_scan > std::chrono::seconds(2)) {
          scan();
          last_scan = std::chrono::steady_clock::now();
        }
        fds.clear();
        for (auto& [path, fd] : devices_) fds.push_back({fd, POLLIN, 0});
        if (fds.empty()) {
          std::this_thread::sleep_for(std::chrono::milliseconds(500));
          continue;
        }
        int n = ::poll(fds.data(), fds.size(), 500);
        if (n <= 0) continue;
        for (auto& p : fds) {
          if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            drop(p.fd);
          } else if (p.revents & POLLIN) {
            read_events(p.fd);
          }
        }
      }
    }

    void scan()
    {
      std::error_code ec;
      // Forget nodes that went away, so a reused eventN path gets probed again
      std::erase_if(ignored_, [](auto& kv) { return !std::filesystem::exists(kv.first); });
      std::erase_if(open_failures_, [](auto& kv) { return !std::filesystem::exists(kv.first); });
      for (auto& entry : std::filesystem::directory_iterator("/dev/input", ec)) {
        auto path = entry.path().string();
        if (entry.path().filename().string().rfind("event", 0) != 0) continue;
        if (devices_.contains(path) || ignored_.contains(path)) continue;
        int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
          // EACCES right after hot-plug is normal: udev hands the node to the `input` group
          // a moment later, and the next scan picks it up. Only warn if it persists.
          int err = errno;
          auto& fails = open_failures_[path];
          if (++fails == 3) {
            LOGW("evdev: can't open {} ({}). Is the user in the 'input' group?", path, std::strerror(err));
          } else if (fails < 3) {
            LOGD("evdev: can't open {} yet ({})", path, std::strerror(err));
          }
          continue;
        }
        open_failures_.erase(path);
        if (!is_keyboard(fd)) {
          ::close(fd);
          ignored_.insert({path, 0});
          continue;
        }
        std::array<char, 256> name = {};
        ::ioctl(fd, EVIOCGNAME(name.size() - 1), name.data());
        LOGI("evdev: using keyboard '{}' ({})", name.data(), path);
        devices_[path] = fd;
      }
    }

    void drop(int fd)
    {
      for (auto it = devices_.begin(); it != devices_.end(); ++it) {
        if (it->second == fd) {
          LOGI("evdev: keyboard {} removed", it->first);
          ::close(fd);
          devices_.erase(it);
          return;
        }
      }
    }

    void read_events(int fd)
    {
      input_event ev{};
      while (true) {
        auto r = ::read(fd, &ev, sizeof(ev));
        if (r != sizeof(ev)) {
          if (r < 0 && errno == ENODEV) drop(fd);
          return;
        }
        if (ev.type == EV_KEY) handle_key(ev.code, ev.value);
      }
    }

    /// value: 0 = release, 1 = press, 2 = autorepeat
    void handle_key(int code, int value)
    {
      switch (code) {
        case KEY_LEFTALT:
        case KEY_RIGHTALT: alt_ = value != 0; return;
        case KEY_LEFTCTRL:
        case KEY_RIGHTCTRL: ctrl_ = value != 0; return;
        default: break;
      }
      const bool press = value == 1;
      const bool repeat = value == 2;

      // Release the key that the press mapped to. The modifiers can change between press and
      // release: QMK drops Alt when one key of an Alt chord goes up while the others are held.
      if (value == 0) {
        if (auto found = held_.find(code); found != held_.end()) {
          LOGD("evdev: key {} -> release {}", code, util::enum_name(found->second));
          handle(KeyRelease{{found->second}});
          held_.erase(found);
        }
        return;
      }

      auto send_key = [&](Key k) {
        if (press) {
          LOGD("evdev: key {} -> press {}", code, util::enum_name(k));
          held_[code] = k;
          handle(KeyPress{{k}});
        }
      };
      auto send_encoder = [&](Encoder e, int n) {
        if (press || repeat) {
          LOGD("evdev: key {} -> encoder {} {:+}", code, util::enum_name(e), n);
          handle(EncoderEvent{{e, n, true}});
        }
      };

      if (alt_) {
        switch (code) {
          case KEY_Q: send_key(Key::seq0); return;
          case KEY_W: send_key(Key::seq1); return;
          case KEY_E: send_key(Key::seq2); return;
          case KEY_R: send_key(Key::seq3); return;
          case KEY_T: send_key(Key::seq4); return;
          case KEY_Y: send_key(Key::seq5); return;
          case KEY_U: send_key(Key::seq6); return;
          case KEY_I: send_key(Key::seq7); return;
          case KEY_O: send_key(Key::seq8); return;
          case KEY_P: send_key(Key::seq9); return;
          case KEY_C: send_key(Key::seq10); return;
          case KEY_V: send_key(Key::seq11); return;
          case KEY_B: send_key(Key::seq12); return;
          case KEY_N: send_key(Key::seq13); return;
          case KEY_M: send_key(Key::seq14); return;
          case KEY_COMMA: send_key(Key::seq15); return;
          case KEY_3: send_key(Key::channel0); return;
          case KEY_4: send_key(Key::channel1); return;
          case KEY_6: send_key(Key::channel2); return;
          case KEY_7: send_key(Key::channel3); return;
          case KEY_8: send_key(Key::channel4); return;
          case KEY_0: send_key(Key::channel5); return;
          case KEY_S: send_key(Key::channel5); return;
          case KEY_D: send_key(Key::channel6); return;
          case KEY_G: send_key(Key::channel7); return;
          case KEY_H: send_key(Key::channel8); return;
          case KEY_J: send_key(Key::channel9); return;
          default: return;
        }
      }

      switch (code) {
        // Encoders: key = +1, key below = -1, ctrl+key = click
        case KEY_Q: ctrl_ ? send_key(Key::blue_enc_click) : send_encoder(Encoder::blue, 1); return;
        case KEY_A: ctrl_ ? send_key(Key::blue_enc_click) : send_encoder(Encoder::blue, -1); return;
        case KEY_W: ctrl_ ? send_key(Key::green_enc_click) : send_encoder(Encoder::green, 1); return;
        case KEY_S: ctrl_ ? send_key(Key::green_enc_click) : send_encoder(Encoder::green, -1); return;
        case KEY_E: ctrl_ ? send_key(Key::yellow_enc_click) : send_encoder(Encoder::yellow, 1); return;
        case KEY_D: ctrl_ ? send_key(Key::yellow_enc_click) : send_encoder(Encoder::yellow, -1); return;
        case KEY_R: ctrl_ ? send_key(Key::red_enc_click) : send_encoder(Encoder::red, 1); return;
        case KEY_F: ctrl_ ? send_key(Key::red_enc_click) : send_encoder(Encoder::red, -1); return;

        case KEY_1: send_key(Key::arp); return;
        case KEY_2: send_key(Key::synth); return;
        case KEY_3: send_key(Key::envelope); return;
        case KEY_4: send_key(Key::voices); return;
        case KEY_5: send_key(Key::fx1); return;
        case KEY_6: send_key(Key::fx2); return;
        case KEY_7: send_key(Key::sends); return;
        case KEY_8: send_key(Key::slots); return;
        case KEY_P: send_key(Key::play); return;
        case KEY_M: send_key(Key::master); return;

        case KEY_Z: send_key(Key::page_a); return;
        case KEY_X: send_key(Key::page_b); return;
        case KEY_C: send_key(Key::page_c); return;
        case KEY_V: send_key(Key::page_d); return;

        case KEY_UP: send_key(Key::plus); return;
        case KEY_DOWN: send_key(Key::minus); return;

        case KEY_LEFTSHIFT:
        case KEY_RIGHTSHIFT: send_key(Key::shift); return;

        // Not in the desktop emulator's keymap: function keys for the remaining buttons
        case KEY_F1: send_key(Key::sequencer); return;
        case KEY_F2: send_key(Key::sampler); return;
        case KEY_F3: send_key(Key::looper); return;
        case KEY_F4: send_key(Key::mixer); return;
        case KEY_F5: send_key(Key::record); return;
        case KEY_F6: send_key(Key::settings); return;
        case KEY_F7: send_key(Key::external); return;
        case KEY_F8: send_key(Key::sigma); return;
        case KEY_F9: send_key(Key::omega); return;
        case KEY_F10: send_key(Key::twist1); return;
        case KEY_F11: send_key(Key::twist2); return;
        default: return;
      }
    }

    std::jthread thread_;
    std::map<std::string, int> devices_;
    std::map<std::string, int> ignored_;
    std::map<std::string, int> open_failures_;
    std::map<int, Key> held_;
    bool alt_ = false;
    bool ctrl_ = false;
  };

  std::unique_ptr<MCUPort> MCUPort::make_default(services::ConfigManager&)
  {
    return std::make_unique<EvdevMCUPort>();
  }
} // namespace otto::drivers
