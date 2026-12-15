#include "app/services/audio.hpp"

#include <RtAudio.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>

#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <thread>

#include "lib/util/dynamic.hpp"

#include "app/services/config.hpp"

namespace otto::drivers {

  struct RtAudioConfig : Config<RtAudioConfig> {
    static constexpr util::string_ref name = "AudioDriver";
    /// Name of the input device. Set to "none" to open the output only
    /// (e.g. a DAC-only HAT like the JustBoom DAC, which has no inputs).
    std::string input_device;
    std::string output_device;
    unsigned buffer_size = 256;
    unsigned sample_rate = 48000;
    /// SCHED_FIFO priority of the audio thread (1-99). Needs rtprio permission,
    /// see scripts/pi/otto-audio-limits.conf. 0 disables real-time scheduling.
    int realtime_priority = 70;

    DECL_VISIT(input_device, output_device, buffer_size, sample_rate, realtime_priority)
  };

  struct RtAudioDriver final : IAudioDriver {
    RtAudioDriver(const RtAudioConfig& conf);

    void start() override;
    void stop() override;
    /// Close the stream before the members go away: otherwise the audio thread can run one more callback into
    /// the already freed `buffers` (heap-use-after-free, crashed OTTO on exit).
    ~RtAudioDriver() override
    {
      try {
        if (adac.isStreamRunning()) adac.stopStream();
        if (adac.isStreamOpen()) adac.closeStream();
      } catch (...) {
      }
    }
    void init_audio();

    void set_callback(Callback&& cb) override;
    [[nodiscard]] std::size_t buffer_size() const noexcept override;
    [[nodiscard]] std::size_t sample_rate() const noexcept override;

    IAudioMixer& mixer() noexcept override
    {
      return *mixer_;
    }

  private:
    int rtaudio_cb(float* out, float* in, int nframes, double time, RtAudioStreamStatus status) noexcept;

    std::vector<RtAudio::Api> get_apis();

    Callback callback = nullptr;
    RtAudioConfig conf;
    unsigned buffer_size_ = conf.buffer_size;
    unsigned sample_rate_ = conf.sample_rate;
    RtAudio adac;
    std::vector<float> buffers;
    RtAudio::StreamParameters i_params;
    RtAudio::StreamParameters o_params;
    std::unique_ptr<IAudioMixer> mixer_;
    /// Written by the master engine, read by the audio callback
    std::atomic<float> software_volume_ = 1.f;
    /// Over/underruns counted in the audio callback, reported by xrun_reporter_
    std::atomic<unsigned> xruns_ = 0;
    /// Result of trying to make the audio thread real-time, reported by xrun_reporter_
    std::atomic<int> rt_status_ = -1;
    std::jthread xrun_reporter_;
    friend struct RtAudioSoftwareMixer;
  };

  std::unique_ptr<IAudioDriver> IAudioDriver::make_default(services::ConfigManager& confman)
  {
    return std::make_unique<RtAudioDriver>(confman.make_conf<RtAudioConfig>());
  }

  struct RtAudioSoftwareMixer final : IAudioMixer {
    RtAudioSoftwareMixer(RtAudioDriver& d) : driver_(d) {}

    void set_volume(float v) override
    {
      driver_.software_volume_.store(v, std::memory_order_relaxed);
    }
    [[nodiscard]] float get_volume() const override
    {
      return driver_.software_volume_.load(std::memory_order_relaxed);
    }

  private:
    RtAudioDriver& driver_;
  };

  std::unique_ptr<IAudioMixer> IAudioMixer::make_software(IAudioDriver& driver)
  {
    return std::make_unique<RtAudioSoftwareMixer>(dynamic_cast<RtAudioDriver&>(driver));
  }

