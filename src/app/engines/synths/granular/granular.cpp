#include "granular.hpp"

#include <algorithm>
#include <array>

#include "lib/itc/itc.hpp"
#include "lib/logging.hpp"

namespace otto::engines::granular {

  namespace {
    Name to_name(std::string_view s)
    {
      Name n = {};
      const auto len = std::min(s.size(), n.size() - 1);
      std::copy_n(s.begin(), len, n.begin());
      return n;
    }
  } // namespace

  /// Finds the sources, loads the selected one (off the audio thread), and frees sources the audio thread has
  /// stopped reading.
  struct Logic final : ILogic, itc::Producer<State, SourceListState, SourceState>, itc::Consumer<AudioState> {
    Logic(itc::Context& c) : Producer(c), Consumer(c)
    {
      rescan();
      load(Producer<State>::state().source);
    }

    void on_state_change(const State& s) noexcept override
    {
      if (s.rescan != last_rescan_) {
        last_rescan_ = s.rescan;
        rescan();
      }
      const int want = std::clamp(static_cast<int>(s.source), 0, std::max(0, count() - 1));
      if (want != static_cast<int>(s.source)) {
        Producer<State>::commit([&](State& st) { st.source = want; });
        return;
      }
      if (want != loaded_index_ || entry_changed(want)) load(want);
    }

    void on_state_change(const AudioState& a) noexcept override
    {
      // Free what the audio thread no longer reads. Only once it has picked up the latest source, so a source it
      // got between two of its reports is never freed under it.
      const Source* cur = Producer<SourceState>::state().source;
      if (a.current != cur) return;
      std::erase_if(loaded_, [&](const std::unique_ptr<Source>& s) {
        return s.get() != cur && s.get() != a.fading;
      });
    }

  private:
    int count() const noexcept
    {
      return static_cast<int>(entries_.size());
    }

    bool entry_changed(int index) const noexcept
    {
      const Source* cur = Producer<SourceState>::state().source;
      return cur != nullptr && index < count() && cur->path != entries_[static_cast<std::size_t>(index)].path;
    }

    void rescan()
    {
      entries_ = find_sources();
      Producer<SourceListState>::commit([&](SourceListState& l) {
        l = {};
        l.count = count();
        for (int i = 0; i < count(); i++) {
          const auto& e = entries_[static_cast<std::size_t>(i)];
          l.names[static_cast<std::size_t>(i)] = to_name(e.name);
          l.is_take[static_cast<std::size_t>(i)] = e.is_take ? 1 : 0;
          if (e.is_take) l.takes++;
        }
      });
      // The list moved under the selected source (a take was deleted): follow it by file
      const Source* cur = Producer<SourceState>::state().source;
      if (cur != nullptr) {
        auto it = std::ranges::find(entries_, cur->path, &SourceEntry::path);
        if (it != entries_.end() && it - entries_.begin() != loaded_index_) {
          loaded_index_ = static_cast<int>(it - entries_.begin());
          Producer<State>::commit([&](State& s) { s.source = loaded_index_; });
          Producer<SourceState>::commit([&](SourceState& ss) { ss.index = loaded_index_; });
        }
      }
    }

    void load(int index)
    {
      loaded_index_ = index;
      if (index < 0 || index >= count()) {
        Producer<SourceState>::commit([&](SourceState& ss) { ss = {}; });
        return;
      }
      const auto& entry = entries_[static_cast<std::size_t>(index)];
      std::unique_ptr<Source> src;
      try {
        src = load_source(entry.path);
      } catch (std::exception& e) {
        LOGW("GRAIN: can't load {}: {}", entry.path.string(), e.what());
        Producer<SourceState>::commit([&](SourceState& ss) {
          ss = {};
          ss.index = index;
          ss.name = to_name(entry.name);
          ss.failed = true;
        });
        return;
      }
      const Source* raw = src.get();
      loaded_.push_back(std::move(src));
      Producer<SourceState>::commit([&](SourceState& ss) {
        ss.source = raw;
        ss.index = index;
        ss.name = to_name(raw->name);
        ss.seconds = static_cast<float>(raw->data.size()) / raw->sample_rate;
        ss.failed = false;
        const std::size_t n = raw->data.size();
        std::array<int, peak_points> peaks = {};
        int top = 1;
        for (std::size_t p = 0; p < peak_points; p++) {
          const std::size_t a = n * p / peak_points;
          const std::size_t b = std::max(a + 1, n * (p + 1) / peak_points);
          for (std::size_t i = a; i < b && i < n; i++) peaks[p] = std::max(peaks[p], std::abs(static_cast<int>(raw->data[i])));
          top = std::max(top, peaks[p]);
        }
        // Scaled to the loudest point, so quiet takes still show their shape
        for (std::size_t p = 0; p < peak_points; p++) ss.peaks[p] = static_cast<std::uint8_t>(peaks[p] * 255 / top);
      });
      LOGI("GRAIN: loaded {} ({:.1f} s)", raw->name, static_cast<double>(raw->data.size()) / raw->sample_rate);
    }

    std::vector<SourceEntry> entries_;
    /// Sources that are or may still be in use by the audio thread
    std::vector<std::unique_ptr<Source>> loaded_;
    int loaded_index_ = -1;
    int last_rescan_ = 0;
  };

  std::unique_ptr<ILogic> make_logic(itc::Context& c)
  {
    return std::make_unique<Logic>(c);
  }

} // namespace otto::engines::granular
