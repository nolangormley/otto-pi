#include "ui.hpp"

#include <cmath>

#include <fmt/format.h>

#include "app/layers/key_encoder_layer.hpp"

namespace otto::ui {

  // ---- Fonts ----
  skia::Font label_font(float size)
  {
    auto f = fonts::black(size);
    f.setEdging(SkFont::Edging::kAntiAlias);
    return f;
  }
  skia::Font value_font(float size)
  {
    auto f = fonts::black(size);
    f.setEdging(SkFont::Edging::kAntiAlias);
    return f;
  }

  float measure_label(std::string_view text, float size)
  {
    return skia::measureText(label_font(size), text).width();
  }

  skia::Box label(skia::Canvas& ctx, std::string_view text, skia::Point p, skia::Color color, float size,
                  skia::Anchor anchor)
  {
    return skia::place_text(ctx, text, label_font(size), color, p, anchor);
  }

  // ---- 14-segment font ----
  namespace {
    // Segment bits
    enum : std::uint16_t {
      A = 1 << 0,   // top
      B = 1 << 1,   // upper right
      C = 1 << 2,   // lower right
      D = 1 << 3,   // bottom
      E = 1 << 4,   // lower left
      F = 1 << 5,   // upper left
      G1 = 1 << 6,  // middle left half
      G2 = 1 << 7,  // middle right half
      H = 1 << 8,   // diagonal upper left
      I = 1 << 9,   // centre upper
      J = 1 << 10,  // diagonal upper right
      K = 1 << 11,  // diagonal lower left
      L = 1 << 12,  // centre lower
      M = 1 << 13,  // diagonal lower right
      ALL = (1 << 14) - 1,
    };

    std::uint16_t glyph(char c) noexcept
    {
      switch (c) {
        case 'A': return A | B | C | E | F | G1 | G2;
        case 'B': return A | B | C | D | I | L | G2;
        case 'C': return A | D | E | F;
        case 'D': return A | B | C | D | I | L;
        case 'E': return A | D | E | F | G1 | G2;
        case 'F': return A | E | F | G1;
        case 'G': return A | C | D | E | F | G2;
        case 'H': return B | C | E | F | G1 | G2;
        case 'I': return A | D | I | L;
        case 'J': return B | C | D | E;
        case 'K': return E | F | G1 | J | M;
        case 'L': return D | E | F;
        case 'M': return B | C | E | F | H | J;
        case 'N': return B | C | E | F | H | M;
        case 'O': return A | B | C | D | E | F;
        case 'P': return A | B | E | F | G1 | G2;
        case 'Q': return A | B | C | D | E | F | M;
        case 'R': return A | B | E | F | G1 | G2 | M;
        case 'S': return A | C | D | F | G1 | G2;
        case 'T': return A | I | L;
        case 'U': return B | C | D | E | F;
        case 'V': return E | F | K | J;
        case 'W': return B | C | E | F | K | M;
        case 'X': return H | J | K | M;
        case 'Y': return H | J | L;
        case 'Z': return A | D | J | K;
        case '0': return A | B | C | D | E | F;
        case '1': return B | C;
        case '2': return A | B | D | E | G1 | G2;
        case '3': return A | B | C | D | G2;
        case '4': return B | C | F | G1 | G2;
        case '5': return A | C | D | F | G1 | G2;
        case '6': return A | C | D | E | F | G1 | G2;
        case '7': return A | B | C;
        case '8': return A | B | C | D | E | F | G1 | G2;
        case '9': return A | B | C | D | F | G1 | G2;
        case '-': return G1 | G2;
        case '+': return G1 | G2 | I | L;
        case '/': return J | K;
        case '_': return D;
        default: return 0;
      }
    }

    bool is_narrow(char c) noexcept
    {
      return c == '.' || c == ':';
    }

    struct Metrics {
      float h, w, t, pitch, narrow;
    };
    Metrics metrics(const SegStyle& s)
    {
      float w = s.width > 0 ? s.width : s.height * 0.5f;
      float t = s.thickness > 0 ? s.thickness : std::max(1.2f, s.height * 0.11f);
      return {s.height, w, t, std::max(2.f, w * 0.38f), t * 1.25f};
    }

