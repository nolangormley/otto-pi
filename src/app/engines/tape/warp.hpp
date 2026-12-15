#pragma once

/// Time warping for takes: change the tempo without changing the pitch, and quantize note starts to a grid.
///
/// Pure functions with no OTTO dependencies, run on the takes worker thread (never in audio).

#include <cstdint>
#include <span>
#include <vector>

namespace otto::engines::tape::warp {

  /// Stretch `in` to exactly `out.size()` samples without changing its pitch (WSOLA: windowed overlap-add,
  /// with each window shifted a little to line up with the previous one so there is no phasing).
  ///
  /// The first samples of `out` are copied straight from `in`, so a note's attack is kept intact.
  /// `in` may be read up to `window` samples past `in_len` when `in.size()` allows it, which smooths the end.
  void stretch(std::span<const float> in, std::size_t in_len, std::span<float> out);

  /// One fixed point of the warp: source frame `from` is played at output frame `to`
  struct Anchor {
    double from;
    double to;
  };

  struct Params {
    /// Tempo the take was played at, and the tempo to play it at
    float source_bpm = 120;
    float target_bpm = 120;
    /// Grid in beats (0.25 = 1/16 notes in 4/4). 0 = no quantize.
    float grid_beats = 0;
    /// 0..1, how far each note moves towards the grid
    float strength = 1;
    /// Where the grid is, in source frames: a grid line falls on frame `grid_phase` (may be negative)
    double grid_phase = 0;
    int sample_rate = 48000;
  };

  /// Where each note start (source frame) should end up, plus the start and end of the take.
  /// Notes that would land on top of each other, or out of order, are merged.
  std::vector<Anchor> anchors(std::span<const std::int64_t> onsets, std::int64_t length, const Params& p);

  /// Render `in` through the anchors. Each stretch between two anchors is time-stretched to fit.
  /// Stretches squeezed to (almost) nothing are dropped, with a short fade so nothing clicks.
  /// `out_len` cuts or pads the result to that length (0 = end at the last anchor).
  std::vector<float> render(std::span<const float> in, std::span<const Anchor> anchors, std::size_t out_len = 0);

  /// Refine rough note starts to the actual attack in the audio: the point from `before` frames before
  /// to `after` frames after each rough start where the level rises fastest.
  std::vector<std::int64_t> refine_onsets(std::span<const float> in,
                                          std::span<const std::int64_t> rough,
                                          std::int64_t before,
                                          std::int64_t after);

  /// Find note starts from the audio alone (for takes recorded without note data, or WAV files dropped in).
  std::vector<std::int64_t> detect_onsets(std::span<const float> in, int sample_rate);

} // namespace otto::engines::tape::warp