  RtAudioDriver::RtAudioDriver(const RtAudioConfig& conf) : conf(conf)
  {
    // Keep all memory resident so the audio thread never waits on a page fault.
    // Needs a memlock limit (see scripts/pi/otto-audio-limits.conf); harmless if it fails.
    if (conf.realtime_priority > 0 && mlockall(MCL_CURRENT | MCL_FUTURE) != 0) {
      LOGW("mlockall failed ({}): audio may glitch under memory pressure", std::strerror(errno));
    }
    i_params.nChannels = 2;
    i_params.deviceId = adac.getDefaultInputDevice();
    o_params.nChannels = 2;
    o_params.deviceId = adac.getDefaultOutputDevice();
    bool found_output = false;
    for (int i = 0; i < adac.getDeviceCount(); i++) {
      const auto& device = adac.getDeviceInfo(i);
      if (device.name == conf.input_device) {
        i_params.deviceId = i;
      }
      if (device.name == conf.output_device) {
        o_params.deviceId = i;
        found_output = true;
      }
      if (!found_output && o_params.deviceId == 0 && device.outputChannels == 2) {
        o_params.deviceId = i;
      }
    }
    LOGI("Available audio devices:");
    for (int i = 0; i < adac.getDeviceCount(); i++) {
      const auto& device = adac.getDeviceInfo(i);
      LOGI(" - '{}'. {} input channels, {} output channels, {} duplex channels", device.name, device.inputChannels,
           device.outputChannels, device.duplexChannels);
    }
    LOGI("Select one by setting 'RtAudio.(input|output)_device' to the name in config");
    auto idev = adac.getDeviceInfo(i_params.deviceId);
    auto odev = adac.getDeviceInfo(o_params.deviceId);
    LOGI("Current input device: '{}'", idev.name);
    LOGI("Current output device: '{}'", odev.name);
    if (idev.inputChannels == 1) LOGW("Input device is mono");
    if (idev.inputChannels == 0) LOGW("Invalid or no input device selected. Continuing without audio input");
    // The callback deinterleaves at most 2 input channels
    i_params.nChannels = std::min(2u, idev.inputChannels);
    if (conf.input_device == "none") {
      LOGI("Audio input disabled in config");
      i_params.nChannels = 0;
    }

    try {
      init_audio();
    } catch (RtAudioError& e) {
      if (i_params.nChannels == 0) throw;
      LOGW("Could not open duplex audio stream ({}). Retrying output only", e.getMessage());
      if (adac.isStreamOpen()) adac.closeStream();
      i_params.nChannels = 0;
      init_audio();
    }

    // Report xruns from a normal thread: logging can allocate and block,
    // which must not happen on the audio thread.
    xrun_reporter_ = std::jthread([this](const std::stop_token& st) {
      unsigned reported = 0;
      bool rt_reported = false;
      while (!st.stop_requested()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (int rt = rt_status_.load(); !rt_reported && rt >= 0) {
          rt_reported = true;
          if (rt == 0)
            LOGI("Audio thread is running with real-time priority {}", this->conf.realtime_priority);
          else if (this->conf.realtime_priority > 0)
            LOGW("Audio thread could NOT get real-time priority ({}). Expect occasional dropouts. "
                 "Add your user to the 'audio' group and install scripts/pi/otto-audio-limits.conf",
                 std::strerror(rt));
        }
        if (unsigned n = xruns_.load(std::memory_order_relaxed); n != reported) {
          LOGW("Audio over/underruns: {} in the last second ({} total)", n - reported, n);
          reported = n;
        }
      }
    });
    try {
      mixer_ = IAudioMixer::make_default(*this);
    } catch (std::exception& e) {
      LOGW("Error constructing default audio mixer: {}", e.what());
      LOGW("Continuing with software mixer");
      mixer_ = IAudioMixer::make_software(*this);
    }
  }

  void RtAudioDriver::start()
  {
    adac.startStream();
  }

  void RtAudioDriver::stop()
  {
    adac.stopStream();
  }

