#include <array>
#include <cmath>
#include <string>

#include <fmt/format.h>

#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/graphics/ui.hpp"
#include "lib/widget.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "chiptune.hpp"

namespace otto::engines::chiptune {

  namespace {
    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }

    /// One period of the selected wave (two for the noises, which show a fixed pattern)
    void draw_wave(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const auto wave = static_cast<Wave>(static_cast<int>(s.wave));
      const float top = r.y() + 8;
      const float bot = r.bottom() - 8;
      const float mid = (top + bot) / 2;
      skia::Path p;
      switch (wave) {
        case Wave::pulse12:
        case Wave::pulse25:
        case Wave::square: {
          const float duty = wave == Wave::pulse12 ? 0.125f : wave == Wave::pulse25 ? 0.25f : 0.5f;
          const float w = r.width() / 2;
          p.moveTo(r.x(), bot);
          for (int k = 0; k < 2; k++) {
            const float x0 = r.x() + static_cast<float>(k) * w;
            p.lineTo(x0, top);
            p.lineTo(x0 + w * duty, top);
            p.lineTo(x0 + w * duty, bot);
            p.lineTo(x0 + w, bot);
          }
        } break;
        case Wave::triangle: {
          // The 32 stair steps
          const float w = r.width() / 64;
          for (int i = 0; i < 64; i++) {
            const int step = i % 32;
            const int lvl = step < 16 ? step : 31 - step;
            const float y = bot - (bot - top) * static_cast<float>(lvl) / 15.f;
            const float x = r.x() + static_cast<float>(i) * w;
            if (i == 0) p.moveTo(x, y);
            else p.lineTo(x, y);
            p.lineTo(x + w, y);
          }
        } break;
        case Wave::noise:
        case Wave::metal: {
          std::uint16_t lfsr = 1;
          const int tap = wave == Wave::metal ? 6 : 1;
          const int n = 62;
          const float w = r.width() / static_cast<float>(n);
          for (int i = 0; i < n; i++) {
            const std::uint16_t fb = (lfsr ^ (lfsr >> tap)) & 1u;
            lfsr = static_cast<std::uint16_t>((lfsr >> 1) | (fb << 14));
            const float y = (lfsr & 1u) ? bot : top;
            const float x = r.x() + static_cast<float>(i) * w;
            if (i == 0) p.moveTo(x, y);
            else p.lineTo(x, y);
            p.lineTo(x + w, y);
          }
        } break;
      }
      ctx.drawLine(r.x(), mid, r.right(), mid, paints::stroke(ui::col::grid, 1));
      ui::glow(ctx, p, ui::col::blue, 2, 6);
    }

    /// The arp's steps as a little piano roll, repeated across the box
    void draw_arp(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const auto& arp = arp_shapes[static_cast<std::size_t>(static_cast<int>(s.arp))];
      const int cells = 12;
      const float w = r.width() / static_cast<float>(cells);
      const float top = r.y() + 8;
      const float bot = r.bottom() - 8;
      for (int i = 0; i < cells; i++) {
        const int semis = arp.steps[static_cast<std::size_t>(i % arp.length)];
        const float y = bot - (bot - top) * static_cast<float>(semis) / 24.f;
        const auto cell = skia::Rect::MakeXYWH(r.x() + static_cast<float>(i) * w + 1, y - 4, w - 2, 7);
        ctx.drawRect(cell, paints::fill(i < arp.length ? ui::col::green : ui::col::green.fade(0.5f)));
      }
    }

