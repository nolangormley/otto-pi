#include "source.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>

#include "lib/globals.hpp"
#include "lib/util/exception.hpp"

namespace otto::engines::granular {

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
        return std::isfinite(f) ? f : 0.f;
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

    std::vector<std::filesystem::path> wavs_in(const std::filesystem::path& dir)
    {
      std::vector<std::filesystem::path> res;
      std::error_code ec;
      for (const auto& f : std::filesystem::directory_iterator(dir, ec)) {
        auto ext = f.path().extension().string();
        std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (f.is_regular_file(ec) && ext == ".wav") res.push_back(f.path());
      }
      std::ranges::sort(res);
      return res;
    }

    /// Gain that brings the source to a common loudness: an RMS of 0.6 over its non-silent parts, which makes a
    /// held note (one voice at 1/3) about as loud as an OTTOFM note. Peaks may reach 3 (1 after the 1/3), and the
    /// gain stays below +24 dB so a near-silent file doesn't turn into loud noise.
    float loudness_gain(const std::vector<std::int16_t>& data, float peak)
    {
      if (peak < 1e-4f) return 1.f;
      constexpr std::size_t block = 4096;
      const double floor = (peak * 32767.0 * 0.01) * (peak * 32767.0 * 0.01); // -40 dB below the peak
      double sum = 0;
      std::size_t count = 0;
      for (std::size_t b = 0; b < data.size(); b += block) {
        const std::size_t e = std::min(data.size(), b + block);
        double sq = 0;
        for (std::size_t i = b; i < e; i++) sq += static_cast<double>(data[i]) * data[i];
        if (sq / static_cast<double>(e - b) < floor) continue;
        sum += sq;
        count += e - b;
      }
      const float rms = count > 0 ? static_cast<float>(std::sqrt(sum / static_cast<double>(count)) / 32767.0) : peak;
      return std::min({0.6f / std::max(rms, 1e-5f), 3.f / peak, 16.f});
    }
  } // namespace

  std::unique_ptr<Source> load_source(const std::filesystem::path& path, float max_seconds)
  {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw util::exception("Can't open {}", path.string());
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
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
      const std::size_t len = le32(chunk + 4);
      const std::size_t avail = std::min(len, bytes.size() - pos - 8);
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
    const std::size_t frames =
      std::min(data_len / frame_bytes, static_cast<std::size_t>(max_seconds * static_cast<float>(rate)));
    if (frames < 64) throw util::exception("{}: too short", path.string());

    auto s = std::make_unique<Source>();
    s->path = path;
    s->name = source_name(path);
    s->sample_rate = static_cast<float>(rate);
    s->data.resize(frames);
    float peak = 0;
    for (std::size_t i = 0; i < frames; i++) {
      float sum = 0;
      for (int c = 0; c < channels; c++) {
        sum += read_sample(data + i * frame_bytes + static_cast<std::size_t>(c * bits / 8), bits, is_float);
      }
      const float v = std::clamp(sum / static_cast<float>(channels), -1.f, 1.f);
      peak = std::max(peak, std::abs(v));
      s->data[i] = static_cast<std::int16_t>(std::lround(v * 32767.f));
    }
    s->gain = loudness_gain(s->data, peak);
    return s;
  }

  std::string source_name(const std::filesystem::path& path)
  {
    std::string stem = path.stem().string();
    // "take007" -> "TAKE 7"
    if (stem.size() > 4 && stem.starts_with("take") &&
        std::all_of(stem.begin() + 4, stem.end(), [](unsigned char c) { return std::isdigit(c); })) {
      return "TAKE " + std::to_string(std::stoi(stem.substr(4)));
    }
    // "01_vox" -> "VOX"
    auto us = stem.find('_');
    if (us != std::string::npos && us > 0 &&
        std::all_of(stem.begin(), stem.begin() + static_cast<long>(us), [](unsigned char c) { return std::isdigit(c); })) {
      stem = stem.substr(us + 1);
    }
    std::string res;
    for (unsigned char c : stem) res += c == '_' ? ' ' : static_cast<char>(std::toupper(c));
    return res;
  }

  std::vector<SourceEntry> find_sources()
  {
    std::vector<SourceEntry> res;
    for (auto& p : wavs_in(globals::data_dir() / "granular")) res.push_back({source_name(p), p, false});
    for (auto& p : wavs_in(globals::data_dir() / "tape" / "takes")) res.push_back({source_name(p), p, true});
    if (res.size() > max_sources) res.resize(max_sources);
    return res;
  }

} // namespace otto::engines::granular
