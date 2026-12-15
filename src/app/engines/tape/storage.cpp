#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include <fcntl.h>
#include <unistd.h>

#include "lib/json.hpp"
#include "lib/logging.hpp"

#include "tape.hpp"
#include "wav.hpp"

namespace otto::engines::tape {

  namespace wav {
    template<typename T>
    void put(std::vector<std::uint8_t>& out, T v)
    {
      // WAV is little endian, as are all of OTTO's targets (x86, armhf)
      const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
      out.insert(out.end(), p, p + sizeof(T));
    }

    std::vector<std::uint8_t> wav_header(std::uint32_t frames, std::uint32_t sample_rate)
    {
      const std::uint32_t data_bytes = frames * 2;
      std::vector<std::uint8_t> h;
      h.reserve(44);
      h.insert(h.end(), {'R', 'I', 'F', 'F'});
      put<std::uint32_t>(h, 36 + data_bytes);
      h.insert(h.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
      put<std::uint32_t>(h, 16);
      put<std::uint16_t>(h, 1); // PCM
      put<std::uint16_t>(h, 1); // mono
      put<std::uint32_t>(h, sample_rate);
      put<std::uint32_t>(h, sample_rate * 2);
      put<std::uint16_t>(h, 2);  // block align
      put<std::uint16_t>(h, 16); // bits
      h.insert(h.end(), {'d', 'a', 't', 'a'});
      put<std::uint32_t>(h, data_bytes);
      return h;
    }

    /// Write the whole buffer, then fsync and rename over `path`, so a power cut never leaves a half-written file.
    bool write_atomically(const std::filesystem::path& path, const void* header, std::size_t header_size,
                          const void* data, std::size_t data_size)
    {
      auto tmp = path;
      tmp += ".tmp";
      int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
      if (fd < 0) {
        LOGE("tape: cannot open {}: {}", tmp.string(), std::strerror(errno));
        return false;
      }
      auto write_all = [fd](const void* buf, std::size_t n) {
        const auto* p = static_cast<const char*>(buf);
        while (n > 0) {
          auto w = ::write(fd, p, n);
          if (w < 0) {
            if (errno == EINTR) continue;
            return false;
          }
          p += w;
          n -= static_cast<std::size_t>(w);
        }
        return true;
      };
      bool ok = write_all(header, header_size) && write_all(data, data_size);
      ok = ok && ::fsync(fd) == 0;
      ::close(fd);
      if (!ok) {
        LOGE("tape: writing {} failed: {}", tmp.string(), std::strerror(errno));
        ::unlink(tmp.c_str());
        return false;
      }
      std::error_code ec;
      std::filesystem::rename(tmp, path, ec);
      if (ec) {
        LOGE("tape: rename to {} failed: {}", path.string(), ec.message());
        return false;
      }
      return true;
    }

  } // namespace wav

  namespace {
    using namespace wav;

    std::uint32_t read_u32(const std::uint8_t* p)
    {
      std::uint32_t v;
      std::memcpy(&v, p, 4);
      return v;
    }
    std::uint16_t read_u16(const std::uint8_t* p)
    {
      std::uint16_t v;
      std::memcpy(&v, p, 2);
      return v;
    }

    std::filesystem::path track_path(const std::filesystem::path& dir, int t)
    {
      return dir / ("track" + std::to_string(t + 1) + ".wav");
    }
  } // namespace

  TapeStorage::TapeStorage(Conf conf, int sample_rate, std::filesystem::path dir)
    : conf_(conf),
      sample_rate_(sample_rate),
      dir_(std::move(dir)),
      length_(static_cast<std::size_t>(std::max(0.1f, conf.minutes) * 60.f * static_cast<float>(sample_rate))),
      overview_size_(length_ / overview_block + 1)
  {
    for (int t = 0; t < num_tracks; t++) {
      // calloc: large zeroed allocations come straight from mmap, so untouched parts of the tape cost no RAM
      // (unless something mlockall's the process).
      tracks_[t] = static_cast<std::int16_t*>(std::calloc(length_, sizeof(std::int16_t)));
      overviews_[t] = static_cast<std::uint8_t*>(std::calloc(overview_size_, 1));
      if (tracks_[t] == nullptr || overviews_[t] == nullptr) {
        LOGC("tape: could not allocate {} MB for the tape", length_ * 2 * num_tracks / 1000000);
        std::terminate();
      }
    }
    LOGI("tape: {} tracks x {:.1f} min ({} MB)", num_tracks, conf.minutes, length_ * 2 * num_tracks / 1000000);
  }

