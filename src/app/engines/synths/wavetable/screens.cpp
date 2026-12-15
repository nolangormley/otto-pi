#include <cmath>
#include <string>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "wavetable.hpp"

namespace otto::engines::wavetable {

  namespace {
    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }

    std::string signed_pct(float v)
    {
      const int i = static_cast<int>(std::round(v * 100));
      return i == 0 ? std::string("0") : fmt::format("{:+}", i);
    }

    /// One cycle of the wave at `pos` (frames, fractional) drawn as a path in `r`
    skia::Path wave_path(int bank, float pos, skia::Rect r, int points = 72)
    {
      const auto& t = get_tables();
      constexpr int mip = 3; // 64 harmonics: plenty for a 200 px drawing
      const int f0 = std::clamp(static_cast<int>(pos), 0, tables::frames - 2);
      const float mix = std::clamp(pos - static_cast<float>(f0), 0.f, 1.f);
      const float* a = t.frame(bank, f0, mip);
      const float* b = t.frame(bank, f0 + 1, mip);
      skia::Path p;
      for (int i = 0; i <= points; i++) {
        const int idx = i * tables::size / points;
        const float v = a[idx] + mix * (b[idx] - a[idx]);
        const float x = r.x() + r.width() * static_cast<float>(i) / static_cast<float>(points);
        const float y = r.centerY() - v * r.height() / 2;
        if (i == 0)
          p.moveTo(x, y);
        else
          p.lineTo(x, y);
      }
      return p;
    }

