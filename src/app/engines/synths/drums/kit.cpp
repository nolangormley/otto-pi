#include "kit.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>

#include "lib/globals.hpp"
#include "lib/json.hpp"
#include "lib/logging.hpp"
#include "lib/util/exception.hpp"

namespace otto::engines::drums {

  namespace {
    std::uint32_t le32(const std::uint8_t* p)
    {
      return p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t(p[3]) << 24);
    }
    std::uint16_t le16(const std::uint8_t* p)
    {
      return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
    }

    /// One sample of one channel as -1..1
    float read_sample(const std::uint8_t* p, int bits, bool is_float)
    {
      if (is_float) {
        float f;
        std::memcpy(&f, p, 4);
        return f;
      }
      switch (bits) {
        case 8: return (static_cast<float>(p[0]) - 128.f) / 128.f;
        case 16: return static_cast<float>(static_cast<std::int16_t>(le16(p))) / 32768.f;
        case 24: {
          std::int32_t v = (p[0] << 8) | (p[1] << 16) | (std::uint32_t(p[2]) << 24);
          return static_cast<float>(v) / 2147483648.f;
        }
        case 32: return static_cast<float>(static_cast<std::int32_t>(le32(p))) / 2147483648.f;
        default: return 0;
      }
    }
  } // namespace

  Sample load_wav(const std::filesystem::path& path)
  {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw util::exception("Can't open {}", path.string());
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
      throw util::exception("{} is not a WAV file", path.string());
    }
    int channels = 0;
    int bits = 0;
    bool is_float = false;
    std::uint32_t rate = 0;
    const std::uint8_t* data = nullptr;
    std::size_t data_len = 0;
    std::size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
      const std::uint8_t* chunk = bytes.data() + pos;
      std::size_t len = le32(chunk + 4);
      std::size_t avail = std::min(len, bytes.size() - pos - 8);
      if (std::memcmp(chunk, "fmt ", 4) == 0 && avail >= 16) {
        std::uint16_t format = le16(chunk + 8);
        channels = le16(chunk + 10);
        rate = le32(chunk + 12);
        bits = le16(chunk + 22);
        // WAVE_FORMAT_EXTENSIBLE: the real format is the first two bytes of the sub-format GUID
        if (format == 0xFFFE && avail >= 26) format = le16(chunk + 32);
        if (format == 3 && bits == 32) {
          is_float = true;
        } else if (format != 1) {
          throw util::exception("{}: unsupported WAV format {}", path.string(), format);
        }
      } else if (std::memcmp(chunk, "data", 4) == 0) {
        data = chunk + 8;
        data_len = avail;
      }
      pos += 8 + len + (len & 1);
    }
    if (data == nullptr || channels == 0 || rate == 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
      throw util::exception("{}: missing or unsupported fmt/data chunk", path.string());
    }
    const std::size_t frame_bytes = static_cast<std::size_t>(channels) * static_cast<std::size_t>(bits / 8);
    const std::size_t frames = data_len / frame_bytes;
    Sample s;
    s.sample_rate = static_cast<float>(rate);
    s.data.resize(frames);
    for (std::size_t i = 0; i < frames; i++) {
      float sum = 0;
      for (int c = 0; c < channels; c++) {
        sum += read_sample(data + i * frame_bytes + static_cast<std::size_t>(c * bits / 8), bits, is_float);
      }
      float v = std::clamp(sum / static_cast<float>(channels), -1.f, 1.f);
      s.data[i] = static_cast<std::int16_t>(std::lround(v * 32767.f));
    }
    return s;
  }

  KitLibrary& KitLibrary::instance()
  {
    static KitLibrary lib;
    return lib;
  }

  KitLibrary::KitLibrary()
  {
    namespace fs = std::filesystem;
    const fs::path root = globals::data_dir() / "drums";
    std::error_code ec;
    std::vector<Entry> found;
    for (const auto& d : fs::directory_iterator(root, ec)) {
      if (!d.is_directory() || !fs::exists(d.path() / "kit.json")) continue;
      std::string name = d.path().filename().string();
      try {
        auto j = json::parse_file(d.path() / "kit.json");
        name = j.value("name", name);
      } catch (std::exception& e) {
        LOGW("Drum kit {}: bad kit.json: {}", d.path().string(), e.what());
        continue;
      }
      found.push_back({name, d.path()});
    }
    if (ec) LOGW("No drum kits: can't read {}: {}", root.string(), ec.message());
    // The kits that ship with BEEPBOOP first, in this order, then any others by name
    static constexpr std::array<std::string_view, 3> builtin = {"808", "acoustic", "brushes"};
    auto rank = [](const Entry& e) {
      auto dir = e.dir.filename().string();
      auto it = std::ranges::find(builtin, dir);
      return static_cast<int>(it - builtin.begin());
    };
    std::ranges::sort(found, [&](const Entry& a, const Entry& b) {
      if (rank(a) != rank(b)) return rank(a) < rank(b);
      return a.name < b.name;
    });
    if (found.size() > max_kits) found.resize(max_kits);
    entries_ = std::move(found);
    loaded_.resize(entries_.size());
    LOGI("Found {} drum kits in {}", entries_.size(), root.string());
  }

  const Kit* KitLibrary::get(int index)
  {
    auto lock = std::scoped_lock(mutex_);
    if (index < 0 || index >= static_cast<int>(entries_.size())) return nullptr;
    auto& slot = loaded_[static_cast<std::size_t>(index)];
    if (slot) return slot.get();
    const auto& entry = entries_[static_cast<std::size_t>(index)];
    try {
      auto j = json::parse_file(entry.dir / "kit.json");
      auto kit = std::make_unique<Kit>();
      kit->name = j.value("name", entry.name);
      kit->license = j.value("license", "");
      kit->source = j.value("source", "");
      const auto& pads = j.at("pads");
      for (std::size_t p = 0; p < num_pads && p < pads.size(); p++) {
        Pad& pad = kit->pads[p];
        pad.name = pads[p].value("name", "");
        pad.choke = pads[p].value("choke", 0);
        for (const auto& layer : pads[p].at("layers")) {
          auto& takes = pad.layers.emplace_back();
          for (const auto& file : layer) {
            takes.push_back(load_wav(entry.dir / file.get<std::string>()));
            kit->bytes += takes.back().data.size() * sizeof(std::int16_t);
          }
          if (takes.empty()) pad.layers.pop_back();
        }
      }
      LOGI("Loaded drum kit {} ({:.1f} MB)", kit->name, static_cast<double>(kit->bytes) / 1e6);
      slot = std::move(kit);
    } catch (std::exception& e) {
      LOGE("Drum kit {}: {}", entry.dir.string(), e.what());
      return nullptr;
    }
    return slot.get();
  }

} // namespace otto::engines::drums