  TapeStorage::~TapeStorage()
  {
    stop_saver();
    for (int t = 0; t < num_tracks; t++) {
      std::free(tracks_[t]);
      std::free(overviews_[t]);
    }
  }

  void TapeStorage::load()
  {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    std::int64_t end = 0;
    for (int t = 0; t < num_tracks; t++) {
      auto path = track_path(dir_, t);
      std::ifstream f(path, std::ios::binary);
      if (!f) continue;
      std::vector<std::uint8_t> head(12);
      if (!f.read(reinterpret_cast<char*>(head.data()), 12) || std::memcmp(head.data(), "RIFF", 4) != 0 ||
          std::memcmp(head.data() + 8, "WAVE", 4) != 0) {
        LOGW("tape: {} is not a WAV file, ignoring it", path.string());
        continue;
      }
      std::uint16_t channels = 0, bits = 0, format = 0;
      std::uint32_t rate = 0;
      bool ok = false;
      // Walk the chunks until "data"
      while (true) {
        std::uint8_t ch[8];
        if (!f.read(reinterpret_cast<char*>(ch), 8)) break;
        std::uint32_t size = read_u32(ch + 4);
        if (std::memcmp(ch, "fmt ", 4) == 0) {
          std::vector<std::uint8_t> fmt(size);
          if (size < 16 || !f.read(reinterpret_cast<char*>(fmt.data()), size)) break;
          format = read_u16(fmt.data());
          channels = read_u16(fmt.data() + 2);
          rate = read_u32(fmt.data() + 4);
          bits = read_u16(fmt.data() + 14);
          if (size % 2) f.ignore(1);
        } else if (std::memcmp(ch, "data", 4) == 0) {
          if (format != 1 || bits != 16 || channels == 0) {
            LOGW("tape: {} must be 16-bit PCM, ignoring it", path.string());
            break;
          }
          if (static_cast<int>(rate) != sample_rate_) {
            LOGW("tape: {} is {} Hz but audio runs at {} Hz; it will play at the wrong speed", path.string(), rate,
                 sample_rate_);
          }
          std::size_t frames = std::min<std::size_t>(size / (2u * channels), length_);
          if (channels == 1) {
            f.read(reinterpret_cast<char*>(tracks_[t]), static_cast<std::streamsize>(frames * 2));
            frames = static_cast<std::size_t>(f.gcount()) / 2;
          } else {
            // Take the first channel
            std::vector<std::int16_t> frame(channels);
            std::size_t i = 0;
            for (; i < frames; i++) {
              if (!f.read(reinterpret_cast<char*>(frame.data()), channels * 2)) break;
              tracks_[t][i] = frame[0];
            }
            frames = i;
          }
          // Rebuild the overview
          for (std::size_t i = 0; i < frames; i++) {
            auto a = static_cast<std::uint8_t>(std::min(255, std::abs(static_cast<int>(tracks_[t][i])) >> 7));
            auto& o = overviews_[t][i / overview_block];
            o = std::max(o, a);
          }
          end = std::max(end, static_cast<std::int64_t>(frames));
          LOGI("tape: loaded {} ({:.1f} s)", path.string(), static_cast<float>(frames) / static_cast<float>(sample_rate_));
          ok = true;
          break;
        } else {
          f.ignore(size + (size % 2));
        }
      }
      if (!ok) LOGW("tape: could not read {}", path.string());
    }
    tape_end = end;

    auto meta_path = dir_ / "tape.json";
    if (std::filesystem::is_regular_file(meta_path)) {
      try {
        auto meta = json::parse_file(meta_path);
        auto clamp = [&](std::int64_t v) { return std::clamp<std::int64_t>(v, 0, static_cast<std::int64_t>(length_)); };
        loop_in = clamp(meta.value("loop_in", std::int64_t{0}));
        loop_out = clamp(meta.value("loop_out", std::int64_t{0}));
        loop_on = meta.value("loop_on", false) && loop_out > loop_in;
      } catch (const std::exception& e) {
        LOGW("tape: could not read {}: {}", meta_path.string(), e.what());
      }
    }
  }

