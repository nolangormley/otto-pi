#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>

/// The PLUCK engine's DSP, kept free of OTTO headers so it can be tested and benchmarked on its own.
///
/// A string is a Karplus-Strong loop: a delay line one period long, filled with a short burst when the
/// string is plucked, fed back through a gentle low-pass. Each output sample costs one interpolated read,
/// one two-tap filter and one write, so six voices are a few percent of a Pi 2B core.
namespace otto::engines::pluck::dsp {

  /// Cheap white noise in [-1, 1) (xorshift32)
  struct Noise {
    std::uint32_t s = 0x9E3779B9u;
    float operator()() noexcept
    {
      s ^= s << 13;
      s ^= s >> 17;
      s ^= s << 5;
      return static_cast<float>(s >> 8) * (2.f / 16777216.f) - 1.f;
    }
  };

  /// Magnitude of the loop filter `(1 - s) + s z^-1` at `w` radians per sample
  inline float loop_filter_gain(float s, float w) noexcept
  {
    return std::sqrt((1 - s) * (1 - s) + s * s + 2 * s * (1 - s) * std::cos(w));
  }

  /// Gain per pass through the loop so the fundamental falls 60 dB in `t60` seconds. Makes up for what the
  /// loop filter takes off the fundamental, so high notes ring about as long as low ones.
  inline float loop_gain(float freq, float t60, float s, float sample_rate) noexcept
  {
    const float g = std::pow(0.001f, 1.f / (freq * std::max(t60, 0.005f)));
    const float w = 2 * std::numbers::pi_v<float> * freq / sample_rate;
    return std::min(g / std::max(loop_filter_gain(s, w), 0.05f), 0.99995f);
  }

  struct String {
    /// Long enough for 12 Hz at 48 kHz (A0 is 27.5 Hz)
    static constexpr int size = 4096;
    static constexpr int mask = size - 1;

    /// Pluck the string. `period` is in samples; `position` 0..1 is where along the string it is plucked
    /// (0.5 = the middle: hollow, no even harmonics; near 0 = by the bridge: thin and bright); `hardness` 0..1
    /// goes from a soft rounded finger to a sharp pick. What is still ringing is damped to `carry` and the
    /// new pluck is added on top, like re-plucking a real string. `scratch` must hold `size` floats.
    void pluck(float period, float position, float hardness, Noise& noise, float carry, std::span<float> scratch) noexcept
    {
      const int n = std::clamp(static_cast<int>(period + 0.5f), 2, size - 1);
      const int p = std::clamp(static_cast<int>(position * static_cast<float>(n) + 0.5f), 1, n - 1);
      float* e = scratch.data();

      // Noise with the pick position's comb (the harmonics with a node at the pick are missing)
      for (int k = 0; k < n; k++) e[k] = noise();
      for (int k = n - 1; k >= p; k--) e[k] -= e[k - p];
      // Blend towards the shape a plucked string really starts in: a triangle with its peak at the pick
      const float h = std::clamp(hardness, 0.f, 1.f);
      const float noise_mix = 0.15f + 0.6f * h;
      for (int k = 0; k < n; k++) {
        const float tri = k < p ? static_cast<float>(k) / static_cast<float>(p)
                                : static_cast<float>(n - k) / static_cast<float>(n - p);
        e[k] = noise_mix * 0.5f * e[k] + (1 - noise_mix) * tri;
      }
      // Soft plucks lose their top end. Run the one-pole both ways so it adds no delay.
      const float c = 0.08f + 0.92f * h * h;
      if (c < 0.999f) {
        float y = e[0];
        for (int k = 0; k < n; k++) e[k] = y += c * (e[k] - y);
        y = e[n - 1];
        for (int k = n - 1; k >= 0; k--) e[k] = y += c * (e[k] - y);
      }
      // No DC, peak 1
      float mean = 0;
      for (int k = 0; k < n; k++) mean += e[k];
      mean /= static_cast<float>(n);
      float peak = 0;
      for (int k = 0; k < n; k++) peak = std::max(peak, std::abs(e[k] -= mean));
      const float scale = peak > 1e-6f ? 1.f / peak : 0.f;

      // The next n samples to be read are the n just behind the write head
      for (int i = 0; i < size; i++) buf_[static_cast<std::size_t>(i)] *= carry;
      for (int k = 0; k < n; k++) {
        auto& b = buf_[static_cast<std::size_t>((w_ - n + k + size) & mask)];
        b += e[k] * scale;
      }
      delay_ = static_cast<float>(n);
      delay_step_ = 0;
      level_ = 1;
    }

