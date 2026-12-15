#pragma once

/// Takes: every pass you record on the tape is also kept on its own, as a clean copy of what you played
/// (without what was already on the track), together with where each note started.
///
/// The TAKES screen lists them. You can audition a take, change its tempo (without changing its pitch),
/// quantize its notes to a grid, and write the result back onto a tape track.
///
/// Threads:
///  - audio: captures takes while the tape records (`capture`), plays the audition clip and the click (`mix`).
///  - `tape-takes` worker: saves captured takes, renders edits (warp.hpp), writes takes onto tracks, deletes.
///  - logic / graphics: the screen and its keys, through the mutex-protected list and the atomics.

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "lib/midi.hpp"
#include "lib/util/visitor.hpp"

#include "app/services/config.hpp"

namespace otto::engines::tape {

  struct TapeStorage;

  /// Quantize grids, in beats (4/4)
  struct Grid {
    std::string_view name;
    float beats;
  };
  inline constexpr std::array<Grid, 7> grids = {{
    {"OFF", 0},
    {"1/4", 1},
    {"1/8", 0.5f},
    {"1/8T", 1.f / 3.f},
    {"1/16", 0.25f},
    {"1/16T", 1.f / 6.f},
    {"1/32", 0.125f},
  }};
  inline constexpr std::array<int, 3> strengths = {100, 75, 50};

  /// Click (metronome) modes
  enum struct ClickMode : int { off, rec, on };

  /// Where a take goes when you press the red click
  enum struct TakeAction : int { track1, track2, track3, track4, del };
  inline constexpr int num_actions = 5;

  /// How a take is edited. Saved in the take's json.
  struct TakeEdit {
    float bpm = 120;
    int grid = 0;     ///< index into `grids`
    int strength = 0; ///< index into `strengths`
    bool operator==(const TakeEdit&) const = default;
  };

  /// One take, as the screen sees it
  struct TakeInfo {
    int id = 0;
    /// Track it was recorded on (0-3)
    int track = 0;
    /// Where on the tape it was recorded, in frames
    std::int64_t tape_pos = 0;
    /// Length as recorded, in frames
    std::int64_t length = 0;
    /// Tempo (the tape's BPM) when it was recorded
    float source_bpm = 120;
    /// A grid line falls on this frame of the take (from the tape's grid when it was recorded)
    double grid_phase = 0;
    /// Note starts, in frames from the start of the take
    std::vector<std::int64_t> onsets;
    /// true when the note starts came from the keys, false when they were found in the audio
    bool from_notes = true;
    TakeEdit edit;
    /// Peaks of the recording, for the list (0-255)
    std::vector<std::uint8_t> peaks;
  };

  /// The rendered (edited) selected take, as the screen draws it
  struct RenderInfo {
    int id = -1;
    TakeEdit edit;
    std::int64_t length = 0;
    /// Peaks of the result (0-255), `render_peaks` columns
    std::vector<std::uint8_t> peaks;
    /// Where the notes landed, in frames of the result
    std::vector<std::int64_t> notes;
    /// Grid lines in frames of the result (empty when not quantizing), and which of them are bar lines
    std::vector<std::int64_t> grid;
    std::vector<bool> bar;
  };

  /// Audio that the audition plays. Handed from the worker to audio, never freed by audio.
  struct Clip {
    int id = -1;
    std::vector<float> samples;
  };

  /// Counts note-ons on their way to the synth, so takes know where the notes start
  struct NoteTap final : midi::IMidiHandler {
    midi::IMidiHandler* target = nullptr;
    std::atomic<int> note_ons = 0;
    void handle(midi::NoteOn e) noexcept override
    {
      note_ons.fetch_add(1, std::memory_order_relaxed);
      if (target) target->handle(e);
    }
    void handle(midi::NoteOff e) noexcept override
    {
      if (target) target->handle(e);
    }
    void handle(midi::Aftertouch e) noexcept override
    {
      if (target) target->handle(e);
    }
    void handle(midi::PolyAftertouch e) noexcept override
    {
      if (target) target->handle(e);
    }
    void handle(midi::PitchBend e) noexcept override
    {
      if (target) target->handle(e);
    }
  };

  struct TakesConf : otto::Config<TakesConf> {
    static constexpr util::string_ref name = "Takes";
    /// Longest take kept, in seconds. Two buffers of this many seconds of 16-bit audio are reserved
    /// (3 minutes at 48 kHz is about 17 MB each). A longer pass is kept up to this length.
    float max_seconds = 180;
    /// Passes shorter than this are not kept as takes
    float min_seconds = 0.3f;
    /// Click volume
    float click_level = 0.35f;
    DECL_VISIT(max_seconds, min_seconds, click_level);
  };

