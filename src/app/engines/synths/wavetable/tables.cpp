#include "tables.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <functional>
#include <memory>
#include <numbers>
#include <vector>

namespace otto::engines::wavetable {

  namespace {
    using cplx = std::complex<double>;
    using Spectrum = std::vector<cplx>; // FFT bins, size tables::size
    constexpr double pi = std::numbers::pi;
    constexpr int N = tables::size;
    constexpr int max_harmonic = N / 2 - 1; // 511: level 0 keeps harmonics 1..511

    /// In-place iterative radix-2 FFT. `inverse` uses e^{+i}, unnormalised.
    void fft(std::vector<cplx>& a, bool inverse)
    {
      const int n = static_cast<int>(a.size());
      for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[static_cast<std::size_t>(i)], a[static_cast<std::size_t>(j)]);
      }
      for (int len = 2; len <= n; len <<= 1) {
        const double ang = 2 * pi / len * (inverse ? 1 : -1);
        const cplx wl(std::cos(ang), std::sin(ang));
        for (int i = 0; i < n; i += len) {
          cplx w(1);
          for (int j = 0; j < len / 2; j++) {
            auto& u = a[static_cast<std::size_t>(i + j)];
            auto& v = a[static_cast<std::size_t>(i + j + len / 2)];
            const cplx t = v * w;
            v = u - t;
            u = u + t;
            w *= wl;
          }
        }
      }
    }

    /// Spectrum of sin-phase harmonics: x(t) = sum amp(k) * sin(2 pi k t)
    Spectrum from_harmonics(const std::function<double(int)>& amp)
    {
      Spectrum s(N);
      for (int k = 1; k <= max_harmonic; k++) {
        // x = (1/N) sum X e^{+i}; X[k] = -i N/2 a and its mirror give a * sin
        s[static_cast<std::size_t>(k)] = cplx(0, -0.5 * N * amp(k));
        s[static_cast<std::size_t>(N - k)] = std::conj(s[static_cast<std::size_t>(k)]);
      }
      return s;
    }

    /// Spectrum of one cycle of `f(phase)`, phase in [0, 1). The FFT then band-limits it.
    Spectrum from_function(const std::function<double(double)>& f)
    {
      // Supersample 4x and average down, so hard edges in `f` land between samples smoothly
      Spectrum s(N);
      for (int i = 0; i < N; i++) {
        double acc = 0;
        for (int j = 0; j < 4; j++) acc += f((i + (j + 0.5) / 4.0) / N);
        s[static_cast<std::size_t>(i)] = acc / 4.0;
      }
      fft(s, false);
      s[0] = 0; // no DC
      s[N / 2] = 0;
      return s;
    }

    double odd(int k)
    {
      return k % 2 == 1 ? 1.0 : 0.0;
    }

    // ---- Banks ----

    std::vector<Spectrum> basic()
    {
      auto pulse = [](double w) { return from_function([w](double p) { return p < w ? 1.0 : -1.0; }); };
      return {
        from_harmonics([](int k) { return k == 1 ? 1.0 : 0.0; }), // sine
        from_harmonics([](int k) { return odd(k) * ((k / 2) % 2 == 0 ? 1.0 : -1.0) / (k * k); }), // triangle
        from_harmonics([](int k) { return 1.0 / k / (1 + std::pow(k / 6.0, 2)); }), // warm saw
        from_harmonics([](int k) { return 1.0 / k; }),                              // saw
        from_harmonics([](int k) { return odd(k) / k; }),                           // square
        pulse(0.30),
        pulse(0.15),
        pulse(0.06),
      };
    }

    /// Vowels: a buzzy 1/k source through three formant peaks, as heard at about 110 Hz
    std::vector<Spectrum> vocal()
    {
      struct Vowel {
        double f1, f2, f3;
      };
      // OO, OH, AW, AH, UH, ER, EH, EE (classic Peterson & Barney averages)
      static constexpr std::array<Vowel, 8> vowels = {{{300, 870, 2240},
                                                       {450, 800, 2830},
                                                       {570, 840, 2410},
                                                       {730, 1090, 2440},
                                                       {520, 1190, 2390},
                                                       {490, 1350, 1690},
                                                       {530, 1840, 2480},
                                                       {270, 2290, 3010}}};
      std::vector<Spectrum> out;
      for (const auto& v : vowels) {
        out.push_back(from_harmonics([v](int k) {
          const double f = 110.0 * k;
          auto peak = [f](double c, double bw, double g) { return g / (1 + std::pow((f - c) / bw, 2)); };
          const double env = 0.03 + peak(v.f1, 90, 1.0) + peak(v.f2, 120, 0.7) + peak(v.f3, 180, 0.35);
          return env / std::sqrt(k);
        }));
      }
      return out;
    }

    /// Hard sync: a saw restarted every cycle of the master, at a rising ratio
    std::vector<Spectrum> sync()
    {
      std::vector<Spectrum> out;
      for (double r : {1.0, 1.5, 2.1, 2.8, 3.5, 4.3, 5.2, 6.3}) {
        out.push_back(from_function([r](double p) {
          const double s = p * r;
          return 2 * (s - std::floor(s)) - 1;
        }));
      }
      return out;
    }

    /// Wavefolding: sine driven harder into a fold, with a growing offset for even harmonics
    std::vector<Spectrum> fold()
    {
      std::vector<Spectrum> out;
      for (int i = 0; i < tables::frames; i++) {
        const double g = 1.0 + i * 1.0;
        const double bias = 0.07 * i;
        out.push_back(from_function([g, bias](double p) { return std::sin(pi / 2 * (g * std::sin(2 * pi * p) + bias)); }));
      }
      return out;
    }
  } // namespace

  Tables::Tables()
  {
    const std::array<std::vector<Spectrum>, tables::banks> spectra = {basic(), vocal(), sync(), fold()};
    std::vector<cplx> buf(N);
    for (int b = 0; b < tables::banks; b++) {
      for (int f = 0; f < tables::frames; f++) {
        const auto& spec = spectra[static_cast<std::size_t>(b)][static_cast<std::size_t>(f)];
        float scale = 1;
        for (int m = 0; m < tables::mips; m++) {
          const int top = (N / 2) >> m; // harmonics below this survive
          for (int k = 0; k < N; k++) {
            const int h = k <= N / 2 ? k : N - k;
            buf[static_cast<std::size_t>(k)] = (h > 0 && h < top) ? spec[static_cast<std::size_t>(k)] : cplx(0);
          }
          fft(buf, true);
          auto* dst = const_cast<float*>(frame(b, f, m));
          for (int i = 0; i < N; i++) dst[i] = static_cast<float>(buf[static_cast<std::size_t>(i)].real() / N);
          if (m == 0) {
            // Same loudness across frames (RMS 0.5), but never past full scale
            double sq = 0;
            float peak = 0;
            for (int i = 0; i < N; i++) {
              sq += dst[i] * dst[i];
              peak = std::max(peak, std::abs(dst[i]));
            }
            const double rms = std::sqrt(sq / N);
            scale = rms > 0 ? static_cast<float>(std::min(0.5 / rms, 0.95 / peak)) : 1.f;
          }
          for (int i = 0; i < N; i++) dst[i] *= scale;
          dst[N] = dst[0];
        }
      }
    }
  }

  const Tables& get_tables()
  {
    // Heap: 1.3 MB is too big for a function-local static on some stacks/sections
    static const std::unique_ptr<Tables> t = std::make_unique<Tables>();
    return *t;
  }

  std::atomic<float>& live_position() noexcept
  {
    static std::atomic<float> p = -1.f;
    return p;
  }

} // namespace otto::engines::wavetable