    /// Loop delay in samples for a frequency: the loop filter delays by `s` samples on its own
    static float delay_for(float freq, float sample_rate, float s) noexcept
    {
      return std::clamp(sample_rate / freq - s, 2.f, static_cast<float>(size - 2));
    }

    /// Set the loop. The delay glides to `delay` over `ramp` samples (0 = jump), so vibrato and
    /// portamento don't step.
    void set(float delay, int ramp, float gain, float s, float buzz) noexcept
    {
      if (ramp <= 0) {
        delay_ = delay;
        delay_step_ = 0;
      } else {
        delay_step_ = (delay - delay_) / static_cast<float>(ramp);
      }
      gain_ = gain;
      s_ = s;
      buzz_ = buzz;
    }

    float operator()() noexcept
    {
      delay_ += delay_step_;
      // Buzz: the string wraps onto a curved bridge (sitar jawari), so it is shorter when it swings one way
      const float d = buzz_ > 0 ? std::max(2.f, delay_ - buzz_ * std::max(last_, 0.f)) : delay_;
      const float rp = static_cast<float>(w_ + size) - d;
      const int i = static_cast<int>(rp);
      const float fr = rp - static_cast<float>(i);
      const float a = buf_[static_cast<std::size_t>(i & mask)];
      const float b = buf_[static_cast<std::size_t>((i + 1) & mask)];
      const float y = a + fr * (b - a);
      buf_[static_cast<std::size_t>(w_)] = ((1 - s_) * y + s_ * prev_) * gain_;
      prev_ = y;
      w_ = (w_ + 1) & mask;
      last_ = y;
      // Peak follower for silence detection (-1 dB per ~1000 samples)
      level_ = std::max(std::abs(y), level_ * 0.9999f);
      return y;
    }

    /// Roughly how loud the string is ringing, 0..1
    [[nodiscard]] float level() const noexcept
    {
      return level_;
    }

    void clear() noexcept
    {
      buf_.fill(0);
      prev_ = last_ = level_ = 0;
    }

  private:
    std::array<float, size> buf_ = {};
    int w_ = 0;
    float delay_ = 100;
    float delay_step_ = 0;
    float gain_ = 0.99f;
    float s_ = 0.5f;
    float buzz_ = 0;
    float prev_ = 0;
    float last_ = 0;
    float level_ = 0;
  };

  /// Decaying sine (two-pole resonator), for the kalimba's tine. Two multiplies per sample.
  struct Tine {
    void set(float freq, float t60, float sample_rate) noexcept
    {
      const float w = 2 * std::numbers::pi_v<float> * std::min(freq, sample_rate * 0.45f) / sample_rate;
      const float r = std::pow(0.001f, 1.f / (std::max(t60, 0.005f) * sample_rate));
      c_ = 2 * r * std::cos(w);
      r2_ = r * r;
      sinw_ = std::sin(w);
    }
    /// Strike it: adds to what is already ringing
    void strike(float amp) noexcept
    {
      y1_ += amp * sinw_;
    }
    float operator()() noexcept
    {
      const float y = c_ * y1_ - r2_ * y2_;
      y2_ = y1_;
      y1_ = y;
      return y;
    }
    /// Amplitude of the ringing sine
    [[nodiscard]] float level() const noexcept
    {
      const float e = y1_ * y1_ + y2_ * y2_ - c_ * y1_ * y2_;
      return sinw_ > 0 ? std::sqrt(std::max(e, 0.f)) / sinw_ : 0.f;
    }
    void clear() noexcept
    {
      y1_ = y2_ = 0;
    }

  private:
    float c_ = 0, r2_ = 0, sinw_ = 0, y1_ = 0, y2_ = 0;
  };

  /// RBJ band-pass (0 dB peak), for the body resonances
  struct BandPass {
    void set(float freq, float q, float sample_rate) noexcept
    {
      const float w = 2 * std::numbers::pi_v<float> * freq / sample_rate;
      const float alpha = std::sin(w) / (2 * q);
      const float a0 = 1 + alpha;
      b0_ = alpha / a0;
      a1_ = -2 * std::cos(w) / a0;
      a2_ = (1 - alpha) / a0;
    }
    float operator()(float x) noexcept
    {
      // Direct form II transposed, b1 = 0, b2 = -b0
      const float y = b0_ * x + z1_;
      z1_ = -a1_ * y + z2_;
      z2_ = -b0_ * x - a2_ * y;
      return y;
    }

  private:
    float b0_ = 0, a1_ = 0, a2_ = 0, z1_ = 0, z2_ = 0;
  };

} // namespace otto::engines::pluck::dsp