    /// Pitch over the first second of a note: sweep plus delayed vibrato
    void draw_pitch(skia::Canvas& ctx, skia::Rect r, const State& s, bool with_sweep)
    {
      const int n = static_cast<int>(r.width() / 2);
      const float span = 1.2f; // seconds shown
      const float depth = vibrato_semis(s.vibrato);
      const float hz = vibrato_hz(s.vib_rate);
      const float delay = vibrato_delay_sec(s.vib_delay);
      const float rate = with_sweep ? sweep_semis_per_sec(s.sweep) : 0.f;
      const float range = with_sweep ? 24.f : 2.5f; // semitones from the middle to the edge
      skia::Path p;
      for (int k = 0; k <= n; k++) {
        const float t = span * static_cast<float>(k) / static_cast<float>(n);
        float semis = std::clamp(rate * t, -60.f, 36.f);
        if (!with_sweep && depth > 0 && t >= delay) {
          float ph = std::fmod((t - delay) * hz, 1.f);
          semis += (ph < 0.5f ? 4.f * ph - 1.f : 3.f - 4.f * ph) * depth;
        }
        const float y = std::clamp(r.centerY() - semis / range * (r.height() / 2 - 6), r.y() + 2, r.bottom() - 2);
        const float x = r.x() + static_cast<float>(k) * 2;
        if (k == 0) p.moveTo(x, y);
        else p.lineTo(x, y);
      }
      ctx.drawLine(r.x(), r.centerY(), r.right(), r.centerY(), paints::stroke(ui::col::grid, 1));
      if (!with_sweep && depth > 0) {
        const float dx = r.x() + r.width() * std::min(1.f, delay / span);
        ctx.drawLine(dx, r.y() + 4, dx, r.bottom() - 4, paints::stroke(ui::col::yellow.fade(0.5f), 1));
      }
      ui::glow(ctx, p, with_sweep ? ui::col::red : ui::col::blue, 2, 6);
    }

