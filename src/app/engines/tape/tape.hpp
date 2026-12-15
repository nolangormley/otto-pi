#pragma once

/// 4-track tape recorder / looper.
///
/// The whole tape lives in RAM (4 mono tracks of 16-bit samples), so playback can never be disturbed by the SD card.
/// A background thread writes the tracks to WAV files in `<data dir>/tape/` while the tape is not recording.
///
/// Signal path: synth -> tape (record into the armed track, add the 4 tracks) -> master volume.

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <thread>
#include <variant>

#include "lib/util/audio_buffer.hpp"
#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

#include "lib/engine.hpp"
#include "lib/graphics.hpp"
#include "lib/itc/itc.hpp"

#include "app/layers.hpp"
#include "app/services/config.hpp"

#include "takes.hpp"

namespace otto::engines::tape {

  constexpr int num_tracks = 4;

  struct Conf : otto::Config<Conf> {
    static constexpr util::string_ref name = "Tape";
    /// Length of the tape in minutes. Memory use is `minutes * 60 * sample_rate * 2 bytes * 4 tracks`
    /// (6 minutes at 48 kHz is about 138 MB).
    float minutes = 6;
    /// Save dirty tracks this many seconds after recording stops
    float save_delay_seconds = 2;
    /// While recording, save at most this often (0 = only when recording stops)
    float save_interval_seconds = 60;
    DECL_VISIT(minutes, save_delay_seconds, save_interval_seconds);
  };

  /// Settings, owned by logic, consumed by audio. Persisted in state.json.
  struct TapeState {
    std::array<util::StaticallyBounded<float, 0, 1>, num_tracks> levels = {0.8f, 0.8f, 0.8f, 0.8f};
    util::StaticallyBounded<int, 0, num_tracks - 1> armed = 0;
    /// true: add the input to what is on the track. false: replace it.
    bool overdub = true;
    DECL_VISIT(levels, armed, overdub);
  };

  enum struct Transport : std::uint8_t { stopped, playing, recording };

  /// Published by audio for the screen
  struct TapeAudioState {
    Transport transport = Transport::stopped;
    std::int64_t position = 0;
    std::int64_t loop_in = 0;
    std::int64_t loop_out = 0;
    bool loop_on = false;
    std::int64_t tape_end = 0;
    std::int64_t length = 0;
    int sample_rate = 48000;
    float wind = 0;
    /// Output peak of each track (after level) during the last buffer
    std::array<float, num_tracks> peaks = {};
  };

  /// Transport commands, sent from the key handlers to audio
  namespace action {
    struct TogglePlay {};
    struct Stop {};
    struct ToggleRecord {};
    /// Go to the loop start if the loop is on, otherwise to the start of the tape
    struct ReturnToStart {};
    /// Move the play head by some seconds
    struct Nudge {
      float seconds = 0;
    };
    /// Wind the tape at `speed` times normal speed (negative = rewind). 0 stops winding.
    struct Wind {
      float speed = 0;
    };
    struct SetLoopIn {};
    /// Set the loop end here, switch the loop on and jump to the loop start (closes a loop while recording)
    struct SetLoopOut {};
    struct ToggleLoop {};

    using Type = std::variant<TogglePlay, Stop, ToggleRecord, ReturnToStart, Nudge, Wind, SetLoopIn, SetLoopOut, ToggleLoop>;
  } // namespace action

  /// The tape itself: sample memory, a coarse peak overview for drawing, and the background saver.
  ///
  /// Audio writes samples and overview; graphics reads the overview; the saver thread reads samples.
  /// These cross-thread reads of plain int16/uint8 data are deliberately unsynchronised: the worst case is a
  /// slightly stale waveform on screen, or a file that is rewritten on the next save because the track got dirty again.
  struct TapeStorage {
    static constexpr std::size_t overview_block = 1024;

    TapeStorage(Conf conf, int sample_rate, std::filesystem::path dir);
    ~TapeStorage();

    TapeStorage(const TapeStorage&) = delete;
    TapeStorage& operator=(const TapeStorage&) = delete;

