#pragma once

#include <array>
#include <atomic>
#include <span>
#include <string>
#include <utility>
#include <string_view>

#include "lib/skia/skia.hpp"

/// BEEPBOOP look: shared palette, 14-segment readouts, the status bar, the encoder legend, and the live scope.
///
/// Everything here is drawn with plain strokes and fills (no blurs or shaders), because the Pi 2B renders
/// on the CPU at 30 fps and the audio thread must not be starved.
namespace otto::ui {

  // ---- Palette ----
  namespace col {
    constexpr auto bg = skia::Color::bytes(0x07, 0x09, 0x0a);
    constexpr auto panel = skia::Color::bytes(0x10, 0x15, 0x13);
    constexpr auto panel_hi = skia::Color::bytes(0x1b, 0x23, 0x1f);
    constexpr auto ghost = skia::Color::bytes(0x0e, 0x13, 0x11);
    constexpr auto grid = skia::Color::bytes(0x16, 0x1d, 0x1a);
    constexpr auto dim = skia::Color::bytes(0x4a, 0x57, 0x51);
    constexpr auto mid = skia::Color::bytes(0x83, 0x90, 0x8a);
    constexpr auto text = skia::Color::bytes(0xe6, 0xef, 0xe9);
    constexpr auto amber = skia::Color::bytes(0xff, 0xb0, 0x3a);
    constexpr auto blue = skia::Color::bytes(0x35, 0xc4, 0xff);
    constexpr auto green = skia::Color::bytes(0x3d, 0xf0, 0x8a);
    constexpr auto yellow = skia::Color::bytes(0xff, 0xd0, 0x3a);
    constexpr auto red = skia::Color::bytes(0xff, 0x4a, 0x5c);
    constexpr auto scope = skia::Color::bytes(0xb9, 0xff, 0xd5);

    /// Encoder colours, left to right
    constexpr std::array<skia::Color, 4> enc = {blue, green, yellow, red};
    /// Dark backgrounds that go with each encoder colour (unlit ladder segments, legend tabs)
    constexpr std::array<skia::Color, 4> enc_dark = {
      skia::Color::bytes(0x0c, 0x2a, 0x38),
      skia::Color::bytes(0x0c, 0x33, 0x20),
      skia::Color::bytes(0x3a, 0x30, 0x0c),
      skia::Color::bytes(0x3a, 0x10, 0x16),
    };
  } // namespace col

  // ---- Layout ----
  constexpr float header_h = 22;
  constexpr float footer_h = 18;
  /// The area between the status bar and the encoder legend
  inline const skia::Rect content = skia::Rect::MakeLTRB(0, header_h, skia::width, skia::height - footer_h);

  // ---- Fonts ----
  skia::Font label_font(float size = 9);
  skia::Font value_font(float size = 13);

  /// Width of a label
  float measure_label(std::string_view text, float size = 9);
  /// Draw a short label (Roboto Black). Returns its box.
  skia::Box label(skia::Canvas& ctx,
                  std::string_view text,
                  skia::Point p,
                  skia::Color color = col::dim,
                  float size = 9,
                  skia::Anchor anchor = anchors::top_left);

  // ---- 14-segment readouts ----
  struct SegStyle {
    float height = 18;
    float width = 0;     ///< 0 = height * 0.5
    float thickness = 0; ///< 0 = height * 0.11
    skia::Color color = col::amber;
    bool ghost = true; ///< draw unlit segments faintly, like a real LCD
  };
  /// Width of `text` in the segment font
  float seg_width(std::string_view text, const SegStyle& s);
  /// Draw `text` in the segment font. Letters, digits, `- + / .` and `:`. Returns the drawn width.
  float seg_text(skia::Canvas& ctx,
                 std::string_view text,
                 skia::Point p,
                 const SegStyle& s,
                 skia::Anchor anchor = anchors::top_left);

