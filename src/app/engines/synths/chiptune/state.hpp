#pragma once

#include <array>

#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

namespace otto::engines::chiptune {

  /// Waveforms of a classic sound chip
  enum class Wave { pulse12, pulse25, square, triangle, noise, metal };
  inline constexpr int wave_count = 6;
  inline constexpr std::array<const char*, wave_count> wave_names = {"PULSE 12", "PULSE 25", "SQUARE",
                                                                     "TRIANGLE", "NOISE",    "METAL"};

  /// Built-in arpeggios: semitone offsets the voice cycles through while a key is held
  struct ArpShape {
    const char* name;
    int length;
    std::array<int, 4> steps;
  };
  inline constexpr int arp_count = 10;
  inline constexpr std::array<ArpShape, arp_count> arp_shapes = {{
    {"OFF", 1, {0, 0, 0, 0}},
    {"OCT", 2, {0, 12, 0, 0}},
    {"MAJ", 3, {0, 4, 7, 0}},
    {"MIN", 3, {0, 3, 7, 0}},
    {"MAJ7", 4, {0, 4, 7, 11}},
    {"MIN7", 4, {0, 3, 7, 10}},
    {"SUS4", 3, {0, 5, 7, 0}},
    {"POWER", 3, {0, 7, 12, 0}},
    {"DIM", 3, {0, 3, 6, 0}},
    {"2 OCT", 3, {0, 12, 24, 0}},
  }};

  /// Arp speed: chip "frames" (1/60 s) per arp step
  inline constexpr int speed_count = 8;
  inline constexpr std::array<int, speed_count> arp_frames = {1, 2, 3, 4, 5, 6, 8, 12};

  struct State {
    // Main screen, page A (TONE)
    util::StaticallyBounded<int, 0, wave_count - 1> wave = 1;
    util::StaticallyBounded<int, 0, arp_count - 1> arp = 0;
    util::StaticallyBounded<int, 0, speed_count - 1> arp_speed = 1;
    util::StaticallyBounded<float, -1, 1> sweep = 0.f;
    // Main screen, page B (WOBBLE)
    util::StaticallyBounded<float, 0, 1> vibrato = 0.f;
    util::StaticallyBounded<float, 0, 1> vib_rate = 0.5f;
    util::StaticallyBounded<float, 0, 1> vib_delay = 0.3f;
    util::StaticallyBounded<float, 0, 1> pwm = 0.f;
    // Envelope screen: a stepped, 16-level volume envelope
    util::StaticallyBounded<float, 0, 1> attack = 0.f;
    util::StaticallyBounded<float, 0, 1> decay = 0.2f;
    util::StaticallyBounded<float, 0, 1> sustain = 0.6f;
    util::StaticallyBounded<float, 0, 1> release = 0.15f;

    util::StaticallyBounded<int, 0, 1> page = 0;
    bool shift = false;

    DECL_VISIT(wave,
               arp,
               arp_speed,
               sweep,
               vibrato,
               vib_rate,
               vib_delay,
               pwm,
               attack,
               decay,
               sustain,
               release,
               page);
  };

  // Mappings shared by the audio and the screens

  /// Duration of an envelope stage in seconds
  inline float envelope_stage_duration(float d) noexcept
  {
    return 5 * d * d + 0.001f;
  }
  /// Pitch sweep speed in semitones per second, signed
  inline float sweep_semis_per_sec(float s) noexcept
  {
    return (s < 0 ? -1.f : 1.f) * s * s * 120.f;
  }
  /// Vibrato depth in semitones
  inline float vibrato_semis(float v) noexcept
  {
    return v * v * 2.f;
  }
  inline float vibrato_hz(float r) noexcept
  {
    return 2.f + r * 10.f;
  }
  inline float vibrato_delay_sec(float d) noexcept
  {
    return d * d * 1.5f;
  }
  /// Duty-cycle sweep speed in Hz (0 = off)
  inline float pwm_hz(float p) noexcept
  {
    return p <= 0.f ? 0.f : 0.1f + p * p * 8.f;
  }
  inline float arp_step_hz(int speed) noexcept
  {
    return 60.f / static_cast<float>(arp_frames[static_cast<std::size_t>(speed)]);
  }

} // namespace otto::engines::chiptune