    /// The bank as a stack of frames receding up and to the right, with the selected wave lit up in front of
    /// its place in the stack, and the modulated position (while a note plays) as a second, green trace.
    void draw_stack(skia::Canvas& ctx, skia::Rect box, int bank, float pos, float live)
    {
      const float w = box.width() - 70;
      const float h = 30;
      auto slot = [&](float f) {
        const float x = box.x() + 8 + f * 8.5f;
        const float y = box.bottom() - h / 2 - 6 - f * 13.f;
        return skia::Rect::MakeXYWH(x, y - h / 2, w, h);
      };
      // Back to front, so nearer frames draw over farther ones
      for (int f = tables::frames - 1; f >= 0; f--) {
        const float near = std::max(0.f, 1.f - std::abs(static_cast<float>(f) - pos));
        auto c = ui::col::dim.mix(ui::col::mid, near);
        ctx.drawPath(wave_path(bank, static_cast<float>(f), slot(static_cast<float>(f)), 48),
                     paints::stroke(c.fade(0.5f * (1 - near)), 1));
      }
      if (live >= 0 && std::abs(live - pos) > 0.02f) {
        ui::glow(ctx, wave_path(bank, live, slot(live)), ui::col::green, 1.5f, 5);
      }
      ui::glow(ctx, wave_path(bank, pos, slot(pos)), ui::col::blue, 2, 7);
    }
  } // namespace

  // ---- Main screen ----

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return (key_groups::enc_clicks | key_groups::pages) + Key::shift;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
        case Key::page_a: state.bank = 0; break;
        case Key::page_b: state.bank = 1; break;
        case Key::page_c: state.bank = 2; break;
        case Key::page_d: state.bank = 3; break;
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
      switch (e.encoder) {
        case Encoder::blue: state.position += e.steps * 0.01f; break;
        case Encoder::green: state.detune += e.steps * 0.01f; break;
        case Encoder::yellow: state.cutoff += e.steps * 0.01f; break;
        case Encoder::red: state.resonance += e.steps * 0.01f; break;
      }
    }
  };

  struct MainScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    void on_state_change(const State&) noexcept override {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const int bank = std::clamp<int>(s.bank, 0, tables::banks - 1);
      ui::background(ctx);
      ui::header(ctx, {.title = "WAVE", .sub = tables::bank_names[static_cast<std::size_t>(bank)], .page = bank,
                       .pages = "ABCD"});

      const auto box = skia::Rect::MakeXYWH(4, 26, 312, 142);
      ui::panel(ctx, box);
      ui::grid(ctx, box, box.width() / 12, box.height() / 4);
      constexpr float last = tables::frames - 1;
      draw_stack(ctx, box, bank, s.position * last, live_position().load(std::memory_order_relaxed));

      const float cents = detune_cents(s.detune);
      const float hz = cutoff_hz(s.cutoff);
      const auto pos = fmt::format("{:.1f}", 1 + s.position * last);
      const auto det = cents < 0.05f ? std::string("0") : fmt::format("{:.1f}", cents);
      const auto cut = hz >= 1000 ? fmt::format("{:.1f}", hz / 1000) : fmt::format("{}", static_cast<int>(hz));
      const auto res = pct(s.resonance);
      ui::readouts(ctx, 173,
                   {{{pos, "", s.position, "WAVE"},
                     {det, "CT", s.detune, "DETUNE"},
                     {cut, hz >= 1000 ? "KHZ" : "HZ", s.cutoff, "CUTOFF"},
                     {res, "%", s.resonance, "RESO"}}});
      ui::footer(ctx, {"WAVE", "DETUNE", "CUTOFF", "RESO"});
    }
  };

  ScreenWithHandler make_main_screen(itc::Context& chan)
  {
    get_tables();
    return {
      .screen = std::make_unique<MainScreen>(chan),
      .input = std::make_unique<MainHandler>(chan),
    };
  }

  // ---- Mod screen (ENVELOPE key) ----

  struct ModHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return (key_groups::enc_clicks | key_groups::pages) + Key::shift;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
        case Key::page_a: state.active_idx = 0; break;
        case Key::page_b: state.active_idx = 1; break;
        case Key::page_c: state.active_idx = 2; break;
        case Key::page_d: state.active_idx = 3; break;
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
      const float d = e.steps * 0.01f;
      const auto enc = static_cast<int>(e.encoder);
      switch (state.active_idx) {
        case 0:
          if (enc == 0) state.attack += d;
          if (enc == 1) state.decay += d;
          if (enc == 2) state.sustain += d;
          if (enc == 3) state.release += d;
          break;
        case 1:
          if (enc == 0) state.wave_attack += d;
          if (enc == 1) state.wave_decay += d;
          if (enc == 2) state.wave_sustain += d;
          if (enc == 3) state.env_to_wave += d;
          break;
        case 2:
          if (enc == 0) state.lfo_speed += d;
          if (enc == 1) state.lfo_type += e.steps;
          if (enc == 2) state.lfo_fade += d;
          if (enc == 3) state.lfo_to_wave += d;
          break;
        default:
          if (enc == 0) state.env_to_filter += d;
          if (enc == 1) state.lfo_to_filter += d;
          if (enc == 2) state.lfo_to_pitch += d;
          if (enc == 3) state.sub += d;
          break;
      }
    }
  };

  struct ModScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    void on_state_change(const State&) noexcept override {}

    static void draw_lfo(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      const int n = static_cast<int>(r.width() / 2);
      const float periods = 1.5f + 6 * s.lfo_speed;
      const float fade = 0.05f + 0.6f * s.lfo_fade;
      float rnd = 0.6f;
      unsigned seed = 7;
      skia::Path wave;
      skia::Path env;
      float prev_phase = 0;
      for (int k = 0; k <= n; k++) {
        const float t = static_cast<float>(k) / static_cast<float>(n);
        const float ph = std::fmod(t * periods, 1.f);
        if (ph < prev_phase) {
          seed = seed * 1103515245u + 12345u;
          rnd = static_cast<float>((seed >> 8) & 0xffff) / 32768.f - 1.f;
        }
        prev_phase = ph;
        const float e = std::min(1.f, t / fade);
        const float v = lfo_shape(s.lfo_type, ph, rnd);
        const float x = r.x() + static_cast<float>(k) * 2;
        const float y = r.centerY() - v * e * (r.height() / 2 - 4);
        const float ey = r.centerY() - e * (r.height() / 2 - 4);
        if (k == 0) {
          wave.moveTo(x, y);
          env.moveTo(x, ey);
        } else {
          wave.lineTo(x, y);
          env.lineTo(x, ey);
        }
      }
      ctx.drawPath(env, paints::stroke(ui::col::yellow.fade(0.5f), 1));
      ui::glow(ctx, wave, ui::col::green, 2, 6);
    }

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const int page = std::clamp(s.active_idx, 0, 3);
      static constexpr std::array<const char*, 4> pages = {"VOLUME ENV", "WAVE ENV", "LFO", "MORE"};
      ui::background(ctx);
      ui::header(ctx, {.title = "WAVE", .sub = pages[static_cast<std::size_t>(page)], .page = page, .pages = "ABCD"});

      const auto graph = skia::Rect::MakeXYWH(4, 26, 312, 140);
      ui::panel(ctx, graph);
      ui::grid(ctx, graph, graph.width() / 12, graph.height() / 4);
      const auto box = graph.makeInset(10, 12);
      auto dur = [](float v) { return ui::fmt_time(stage_seconds(v)); };

      switch (page) {
        case 0: {
          ui::adsr(ctx, box, s.attack, s.decay, s.sustain, s.release, ui::col::blue, true);
          auto [at, au] = dur(s.attack);
          auto [dt, du] = dur(s.decay);
          auto st = pct(s.sustain);
          auto [rt, ru] = dur(s.release);
          ui::readouts(ctx, 173, {{{at, au, s.attack, "ATTACK"}, {dt, du, s.decay, "DECAY"},
                                   {st, "%", s.sustain, "SUSTAIN"}, {rt, ru, s.release, "RELEASE"}}});
          ui::footer(ctx, {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"});
        } break;
        case 1: {
          // Curve height shows how far the envelope moves the wave, upside down when the amount is negative
          const float amt = s.env_to_wave;
          auto ebox = box;
          const float hgt = box.height() * std::max(0.08f, std::abs(amt));
          if (amt >= 0)
            ebox.fTop = box.bottom() - hgt;
          else
            ebox.fBottom = box.y() + hgt;
          ctx.save();
          if (amt < 0) {
            ctx.translate(0, ebox.y() + ebox.bottom());
            ctx.scale(1, -1);
          }
          ui::adsr(ctx, ebox, s.wave_attack, s.wave_decay, s.wave_sustain, s.release, ui::col::yellow, true);
          ctx.restore();
          ui::label(ctx, "MOVES THE WAVE BY AMOUNT", {box.right(), box.y()}, ui::col::dim, 8, anchors::top_right);
          auto [at, au] = dur(s.wave_attack);
          auto [dt, du] = dur(s.wave_decay);
          auto st = pct(s.wave_sustain);
          auto am = signed_pct(amt);
          ui::readouts(ctx, 173, {{{at, au, s.wave_attack, "ATTACK"}, {dt, du, s.wave_decay, "DECAY"},
                                   {st, "%", s.wave_sustain, "SUSTAIN"}, {am, "%", (amt + 1) / 2, "AMOUNT", true}}});
          ui::footer(ctx, {"ATTACK", "DECAY", "SUSTAIN", "AMOUNT"});
        } break;
        case 2: {
          draw_lfo(ctx, box, s);
          const float hz = lfo_hz(s.lfo_speed);
          auto sp = hz < 1 ? fmt::format("{:.2f}", hz) : fmt::format("{:.1f}", hz);
          const auto type = std::string(lfo_names[static_cast<std::size_t>(std::clamp<int>(s.lfo_type, 0, 4))]);
          auto [ft, fu] = dur(s.lfo_fade);
          auto am = pct(s.lfo_to_wave);
          ui::readouts(ctx, 173, {{{sp, "HZ", s.lfo_speed, "SPEED"},
                                   {type, "", static_cast<float>(s.lfo_type) / 4.f, "SHAPE", false, true},
                                   {ft, fu, s.lfo_fade, "FADE IN"},
                                   {am, "%", s.lfo_to_wave, "TO WAVE"}}});
          ui::footer(ctx, {"SPEED", "SHAPE", "FADE IN", "TO WAVE"});
        } break;
        default: {
          const std::array<float, 4> amounts = {s.env_to_filter, s.lfo_to_filter, s.lfo_to_pitch, s.sub};
          const std::array<const char*, 4> names = {"ENV>FILTER", "LFO>FILTER", "VIBRATO", "SUB OSC"};
          for (int i = 0; i < 4; i++) {
            const auto ui_ = static_cast<std::size_t>(i);
            const float y = box.y() + 4 + static_cast<float>(i) * 29;
            const bool bip = i == 0;
            const float v = bip ? (amounts[ui_] + 1) / 2 : amounts[ui_];
            ui::label(ctx, names[ui_], {box.x() + 4, y + 6}, ui::col::enc[ui_], 10, anchors::middle_left);
            ui::hbar(ctx, skia::Rect::MakeXYWH(box.x() + 84, y + 2, 146, 8), v, i, bip);
            ui::seg_text(ctx, bip ? signed_pct(amounts[0]) : pct(amounts[ui_]), {box.right() - 4, y - 1},
                         {.height = 14, .width = 7, .thickness = 1.9f, .color = ui::col::enc[ui_]},
                         anchors::top_right);
          }
          draw_lfo(ctx, skia::Rect::MakeXYWH(10, 176, 300, 36), s);
          ui::footer(ctx, {"ENV>FILT", "LFO>FILT", "VIBRATO", "SUB"});
        } break;
      }
    }
  };

  ScreenWithHandler make_mod_screen(itc::Context& chan)
  {
    return {
      .screen = std::make_unique<ModScreen>(chan),
      .input = std::make_unique<ModHandler>(chan),
    };
  }

} // namespace otto::engines::wavetable