  void RtAudioDriver::init_audio()
  {
    RtAudio::StreamOptions opts;
    opts.flags = conf.realtime_priority > 0 ? RTAUDIO_SCHEDULE_REALTIME : 0;
    opts.priority = conf.realtime_priority;
    opts.numberOfBuffers = 1;
    opts.streamName = "OTTO";
    unsigned samplerate = conf.sample_rate;
    // RtAudio rejects input parameters with 0 channels, so pass nullptr for output-only
    adac.openStream(
      &o_params, i_params.nChannels > 0 ? &i_params : nullptr, RTAUDIO_FLOAT32, samplerate, &buffer_size_,
      [](void* out, void* in, unsigned nframes, double time, RtAudioStreamStatus status, void* self_) {
        return static_cast<RtAudioDriver*>(self_)->rtaudio_cb(static_cast<float*>(out), static_cast<float*>(in),
                                                              static_cast<int>(nframes), time, status);
      },
      this, &opts);
    buffers.resize(buffer_size_ * 4);
    LOGI("Buffer size: {}", buffer_size_);
  }

  int RtAudioDriver::rtaudio_cb(float* out, float* in, int nframes, double time, RtAudioStreamStatus status) noexcept
  {
    if (status != 0) xruns_.fetch_add(1, std::memory_order_relaxed);
    if (rt_status_.load(std::memory_order_relaxed) < 0) [[unlikely]] {
      // RtAudio asks for SCHED_RR but silently falls back to normal scheduling when that
      // fails. Check, and try SCHED_FIFO ourselves. Reported from xrun_reporter_.
      int policy = sched_getscheduler(0);
      int res = 0;
      if (conf.realtime_priority <= 0) {
        res = EPERM;
      } else if (policy != SCHED_FIFO && policy != SCHED_RR) {
        sched_param param{.sched_priority = std::clamp(conf.realtime_priority, 1, 99)};
        res = pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);
      }
      rt_status_.store(res, std::memory_order_relaxed);
    }
    auto input_buf = util::stereo_audio_buffer(
      util::audio_buffer(std::span(buffers.data() + 0 * buffer_size_, buffer_size_), nullptr),
      util::audio_buffer(std::span(buffers.data() + 1 * buffer_size_, buffer_size_), nullptr));
    auto output_buf = util::stereo_audio_buffer(
      util::audio_buffer(std::span(buffers.data() + 2 * buffer_size_, buffer_size_), nullptr),
      util::audio_buffer(std::span(buffers.data() + 3 * buffer_size_, buffer_size_), nullptr));
    CallbackData cbd = {
      .input = input_buf,
      .output = output_buf,
    };
    // Deinterleave and copy input audio
    if (i_params.nChannels == 2) {
      for (int i = 0; i < nframes; i++) {
        input_buf.left[i] = in[i * 2];
        input_buf.right[i] = in[i * 2 + 1];
      }
    } else if (i_params.nChannels == 1) {
      std::copy_n(in, nframes, input_buf.left.begin());
      std::copy_n(in, nframes, input_buf.right.begin());
    } else if (i_params.nChannels == 0) {
      input_buf.clear();
    }
    OTTO_ASSERT(callback != nullptr);
    callback(cbd);
    // Interleave audio and apply the master volume
    const float volume = software_volume_.load(std::memory_order_relaxed);
    for (int i = 0; i < nframes; i++) {
      out[i * 2] = cbd.output.left[i] * volume;
      out[i * 2 + 1] = cbd.output.right[i] * volume;
    }
    return 0;
  }


  void RtAudioDriver::set_callback(Callback&& cb)
  {
    callback = std::move(cb);
  }

  std::size_t RtAudioDriver::buffer_size() const noexcept
  {
    return buffer_size_;
  }

  std::size_t RtAudioDriver::sample_rate() const noexcept
  {
    return sample_rate_;
  }

  std::vector<RtAudio::Api> RtAudioDriver::get_apis()
  {
    std::vector<RtAudio::Api> res;
    adac.getCompiledApi(res);
    return res;
  }

} // namespace otto::drivers
