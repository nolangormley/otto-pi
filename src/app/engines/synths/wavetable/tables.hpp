#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>

/// Band-limited wavetable banks for the WAVE engine.
///
/// Four banks of eight single-cycle frames each. The engine morphs between neighbouring frames, so a bank is
/// a path through timbres (BASIC goes sine -> triangle -> saw -> square -> thin pulse).
///
/// Every frame is stored as ten mip levels: level `m` holds only the first `512 >> m` harmonics, so a voice
/// picks the level whose top harmonic stays under Nyquist and never aliases. The tables are built once with
/// an FFT (well under 100 ms on the Pi 2B) and take about 1.3 MB.
namespace otto::engines::wavetable {

  namespace tables {
    constexpr int size = 1024;           ///< samples per cycle
    constexpr int size_bits = 10;        ///< log2(size)
    constexpr int stride = size + 1;     ///< one guard sample so interpolation never wraps
    constexpr int frames = 8;            ///< frames per bank
    constexpr int banks = 4;             ///< banks (page keys A-D)
    constexpr int mips = 10;             ///< mip levels: 512, 256, ... 1 harmonics

    constexpr std::array<std::string_view, banks> bank_names = {"BASIC", "VOCAL", "SYNC", "FOLD"};
  } // namespace tables

  struct Tables {
    /// One frame at one mip level: `tables::stride` samples, the last one a copy of the first
    [[nodiscard]] const float* frame(int bank, int frame, int mip) const noexcept
    {
      return data_.data() + ((bank * tables::frames + frame) * tables::mips + mip) * tables::stride;
    }

    /// Mip level for a phase increment (cycles per sample): the first level whose top harmonic is under Nyquist
    [[nodiscard]] static int mip_for(float inc) noexcept
    {
      // Level m has 512 >> m harmonics; the top one is at 512 / 2^m * inc cycles/sample, which must stay < 0.5
      float top = 512.f * inc;
      int m = 0;
      while (top >= 0.5f && m < tables::mips - 1) {
        top *= 0.5f;
        m++;
      }
      return m;
    }

    Tables();

  private:
    std::array<float, tables::banks * tables::frames * tables::mips * tables::stride> data_ = {};
  };

  /// The shared tables. Built on first call, so call it once outside the audio thread (make_audio does).
  const Tables& get_tables();

  /// The wave position the last played voice is at right now (bank frames, 0..frames-1), with modulation.
  /// Written by the audio thread at control rate, read by the screen to draw a moving marker. -1 when idle.
  std::atomic<float>& live_position() noexcept;

} // namespace otto::engines::wavetable
