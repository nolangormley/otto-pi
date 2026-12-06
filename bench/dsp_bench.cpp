// otto_bench: offline CPU benchmark for the synth engines.
//
// Renders audio through each synth engine as fast as possible (no sound card needed)
// and reports how long one audio buffer takes to compute, compared to the real-time
// budget. Run it on the target (e.g. the Pi 2B) to see how much headroom there is:
//
//   ./otto_bench                 # 256-frame buffers at 48 kHz, 10 s of audio per scenario
//   ./otto_bench --seconds 30
//   ./otto_bench --wav out       # also writes out-fm.wav / out-nuke.wav (the 6-voice scenario,
//                                # mono 16-bit), for A/B listening between builds
//
// "load" is the share of one CPU core the audio thread needs. Above ~70% you will
// start to hear dropouts on a real system.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <numeric>
#include <thread>
#include <vector>

#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/itc/itc.hpp"

#include "app/engines/synths/nuke/nuke.hpp"
#include "app/engines/synths/ottofm/ottofm.hpp"
#include "app/services/audio.hpp"

using namespace otto;
using clk = std::chrono::steady_clock;

namespace {

  struct NullMixer final : drivers::IAudioMixer {
    void set_volume(float) override {}
    [[nodiscard]] float get_volume() const override
    {
      return 1.f;
    }
  };

  /// Audio driver that calls the callback in a tight loop on its own thread,
  /// timing each call while recording is requested.
  struct BenchDriver final : drivers::IAudioDriver {
    static constexpr std::size_t frames = 256;
    static constexpr std::size_t rate = 48000;

    ~BenchDriver() override
    {
      stop();
    }

    void set_callback(Callback&& cb) override
    {
      callback_ = std::move(cb);
    }
    void start() override
    {
      running_ = true;
      thread_ = std::thread([this] { loop(); });
    }
    void stop() override
    {
      running_ = false;
      if (thread_.joinable()) thread_.join();
    }
    [[nodiscard]] std::size_t buffer_size() const override
    {
      return frames;
    }
    [[nodiscard]] std::size_t sample_rate() const override
    {
      return rate;
    }
    drivers::IAudioMixer& mixer() override
    {
      return mixer_;
    }

    /// If set, record() also captures the left output channel here
    std::vector<float>* capture = nullptr;

    /// Blocks until `n` buffers have been timed, and returns their durations in microseconds
    std::vector<double> record(std::size_t n)
    {
      if (capture != nullptr) capture->reserve(capture->size() + n * frames);
      samples_.assign(n, 0);
      recorded_ = 0;
      to_record_ = n;
      while (recorded_.load() < n) std::this_thread::sleep_for(std::chrono::milliseconds(5));
      to_record_ = 0;
      return samples_;
    }

  private:
    void loop()
    {
      std::vector<float> mem(frames * 4, 0.f);
      auto buf = [&](int i) { return util::audio_buffer(std::span(mem.data() + i * frames, frames), nullptr); };
      auto in = util::stereo_audio_buffer(buf(0), buf(1));
      auto out = util::stereo_audio_buffer(buf(2), buf(3));
      while (running_) {
        auto t0 = clk::now();
        callback_(CallbackData{.input = in, .output = out});
        auto dt = std::chrono::duration<double, std::micro>(clk::now() - t0).count();
        if (auto i = recorded_.load(); i < to_record_.load()) {
          samples_[i] = dt;
          if (capture != nullptr) capture->insert(capture->end(), out.left.begin(), out.left.end());
          recorded_ = i + 1;
        }
      }
    }

    Callback callback_;
    NullMixer mixer_;
    std::thread thread_;
    std::atomic<bool> running_ = false;
    std::atomic<std::size_t> to_record_ = 0;
    std::atomic<std::size_t> recorded_ = 0;
    std::vector<double> samples_;
  };

  void report(const char* engine, const char* scenario, std::vector<double> us)
  {
    std::ranges::sort(us);
    const double budget = 1e6 * BenchDriver::frames / BenchDriver::rate;
    const double mean = std::accumulate(us.begin(), us.end(), 0.0) / us.size();
    const double p99 = us[us.size() * 99 / 100];
    std::printf("%-6s %-10s mean %8.1f us  p99 %8.1f us  max %8.1f us  load %5.1f%%\n", engine, scenario, mean, p99,
                us.back(), 100.0 * mean / budget);
  }

  void write_wav(const std::string& path, const std::vector<float>& samples, std::uint32_t rate)
  {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const auto bytes = static_cast<std::uint32_t>(samples.size() * 2);
    f.write("RIFF", 4), u32(36 + bytes), f.write("WAVEfmt ", 8), u32(16), u16(1), u16(1), u32(rate), u32(rate * 2),
      u16(2), u16(16), f.write("data", 4), u32(bytes);
    for (float x : samples) u16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(x, -1.f, 1.f) * 32767)));
  }

} // namespace

int main(int argc, char* argv[])
{
  double seconds = 10;
  std::string wav_prefix;
  for (int i = 1; i < argc; i++) {
    if (std::strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) seconds = std::atof(argv[++i]);
    if (std::strcmp(argv[i], "--wav") == 0 && i + 1 < argc) wav_prefix = argv[++i];
  }
  const auto n_buffers = static_cast<std::size_t>(seconds * BenchDriver::rate / BenchDriver::frames);

  log::init();
  log::set_level(log::level::from_str("warning"));

  auto driver_ptr = std::make_unique<BenchDriver>();
  auto& driver = *driver_ptr;
  services::Audio audio(std::move(driver_ptr));

  std::printf("otto_bench: %zu frames @ %zu Hz (budget %.0f us/buffer), %zu buffers per scenario\n",
              BenchDriver::frames, BenchDriver::rate, 1e6 * BenchDriver::frames / BenchDriver::rate, n_buffers);

  struct Eng {
    const char* name;
    SynthEngineFactory& factory;
  };
  for (auto& [name, factory] : {Eng{"fm", engines::ottofm::factory}, Eng{"nuke", engines::nuke::factory}}) {
    itc::Context ctx;
    auto eng = factory.make_without_screens(ctx);
    auto* synth = eng.audio.get();
    auto stop_cb = audio.set_process_callback([synth](services::Audio::CallbackData data) {
      const auto res = synth->process();
      std::ranges::copy(util::zip(res, res), data.output.begin());
    });

    auto notes = [&](std::initializer_list<int> ns, bool on) {
      AudioDomain::static_executor().execute([synth, ns = std::vector<int>(ns), on] {
        for (int n : ns) {
          if (on)
            synth->midi_handler().handle(midi::NoteOn{.note = std::uint8_t(n), .velocity = 100});
          else
            synth->midi_handler().handle(midi::NoteOff{.note = std::uint8_t(n), .velocity = 0});
        }
      });
      AudioDomain::static_executor().sync();
    };

    report(name, "idle", driver.record(n_buffers));
    notes({60}, true);
    report(name, "1 note", driver.record(n_buffers));
    notes({48, 55, 62, 64, 67, 71}, true); // 7 held total; all 6 voices busy
    std::vector<float> captured;
    if (!wav_prefix.empty()) driver.capture = &captured;
    report(name, "6 voices", driver.record(n_buffers));
    driver.capture = nullptr;
    if (!wav_prefix.empty()) write_wav(wav_prefix + "-" + name + ".wav", captured, BenchDriver::rate);
    notes({48, 55, 60, 62, 64, 67, 71}, false);
    // Let the release tails die out before switching engine
    driver.record(BenchDriver::rate * 6 / BenchDriver::frames);
  }
  return 0;
}
