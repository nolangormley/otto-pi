#pragma once

#include <cmath>
#include <numbers>

#include "lib/graphics/ui.hpp"
#include "lib/skia/skia.hpp"

#include "state.hpp"

/// BEEPBOOP drawing helpers shared by the OTTO.FM screens
namespace otto::engines::ottofm::draw {

  /// Operator identity colours, operator 0 (bottom) to 3 (top). Same order as the page keys' LEDs.
  inline constexpr std::array<skia::Color, 4> op_colors = {ui::col::red, ui::col::yellow, ui::col::green,
                                                           ui::col::blue};

  /// Page tab (A..D) for an operator: page A is the top operator
  inline int page_of(int op) noexcept
  {
    return 3 - op;
  }

  /// The algorithm as a column of operators: squares are modulators, circles are carriers.
  /// Activity (0..1 per operator) fills them in as notes play.
  inline void algorithm(skia::Canvas& ctx,
                        skia::Rect r,
                        int algorithm_idx,
                        int cur_op,
                        const std::array<float, 4>& activity)
  {
    const auto& alg = algorithms[static_cast<std::size_t>(algorithm_idx)];
    const float size = 22;
    const float cx = r.centerX();
    const float space = (r.height() - size) / 3.f;
    auto op_y = [&](float i) { return r.y() + (3.f - i) * space + size / 2; };
    const float side_l = cx - size / 2 - 12;
    const float side_r = cx + size / 2 + 12;

    // Connections
    skia::Path lines;
    for (auto&& line : alg.operator_lines) {
      float y1 = op_y(line.start);
      float y2 = op_y(line.end);
      if (line.side == Drawside::left) {
        lines.moveTo(cx - size / 2, y1);
        lines.lineTo(side_l, y1);
        lines.lineTo(side_l, y2);
        lines.lineTo(cx - size / 2, y2);
      } else if (line.side == Drawside::right) {
        lines.moveTo(cx + size / 2, y1);
        lines.lineTo(side_r, y1);
        lines.lineTo(side_r, y2);
        lines.lineTo(cx + size / 2, y2);
      } else {
        lines.moveTo(cx, y1 + size / 2);
        lines.lineTo(cx, y2 - size / 2);
      }
    }
    auto line_paint = paints::stroke(ui::col::dim, 2);
    line_paint.setStrokeCap(SkPaint::kButt_Cap);
    ctx.drawPath(lines, line_paint);

    // Output bus: every carrier feeds the arrow at the bottom right
    const float bus_x = r.right() - 4;
    // only draw the vertical part where there are carriers above
    skia::Path out;
    float top = r.bottom();
    for (int i = 0; i < 4; i++) {
      if (!alg.modulator_flags[static_cast<std::size_t>(i)]) top = std::min(top, op_y(static_cast<float>(i)));
    }
    out.moveTo(bus_x, top);
    out.lineTo(bus_x, r.bottom() - 4);
    skia::Path horizontal;
    for (int i = 0; i < 4; i++) {
      if (alg.modulator_flags[static_cast<std::size_t>(i)]) continue;
      horizontal.moveTo(cx + size / 2 + 2, op_y(static_cast<float>(i)));
      horizontal.lineTo(bus_x, op_y(static_cast<float>(i)));
    }
    auto bus_paint = paints::stroke(ui::col::text.fade(0.4f), 1.5f);
    bus_paint.setStrokeCap(SkPaint::kButt_Cap);
    ctx.drawPath(horizontal, bus_paint);
    ctx.drawPath(out, bus_paint);
    skia::Path arrow;
    arrow.moveTo(bus_x - 4, r.bottom() - 7);
    arrow.lineTo(bus_x, r.bottom());
    arrow.lineTo(bus_x + 4, r.bottom() - 7);
    arrow.close();
    ctx.drawPath(arrow, paints::fill(ui::col::text.fade(0.4f)));

    // Operators
    for (int i = 0; i < 4; i++) {
      const bool sel = i == cur_op;
      const auto c = op_colors[static_cast<std::size_t>(i)];
      const float y = op_y(static_cast<float>(i));
      const auto box = skia::Rect::MakeXYWH(cx - size / 2, y - size / 2, size, size);
      const float act = std::clamp(activity[static_cast<std::size_t>(i)], 0.f, 1.f);
      const bool carrier = !alg.modulator_flags[static_cast<std::size_t>(i)];
      const float radius = carrier ? size / 2 : 4;
      if (sel) {
        // Selection ring
        ctx.drawRoundRect(box.makeOutset(3, 3), radius + 3, radius + 3, paints::stroke(ui::col::amber, 1.5f));
      }
      ui::panel(ctx, box, ui::col::bg, radius);
      // Activity fill grows from the centre
      if (act > 0.02f) {
        auto inner = box.makeInset(size / 2 * (1 - act), size / 2 * (1 - act));
        ui::panel(ctx, inner, c.fade(0.35f), radius * act);
      }
      ctx.drawRoundRect(box.makeInset(1, 1), radius - 1, radius - 1, paints::stroke(sel ? c : c.mix(ui::col::bg, 0.45f), 2));
      char n[2] = {static_cast<char>('A' + page_of(i)), 0};
      ui::label(ctx, n, {box.centerX(), box.centerY() + 0.5f}, sel ? ui::col::text : c, 10, anchors::center);
    }
  }

  /// A small picture of an operator's wave shape. 0.5 is a sine; lower adds even harmonics, higher odd ones.
  inline void wave(skia::Canvas& ctx, skia::Rect r, float shape, skia::Color c, float width = 1.6f)
  {
    skia::Path p;
    const int n = static_cast<int>(r.width());
    const float even = std::clamp((0.5f - shape) * 2, 0.f, 1.f);
    const float odd = std::clamp((shape - 0.5f) * 2, 0.f, 1.f);
    float peak = 1 + 0.5f * even + 0.53f * odd;
    for (int k = 0; k <= n; k++) {
      float t = static_cast<float>(k) / static_cast<float>(n) * 2 * std::numbers::pi_v<float>;
      float v = std::sin(t) + even * (std::sin(2 * t) / 2 + std::sin(3 * t) / 3) +
                odd * (std::sin(3 * t) / 3 + std::sin(5 * t) / 5);
      float x = r.x() + static_cast<float>(k);
      float y = r.centerY() - v / peak * r.height() / 2;
      if (k == 0) {
        p.moveTo(x, y);
      } else {
        p.lineTo(x, y);
      }
    }
    ctx.drawPath(p, paints::stroke(c, width));
  }

} // namespace otto::engines::ottofm::draw
