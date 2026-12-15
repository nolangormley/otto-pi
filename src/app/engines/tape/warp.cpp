#include "warp.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace otto::engines::tape::warp {

  namespace {
    /// WSOLA window (about 21 ms at 48 kHz). Long enough for bass notes, short enough to keep attacks tight.
    constexpr std::size_t window = 1024;
    constexpr std::size_t hop = window / 2;
    /// How far a window may move to line up with the previous one
    constexpr std::ptrdiff_t tolerance = 256;
    /// Short fades where audio is cut
    constexpr std::size_t fade = 96;

    const std::array<float, window>& hann()
    {
      static const auto w = [] {
        std::array<float, window> res;
        for (std::size_t i = 0; i < window; i++) {
          res[i] = 0.5f - 0.5f * std::cos(2.f * std::numbers::pi_v<float> * static_cast<float>(i) / window);
        }
        return res;
      }();
      return w;
    }

    /// Copy what fits and fade out where `in` runs out, for pieces too short to stretch
    void copy_short(std::span<const float> in, std::size_t in_len, std::span<float> out, bool fade_out = true)
    {
      const std::size_t n = std::min(in_len, out.size());
      std::copy_n(in.begin(), n, out.begin());
      std::fill(out.begin() + static_cast<std::ptrdiff_t>(n), out.end(), 0.f);
      if (!fade_out) return;
      const std::size_t f = std::min(fade, n);
      for (std::size_t i = 0; i < f; i++) out[n - 1 - i] *= static_cast<float>(i) / static_cast<float>(f);
    }

    /// How well `a` lines up with `b` (normalised cross-correlation, on every 4th sample)
    float similarity(const float* a, const float* b)
    {
      float dot = 0, ea = 1e-9f;
      for (std::size_t i = 0; i < window; i += 4) {
        dot += a[i] * b[i];
        ea += a[i] * a[i];
      }
      return dot / std::sqrt(ea);
    }
  } // namespace

  void stretch(std::span<const float> in, std::size_t in_len, std::span<float> out)
  {
    const std::size_t out_len = out.size();
    if (out_len == 0) return;
    in_len = std::min(in_len, in.size());
    if (in_len == 0) {
      std::fill(out.begin(), out.end(), 0.f);
      return;
    }
    // Same length: plain copy
    if (in_len + 1 >= out_len && out_len + 1 >= in_len) {
      copy_short(in, in_len, out, false);
      return;
    }
    if (in_len < 2 * window || out_len < 2 * window || in.size() < window + 1) {
      copy_short(in, in_len, out);
      return;
    }

    const auto& w = hann();
    const double alpha = static_cast<double>(in_len) / static_cast<double>(out_len);
    // Windows may read a little past the end of the piece (smoother ending), but not into the next note's attack
    const auto max_src = static_cast<std::ptrdiff_t>(std::min(in.size(), in_len + hop / 2) - window);
    std::vector<float> acc(out_len + window, 0.f);

    // The first half window: Hann windows at half-window hops add up to 1, so give the first window's rising half
    // the missing (1 - w) straight from the input. The attack comes through unchanged.
    for (std::size_t i = 0; i < hop; i++) acc[i] += in[i] * (1.f - w[i]);

    std::ptrdiff_t prev = 0;
    for (std::size_t k = 0; k * hop < out_len; k++) {
      std::ptrdiff_t src = 0;
      if (k > 0) {
        const auto nominal = static_cast<std::ptrdiff_t>(std::llround(static_cast<double>(k * hop) * alpha));
        // What would follow the previous window naturally
        const std::ptrdiff_t natural = std::min(prev + static_cast<std::ptrdiff_t>(hop), max_src);
        const std::ptrdiff_t lo = std::clamp(nominal - tolerance, std::ptrdiff_t{0}, max_src);
        const std::ptrdiff_t hi = std::clamp(nominal + tolerance, std::ptrdiff_t{0}, max_src);
        const float* target = in.data() + natural;
        // Coarse search every 4 samples, then fine around the best
        std::ptrdiff_t best = std::clamp(nominal, lo, hi);
        float best_s = -1e30f;
        for (std::ptrdiff_t c = lo; c <= hi; c += 4) {
          const float s = similarity(in.data() + c, target);
          if (s > best_s) best_s = s, best = c;
        }
        const std::ptrdiff_t c0 = std::max(lo, best - 3), c1 = std::min(hi, best + 3);
        for (std::ptrdiff_t c = c0; c <= c1; c++) {
          const float s = similarity(in.data() + c, target);
          if (s > best_s) best_s = s, best = c;
        }
        src = best;
      }
      prev = src;
      float* dst = acc.data() + k * hop;
      const float* s = in.data() + src;
      for (std::size_t i = 0; i < window; i++) dst[i] += s[i] * w[i];
    }

    std::copy_n(acc.begin(), out_len, out.begin());
  }

  std::vector<Anchor> anchors(std::span<const std::int64_t> onsets, std::int64_t length, const Params& p)
  {
    std::vector<Anchor> res;
    const double ratio = static_cast<double>(p.source_bpm) / static_cast<double>(std::max(1.f, p.target_bpm));
    const double beat = static_cast<double>(p.sample_rate) * 60.0 / static_cast<double>(std::max(1.f, p.source_bpm));
    const double step = beat * static_cast<double>(p.grid_beats);
    const bool quantize = step > 1 && p.strength > 0;
    // Notes closer than this (in output frames) are merged into one
    const double min_gap = static_cast<double>(p.sample_rate) * 0.03;

    auto snap = [&](double s) {
      if (!quantize) return s;
      const double g = std::round((s - p.grid_phase) / step) * step + p.grid_phase;
      return s + static_cast<double>(p.strength) * (g - s);
    };

    // Where the output starts: the take start, or when quantizing, the bar line at or before the first note,
    // so that the result starts on the beat and can be dropped onto the tape at a bar line.
    double origin = 0;
    if (quantize && !onsets.empty()) {
      const double bar = beat * 4;
      origin = std::floor((snap(static_cast<double>(onsets.front())) - p.grid_phase + 1) / bar) * bar + p.grid_phase;
    }

    res.push_back({origin, 0});
    for (auto o : onsets) {
      const auto s = static_cast<double>(o);
      if (s <= origin || s >= static_cast<double>(length)) continue;
      const double to = (snap(s) - origin) * ratio;
      // The first note lands right at the start: start the output on it
      if (res.size() == 1 && to < min_gap) {
        res[0] = {s, 0};
        continue;
      }
      // Keep the notes in order: one that would land on or before the previous is merged into it
      if (to < res.back().to + min_gap || s < res.back().from + min_gap / ratio) continue;
      res.push_back({s, to});
    }
    const auto& last = res.back();
    res.push_back({static_cast<double>(length), last.to + (static_cast<double>(length) - last.from) * ratio});
    return res;
  }

  std::vector<float> render(std::span<const float> in, std::span<const Anchor> anchors, std::size_t out_len)
  {
    if (anchors.size() < 2) return {};
    if (out_len == 0) out_len = static_cast<std::size_t>(std::max(0.0, std::round(anchors.back().to)));
    std::vector<float> out(out_len, 0.f);
    const auto in_size = static_cast<std::int64_t>(in.size());

    for (std::size_t i = 0; i + 1 < anchors.size(); i++) {
      const auto& a = anchors[i];
      const auto& b = anchors[i + 1];
      const auto o0 = static_cast<std::int64_t>(std::round(a.to));
      const auto o1 = std::min(static_cast<std::int64_t>(std::round(b.to)), static_cast<std::int64_t>(out_len));
      if (o1 - o0 < static_cast<std::int64_t>(fade)) continue;
      auto s0 = static_cast<std::int64_t>(std::round(a.from));
      auto s1 = static_cast<std::int64_t>(std::round(b.from));
      auto dst = std::span(out).subspan(static_cast<std::size_t>(o0), static_cast<std::size_t>(o1 - o0));
      // Before the take started (the result was moved back to a bar line): silence
      if (s0 < 0) {
        const auto skip = static_cast<std::size_t>(std::min<std::int64_t>(
          static_cast<std::int64_t>(dst.size()),
          static_cast<std::int64_t>(std::round(static_cast<double>(-s0) * static_cast<double>(dst.size()) /
                                               std::max(1.0, b.from - a.from)))));
        dst = dst.subspan(skip);
        s0 = 0;
      }
      s0 = std::min(s0, in_size);
      s1 = std::clamp(s1, s0, in_size);
      if (dst.empty() || s1 <= s0) continue;
      stretch(in.subspan(static_cast<std::size_t>(s0)), static_cast<std::size_t>(s1 - s0), dst);
      // A short fade at the cut, unless this piece and the next both play unchanged (then the audio is continuous)
      auto unchanged = [&](std::size_t j) {
        return j + 1 < anchors.size() &&
               std::abs((anchors[j + 1].to - anchors[j].to) - (anchors[j + 1].from - anchors[j].from)) < 1;
      };
      if (!(unchanged(i) && unchanged(i + 1))) {
        const std::size_t f = std::min(fade, dst.size());
        for (std::size_t j = 0; j < f; j++) dst[dst.size() - 1 - j] *= static_cast<float>(j) / static_cast<float>(f);
      }
    }
    return out;
  }

  namespace {
    /// Mean absolute level in frames of `hop` samples
    std::vector<float> envelope(std::span<const float> in, std::size_t frame)
    {
      std::vector<float> env(in.size() / frame + 1, 0.f);
      for (std::size_t i = 0; i < in.size(); i++) env[i / frame] += std::abs(in[i]);
      for (auto& e : env) e /= static_cast<float>(frame);
      return env;
    }
  } // namespace

  std::vector<std::int64_t> refine_onsets(std::span<const float> in,
                                          std::span<const std::int64_t> rough,
                                          std::int64_t before,
                                          std::int64_t after)
  {
    constexpr std::int64_t frame = 32;
    const auto env = envelope(in, frame);
    const auto n = static_cast<std::int64_t>(env.size());
    std::vector<std::int64_t> res;
    res.reserve(rough.size());
    for (auto r : rough) {
      const std::int64_t f0 = std::clamp<std::int64_t>((r - before) / frame, 1, n - 1);
      const std::int64_t f1 = std::clamp<std::int64_t>((r + after) / frame, f0, n - 1);
      std::int64_t best = std::clamp<std::int64_t>(r / frame, f0, f1);
      float best_rise = 0;
      for (auto f = f0; f <= f1; f++) {
        const float rise = env[static_cast<std::size_t>(f)] - env[static_cast<std::size_t>(f - 1)];
        if (rise > best_rise) best_rise = rise, best = f;
      }
      // Nothing rose (a note with a slow attack): keep the rough time
      res.push_back(best_rise > 1e-4f ? (best - 1) * frame : r);
    }
    std::sort(res.begin(), res.end());
    return res;
  }

  std::vector<std::int64_t> detect_onsets(std::span<const float> in, int sample_rate)
  {
    constexpr std::size_t frame = 256;
    const auto env = envelope(in, frame);
    std::vector<std::int64_t> rough;
    const auto min_gap = static_cast<std::size_t>(sample_rate) * 60 / 1000 / frame;
    std::size_t last = 0;
    bool any = false;
    for (std::size_t f = 3; f < env.size(); f++) {
      const float before = std::min({env[f - 1], env[f - 2], env[f - 3]});
      // About -40 dBFS, and twice the level of just before (+6 dB)
      if (env[f] > 0.01f && env[f] > 2.f * before + 0.002f && (!any || f - last >= min_gap)) {
        rough.push_back(static_cast<std::int64_t>((f - 1) * frame));
        last = f;
        any = true;
      }
    }
    return refine_onsets(in, rough, static_cast<std::int64_t>(frame), static_cast<std::int64_t>(frame) * 2);
  }

} // namespace otto::engines::tape::warp
