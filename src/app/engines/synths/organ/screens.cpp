#include <numbers>
#include <cmath>
#include <string>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "organ.hpp"

namespace otto::engines::organ {

  namespace {
    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }

    /// Flip the rotary between slow and fast (from off it starts slow), like the half-moon switch
    void toggle_rotary(State& s) noexcept
    {
      s.rotary = s.rotary == static_cast<int>(Rotary::fast) ? static_cast<int>(Rotary::slow)
                                                             : static_cast<int>(Rotary::fast);
    }

    /// Drawbar colours: brown for the sub-harmonics, white for the octaves, black for the rest
    skia::Color drawbar_color(int i) noexcept
    {
      switch (i) {
        case 0:
        case 1: return skia::Color::bytes(0xc0, 0x7a, 0x3a);
        case 4:
        case 6:
        case 7: return ui::col::mid;
        default: return ui::col::text;
      }
    }

    /// Top view of the rotary speaker: the horn (two bells) over the drum, both turning at their real speed.
    /// The audio thread publishes the angle every ~20 ms; in between it is moved on by the published speed.
    struct RotorView {
      float horn = 0;
      float drum = 0;
      AudioState last = {};

      void update(const AudioState& a, float dt) noexcept
      {
        if (a.horn_angle != last.horn_angle || a.drum_angle != last.drum_angle) {
          horn = a.horn_angle;
          drum = a.drum_angle;
          last = a;
        } else {
          horn = std::fmod(horn + a.horn_hz * dt, 1.f);
          drum = std::fmod(drum + a.drum_hz * dt, 1.f);
        }
      }

      void draw(skia::Canvas& ctx, skia::Rect r, bool on) const
      {
        ui::panel(ctx, r);
        const float cx = r.centerX();
        const float cy = r.centerY();
        const float rad = std::min(r.width(), r.height()) * 0.42f;
        skia::Paint p;
        p.setAntiAlias(true);
        p.setStyle(skia::Paint::kStroke_Style);
        p.setStrokeWidth(1.f);
        p.setColor(ui::col::grid);
        ctx.drawCircle(cx, cy, rad, p);
        const auto c = on ? ui::col::yellow : ui::col::dim;
        // Drum: a half-disc baffle
        {
          const float a = drum * 2.f * std::numbers::pi_v<float>;
          skia::Path path;
          path.moveTo(cx + std::cos(a) * rad * 0.8f, cy + std::sin(a) * rad * 0.8f);
          path.lineTo(cx - std::cos(a) * rad * 0.8f, cy - std::sin(a) * rad * 0.8f);
          ui::glow(ctx, path, on ? ui::col::red : ui::col::dim, 2.5f, 5);
        }
        // Horn: two bells, one a dummy, at right angles to the drum's own axis
        {
          const float a = horn * 2.f * std::numbers::pi_v<float>;
          skia::Path path;
          path.moveTo(cx + std::cos(a) * rad, cy + std::sin(a) * rad);
          path.lineTo(cx - std::cos(a) * rad, cy - std::sin(a) * rad);
          ui::glow(ctx, path, c, 1.5f, 5);
          skia::Paint bell;
          bell.setAntiAlias(true);
          bell.setColor(c);
          ctx.drawCircle(cx + std::cos(a) * rad, cy + std::sin(a) * rad, 2.5f, bell);
        }
      }
    };