    [[nodiscard]] std::size_t length() const noexcept
    {
      return length_;
    }
    [[nodiscard]] int sample_rate() const noexcept
    {
      return sample_rate_;
    }
    [[nodiscard]] std::int16_t* track(int t) noexcept
    {
      return tracks_[t];
    }
    [[nodiscard]] std::uint8_t* overview(int t) noexcept
    {
      return overviews_[t];
    }
    [[nodiscard]] std::size_t overview_size() const noexcept
    {
      return overview_size_;
    }

    /// Load the tracks and tape.json from disk. Call before audio starts.
    void load();
    /// Write all dirty tracks (and tape.json) now. Thread safe with respect to the saver thread.
    void save_dirty();
    /// Erase a track. Done on the saver thread, since clearing up to 35 MB would stall audio.
    void request_clear(int track);

    void start_saver();
    void stop_saver();

    // Shared with audio
    std::atomic<std::int64_t> tape_end = 0;
    std::array<std::atomic<bool>, num_tracks> dirty = {};
    std::array<std::atomic<bool>, num_tracks> clearing = {};
    std::atomic<bool> meta_dirty = false;
    std::atomic<Transport> transport = Transport::stopped;
    std::atomic<std::int64_t> loop_in = 0;
    std::atomic<std::int64_t> loop_out = 0;
    std::atomic<bool> loop_on = false;
    /// The armed track, published by audio for the transport keys
    std::atomic<int> armed = 0;
    /// Play head and overdub/replace, published by audio for the takes (writing a take onto a track)
    std::atomic<std::int64_t> position = 0;
    std::atomic<bool> overdub = true;

  private:
    void saver_loop();
    void save_track(int t, std::int64_t frames);
    void save_meta();
    void do_clears();

    Conf conf_;
    int sample_rate_;
    std::filesystem::path dir_;
    std::size_t length_;
    std::size_t overview_size_;
    std::array<std::int16_t*, num_tracks> tracks_ = {};
    std::array<std::uint8_t*, num_tracks> overviews_ = {};

    std::mutex save_mutex_;
    std::mutex wake_mutex_;
    std::condition_variable wake_;
    std::atomic<bool> clear_requested_ = false;
    bool stop_ = false;
    std::thread saver_;
  };

  struct ITapeAudio {
    virtual ~ITapeAudio() = default;
    /// Record from `io` and add the tape playback into it, in place.
    virtual void process(util::audio_buffer& io) noexcept = 0;
  };

  using ActionSender = itc::Sender<action::Type>;

  struct Tape {
    std::unique_ptr<TapeStorage> storage;
    std::unique_ptr<Takes> takes;
    std::unique_ptr<ActionSender> sender;
    std::unique_ptr<ITapeAudio> audio;
    ScreenWithHandler screen;
    /// The TAKES screen (record screen): the passes you recorded, with tempo and quantize
    ScreenWithHandler takes_screen;

    static Tape make(itc::Context& ctx, Conf conf, TakesConf takes_conf, int sample_rate, const std::filesystem::path& dir);
  };

  /// Global tape keys, active on every screen:
  ///  - PLAY: play / stop. SHIFT+PLAY: return to start (loop start when looping).
  ///  - RECORD: punch in / out on the armed track (starts playback when stopped).
  ///    SHIFT+RECORD while stopped: erase the armed track.
  ///
  /// It also takes SHIFT (to know when it is held) and forwards it to `next`, normally the navigator.
  /// Lights PLAY green while playing and RECORD red while recording.
  struct TransportLayer final : IInputLayer, ILEDLayer {
    TransportLayer(Tape& tape, IInputLayer& next) : tape_(tape), next_(next) {}

    [[nodiscard]] KeySet key_mask() const noexcept override
    {
      return {Key::play, Key::record, Key::shift};
    }
    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      return {Led::play, Led::record};
    }

    void handle(KeyPress e) noexcept override;
    void handle(KeyRelease e) noexcept override;
    void handle(EncoderEvent e) noexcept override
    {
      next_.handle(e);
    }
    void leds(LEDColorSet& colors) noexcept override;

  private:
    Tape& tape_;
    IInputLayer& next_;
    std::atomic<bool> shift_ = false;
  };

  std::unique_ptr<ITapeAudio> make_audio(itc::Context& ctx, TapeStorage& storage, Takes& takes);
  ScreenWithHandler make_takes_screen(Takes& takes);
  ScreenWithHandler make_screen(itc::Context& ctx, TapeStorage& storage, ActionSender& sender);

} // namespace otto::engines::tape