    // Add the segments in `mask` for a glyph whose top-left corner is (x, y)
    void add_segments(skia::Path& p, std::uint16_t mask, float x, float y, const Metrics& m)
    {
      const float w = m.w;
      const float h = m.h;
      const float g = m.t * 0.75f; // gap between segment ends
      auto seg = [&](std::uint16_t bit, float x1, float y1, float x2, float y2) {
        if ((mask & bit) == 0) return;
        float dx = x2 - x1;
        float dy = y2 - y1;
        float len = std::sqrt(dx * dx + dy * dy);
        float nx = dx / len * g;
        float ny = dy / len * g;
        p.moveTo(x + x1 + nx, y + y1 + ny);
        p.lineTo(x + x2 - nx, y + y2 - ny);
      };
      const float mh = h / 2;
      seg(A, 0, 0, w, 0);
      seg(B, w, 0, w, mh);
      seg(C, w, mh, w, h);
      seg(D, 0, h, w, h);
      seg(E, 0, mh, 0, h);
      seg(F, 0, 0, 0, mh);
      seg(G1, 0, mh, w / 2, mh);
      seg(G2, w / 2, mh, w, mh);
      seg(H, 0, 0, w / 2, mh);
      seg(I, w / 2, 0, w / 2, mh);
      seg(J, w, 0, w / 2, mh);
      seg(K, 0, h, w / 2, mh);
      seg(L, w / 2, mh, w / 2, h);
      seg(M, w, h, w / 2, mh);
    }
  } // namespace

  float seg_width(std::string_view text, const SegStyle& s)
  {
    auto m = metrics(s);
    float x = 0;
    bool first = true;
    for (char c : text) {
      if (is_narrow(c)) {
        x += (first ? 0 : m.pitch * 0.6f) + m.narrow;
        first = false;
        continue;
      }
      if (!first) x += m.pitch;
      x += m.w;
      first = false;
    }
    return x;
  }

  float seg_text(skia::Canvas& ctx, std::string_view text, skia::Point p, const SegStyle& s, skia::Anchor anchor)
  {
    auto m = metrics(s);
    const float total = seg_width(text, s);
    skia::Box box({0, 0}, {total, m.h});
    box.move_to(p, anchor);
    float x = box.x();
    const float y = box.y();

    skia::Path lit;
    skia::Path unlit;
    skia::Path dots;
    bool first = true;
    for (char raw : text) {
      char c = static_cast<char>(std::toupper(static_cast<unsigned char>(raw)));
      if (is_narrow(c)) {
        if (!first) x += m.pitch * 0.6f;
        first = false;
        const float r = m.narrow / 2;
        const float cx = x + r;
        if (c == '.') {
          dots.addRect(skia::Rect::MakeLTRB(cx - r, y + m.h - 2 * r, cx + r, y + m.h));
        } else {
          dots.addRect(skia::Rect::MakeLTRB(cx - r, y + m.h * 0.3f - r, cx + r, y + m.h * 0.3f + r));
          dots.addRect(skia::Rect::MakeLTRB(cx - r, y + m.h * 0.7f - r, cx + r, y + m.h * 0.7f + r));
        }
        x += m.narrow;
        continue;
      }
      if (!first) x += m.pitch;
      first = false;
      auto mask = glyph(c);
      add_segments(lit, mask, x, y, m);
      if (s.ghost && c != ' ') add_segments(unlit, static_cast<std::uint16_t>(ALL & ~mask), x, y, m);
      x += m.w;
    }
    auto paint = paints::stroke(s.color, m.t);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    if (s.ghost) {
      auto gp = paint;
      gp.setColor(col::ghost);
      ctx.drawPath(unlit, gp);
    }
    ctx.drawPath(lit, paint);
    if (!dots.isEmpty()) {
      skia::Paint dp;
      dp.setAntiAlias(true);
      dp.setColor(s.color);
      ctx.drawPath(dots, dp);
    }
    return total;
  }

  // ---- Building blocks ----
  void panel(skia::Canvas& ctx, skia::Rect r, skia::Color c, float radius)
  {
    skia::Paint p;
    p.setAntiAlias(true);
    p.setColor(c);
    ctx.drawRoundRect(r, radius, radius, p);
  }

  void ladder(skia::Canvas& ctx, skia::Rect r, float value, int enc, int segments)
  {
    const float gap = 2;
    const float sh = (r.height() - static_cast<float>(segments - 1) * gap) / static_cast<float>(segments);
    const int lit = static_cast<int>(std::round(std::clamp(value, 0.f, 1.f) * static_cast<float>(segments)));
    skia::Paint on;
    on.setColor(col::enc[enc]);
    skia::Paint off;
    off.setColor(col::enc_dark[enc]);
    for (int k = 0; k < segments; k++) {
      float y = r.bottom() - static_cast<float>(k + 1) * sh - static_cast<float>(k) * gap;
      ctx.drawRect(skia::Rect::MakeXYWH(r.x(), y, r.width(), sh), k < lit ? on : off);
    }
  }

