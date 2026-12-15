#include <cmath>
#include <string>

#include <fmt/format.h>

#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"
#include "lib/graphics/ui.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "pluck.hpp"

namespace otto::engines::pluck {

  namespace {
    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }
  } // namespace

  // ---- SYNTH screen: model (page keys), DECAY, TONE, POSITION, HARDNESS ----

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks | key_groups::pages;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
        case Key::page_a: state.model = 0; break;
        case Key::page_b: state.model = 1; break;
        case Key::page_c: state.model = 2; break;
        case Key::page_d: state.model = 3; break;
        default: break;
      }
    }

    void reduce(EncoderEvent e, State& state) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: state.decay += e.steps * 0.01f; break;
        case Encoder::green: state.tone += e.steps * 0.01f; break;
        case Encoder::yellow: state.position += e.steps * 0.01f; break;
        case Encoder::red: state.hardness += e.steps * 0.01f; break;
      }
    }
  };

  struct MainScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    /// The string from bridge to nut, pulled into a triangle at the pick position. Harder plucks pull further.
    static void draw_string(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const float x0 = r.x() + 18;
      const float x1 = r.right() - 18;
      const float y = r.centerY() + 6;
      const Model m = static_cast<Model>(static_cast<int>(s.model));

      // Bridge and nut
      auto post = paints::fill(ui::col::mid);
      ctx.drawRect(skia::Rect::MakeXYWH(x0 - 4, y - 14, 4, 28), post);
      ctx.drawRect(skia::Rect::MakeXYWH(x1, y - 14, 4, 28), post);
      ui::label(ctx, "BRIDGE", {x0 - 4, y + 18}, ui::col::dim, 8, anchors::top_left);
      ui::label(ctx, m == Model::kalimba ? "TINE TIP" : "NUT", {x1 + 4, y + 18}, ui::col::dim, 8, anchors::top_right);

      // Rest position
      skia::Path rest;
      rest.moveTo(x0, y);
      rest.lineTo(x1, y);
      ctx.drawPath(rest, paints::stroke(ui::col::grid, 1));

      // Pulled string. The sharper the pick, the sharper the corner.
      const float px = x0 + (x1 - x0) * std::clamp(static_cast<float>(s.position), 0.02f, 0.98f);
      const float py = y - (12 + 22 * s.hardness);
      const float round = 18 * (1 - s.hardness);
      // Round the corner by `round` px along each side
      const float la = std::hypot(px - x0, py - y);
      const float lb = std::hypot(x1 - px, py - y);
      const float ta = std::min(0.9f, round / std::max(la, 1.f));
      const float tb = std::min(0.9f, round / std::max(lb, 1.f));
      skia::Path str;
      str.moveTo(x0, y);
      str.lineTo(px + (x0 - px) * ta, py + (y - py) * ta);
      str.quadTo(px, py, px + (x1 - px) * tb, py + (y - py) * tb);
      str.lineTo(x1, y);
      ui::glow(ctx, str, ui::col::yellow, 2, 6);

      // Pick
      skia::Path pick;
      pick.moveTo(px, py - 4);
      pick.lineTo(px - 6, py - 16);
      pick.lineTo(px + 6, py - 16);
      pick.close();
      ctx.drawPath(pick, paints::fill(ui::col::red));

      // Decay: how long it rings, as a fading bar under the string
      const float t60 = decay_seconds(s.decay) * model_decay[static_cast<std::size_t>(m)];
      const float frac = std::clamp(std::log2(1 + t60) / std::log2(1 + 18.f), 0.f, 1.f);
      const auto bar = skia::Rect::MakeXYWH(x0, r.bottom() - 10, (x1 - x0) * frac, 3);
      ctx.drawRect(bar, paints::fill(ui::col::blue.fade(0.5f)));
    }

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const int model = std::clamp<int>(s.model, 0, num_models - 1);
      ui::background(ctx);
      ui::header(ctx, {.title = "PLUCK", .sub = model_names[static_cast<std::size_t>(model)], .page = model,
                       .pages = "ABCD"});

      const auto scope_box = skia::Rect::MakeXYWH(4, 26, 312, 48);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 24);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      const auto string_box = skia::Rect::MakeXYWH(4, 78, 312, 90);
      ui::panel(ctx, string_box);
      draw_string(ctx, string_box, s);

      const float t60 = decay_seconds(s.decay) * model_decay[static_cast<std::size_t>(model)];
      auto [dt, du] = ui::fmt_time(t60);
      const auto tn = pct(s.tone);
      const auto ps = pct(s.position);
      const auto hd = pct(s.hardness);
      ui::readouts(ctx, 173,
                   {{{dt, du, s.decay, "DECAY"},
                     {tn, "%", s.tone, model == 2 ? "OVERTONE" : "TONE"},
                     {ps, "%", s.position, "POSITION"},
                     {hd, "%", s.hardness, "HARDNESS"}}});
      ui::footer(ctx, {"DECAY", model == 2 ? "OVERTONE" : "TONE", "POSITION", "HARDNESS"});
    }
  };

  ScreenWithHandler make_main_screen(itc::Context& c)
  {
    return {
      .screen = std::make_unique<MainScreen>(c),
      .input = std::make_unique<MainHandler>(c),
    };
  }

  // ---- ENVELOPE screen: MUTE, DOUBLE, VIBRATO, BODY ----

  struct ModHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& state) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: state.mute += e.steps * 0.01f; break;
        case Encoder::green: state.doubled += e.steps * 0.01f; break;
        case Encoder::yellow: state.vibrato += e.steps * 0.01f; break;
        case Encoder::red: state.body += e.steps * 0.01f; break;
      }
    }
  };

  struct ModScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    /// Loudness over time: the string rings while the key is held, and is damped by MUTE once it is let go.
    /// Vibrato wobbles the line, DOUBLE draws the second string's beating.
    static void draw_envelope(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const Model m = static_cast<Model>(static_cast<int>(s.model));
      const float t60 = decay_seconds(s.decay) * model_decay[static_cast<std::size_t>(m)];
      const float window = 4.f; // seconds across the graph
      const float key_up = 1.5f;
      const float rel = mute_rings(s.mute) ? t60 : std::min(t60, mute_seconds(s.mute));
      const float up_x = r.x() + r.width() * key_up / window;

      skia::Path held;
      skia::Path after;
      const int n = static_cast<int>(r.width() / 2);
      const float vib = vibrato_semitones(s.vibrato);
      const float beat_hz = double_cents(s.doubled) * 0.06f; // just a picture: more detune, faster beating
      float level_at_up = 1;
      for (int k = 0; k <= n; k++) {
        const float t = window * static_cast<float>(k) / static_cast<float>(n);
        float db;
        if (t < key_up) {
          db = -60 * t / t60;
          level_at_up = db;
        } else {
          db = level_at_up - 60 * (t - key_up) / rel;
        }
        float a = std::clamp(1 + db / 60, 0.f, 1.f);
        if (s.doubled > 0.005f) a *= 0.8f + 0.2f * std::cos(2 * std::numbers::pi_v<float> * beat_hz * t);
        const float wob = vib > 0 ? 3 * (vib / 0.5f) * std::sin(2 * std::numbers::pi_v<float> * 5.5f * t) : 0;
        const float x = r.x() + static_cast<float>(k) * 2;
        const float y = r.bottom() - a * (r.height() - 8) + wob;
        auto& p = t < key_up ? held : after;
        if (p.isEmpty()) {
          if (&p == &after) p.moveTo(up_x, r.bottom() - std::clamp(1 + level_at_up / 60, 0.f, 1.f) * (r.height() - 8));
          else p.moveTo(x, y);
        }
        p.lineTo(x, y);
      }
      ui::glow(ctx, held, ui::col::scope, 2, 6);
      ui::glow(ctx, after, ui::col::blue, 2, 6);

      skia::Path mark;
      mark.moveTo(up_x, r.y() + 4);
      mark.lineTo(up_x, r.bottom());
      ctx.drawPath(mark, paints::stroke(ui::col::dim, 1));
      ui::label(ctx, "KEY UP", {up_x + 4, r.y() + 2}, ui::col::dim, 8, anchors::top_left);
      ui::label(ctx, "4 S", {r.right(), r.bottom() + 2}, ui::col::dim, 8, anchors::bottom_right);
    }

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      ui::background(ctx);
      ui::header(ctx, {.title = "PLUCK", .sub = "STRING"});

      const auto graph = skia::Rect::MakeXYWH(4, 26, 312, 140);
      ui::panel(ctx, graph);
      ui::grid(ctx, graph, graph.width() / 8, graph.height() / 4);
      draw_envelope(ctx, graph.makeInset(10, 12), s);

      std::string mt;
      std::string_view mu;
      if (mute_rings(s.mute)) {
        mt = "RING";
      } else {
        auto [t, u] = ui::fmt_time(mute_seconds(s.mute));
        mt = t;
        mu = u;
      }
      const std::string db =
        s.doubled > 0.005f ? fmt::format("{}", static_cast<int>(std::round(double_cents(s.doubled)))) : "OFF";
      const std::string vb = s.vibrato > 0.005f ? pct(s.vibrato) : "OFF";
      const auto bd = pct(s.body);
      ui::readouts(ctx, 173,
                   {{{mt, mu, s.mute, "MUTE"},
                     {db, s.doubled > 0.005f ? "CT" : "", s.doubled, "DOUBLE"},
                     {vb, s.vibrato > 0.005f ? "%" : "", s.vibrato, "VIBRATO"},
                     {bd, "%", s.body, "BODY"}}});
      ui::footer(ctx, {"MUTE", "DOUBLE", "VIBRATO", "BODY"});
    }
  };

  ScreenWithHandler make_mod_screen(itc::Context& c)
  {
    return {
      .screen = std::make_unique<ModScreen>(c),
      .input = std::make_unique<ModHandler>(c),
    };
  }

} // namespace otto::engines::pluck
