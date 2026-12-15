#include "instrument.hpp"

#include <algorithm>
#include <array>
#include <climits>

#include "lib/globals.hpp"
#include "lib/json.hpp"
#include "lib/logging.hpp"

namespace otto::engines::piano {

  const Zone* Instrument::find(int note, int velocity) const noexcept
  {
    const Zone* best = nullptr;
    int best_dist = INT_MAX;
    for (const auto& z : zones) {
      if (velocity < z.lovel || velocity > z.hivel) continue;
      if (note >= z.lokey && note <= z.hikey) return &z;
      const int d = note < z.lokey ? z.lokey - note : note - z.hikey;
      if (d < best_dist) {
        best_dist = d;
        best = &z;
      }
    }
    if (best != nullptr) return best;
    // No zone covers this velocity at all: fall back to any zone near the note
    for (const auto& z : zones) {
      const int d = note < z.lokey ? z.lokey - note : (note > z.hikey ? note - z.hikey : 0);
      if (d < best_dist) {
        best_dist = d;
        best = &z;
      }
    }
    return best;
  }

  int Instrument::layer_of(int velocity) const noexcept
  {
    for (std::size_t i = 0; i < layer_tops.size(); i++) {
      if (velocity <= layer_tops[i]) return static_cast<int>(i);
    }
    return std::max(0, static_cast<int>(layer_tops.size()) - 1);
  }

  InstrumentLibrary& InstrumentLibrary::instance()
  {
    static InstrumentLibrary lib;
    return lib;
  }

  InstrumentLibrary::InstrumentLibrary()
  {
    namespace fs = std::filesystem;
    const fs::path root = globals::data_dir() / "instruments";
    std::error_code ec;
    std::vector<Entry> found;
    for (const auto& d : fs::directory_iterator(root, ec)) {
      if (!d.is_directory() || !fs::exists(d.path() / "instrument.json")) continue;
      std::string name = d.path().filename().string();
      try {
        auto j = json::parse_file(d.path() / "instrument.json");
        name = j.value("name", name);
      } catch (std::exception& e) {
        LOGW("Instrument {}: bad instrument.json: {}", d.path().string(), e.what());
        continue;
      }
      found.push_back({name, d.path()});
    }
    if (ec) LOGW("No instruments: can't read {}: {}", root.string(), ec.message());
    // The piano that ships with BEEPBOOP first, then any others by name
    auto rank = [](const Entry& e) { return e.dir.filename() == "upright" ? 0 : 1; };
    std::ranges::sort(found, [&](const Entry& a, const Entry& b) {
      if (rank(a) != rank(b)) return rank(a) < rank(b);
      return a.name < b.name;
    });
    if (found.size() > max_instruments) found.resize(max_instruments);
    entries_ = std::move(found);
    loaded_.resize(entries_.size());
    LOGI("Found {} instruments in {}", entries_.size(), root.string());
  }

  const Instrument* InstrumentLibrary::get(int index)
  {
    auto lock = std::scoped_lock(mutex_);
    if (index < 0 || index >= static_cast<int>(entries_.size())) return nullptr;
    auto& slot = loaded_[static_cast<std::size_t>(index)];
    if (slot) return slot.get();
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    try {
      auto j = json::parse_file(entry.dir / "instrument.json");
      auto inst = std::make_unique<Instrument>();
      inst->name = j.value("name", entry.name);
      inst->license = j.value("license", "");
      inst->source = j.value("source", "");
      for (const auto& r : j.at("regions")) {
        Zone z;
        z.sample = drums::load_wav(entry.dir / r.at("file").get<std::string>());
        if (z.sample.data.size() < 2) continue;
        z.lokey = r.value("lokey", 0);
        z.hikey = r.value("hikey", 127);
        z.root = r.value("root", (z.lokey + z.hikey) / 2);
        z.lovel = r.value("lovel", 0);
        z.hivel = r.value("hivel", 127);
        z.loop_start = r.value("loop_start", std::int64_t{-1});
        z.loop_end = r.value("loop_end", std::int64_t{-1});
        // The player reads one frame past the loop end, so the loop must end before the last frame
        const auto frames = static_cast<std::int64_t>(z.sample.data.size());
        if (z.looped() && z.loop_end >= frames - 1) z.loop_end = frames - 2;
        if (!z.looped()) z.loop_start = z.loop_end = -1;
        inst->bytes += z.sample.data.size() * sizeof(std::int16_t);
        inst->zones.push_back(std::move(z));
      }
      for (const auto& z : inst->zones) inst->layer_tops.push_back(z.hivel);
      std::ranges::sort(inst->layer_tops);
      inst->layer_tops.erase(std::unique(inst->layer_tops.begin(), inst->layer_tops.end()), inst->layer_tops.end());
      inst->layers = std::max(1, static_cast<int>(inst->layer_tops.size()));
      LOGI("Loaded instrument {} ({} zones, {:.1f} MB)", inst->name, inst->zones.size(),
           static_cast<double>(inst->bytes) / 1e6);
      slot = std::move(inst);
    } catch (std::exception& e) {
      LOGE("Instrument {}: {}", entry.dir.string(), e.what());
      return nullptr;
    }
    return slot.get();
  }

} // namespace otto::engines::piano