  struct Takes {
    static constexpr int render_peaks = 288;
    static constexpr int list_peaks = 64;

    Takes(TakesConf conf, int sample_rate, std::filesystem::path dir, TapeStorage& storage);
    ~Takes();
    Takes(const Takes&) = delete;
    Takes& operator=(const Takes&) = delete;

    /// Read the takes from disk and start the worker
    void start();
    void stop();

    // ---- For the screen (any thread but audio) ----

    /// The takes, newest first
    std::vector<TakeInfo> list() const;
    RenderInfo render_info() const;
    [[nodiscard]] int count() const;

    /// Select a take by id (-1 = none) and render it
    void select(int id);
    [[nodiscard]] int selected() const;
    [[nodiscard]] std::optional<TakeInfo> info(int id) const;
    [[nodiscard]] bool auditioning() const noexcept
    {
      return audition_on_.load();
    }
    void set_edit(int id, TakeEdit edit);
    /// Start / stop playing the selected take on its own (looped)
    void audition(bool on);
    void put_on_track(int id, int track);
    void remove(int id);

    // Tape tempo and click. Saved in takes.json.
    std::atomic<int> bpm = 120;
    std::atomic<ClickMode> click = ClickMode::off;
    void settings_changed();

    /// Busy rendering / writing, for the screen
    std::atomic<bool> busy = false;
    /// Short message for the screen ("ON TRACK 2", ...) and when it was set
    std::string message() const;

    // ---- Audio thread ----

    /// Called once per buffer, after the synth and before the tape adds its tracks:
    /// `live` is the synth output, `recording` whether the tape records it on track `track`
    /// at tape position `pos` (frame of the first sample).
    void capture(std::span<const float> live, bool recording, int track, std::int64_t pos, std::int64_t grid_origin) noexcept;
    /// Add the audition and the click to `io`. `running`/`recording`: the tape transport; `pos`: the tape position
    /// of the first sample; `grid_origin`: tape frame of a bar line.
    void mix(std::span<float> io, bool running, bool recording, std::int64_t pos, std::int64_t grid_origin) noexcept;

    NoteTap tap;
    /// Audition play position in frames of the clip, -1 when not playing
    std::atomic<std::int64_t> audition_pos = -1;

  private:
    struct Capture {
      enum struct State : int { free, recording, full };
      std::atomic<State> state = State::free;
      std::int16_t* samples = nullptr;
      std::int64_t length = 0;
      std::int64_t tape_pos = 0;
      std::int64_t grid_origin = 0;
      int track = 0;
      float bpm = 120;
      std::vector<std::int64_t> marks;
      std::size_t num_marks = 0;
    };
    static constexpr std::size_t max_marks = 8192;

    void worker_loop();
    void save_capture(Capture& c);
    void load_all();
    void save_info(const TakeInfo& t);
    void save_settings();
    std::filesystem::path wav_path(int id) const;
    std::filesystem::path json_path(int id) const;
    std::vector<float> load_audio(int id);
    void do_render();
    void do_put(int id, int track);
    void do_remove(int id);
    void publish(Clip* c);
    void set_message(std::string m);
    TakeInfo* find(int id);

    TakesConf conf_;
    int sample_rate_;
    std::filesystem::path dir_;
    TapeStorage& storage_;
    std::int64_t max_frames_;

    mutable std::mutex mutex_;
    std::vector<TakeInfo> takes_; // oldest first
    int next_id_ = 1;
    int selected_ = -1;
    RenderInfo render_;
    std::string message_;
    std::chrono::steady_clock::time_point message_time_;

    // Worker jobs (under mutex_)
    bool render_wanted_ = false;
    bool settings_dirty_ = false;
    std::vector<int> dirty_info_;
    std::vector<std::pair<int, int>> puts_;
    std::vector<int> removes_;
    bool stop_ = false;
    std::condition_variable wake_;
    std::thread worker_;

    // Worker-only
    int cached_id_ = -1;
    std::vector<float> cached_audio_;
    Clip* worker_clip_ = nullptr;

    // Audio side
    std::array<Capture, 2> captures_;
    Capture* recording_ = nullptr;
    bool was_recording_ = false;
    std::atomic<bool> audition_on_ = false;
    std::atomic<Clip*> pending_clip_ = nullptr;
    std::atomic<Clip*> retired_clip_ = nullptr;
    Clip* clip_ = nullptr;
    std::int64_t audition_frame_ = 0;
    float click_env_ = 0;
    float click_phase_ = 0;
    float click_freq_ = 1000;
  };

} // namespace otto::engines::tape