    void draw_drawbars(skia::Canvas& ctx, const State& s, float top, float bottom)
    {
      constexpr float x0 = 6;
      constexpr float col_w = (320 - 2 * x0) / num_drawbars;
      const float slot_h = bottom - top - 14;
      const float step = slot_h / 8.f;
      const bool keys = ui::key_focus() >= 0;
      for (int i = 0; i < num_drawbars; i++) {
        const auto ui_ = static_cast<std::size_t>(i);
        const int level = s.drawbars[ui_];
        const bool sel = s.bar == i;
        const float cx = x0 + col_w * (static_cast<float>(i) + 0.5f);
        const float w = col_w * 0.52f;
        const auto slot = skia::Rect::MakeXYWH(cx - w / 2, top, w, slot_h);
        ui::panel(ctx, slot, sel ? ui::col::panel_hi : ui::col::panel, 2);
        // Notches 1-8
        skia::Paint tick;
        tick.setColor(ui::col::grid);
        tick.setStrokeWidth(1);
        for (int n = 1; n < 8; n++) {
          const float y = top + step * static_cast<float>(n);
          ctx.drawLine(slot.left() + 2, y, slot.right() - 2, y, tick);
        }
        // The pulled-out part of the drawbar, with its numbered handle at the end
        const auto color = drawbar_color(i);
        if (level > 0) {
          const auto bar = skia::Rect::MakeLTRB(slot.left() + 3, top + 1, slot.right() - 3, top + step * level);
          ui::panel(ctx, bar, color.fade(0.55f), 1.5f);
        }
        const float hy = top + step * static_cast<float>(level);
        const auto handle = skia::Rect::MakeLTRB(slot.left() - 1, std::max(top, hy - 9), slot.right() + 1, std::max(top + 9, hy));
        ui::panel(ctx, handle, level > 0 ? color : ui::col::dim, 2);
        ui::label(ctx, fmt::format("{}", level), {handle.centerX(), handle.centerY() + 3.5f}, ui::col::bg, 8,
                  anchors::center);
        if (sel) {
          skia::Paint p;
          p.setAntiAlias(true);
          p.setStyle(skia::Paint::kStroke_Style);
          p.setStrokeWidth(1.5f);
          p.setColor(keys && ui::key_focus() != 1 ? ui::col::amber : ui::col::green);
          ctx.drawRoundRect(slot.makeOutset(2.5f, 2.5f), 3, 3, p);
        }
        ui::label(ctx, drawbar_name[ui_], {cx, bottom - 10}, sel ? ui::col::amber : ui::col::dim, 7,
                  anchors::top_center);
      }
    }
  } // namespace

  // ---- Main screen (SYNTH): drawbars, presets, rotary speed ----

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks + Key::page_a;
    }

    void reduce(KeyPress e, State& s) noexcept final
    {
      switch (e.key) {
        case Key::page_a: [[fallthrough]];
        case Key::red_enc_click: toggle_rotary(s); break;
        // Click the level encoder to push the drawbar in, or pull it all the way out
        case Key::green_enc_click: {
          auto& bar = s.drawbars[static_cast<std::size_t>(static_cast<int>(s.bar))];
          bar = bar > 0 ? 0 : 8;
        } break;
        // Click the preset encoder to load the shown preset again (undo drawbar changes)
        case Key::yellow_enc_click: load_preset(s); break;
        default: break;
      }
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: s.bar += e.steps; break;
        case Encoder::green: s.drawbars[static_cast<std::size_t>(static_cast<int>(s.bar))] += e.steps; break;
        case Encoder::yellow:
          s.preset += e.steps;
          load_preset(s);
          break;
        case Encoder::red: s.rotary += e.steps; break;
      }
    }

  private:
    static void load_preset(State& s) noexcept
    {
      const auto& r = registrations[static_cast<std::size_t>(static_cast<int>(s.preset))];
      for (std::size_t i = 0; i < num_drawbars; i++) s.drawbars[i] = r.bars[i];
    }
  };

  struct MainScreen final : itc::Consumer<State, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      rotor_.update(state<AudioState>(), 1.f / 30.f);
      const int reg = matching_registration(s);
      const std::string_view reg_name = reg >= 0 ? registrations[static_cast<std::size_t>(reg)].name : "CUSTOM";

      ui::background(ctx);
      ui::header(ctx, {.title = "ORGAN", .sub = reg_name});

      const auto scope_box = skia::Rect::MakeXYWH(4, 26, 266, 36);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 266.f / 10, 18);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));
      rotor_.draw(ctx, skia::Rect::MakeXYWH(274, 26, 42, 36), s.rotary != static_cast<int>(Rotary::off));

      draw_drawbars(ctx, s, 68, 168);

      const int bar = s.bar;
      const int level = s.drawbars[static_cast<std::size_t>(bar)];
      const auto& preset = registrations[static_cast<std::size_t>(static_cast<int>(s.preset))];
      const int rot = s.rotary;
      const auto level_str = fmt::format("{}", level);
      ui::readouts(ctx, 173,
                   {{{drawbar_name[static_cast<std::size_t>(bar)], "", static_cast<float>(bar) / (num_drawbars - 1),
                      "DRAWBAR", false, true},
                     {level_str, "", static_cast<float>(level) / 8.f, "LEVEL"},
                     {preset.name, "", static_cast<float>(static_cast<int>(s.preset)) / (registrations.size() - 1),
                      reg == static_cast<int>(s.preset) ? "PRESET" : "PRESET *", false, true},
                     {rotary_names[static_cast<std::size_t>(rot)], "", static_cast<float>(rot) / 2.f, "ROTARY", false,
                      true}}});
      ui::footer(ctx, {"DRAWBAR", "LEVEL", "PRESET", "ROTARY"});
    }

  private:
    RotorView rotor_;
  };

  ScreenWithHandler make_main_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<MainScreen>(c), .input = std::make_unique<MainHandler>(c)};
  }

  // ---- Mod screen (ENVELOPE): A = percussion and click, B = vibrato, drive, rotary depth, volume ----

  struct ModHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks | key_groups::pages;
    }

    void reduce(KeyPress e, State& s) noexcept final
    {
      switch (e.key) {
        case Key::page_a: s.page = 0; break;
        case Key::page_b: s.page = 1; break;
        // Page C / D are not used; let them flip pages too so any black key works
        case Key::page_c: s.page = 0; break;
        case Key::page_d: s.page = 1; break;
        case Key::blue_enc_click: s.page = 1 - s.page; break;
        default: break;
      }
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      const float f = static_cast<float>(e.steps) * 0.02f;
      if (s.page == 0) {
        switch (e.encoder) {
          case Encoder::blue: s.perc += e.steps; break;
          case Encoder::green: s.perc_decay += f; break;
          case Encoder::yellow: s.perc_level += f; break;
          case Encoder::red: s.click += f; break;
        }
      } else {
        switch (e.encoder) {
          case Encoder::blue: s.vibrato += e.steps; break;
          case Encoder::green: s.drive += f; break;
          case Encoder::yellow: s.rotary_depth += f; break;
          case Encoder::red: s.volume += f; break;
        }
      }
    }
  };

  struct ModScreen final : itc::Consumer<State, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      rotor_.update(state<AudioState>(), 1.f / 30.f);
      ui::background(ctx);
      if (s.page == 0) {
        draw_perc(ctx, s);
      } else {
        draw_tone(ctx, s);
      }
    }

  private:
    /// Level over the first 1.5 s of a note: the drawbars' steady tone, the percussion's decay on top, and the
    /// click at the start
    void draw_perc(skia::Canvas& ctx, const State& s)
    {
      ui::header(ctx, {.title = "ORGAN", .sub = "PERCUSSION", .page = 0, .pages = "AB"});
      const auto box = skia::Rect::MakeXYWH(4, 26, 312, 140);
      ui::panel(ctx, box);
      ui::grid(ctx, box, 312.f / 12, 140.f / 6);
      const auto r = box.makeInset(8, 12);
      constexpr float seconds = 1.5f;
      const bool perc_on = s.perc != static_cast<int>(Perc::off);
      const float base = 0.45f;
      const float tau = perc_seconds(s.perc_decay);
      skia::Path steady;
      skia::Path perc;
      constexpr int n = 120;
      for (int k = 0; k <= n; k++) {
        const float t = seconds * static_cast<float>(k) / n;
        const float x = r.left() + r.width() * static_cast<float>(k) / n;
        const float p = perc_on ? s.perc_level * 0.5f * std::exp(-t / tau) : 0.f;
        const float ys = r.bottom() - r.height() * base;
        const float yp = r.bottom() - r.height() * (base + p);
        if (k == 0) {
          steady.moveTo(x, ys);
          perc.moveTo(x, yp);
        } else {
          steady.lineTo(x, ys);
          perc.lineTo(x, yp);
        }
      }
      ui::glow(ctx, steady, ui::col::dim, 1.5f, 4);
      if (perc_on) ui::glow(ctx, perc, ui::col::green, 2, 7);
      // Click: a spike at the key press
      if (s.click > 0.01f) {
        skia::Path click;
        const float x = r.left() + 2;
        click.moveTo(x, r.bottom() - r.height() * base);
        click.lineTo(x + 1.5f, r.bottom() - r.height() * (base + 0.5f * s.click));
        click.lineTo(x + 4, r.bottom() - r.height() * base);
        ui::glow(ctx, click, ui::col::red, 1.5f, 6);
      }
      ui::label(ctx, "0", {r.left(), box.bottom() - 11}, ui::col::dim, 7);
      ui::label(ctx, "1.5 S", {r.right(), box.bottom() - 11}, ui::col::dim, 7, anchors::top_right);
      if (perc_on) {
        ui::label(ctx, s.perc == static_cast<int>(Perc::second) ? "ON THE 4' DRAWBAR" : "ON THE 2 2/3' DRAWBAR",
                  {box.right() - 8, box.top() + 6}, ui::col::mid, 8, anchors::top_right);
      }

      auto [t, unit] = ui::fmt_time(tau);
      ui::readouts(ctx, 173,
                   {{{perc_names[static_cast<std::size_t>(static_cast<int>(s.perc))], "",
                      static_cast<float>(static_cast<int>(s.perc)) / 2.f, "PERC", false, true},
                     {t, unit, s.perc_decay, "DECAY"},
                     {pct(s.perc_level), "%", s.perc_level, "PERC LVL"},
                     {pct(s.click), "%", s.click, "CLICK"}}});
      ui::footer(ctx, {"PERC", "DECAY", "PERC LVL", "CLICK"});
    }

    /// Output scope, the overdrive's curve, and the rotary speaker
    void draw_tone(skia::Canvas& ctx, const State& s)
    {
      ui::header(ctx, {.title = "ORGAN", .sub = "TONE", .page = 1, .pages = "AB"});
      const auto scope_box = skia::Rect::MakeXYWH(4, 26, 196, 140);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 196.f / 8, 140.f / 6);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      // Drive transfer curve
      const auto drive_box = skia::Rect::MakeXYWH(204, 26, 112, 68);
      ui::panel(ctx, drive_box);
      {
        const auto r = drive_box.makeInset(8, 8);
        const float g = 1.f + 14.f * s.drive * s.drive;
        const float mk = 1.f / std::sqrt(g);
        skia::Path p;
        constexpr int n = 48;
        for (int k = 0; k <= n; k++) {
          const float x = -1.f + 2.f * static_cast<float>(k) / n;
          float d = std::clamp(x * g, -3.f, 3.f);
          d = s.drive > 0.001f ? d * (27.f + d * d) / (27.f + 9.f * d * d) * mk : x;
          const float px = r.left() + r.width() * static_cast<float>(k) / n;
          const float py = r.centerY() - std::clamp(d, -1.f, 1.f) * r.height() / 2;
          if (k == 0) p.moveTo(px, py);
          else p.lineTo(px, py);
        }
        ui::glow(ctx, p, ui::col::green, 1.5f, 5);
        ui::label(ctx, "DRIVE", {drive_box.left() + 5, drive_box.top() + 4}, ui::col::dim, 7);
      }
      rotor_.draw(ctx, skia::Rect::MakeXYWH(204, 98, 112, 68), s.rotary != static_cast<int>(Rotary::off));
      ui::label(ctx, rotary_names[static_cast<std::size_t>(static_cast<int>(s.rotary))], {209, 102}, ui::col::dim, 7);

      const int vib = s.vibrato;
      ui::readouts(ctx, 173,
                   {{{vibrato_names[static_cast<std::size_t>(vib)], "", static_cast<float>(vib) / 6.f, "VIB/CHORUS",
                      false, true},
                     {pct(s.drive), "%", s.drive, "DRIVE"},
                     {pct(s.rotary_depth), "%", s.rotary_depth, "ROT DEPTH"},
                     {pct(s.volume), "%", s.volume, "VOLUME"}}});
      ui::footer(ctx, {"VIBRATO", "DRIVE", "ROT DEPTH", "VOLUME"});
    }

    RotorView rotor_;
  };

  ScreenWithHandler make_mod_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<ModScreen>(c), .input = std::make_unique<ModHandler>(c)};
  }

} // namespace otto::engines::organ