  void hbar(skia::Canvas& ctx, skia::Rect r, float value, int enc, bool bipolar)
  {
    value = std::clamp(value, 0.f, 1.f);
    const float rad = r.height() / 2;
    panel(ctx, r, col::enc_dark[enc], rad);
    skia::Rect fill = r;
    if (bipolar) {
      float mid = r.centerX();
      float x = r.x() + r.width() * value;
      fill = skia::Rect::MakeLTRB(std::min(mid, x), r.y(), std::max(mid, x), r.bottom());
      fill.outset(rad / 2, 0);
    } else {
      fill.fRight = r.x() + std::max(r.height(), r.width() * value);
    }
    panel(ctx, fill, col::enc[enc], rad);
  }

  void glow(skia::Canvas& ctx, const skia::Path& p, skia::Color c, float width, float glow_width)
  {
    ctx.drawPath(p, paints::stroke(c.fade(0.78f), glow_width));
    ctx.drawPath(p, paints::stroke(c, width));
  }

  void adsr(skia::Canvas& ctx, skia::Rect rect, float a, float d, float s, float r, skia::Color c, bool full,
            float stage)
  {
    // Each timed stage gets up to a quarter of the width, the sustain hold the rest
    const float q = rect.width() * 0.27f;
    const float x0 = rect.x();
    const float xa = x0 + 2 + q * a;
    const float xd = xa + 2 + q * d;
    const float xr_len = 2 + q * r;
    const float xs = rect.right() - xr_len;
    const float xe = rect.right();
    const float yb = rect.bottom();
    const float yt = rect.y();
    const float ys = yb - (yb - yt) * std::clamp(s, 0.f, 1.f);

    skia::Path p;
    p.moveTo(x0, yb);
    p.lineTo(xa, yt);
    p.quadTo(xa + (xd - xa) * 0.15f, ys, xd, ys);
    p.lineTo(xs, ys);
    p.quadTo(xs + xr_len * 0.15f, yb, xe, yb);

    if (!full) {
      ctx.drawPath(p, paints::stroke(c, 1.2f));
      return;
    }
    skia::Path area = p;
    area.lineTo(x0, yb);
    area.close();
    ctx.drawPath(area, paints::fill(c.fade(0.88f)));
    glow(ctx, p, c, 2, 7);

    // Playing position
    if (stage > 0 && stage < 4) {
      float px = 0;
      float py = 0;
      if (stage < 1) {
        px = x0 + (xa - x0) * stage;
        py = yb + (yt - yb) * stage;
      } else if (stage < 2) {
        float f = stage - 1;
        px = xa + (xd - xa) * f;
        py = yt + (ys - yt) * (1 - (1 - f) * (1 - f));
      } else if (stage <= 3) {
        px = (xd + xs) / 2;
        py = ys;
      } else {
        float f = stage - 3;
        px = xs + (xe - xs) * f;
        py = ys + (yb - ys) * (1 - (1 - f) * (1 - f));
      }
      ctx.drawCircle(px, py, 5, paints::fill(c.fade(0.6f)));
      ctx.drawCircle(px, py, 2.5f, paints::fill(col::text));
    }

    // Handles at the knees
    const std::array<skia::Point, 4> knees = {{{xa, yt}, {xd, ys}, {xs, ys}, {xe, yb}}};
    for (int i = 0; i < 4; i++) {
      auto k = knees[static_cast<std::size_t>(i)];
      ctx.drawCircle(k.x(), k.y(), 3.5f, paints::fill(col::bg));
      ctx.drawCircle(k.x(), k.y(), 3.5f, paints::stroke(col::enc[static_cast<std::size_t>(i)], 1.8f));
    }
  }