  void TapeStorage::save_track(int t, std::int64_t frames)
  {
    frames = std::clamp<std::int64_t>(frames, 0, static_cast<std::int64_t>(length_));
    auto header = wav_header(static_cast<std::uint32_t>(frames), static_cast<std::uint32_t>(sample_rate_));
    auto path = track_path(dir_, t);
    if (write_atomically(path, header.data(), header.size(), tracks_[t], static_cast<std::size_t>(frames) * 2)) {
      LOGI("tape: saved {} ({:.1f} s)", path.string(), static_cast<float>(frames) / static_cast<float>(sample_rate_));
    } else {
      dirty[t] = true;
    }
  }

  void TapeStorage::save_meta()
  {
    json::value meta = {
      {"version", 1},
      {"sample_rate", sample_rate_},
      {"loop_in", loop_in.load()},
      {"loop_out", loop_out.load()},
      {"loop_on", loop_on.load()},
    };
    auto text = meta.dump(2) + "\n";
    if (!write_atomically(dir_ / "tape.json", text.data(), text.size(), nullptr, 0)) meta_dirty = true;
  }

  void TapeStorage::save_dirty()
  {
    auto l = std::scoped_lock(save_mutex_);
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    const auto frames = tape_end.load();
    bool any = false;
    for (int t = 0; t < num_tracks; t++) {
      // Clear the flag first: if audio records into the track while we write, it gets saved again next time.
      if (dirty[t].exchange(false)) {
        save_track(t, frames);
        any = true;
      }
    }
    if (meta_dirty.exchange(false) || any) save_meta();
  }

  void TapeStorage::request_clear(int track)
  {
    if (track < 0 || track >= num_tracks) return;
    clearing[track] = true;
    clear_requested_ = true;
    wake_.notify_all();
  }

  void TapeStorage::do_clears()
  {
    if (!clear_requested_.exchange(false)) return;
    for (int t = 0; t < num_tracks; t++) {
      if (!clearing[t]) continue;
      const auto frames = static_cast<std::size_t>(std::min<std::int64_t>(tape_end.load(), length_));
      std::memset(tracks_[t], 0, frames * sizeof(std::int16_t));
      std::memset(overviews_[t], 0, overview_size_);
      clearing[t] = false;
      dirty[t] = true;
      LOGI("tape: erased track {}", t + 1);
    }
  }

  void TapeStorage::start_saver()
  {
    stop_saver();
    stop_ = false;
    saver_ = std::thread([this] { saver_loop(); });
  }

  void TapeStorage::stop_saver()
  {
    if (!saver_.joinable()) return;
    {
      auto l = std::scoped_lock(wake_mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    saver_.join();
    // Final save on shutdown
    save_dirty();
  }

  void TapeStorage::saver_loop()
  {
    log::set_thread_name("tape-saver");
    using clock = std::chrono::steady_clock;
    auto last_recording = clock::time_point{};
    auto last_save = clock::now();
    auto l = std::unique_lock(wake_mutex_);
    while (!stop_) {
      wake_.wait_for(l, std::chrono::milliseconds(250));
      if (stop_) break;
      l.unlock();
      do_clears();
      const auto now = clock::now();
      const bool recording = transport.load() == Transport::recording;
      if (recording) last_recording = now;
      bool any_dirty = meta_dirty.load();
      for (auto& d : dirty) any_dirty |= d.load();
      if (any_dirty) {
        const auto since_rec = std::chrono::duration<float>(now - last_recording).count();
        const auto since_save = std::chrono::duration<float>(now - last_save).count();
        const bool idle_save = !recording && since_rec >= conf_.save_delay_seconds;
        const bool periodic_save =
          recording && conf_.save_interval_seconds > 0 && since_save >= conf_.save_interval_seconds;
        if (idle_save || periodic_save) {
          save_dirty();
          last_save = clock::now();
        }
      }
      l.lock();
    }
  }

} // namespace otto::engines::tape