    /// Duty cycle over a few PWM periods
    void draw_pwm(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const auto wave = static_cast<Wave>(static_cast<int>(s.wave));
      const float base = wave == Wave::pulse12 ? 0.125f : wave == Wave::pulse25 ? 0.25f : 0.5f;
      const bool on = s.pwm > 0 && wave != Wave::triangle;
      const float periods = on ? 1.f + 3.f * s.pwm : 0.f;
      const int n = static_cast<int>(r.width() / 2);
      skia::Path p;
      for (int k = 0; k <= n; k++) {
        const float t = static_cast<float>(k) / static_cast<float>(n);
        const float ph = std::fmod(t * periods, 1.f);
        const float tri = ph < 0.5f ? 2.f * ph : 2.f - 2.f * ph;
        const float duty = on ? base + (0.0625f - base) * tri : base;
        const float y = r.bottom() - 6 - (r.height() - 12) * duty * 2.f;
        const float x = r.x() + static_cast<float>(k) * 2;
        if (k == 0) p.moveTo(x, y);
        else p.lineTo(x, y);
      }
      ui::glow(ctx, p, ui::col::red, 2, 6);
    }
  } // namespace

  // MAIN SCREEN (SYNTH key): A = TONE, B = WOBBLE

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return (key_groups::enc_clicks | key_groups::pages) + Key::shift;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
        case Key::page_a: state.page = 0; break;
        case Key::page_b: state.page = 1; break;
        case Key::shift: state.shift = true; break;
        default: break;
      }
    }

    void reduce(KeyRelease e, State& state) noexcept final
    {
      if (e.key == Key::shift) state.shift = false;
    }

    void reduce(EncoderEvent e, State& state) noexcept final
    {
      if (state.page == 0) {
        switch (e.encoder) {
          case Encoder::blue: state.wave += e.steps; break;
          case Encoder::green: state.arp += e.steps; break;
          // Faster speed to the right: the table is in frames per step
          case Encoder::yellow: state.arp_speed -= e.steps; break;
          case Encoder::red: state.sweep += e.steps * 0.02f; break;
        }
      } else {
        switch (e.encoder) {
          case Encoder::blue: state.vibrato += e.steps * 0.02f; break;
          case Encoder::green: state.vib_rate += e.steps * 0.02f; break;
          case Encoder::yellow: state.vib_delay += e.steps * 0.02f; break;
          case Encoder::red: state.pwm += e.steps * 0.02f; break;
        }
      }
    }
  };

  struct MainScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const int page = std::clamp<int>(s.page, 0, 1);
      ui::background(ctx);
      ui::header(ctx, {.title = "CHIP", .sub = page == 0 ? "TONE" : "WOBBLE", .page = page, .pages = "AB"});

      const auto scope_box = skia::Rect::MakeXYWH(4, 26, 312, 48);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 24);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      const auto left = skia::Rect::MakeXYWH(4, 78, 154, 90);
      const auto right = skia::Rect::MakeXYWH(162, 78, 154, 90);
      ui::panel(ctx, left);
      ui::panel(ctx, right);

      if (page == 0) {
        draw_wave(ctx, left.makeInset(8, 4), s);
        ui::label(ctx, "WAVE", {left.x() + 6, left.y() + 4}, ui::col::dim, 8);
        if (s.sweep == 0.f) {
          draw_arp(ctx, right.makeInset(8, 4), s);
          ui::label(ctx, "ARP", {right.x() + 6, right.y() + 4}, ui::col::dim, 8);
        } else {
          draw_pitch(ctx, right.makeInset(8, 4), s, true);
          ui::label(ctx, "SWEEP", {right.x() + 6, right.y() + 4}, ui::col::dim, 8);
        }
        const auto& arp = arp_shapes[static_cast<std::size_t>(static_cast<int>(s.arp))];
        const auto speed = fmt::format("{}", static_cast<int>(std::round(arp_step_hz(s.arp_speed))));
        const float sw = sweep_semis_per_sec(s.sweep);
        const auto sweep = std::abs(sw) < 0.05f ? std::string("OFF") : fmt::format("{:+}", static_cast<int>(std::round(sw)));
        ui::readouts(ctx, 173,
                     {{{wave_names[static_cast<std::size_t>(static_cast<int>(s.wave))], "",
                        static_cast<float>(s.wave) / (wave_count - 1), "WAVE", false, true},
                       {arp.name, "", static_cast<float>(s.arp) / (arp_count - 1), "ARP", false, true},
                       {speed, "HZ", 1.f - static_cast<float>(s.arp_speed) / (speed_count - 1), "ARP SPEED"},
                       {sweep, std::abs(sw) < 0.05f ? "" : "ST/S", (s.sweep + 1) / 2, "SWEEP", true}}});
        ui::footer(ctx, {"WAVE", "ARP", "SPEED", "SWEEP"});
      } else {
        draw_pitch(ctx, left.makeInset(8, 4), s, false);
        ui::label(ctx, "VIBRATO", {left.x() + 6, left.y() + 4}, ui::col::dim, 8);
        draw_pwm(ctx, right.makeInset(8, 4), s);
        ui::label(ctx, "DUTY CYCLE", {right.x() + 6, right.y() + 4}, ui::col::dim, 8);
        const auto depth = fmt::format("{:.1f}", vibrato_semis(s.vibrato));
        const auto rate = fmt::format("{:.1f}", vibrato_hz(s.vib_rate));
        auto [dl, du] = ui::fmt_time(vibrato_delay_sec(s.vib_delay));
        const float ph = pwm_hz(s.pwm);
        const auto pwm = ph <= 0 ? std::string("OFF") : fmt::format("{:.1f}", ph);
        ui::readouts(ctx, 173, {{{depth, "ST", s.vibrato, "VIBRATO"},
                                 {rate, "HZ", s.vib_rate, "VIB RATE"},
                                 {dl, du, s.vib_delay, "VIB DELAY"},
                                 {pwm, ph <= 0 ? "" : "HZ", s.pwm, "PWM"}}});
        ui::footer(ctx, {"VIBRATO", "RATE", "DELAY", "PWM"});
      }
    }
  };

  ScreenWithHandler make_main_screen(itc::Context& chan)
  {
    return {
      .screen = std::make_unique<MainScreen>(chan),
      .input = std::make_unique<MainHandler>(chan),
    };
  }

  // ENVELOPE SCREEN: stepped volume envelope

  struct ModHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks + Key::shift;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      if (e.key == Key::shift) state.shift = true;
    }
    void reduce(KeyRelease e, State& state) noexcept final
    {
      if (e.key == Key::shift) state.shift = false;
    }

    void reduce(EncoderEvent e, State& state) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: state.attack += e.steps * 0.01f; break;
        case Encoder::green: state.decay += e.steps * 0.01f; break;
        // One volume step (of 15) per click
        case Encoder::yellow: state.sustain += e.steps * (1.f / 15.f); break;
        case Encoder::red: state.release += e.steps * 0.01f; break;
      }
    }
  };

  struct ModScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    /// The envelope as the chip plays it: 16 volume steps
    static void draw_env(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const float wa = 0.04f + 0.26f * s.attack;
      const float wd = 0.04f + 0.26f * s.decay;
      const float wr = 0.04f + 0.26f * s.release;
      const float ws = std::max(0.08f, 1.f - wa - wd - wr);
      const float total = wa + wd + ws + wr;
      const int n = 120;
      skia::Path p;
      skia::Path area;
      float prev_y = r.bottom();
      area.moveTo(r.x(), r.bottom());
      for (int k = 0; k <= n; k++) {
        const float t = total * static_cast<float>(k) / static_cast<float>(n);
        float v = 0;
        if (t < wa) v = t / wa;
        else if (t < wa + wd) v = 1.f - (1.f - s.sustain) * (t - wa) / wd;
        else if (t < wa + wd + ws) v = s.sustain;
        else v = s.sustain * std::max(0.f, 1.f - (t - wa - wd - ws) / wr);
        const float q = std::floor(v * 15.f + 0.5f) / 15.f;
        const float x = r.x() + r.width() * static_cast<float>(k) / static_cast<float>(n);
        const float y = r.bottom() - q * r.height();
        if (k == 0) p.moveTo(x, y);
        else {
          p.lineTo(x, prev_y);
          p.lineTo(x, y);
        }
        area.lineTo(x, prev_y);
        area.lineTo(x, y);
        prev_y = y;
      }
      area.lineTo(r.right(), r.bottom());
      area.close();
      ctx.drawPath(area, paints::fill(ui::col::blue.fade(0.85f)));
      ui::glow(ctx, p, ui::col::blue, 2, 6);
      // Stage boundaries in the encoder colours
      float x = r.x();
      const std::array<float, 3> ws_ = {wa, wd, ws};
      for (int i = 0; i < 3; i++) {
        x += r.width() * ws_[static_cast<std::size_t>(i)] / total;
        ctx.drawLine(x, r.y(), x, r.bottom(), paints::stroke(ui::col::enc[static_cast<std::size_t>(i + 1)].fade(0.6f), 1));
      }
    }

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      ui::background(ctx);
      ui::header(ctx, {.title = "CHIP", .sub = "VOLUME ENV"});
      const auto graph = skia::Rect::MakeXYWH(4, 26, 312, 140);
      ui::panel(ctx, graph);
      ui::grid(ctx, graph, graph.width() / 12, graph.height() / 4);
      const auto box = graph.makeInset(10, 14);
      draw_env(ctx, box, s);
      ui::label(ctx, "16 VOLUME STEPS", {graph.right() - 8, graph.y() + 4}, ui::col::dim, 8, anchors::top_right);
      auto [at, au] = ui::fmt_time(envelope_stage_duration(s.attack));
      auto [dt, du] = ui::fmt_time(envelope_stage_duration(s.decay));
      const auto st = fmt::format("{}", static_cast<int>(std::round(s.sustain * 15.f)));
      auto [rt, ru] = ui::fmt_time(envelope_stage_duration(s.release));
      ui::readouts(ctx, 173, {{{at, au, s.attack, "ATTACK"},
                               {dt, du, s.decay, "DECAY"},
                               {st, "/15", s.sustain, "SUSTAIN"},
                               {rt, ru, s.release, "RELEASE"}}});
      ui::footer(ctx, {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"});
    }
  };

  ScreenWithHandler make_mod_screen(itc::Context& chan)
  {
    return {
      .screen = std::make_unique<ModScreen>(chan),
      .input = std::make_unique<ModHandler>(chan),
    };
  }

} // namespace otto::engines::chiptune
