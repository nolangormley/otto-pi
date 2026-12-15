#pragma once

#include <cmath>

namespace otto::dsp {

  /// Leaves the signal alone below 0.75 and bends anything louder smoothly towards 1, so a synth's summed voices
  /// saturate instead of hard-clipping at the DAC. tanh only runs on the loud samples.
  inline float soft_limit(float x) noexcept
  {
    const float ax = std::abs(x);
    if (ax <= 0.75f) return x;
    return std::copysign(0.75f + 0.25f * std::tanh((ax - 0.75f) * 4.f), x);
  }

} // namespace otto::dsp