  void readouts(skia::Canvas& ctx, float y, const std::array<Readout, 4>& rs)
  {
    for (int i = 0; i < 4; i++) {
      const auto& r = rs[static_cast<std::size_t>(i)];
      if (r.value.empty() && r.name.empty()) continue;
      const auto c = col::enc[static_cast<std::size_t>(i)];
      const float cx = 40 + static_cast<float>(i) * 80;
      if (r.text) {
        label(ctx, r.value, {cx, y + 9}, c, r.value.size() > 7 ? 10 : 13, anchors::center);
        hbar(ctx, skia::Rect::MakeXYWH(cx - 32, y + 24, 64, 4), r.bar, i, r.bipolar);
        if (!r.name.empty()) label(ctx, r.name, {cx, y + 32}, col::dim, 8, anchors::top_center);
        continue;
      }
      const SegStyle st = {.height = 18, .width = 9, .thickness = 2.2f, .color = c};
      const float w = seg_width(r.value, st);
      const float unit_w = r.unit.empty() ? 0 : measure_label(r.unit, 8) + 2;
      const float x = cx - (w + unit_w) / 2;
      seg_text(ctx, r.value, {x, y}, st);
      if (!r.unit.empty()) label(ctx, r.unit, {x + w + 2, y + 18}, c.fade(0.3f), 8, anchors::bottom_left);
      hbar(ctx, skia::Rect::MakeXYWH(cx - 32, y + 24, 64, 4), r.bar, i, r.bipolar);
      if (!r.name.empty()) label(ctx, r.name, {cx, y + 32}, col::dim, 8, anchors::top_center);
    }
  }

  std::pair<std::string, std::string_view> fmt_time(float seconds)
  {
    if (seconds >= 1) return {fmt::format("{:.1f}", seconds), "S"};
    return {fmt::format("{}", static_cast<int>(std::round(seconds * 1000))), "MS"};
  }

  void grid(skia::Canvas& ctx, skia::Rect r, float step_x, float step_y)
  {
    skia::Paint p;
    p.setColor(col::grid);
    p.setStrokeWidth(1);
    for (float x = r.x() + step_x; x < r.right() - 1; x += step_x) {
      ctx.drawLine(std::round(x) + 0.5f, r.y(), std::round(x) + 0.5f, r.bottom(), p);
    }
    for (float y = r.y() + step_y; y < r.bottom() - 1; y += step_y) {
      ctx.drawLine(r.x(), std::round(y) + 0.5f, r.right(), std::round(y) + 0.5f, p);
    }
  }

  // ---- Chrome ----
  Status& status() noexcept
  {
    static Status s;
    return s;
  }

  int battery_percent(int pack_mv) noexcept
  {
    // Typical 18650 rest voltage per cell against charge, for a 2S pack
    constexpr std::array<std::pair<int, int>, 9> curve = {{
      {3200, 0}, {3500, 5}, {3600, 12}, {3700, 35}, {3750, 50}, {3800, 60}, {3900, 75}, {4000, 87}, {4150, 100},
    }};
    const int cell = pack_mv / 2;
    if (cell <= curve.front().first) return 0;
    for (std::size_t i = 1; i < curve.size(); i++) {
      const auto [v1, p1] = curve[i];
      if (cell < v1) {
        const auto [v0, p0] = curve[i - 1];
        return p0 + (p1 - p0) * (cell - v0) / (v1 - v0);
      }
    }
    return 100;
  }

  skia::Color battery_color(int percent) noexcept
  {
    if (percent < 10) return col::red;
    if (percent < 30) return col::amber;
    return col::green;
  }

  int key_focus() noexcept
  {
    if (!KeyEncoderLayer::active()) return -1;
    return static_cast<int>(KeyEncoderLayer::selected());
  }

  void background(skia::Canvas& ctx)
  {
    ctx.drawColor(col::bg);
  }