  // ---- Building blocks ----
  void panel(skia::Canvas& ctx, skia::Rect r, skia::Color c = col::panel, float radius = 4);
  /// Vertical LED ladder, `value` 0..1
  void ladder(skia::Canvas& ctx, skia::Rect r, float value, int enc, int segments = 16);
  /// Horizontal bar, `value` 0..1, optionally bipolar (fills from the middle)
  void hbar(skia::Canvas& ctx, skia::Rect r, float value, int enc, bool bipolar = false);
  /// Stroke a path with a soft glow: a wide faint stroke under a thin bright one
  void glow(skia::Canvas& ctx, const skia::Path& p, skia::Color c, float width = 2, float glow_width = 7);
  /// Envelope curve in `r`. a, d, s, r are 0..1. `stage` is the playing position (0..1 attack, 1..2 decay,
  /// 3..4 release, see the FM engine), or -1 for none. With `full` the knees get encoder-coloured handles
  /// and the area under the curve is shaded; otherwise it is a thin outline (for the other operators).
  void adsr(skia::Canvas& ctx,
            skia::Rect rect,
            float a,
            float d,
            float s,
            float r,
            skia::Color c,
            bool full,
            float stage = -1);
  /// Dotted background grid
  void grid(skia::Canvas& ctx, skia::Rect r, float step_x, float step_y);

  /// One encoder's readout: segment number + unit, a bar, and a name. Four of these fit across the screen.
  struct Readout {
    std::string_view value;
    std::string_view unit = {};
    float bar = 0;          ///< 0..1
    std::string_view name = {};
    bool bipolar = false;
    bool text = false;      ///< show `value` as plain text (names), not in the segment font
  };
  /// Draw four readouts in a row with their tops at `y` (about 40 px tall)
  void readouts(skia::Canvas& ctx, float y, const std::array<Readout, 4>& r);
  /// Format seconds as a short readout: "450" + "MS" or "1.2" + "S"
  std::pair<std::string, std::string_view> fmt_time(float seconds);

  // ---- Screen chrome ----
  struct Header {
    std::string_view title;       ///< segment font, amber
    std::string_view sub = {};    ///< small text after the title
    int page = -1;                ///< highlighted page tab, -1 for none
    std::string_view pages = {};  ///< page tab letters, e.g. "ABCD"
  };
  /// Status bar: title, page tabs, tape transport + time
  void header(skia::Canvas& ctx, const Header& h);
  /// Encoder legend along the bottom. The encoder the keys are turning is filled in.
  void footer(skia::Canvas& ctx, std::array<std::string_view, 4> labels);
  /// Fill the background
  void background(skia::Canvas& ctx);

  /// Shared status the header shows, written by the engines that own it
  struct Status {
    /// 0 stopped, 1 playing, 2 recording
    std::atomic<int> tape_transport = 0;
    std::atomic<float> tape_seconds = 0;
    /// Battery pack voltage in millivolts, 0 when unknown (no battery sense)
    std::atomic<int> battery_mv = 0;
  };
  Status& status() noexcept;

  /// Charge estimate of BEEPBOOP's 2S Li-ion pack from its voltage at rest, 0..100
  int battery_percent(int pack_mv) noexcept;
  /// Colour for a charge level: green, amber under 30 %, red under 10 %
  skia::Color battery_color(int percent) noexcept;

  /// Encoder that PLUS / MINUS turn when the keys stand in for encoders, -1 when they don't
  int key_focus() noexcept;

  // ---- Live output scope ----
  /// Lock-free tap of the master output. The audio thread pushes, the graphics thread reads.
  struct Scope {
    static constexpr int size = 2048;
    /// Called by the audio thread with each output buffer (mono). Keeps every 4th sample (about 25 ms on screen).
    static void push(std::span<const float> samples) noexcept;
    /// Draw the latest output in `r`, triggered on a rising zero crossing so it stands still
    static void draw(skia::Canvas& ctx, skia::Rect r, skia::Color c = col::scope, float gain = 1.f);
  };

} // namespace otto::ui
