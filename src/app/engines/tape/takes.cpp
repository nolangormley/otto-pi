#include "takes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numbers>

#include <fmt/format.h>

#include "lib/json.hpp"
#include "lib/logging.hpp"

#include "tape.hpp"
#include "warp.hpp"
#include "wav.hpp"

namespace otto::engines::tape {

  namespace {
    /// Read a 16-bit PCM WAV file (first channel) as floats
    std::vector<float> read_wav(const std::filesystem::path& path)
    {
      std::vector<float> res;
      std::ifstream f(path, std::ios::binary);
      if (!f) return res;
      char head[12];
      if (!f.read(head, 12) || std::memcmp(head, "RIFF", 4) != 0 || std::memcmp(head + 8, "WAVE", 4) != 0) return res;
      std::uint16_t channels = 1, bits = 16, format = 1;
      while (true) {
        char ch[8];
        if (!f.read(ch, 8)) break;
        std::uint32_t size;
        std::memcpy(&size, ch + 4, 4);
        if (std::memcmp(ch, "fmt ", 4) == 0) {
          std::vector<char> fmt(size);
          if (size < 16 || !f.read(fmt.data(), size)) break;
          std::memcpy(&format, fmt.data(), 2);
          std::memcpy(&channels, fmt.data() + 2, 2);
          std::memcpy(&bits, fmt.data() + 14, 2);
          if (size % 2) f.ignore(1);
        } else if (std::memcmp(ch, "data", 4) == 0) {
          if (format != 1 || bits != 16 || channels == 0) break;
          std::vector<std::int16_t> raw(size / 2);
          f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size() * 2));
          raw.resize(static_cast<std::size_t>(f.gcount()) / 2);
          res.resize(raw.size() / channels);
          for (std::size_t i = 0; i < res.size(); i++) res[i] = static_cast<float>(raw[i * channels]) / 32768.f;
          break;
        } else {
          f.ignore(size + (size % 2));
        }
      }
      return res;
    }

    std::vector<std::uint8_t> peaks_of(std::span<const float> in, int columns)
    {
      std::vector<std::uint8_t> res(static_cast<std::size_t>(columns), 0);
      if (in.empty()) return res;
      for (std::size_t i = 0; i < in.size(); i++) {
        const auto c = std::min<std::size_t>(i * static_cast<std::size_t>(columns) / in.size(), res.size() - 1);
        const auto a = static_cast<std::uint8_t>(std::min(255.f, std::abs(in[i]) * 255.f));
        res[c] = std::max(res[c], a);
      }
      return res;
    }

    /// Note starts that are this close together (a chord, or a quick double press) count as one
    std::vector<std::int64_t> merge_close(std::vector<std::int64_t> v, std::int64_t gap)
    {
      std::sort(v.begin(), v.end());
      std::vector<std::int64_t> res;
      for (auto x : v) {
        if (res.empty() || x - res.back() >= gap) res.push_back(x);
      }
      return res;
    }

    float peak_of(std::span<const float> in)
    {
      float p = 0;
      for (float v : in) p = std::max(p, std::abs(v));
      return p;
    }
  } // namespace

  Takes::Takes(TakesConf conf, int sample_rate, std::filesystem::path dir, TapeStorage& storage)
    : conf_(conf),
      sample_rate_(sample_rate),
      dir_(std::move(dir)),
      storage_(storage),
      max_frames_(static_cast<std::int64_t>(std::max(1.f, conf.max_seconds) * static_cast<float>(sample_rate)))
  {
    for (auto& c : captures_) {
      // calloc: untouched pages cost no RAM
      c.samples = static_cast<std::int16_t*>(std::calloc(static_cast<std::size_t>(max_frames_), sizeof(std::int16_t)));
      if (c.samples == nullptr) {
        LOGC("takes: could not allocate the take buffers");
        std::terminate();
      }
      c.marks.resize(max_marks);
    }
  }

  Takes::~Takes()
  {
    stop();
    for (auto& c : captures_) std::free(c.samples);
    delete clip_;
    delete pending_clip_.load();
    delete retired_clip_.load();
  }

  std::filesystem::path Takes::wav_path(int id) const
  {
    return dir_ / fmt::format("take{:03}.wav", id);
  }
  std::filesystem::path Takes::json_path(int id) const
  {
    return dir_ / fmt::format("take{:03}.json", id);
  }

  void Takes::start()
  {
    load_all();
    {
      auto l = std::scoped_lock(mutex_);
      stop_ = false;
      if (!takes_.empty()) {
        selected_ = takes_.back().id;
        render_wanted_ = true;
      }
    }
    worker_ = std::thread([this] { worker_loop(); });
  }

  void Takes::stop()
  {
    if (!worker_.joinable()) return;
    {
      auto l = std::scoped_lock(mutex_);
      stop_ = true;
    }
    wake_.notify_all();
    worker_.join();
  }

  // ---- Screen side ----

  std::vector<TakeInfo> Takes::list() const
  {
    auto l = std::scoped_lock(mutex_);
    std::vector<TakeInfo> res(takes_.rbegin(), takes_.rend());
    // The screen doesn't need the note lists
    for (auto& t : res) t.onsets.clear();
    return res;
  }

  RenderInfo Takes::render_info() const
  {
    auto l = std::scoped_lock(mutex_);
    return render_;
  }

  int Takes::count() const
  {
    auto l = std::scoped_lock(mutex_);
    return static_cast<int>(takes_.size());
  }

  std::string Takes::message() const
  {
    auto l = std::scoped_lock(mutex_);
    if (std::chrono::steady_clock::now() - message_time_ > std::chrono::seconds(3)) return {};
    return message_;
  }

  void Takes::set_message(std::string m)
  {
    auto l = std::scoped_lock(mutex_);
    message_ = std::move(m);
    message_time_ = std::chrono::steady_clock::now();
  }

  TakeInfo* Takes::find(int id)
  {
    auto it = std::find_if(takes_.begin(), takes_.end(), [&](auto& t) { return t.id == id; });
    return it == takes_.end() ? nullptr : &*it;
  }

  void Takes::select(int id)
  {
    {
      auto l = std::scoped_lock(mutex_);
      if (id == selected_) return;
      selected_ = id;
      render_wanted_ = true;
    }
    wake_.notify_all();
  }

  int Takes::selected() const
  {
    auto l = std::scoped_lock(mutex_);
    return selected_;
  }

  std::optional<TakeInfo> Takes::info(int id) const
  {
    auto l = std::scoped_lock(mutex_);
    auto it = std::find_if(takes_.begin(), takes_.end(), [&](auto& t) { return t.id == id; });
    if (it == takes_.end()) return std::nullopt;
    return *it;
  }

  void Takes::set_edit(int id, TakeEdit edit)
  {
    {
      auto l = std::scoped_lock(mutex_);
      auto* t = find(id);
      if (t == nullptr || t->edit == edit) return;
      t->edit = edit;
      dirty_info_.push_back(id);
      if (id == selected_) render_wanted_ = true;
    }
    wake_.notify_all();
  }

  void Takes::audition(bool on)
  {
    if (on) audition_pos = 0;
    audition_on_ = on;
  }

  void Takes::put_on_track(int id, int track)
  {
    {
      auto l = std::scoped_lock(mutex_);
      puts_.emplace_back(id, track);
    }
    wake_.notify_all();
  }

  void Takes::remove(int id)
  {
    {
      auto l = std::scoped_lock(mutex_);
      removes_.push_back(id);
    }
    wake_.notify_all();
  }

  void Takes::settings_changed()
  {
    {
      auto l = std::scoped_lock(mutex_);
      settings_dirty_ = true;
    }
    wake_.notify_all();
  }

  // ---- Audio ----

  void Takes::capture(std::span<const float> live,
                      bool recording,
                      int track,
                      std::int64_t pos,
                      std::int64_t grid_origin) noexcept
  {
    const int notes = tap.note_ons.exchange(0, std::memory_order_relaxed);
    // Punch out (or the armed track changed mid-pass)
    if (recording_ != nullptr && (!recording || track != recording_->track)) {
      recording_->state = Capture::State::full;
      recording_ = nullptr;
    }
    // Punch in
    if (recording && recording_ == nullptr && !was_recording_) {
      for (auto& c : captures_) {
        if (c.state.load() != Capture::State::free) continue;
        c.length = 0;
        c.tape_pos = pos;
        c.grid_origin = grid_origin;
        c.track = track;
        c.bpm = static_cast<float>(bpm.load(std::memory_order_relaxed));
        c.num_marks = 0;
        c.state = Capture::State::recording;
        recording_ = &c;
        break;
      }
      // Both buffers still being saved: this pass is recorded on the tape but not kept as a take
    }
    was_recording_ = recording;
    if (recording_ == nullptr) return;

    auto& c = *recording_;
    if (notes > 0 && c.num_marks < max_marks) c.marks[c.num_marks++] = c.length;
    const auto n = std::min<std::int64_t>(static_cast<std::int64_t>(live.size()), max_frames_ - c.length);
    for (std::int64_t i = 0; i < n; i++) {
      const float v = std::clamp(live[static_cast<std::size_t>(i)] * 32767.f, -32768.f, 32767.f);
      c.samples[c.length + i] = static_cast<std::int16_t>(std::lrint(v));
    }
    c.length += n;
  }

  void Takes::mix(std::span<float> io, bool running, bool recording, std::int64_t pos, std::int64_t grid_origin) noexcept
  {
    // Pick up a new audition clip. The old one goes back to the worker, which frees it.
    if (auto* p = pending_clip_.load(std::memory_order_acquire)) {
      retired_clip_.store(clip_, std::memory_order_relaxed);
      clip_ = p;
      pending_clip_.store(nullptr, std::memory_order_release);
      audition_frame_ = 0;
    }

    // Audition: the selected take, looped
    if (audition_on_.load(std::memory_order_relaxed) && clip_ != nullptr && !clip_->samples.empty()) {
      const auto size = static_cast<std::int64_t>(clip_->samples.size());
      auto requested = audition_pos.load(std::memory_order_relaxed);
      if (requested == 0) audition_frame_ = 0;
      audition_frame_ = std::clamp<std::int64_t>(audition_frame_, 0, size - 1);
      for (float& s : io) {
        s += clip_->samples[static_cast<std::size_t>(audition_frame_)];
        if (++audition_frame_ >= size) audition_frame_ = 0;
      }
      // 0 is the "restart" request, so never publish it
      audition_pos.store(std::max<std::int64_t>(1, audition_frame_), std::memory_order_relaxed);
    } else {
      audition_pos.store(-1, std::memory_order_relaxed);
    }

    // Click
    const auto mode = click.load(std::memory_order_relaxed);
    const bool click_on = running && (mode == ClickMode::on || (mode == ClickMode::rec && recording));
    const double beat = static_cast<double>(sample_rate_) * 60.0 / std::max(1, bpm.load(std::memory_order_relaxed));
    const float decay = std::exp(-1.f / (0.012f * static_cast<float>(sample_rate_)));
    for (std::size_t i = 0; i < io.size(); i++) {
      if (click_on) {
        const double p = static_cast<double>(pos + static_cast<std::int64_t>(i) - grid_origin);
        const auto b = static_cast<std::int64_t>(std::floor(p / beat));
        if (b != static_cast<std::int64_t>(std::floor((p - 1) / beat))) {
          click_env_ = 1;
          click_phase_ = 0;
          click_freq_ = ((b % 4) + 4) % 4 == 0 ? 1600.f : 1000.f;
        }
      }
      if (click_env_ > 1e-4f) {
        io[i] += conf_.click_level * click_env_ * std::sin(click_phase_);
        click_phase_ += 2.f * std::numbers::pi_v<float> * click_freq_ / static_cast<float>(sample_rate_);
        click_env_ *= decay;
      }
    }
  }

  // ---- Worker ----

  void Takes::publish(Clip* c)
  {
    // Wait for audio to take the previous one (it does so within one buffer, unless audio is stopped)
    for (int i = 0; i < 200 && pending_clip_.load(std::memory_order_acquire) != nullptr; i++) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    // Audio never took the previous one (audio isn't running), so it is safe to free
    delete pending_clip_.exchange(nullptr, std::memory_order_acq_rel);
    delete retired_clip_.exchange(nullptr, std::memory_order_acq_rel);
    worker_clip_ = c;
    pending_clip_.store(c, std::memory_order_release);
  }

  void Takes::worker_loop()
  {
    log::set_thread_name("tape-takes");
    auto l = std::unique_lock(mutex_);
    while (!stop_) {
      wake_.wait_for(l, std::chrono::milliseconds(100));
      if (stop_) break;

      // Finished captures
      for (auto& c : captures_) {
        if (c.state.load() != Capture::State::full) continue;
        l.unlock();
        save_capture(c);
        c.state = Capture::State::free;
        l.lock();
      }

      auto removes = std::exchange(removes_, {});
      auto puts = std::exchange(puts_, {});
      auto dirty = std::exchange(dirty_info_, {});
      const bool settings = std::exchange(settings_dirty_, false);
      const bool render = std::exchange(render_wanted_, false);
      l.unlock();

      for (int id : removes) do_remove(id);
      if (render) {
        busy = true;
        do_render();
        busy = false;
      }
      for (auto [id, track] : puts) {
        busy = true;
        do_put(id, track);
        busy = false;
      }
      std::sort(dirty.begin(), dirty.end());
      dirty.erase(std::unique(dirty.begin(), dirty.end()), dirty.end());
      for (int id : dirty) {
        TakeInfo copy;
        {
          auto l2 = std::scoped_lock(mutex_);
          auto* t = find(id);
          if (t == nullptr) continue;
          copy = *t;
        }
        save_info(copy);
      }
      if (settings) save_settings();
      l.lock();
    }
  }

  void Takes::save_capture(Capture& c)
  {
    const auto len = c.length;
    if (len < static_cast<std::int64_t>(conf_.min_seconds * static_cast<float>(sample_rate_))) return;
    std::vector<float> audio(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; i++) audio[static_cast<std::size_t>(i)] = static_cast<float>(c.samples[i]) / 32768.f;
    // Armed and recording but nothing played (about -50 dBFS)
    if (peak_of(audio) < 0.003f) {
      LOGI("takes: pass on track {} was silent, not kept", c.track + 1);
      return;
    }

    TakeInfo t;
    t.track = c.track;
    t.tape_pos = c.tape_pos;
    t.length = len;
    t.source_bpm = c.bpm;
    t.grid_phase = static_cast<double>(c.grid_origin - c.tape_pos);
    const auto chord_gap = static_cast<std::int64_t>(sample_rate_ / 40); // 25 ms
    if (c.num_marks > 0) {
      std::vector<std::int64_t> marks(c.marks.begin(), c.marks.begin() + static_cast<std::ptrdiff_t>(c.num_marks));
      // A note-on is counted at the start of the buffer it reached the synth in, which can be a few buffers off
      // the sound: look for the attack from 40 ms before to 40 ms after
      t.onsets = merge_close(
        warp::refine_onsets(audio, merge_close(marks, chord_gap), sample_rate_ / 25, sample_rate_ / 25), chord_gap);
      t.from_notes = true;
    } else {
      t.onsets = merge_close(warp::detect_onsets(audio, sample_rate_), chord_gap);
      t.from_notes = false;
    }
    t.edit.bpm = c.bpm;
    t.peaks = peaks_of(audio, list_peaks);

    {
      auto l = std::scoped_lock(mutex_);
      t.id = next_id_++;
      settings_dirty_ = true;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    auto header = wav::wav_header(static_cast<std::uint32_t>(len), static_cast<std::uint32_t>(sample_rate_));
    if (!wav::write_atomically(wav_path(t.id), header.data(), header.size(), c.samples, static_cast<std::size_t>(len) * 2)) {
      return;
    }
    save_info(t);
    LOGI("takes: saved take {} ({:.1f} s, {} notes, track {})", t.id, static_cast<float>(len) / static_cast<float>(sample_rate_),
         t.onsets.size(), t.track + 1);
    const int id = t.id;
    {
      auto l = std::scoped_lock(mutex_);
      takes_.push_back(std::move(t));
      // Show the newest take, unless one is being auditioned
      if (!audition_on_) {
        selected_ = id;
        render_wanted_ = true;
      }
    }
    set_message(fmt::format("TAKE {} SAVED", id));
  }

  void Takes::save_info(const TakeInfo& t)
  {
    json::value j = {
      {"version", 1},
      {"id", t.id},
      {"track", t.track},
      {"tape_pos", t.tape_pos},
      {"length", t.length},
      {"sample_rate", sample_rate_},
      {"source_bpm", t.source_bpm},
      {"grid_phase", t.grid_phase},
      {"onsets", t.onsets},
      {"from_notes", t.from_notes},
      {"edit", {{"bpm", t.edit.bpm}, {"grid", t.edit.grid}, {"strength", t.edit.strength}}},
      {"peaks", t.peaks},
    };
    auto text = j.dump() + "\n";
    wav::write_atomically(json_path(t.id), text.data(), text.size(), nullptr, 0);
  }

  void Takes::save_settings()
  {
    int next;
    {
      auto l = std::scoped_lock(mutex_);
      next = next_id_;
    }
    json::value j = {
      {"version", 1},
      {"bpm", bpm.load()},
      {"click", static_cast<int>(click.load())},
      {"next_id", next},
    };
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    auto text = j.dump(2) + "\n";
    wav::write_atomically(dir_ / "takes.json", text.data(), text.size(), nullptr, 0);
  }

  void Takes::load_all()
  {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    std::vector<TakeInfo> loaded;
    int next = 1;
    try {
      if (std::filesystem::is_regular_file(dir_ / "takes.json")) {
        auto j = json::parse_file(dir_ / "takes.json");
        bpm = std::clamp(j.value("bpm", 120), 30, 300);
        click = static_cast<ClickMode>(std::clamp(j.value("click", 0), 0, 2));
        next = std::max(1, j.value("next_id", 1));
      }
    } catch (const std::exception& e) {
      LOGW("takes: could not read takes.json: {}", e.what());
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
      const auto& p = entry.path();
      if (p.extension() != ".json" || p.filename() == "takes.json") continue;
      try {
        auto j = json::parse_file(p);
        TakeInfo t;
        t.id = j.at("id").get<int>();
        if (!std::filesystem::is_regular_file(wav_path(t.id))) continue;
        t.track = std::clamp(j.value("track", 0), 0, num_tracks - 1);
        t.tape_pos = j.value("tape_pos", std::int64_t{0});
        t.length = j.value("length", std::int64_t{0});
        t.source_bpm = std::clamp(j.value("source_bpm", 120.f), 30.f, 300.f);
        t.grid_phase = j.value("grid_phase", 0.0);
        t.onsets = j.value("onsets", std::vector<std::int64_t>{});
        t.from_notes = j.value("from_notes", true);
        if (j.contains("edit")) {
          const auto& e = j["edit"];
          t.edit.bpm = std::clamp(e.value("bpm", t.source_bpm), 30.f, 300.f);
          t.edit.grid = std::clamp(e.value("grid", 0), 0, static_cast<int>(grids.size()) - 1);
          t.edit.strength = std::clamp(e.value("strength", 0), 0, static_cast<int>(strengths.size()) - 1);
        } else {
          t.edit.bpm = t.source_bpm;
        }
        t.peaks = j.value("peaks", std::vector<std::uint8_t>{});
        t.peaks.resize(list_peaks, 0);
        next = std::max(next, t.id + 1);
        loaded.push_back(std::move(t));
      } catch (const std::exception& e) {
        LOGW("takes: could not read {}: {}", p.string(), e.what());
      }
    }
    std::sort(loaded.begin(), loaded.end(), [](auto& a, auto& b) { return a.id < b.id; });
    LOGI("takes: {} takes in {}", loaded.size(), dir_.string());
    auto l = std::scoped_lock(mutex_);
    takes_ = std::move(loaded);
    next_id_ = next;
  }

  std::vector<float> Takes::load_audio(int id)
  {
    if (cached_id_ != id) {
      cached_audio_ = read_wav(wav_path(id));
      cached_id_ = id;
    }
    return cached_audio_;
  }

  namespace {
    struct Rendered {
      std::vector<float> samples;
      RenderInfo info;
    };

    Rendered render_take(const TakeInfo& t, std::span<const float> audio, int sample_rate)
    {
      Rendered r;
      const auto& grid = grids[static_cast<std::size_t>(std::clamp<int>(t.edit.grid, 0, grids.size() - 1))];
      warp::Params p{
        .source_bpm = t.source_bpm,
        .target_bpm = t.edit.bpm,
        .grid_beats = grid.beats,
        .strength = static_cast<float>(strengths[static_cast<std::size_t>(t.edit.strength)]) / 100.f,
        .grid_phase = t.grid_phase,
        .sample_rate = sample_rate,
      };
      const bool quantize = grid.beats > 0;
      const double ratio = static_cast<double>(t.source_bpm) / static_cast<double>(t.edit.bpm);
      const auto length = std::min<std::int64_t>(t.length, static_cast<std::int64_t>(audio.size()));
      std::vector<std::int64_t> onsets;
      for (auto o : t.onsets)
        if (o < length) onsets.push_back(o);
      auto anchors = warp::anchors(onsets, length, p);

      const double beat_out = static_cast<double>(sample_rate) * 60.0 / static_cast<double>(t.edit.bpm);
      std::size_t out_len = 0;
      if (quantize) {
        // Whole bars, so the result loops cleanly
        const double bar = beat_out * 4;
        const double natural = anchors.back().to;
        double last_note = 0;
        for (std::size_t i = 0; i + 1 < anchors.size(); i++) last_note = anchors[i].to;
        double bars = std::max(1.0, std::round(natural / bar));
        if (bars * bar <= last_note) bars = std::ceil((last_note + 1) / bar);
        out_len = static_cast<std::size_t>(std::llround(bars * bar));
      }
      r.samples = warp::render(audio.first(static_cast<std::size_t>(length)), anchors, out_len);
      // A short fade at the end so a loop of it doesn't click
      const std::size_t f = std::min<std::size_t>(r.samples.size(), 64);
      for (std::size_t i = 0; i < f; i++) r.samples[r.samples.size() - 1 - i] *= static_cast<float>(i) / static_cast<float>(f);

      r.info.id = t.id;
      r.info.edit = t.edit;
      r.info.length = static_cast<std::int64_t>(r.samples.size());
      r.info.peaks = peaks_of(r.samples, Takes::render_peaks);
      for (std::size_t i = 0; i + 1 < anchors.size(); i++) {
        const auto from = static_cast<std::int64_t>(anchors[i].from);
        if (std::binary_search(onsets.begin(), onsets.end(), from)) {
          r.info.notes.push_back(static_cast<std::int64_t>(anchors[i].to));
        }
      }
      if (!quantize) {
        // Not moved to a grid: the notes are just stretched
        r.info.notes.clear();
        for (auto o : onsets) r.info.notes.push_back(static_cast<std::int64_t>(static_cast<double>(o) * ratio));
      } else {
        const double step = beat_out * static_cast<double>(grid.beats);
        for (int k = 0; static_cast<double>(k) * step < static_cast<double>(r.samples.size()); k++) {
          r.info.grid.push_back(static_cast<std::int64_t>(static_cast<double>(k) * step));
          const double beats = k * static_cast<double>(grid.beats);
          r.info.bar.push_back(std::abs(beats / 4 - std::round(beats / 4)) < 1e-3);
        }
      }
      return r;
    }
  } // namespace

  void Takes::do_render()
  {
    TakeInfo t;
    bool found = false;
    {
      auto l = std::scoped_lock(mutex_);
      if (auto* p = find(selected_)) {
        t = *p;
        found = true;
      }
    }
    if (!found) {
      publish(nullptr);
      auto l = std::scoped_lock(mutex_);
      render_ = {};
      return;
    }
    auto audio = load_audio(t.id);
    if (audio.empty()) {
      set_message("TAKE MISSING");
      return;
    }
    auto r = render_take(t, audio, sample_rate_);
    auto* clip = new Clip{.id = t.id, .samples = std::move(r.samples)};
    publish(clip);
    auto l = std::scoped_lock(mutex_);
    render_ = std::move(r.info);
  }

  void Takes::do_put(int id, int track)
  {
    TakeInfo t;
    {
      auto l = std::scoped_lock(mutex_);
      auto* p = find(id);
      if (p == nullptr) return;
      t = *p;
    }
    if (track < 0 || track >= num_tracks) return;
    // Use the clip being auditioned when it is this take as edited now, otherwise render it
    std::vector<float> rendered;
    const std::vector<float>* samples = nullptr;
    if (worker_clip_ != nullptr && worker_clip_->id == id && render_info().edit == t.edit) {
      samples = &worker_clip_->samples;
    } else {
      auto audio = load_audio(id);
      rendered = render_take(t, audio, sample_rate_).samples;
      samples = &rendered;
    }

    // At the loop start when the loop is on (so a loop of whole bars lines up), otherwise at the play head
    const std::int64_t pos = storage_.loop_on ? storage_.loop_in.load() : storage_.position.load();
    const auto tape_len = static_cast<std::int64_t>(storage_.length());
    const std::int64_t n = std::min<std::int64_t>(static_cast<std::int64_t>(samples->size()), tape_len - pos);
    if (n <= 0) return;
    const bool overdub = storage_.overdub;
    std::int16_t* dst = storage_.track(track);
    for (std::int64_t i = 0; i < n; i++) {
      float v = (*samples)[static_cast<std::size_t>(i)] * 32767.f;
      if (overdub) v += static_cast<float>(dst[pos + i]);
      dst[pos + i] = static_cast<std::int16_t>(std::lrint(std::clamp(v, -32768.f, 32767.f)));
    }
    // Rebuild the overview where we wrote
    std::uint8_t* ov = storage_.overview(track);
    const auto b0 = static_cast<std::size_t>(pos) / TapeStorage::overview_block;
    const auto b1 = static_cast<std::size_t>(pos + n - 1) / TapeStorage::overview_block;
    for (auto b = b0; b <= b1 && b < storage_.overview_size(); b++) {
      int peak = 0;
      const auto s0 = b * TapeStorage::overview_block;
      const auto s1 = std::min(s0 + TapeStorage::overview_block, storage_.length());
      for (auto s = s0; s < s1; s++) peak = std::max(peak, std::abs(static_cast<int>(dst[s])));
      ov[b] = static_cast<std::uint8_t>(std::min(255, peak >> 7));
    }
    std::int64_t end = storage_.tape_end.load();
    while (end < pos + n && !storage_.tape_end.compare_exchange_weak(end, pos + n)) {
    }
    storage_.dirty[track] = true;
    const auto tenths = pos * 10 / sample_rate_;
    set_message(fmt::format("ON TRACK {} AT {}:{:02}.{}", track + 1, tenths / 600, (tenths / 10) % 60, tenths % 10));
    LOGI("takes: take {} written to track {} at {:.2f} s ({} frames, {})", id, track + 1,
         static_cast<double>(pos) / sample_rate_, n, overdub ? "overdub" : "replace");
  }

  void Takes::do_remove(int id)
  {
    std::error_code ec;
    std::filesystem::remove(wav_path(id), ec);
    std::filesystem::remove(json_path(id), ec);
    if (cached_id_ == id) {
      cached_id_ = -1;
      cached_audio_.clear();
    }
    bool rerender = false;
    {
      auto l = std::scoped_lock(mutex_);
      auto it = std::find_if(takes_.begin(), takes_.end(), [&](auto& t) { return t.id == id; });
      if (it == takes_.end()) return;
      it = takes_.erase(it);
      if (selected_ == id) {
        // Select the next older take, or the newest if this was the oldest
        if (it != takes_.begin()) --it;
        selected_ = takes_.empty() ? -1 : (it == takes_.end() ? takes_.back().id : it->id);
        rerender = true;
      }
    }
    LOGI("takes: deleted take {}", id);
    set_message(fmt::format("TAKE {} DELETED", id));
    if (rerender) do_render();
  }

} // namespace otto::engines::tape