  void header(skia::Canvas& ctx, const Header& h)
  {
    skia::Paint bar;
    bar.setColor(col::panel);
    ctx.drawRect(skia::Rect::MakeWH(skia::width, header_h), bar);

    float x = 6;
    x += seg_text(ctx, h.title, {x, 5}, {.height = 12, .width = 7, .thickness = 1.9f, .color = col::amber});
    if (!h.sub.empty()) {
      label(ctx, h.sub, {x + 7, 11}, col::dim, 9, anchors::middle_left);
    }

    // Page tabs
    if (!h.pages.empty()) {
      const float tab_w = 14;
      const float pitch = 17;
      float px = 214 - pitch * static_cast<float>(h.pages.size());
      for (std::size_t i = 0; i < h.pages.size(); i++) {
        bool on = static_cast<int>(i) == h.page;
        auto r = skia::Rect::MakeXYWH(px + static_cast<float>(i) * pitch, 5, tab_w, 12);
        if (on) {
          panel(ctx, r, col::amber, 2);
        } else {
          skia::RRect rr = skia::RRect::MakeRectXY(r.makeInset(0.5f, 0.5f), 2, 2);
          ctx.drawRRect(rr, paints::stroke(col::dim, 1));
        }
        char s[2] = {h.pages[i], 0};
        label(ctx, s, {r.centerX(), r.centerY() + 0.5f}, on ? col::bg : col::dim, 9, anchors::center);
      }
    }

    // Battery: outline with a fill for the charge, between the page tabs and the tape status
    if (const int mv = status().battery_mv.load(std::memory_order_relaxed); mv > 0) {
      const int pct = battery_percent(mv);
      const auto c = battery_color(pct);
      const auto body = skia::Rect::MakeXYWH(242, 6.5f, 14, 9);
      ctx.drawRect(body.makeInset(0.5f, 0.5f), paints::stroke(c, 1));
      ctx.drawRect(skia::Rect::MakeXYWH(256, 9, 1.5f, 4), paints::fill(c));
      ctx.drawRect(skia::Rect::MakeXYWH(244, 8.5f, 10.f * static_cast<float>(pct) / 100.f, 5), paints::fill(c));
    }

    // Tape transport + time
    const int tr = status().tape_transport.load(std::memory_order_relaxed);
    const float secs = status().tape_seconds.load(std::memory_order_relaxed);
    const float tx = 228;
    if (tr == 2) {
      ctx.drawCircle(tx + 4, 11, 4, paints::fill(col::red));
    } else if (tr == 1) {
      skia::Path tri;
      tri.moveTo(tx, 6.5f);
      tri.lineTo(tx + 8, 11);
      tri.lineTo(tx, 15.5f);
      tri.close();
      ctx.drawPath(tri, paints::fill(col::green));
    } else {
      panel(ctx, skia::Rect::MakeXYWH(tx, 7, 8, 8), col::dim, 1);
    }
    const int total = static_cast<int>(secs * 10);
    auto time = fmt::format("{}:{:02}.{}", total / 600, (total / 10) % 60, total % 10);
    seg_text(ctx, time, {skia::width - 6, 6}, {.height = 11, .width = 6, .thickness = 1.5f, .color = col::text},
             anchors::top_right);
  }

  void footer(skia::Canvas& ctx, std::array<std::string_view, 4> labels)
  {
    const float w = skia::width / 4;
    const float y = skia::height - footer_h + 2;
    const int focus = key_focus();
    for (int i = 0; i < 4; i++) {
      if (labels[i].empty()) continue;
      auto r = skia::Rect::MakeXYWH(static_cast<float>(i) * w + 2, y, w - 4, footer_h - 4);
      bool sel = i == focus;
      panel(ctx, r, sel ? col::enc[i] : col::enc_dark[i], 3);
      if (!sel) panel(ctx, skia::Rect::MakeXYWH(r.x(), r.y(), 3, r.height()), col::enc[i], 1);
      label(ctx, labels[i], {r.centerX() + (sel ? 0.f : 1.f), r.centerY() + 0.5f}, sel ? col::bg : col::enc[i], 9,
            anchors::center);
    }
  }

  // ---- Scope ----
  namespace {
    std::array<float, Scope::size> scope_buf = {};
    std::atomic<int> scope_write = 0;
  } // namespace

  void Scope::push(std::span<const float> samples) noexcept
  {
    int w = scope_write.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < samples.size(); i += 4) {
      scope_buf[static_cast<std::size_t>(w)] = samples[i];
      w = (w + 1) % size;
    }
    scope_write.store(w, std::memory_order_release);
  }

  void Scope::draw(skia::Canvas& ctx, skia::Rect r, skia::Color c, float gain)
  {
    const int n = static_cast<int>(r.width() / 2); // one point every 2 px
    const int w = scope_write.load(std::memory_order_acquire);
    // Search back from the newest samples for a rising zero crossing, leaving room for n points
    int start = (w - n - 1 + size) % size;
    for (int k = 0; k < size / 2; k++) {
      int i = (w - n - 1 - k + 2 * size) % size;
      int j = (i + size - 1) % size;
      if (scope_buf[static_cast<std::size_t>(j)] < 0 && scope_buf[static_cast<std::size_t>(i)] >= 0) {
        start = i;
        break;
      }
    }
    // Auto gain, so quiet patches still show a shape
    float peak = 0.05f;
    for (int k = 0; k < n; k++) peak = std::max(peak, std::abs(scope_buf[static_cast<std::size_t>((start + k) % size)]));
    const float scale = gain * (r.height() / 2 - 3) / peak;
    skia::Path path;
    for (int k = 0; k < n; k++) {
      float v = scope_buf[static_cast<std::size_t>((start + k) % size)];
      float x = r.x() + static_cast<float>(k) * 2;
      float y = r.centerY() - v * scale;
      if (k == 0) {
        path.moveTo(x, y);
      } else {
        path.lineTo(x, y);
      }
    }
    glow(ctx, path, c, 1.5f, 5.f);
  }

} // namespace otto::ui
