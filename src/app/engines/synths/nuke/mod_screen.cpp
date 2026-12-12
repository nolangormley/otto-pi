#include <string>

#include <choreograph/Choreograph.h>
#include <fmt/format.h>

#include "lib/util/with_limits.hpp"

#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"
#include "lib/graphics/ui.hpp"

#include "app/engines/synths/nuke/state.hpp"
#include "app/input.hpp"
#include "app/services/config.hpp"
#include "app/services/graphics.hpp"
#include "app/services/ui_manager.hpp"

#include "nuke.hpp"
#include "widgets.hpp"

namespace otto::engines::nuke {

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
      switch (e.key) {
        case Key::shift: state.shift = false; break;
        default: break;
      }
    }

    void reduce(EncoderEvent e, State& state) noexcept final
    {
      // TODO
      switch (state.active_idx) {
        case 0: {
          switch (e.encoder) {
            case Encoder::blue: state.attack += e.steps * 0.01; break;
            case Encoder::green: state.decay += e.steps * 0.01; break;
            case Encoder::yellow: state.sustain += e.steps * 0.01; break;
            case Encoder::red: state.release += e.steps * 0.01; break;
          }
          break;
        }
        case 1: {
          switch (e.encoder) {
            case Encoder::blue: state.filter_attack += e.steps * 0.01; break;
            case Encoder::green: state.filter_decay += e.steps * 0.01; break;
            case Encoder::yellow: state.filter_sustain += e.steps * 0.01; break;
            case Encoder::red: state.filter_amount += e.steps * 0.01; break;
          }
          break;
        }
        case 2: {
          switch (e.encoder) {
            case Encoder::blue: state.lfo_speed += e.steps * 0.01; break;
            case Encoder::green: state.lfo_type += e.steps; break;
            case Encoder::yellow: state.lfo_attack += e.steps * 0.01; break;
            case Encoder::red: state.lfo_decay += e.steps * 0.01; break;
          }
          break;
        }
        case 3: {
          switch (e.encoder) {
            case Encoder::blue: state.lfo_pitch_amount += e.steps * 0.01; break;
            case Encoder::green: state.lfo_volume_amount += e.steps * 0.01; break;
            case Encoder::yellow: state.lfo_filter_amount += e.steps * 0.01; break;
            case Encoder::red: state.lfo_osc2_pitch_amount += e.steps * 0.01; break;
          }
          break;
        }
        default: break;
      }
    }
  };


  struct ModScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    void on_state_change(const State& s) noexcept override {}

    static constexpr std::array<const char*, 8> lfo_names = {"FLAT", "RAMP UP", "RAMP DN", "TRI",
                                                             "SQUARE", "SINE", "C2", "S5"};

    /// LFO shape over a few periods, faded in by the LFO attack and out by its decay
    void draw_lfo(skia::Canvas& ctx, skia::Rect r, const State& s)
    {
      gam::LFO<gam::phsInc::Loop, gam::Domain1> lfo;
      const int n = static_cast<int>(r.width() / 2);
      const float periods = 1.5f + 6 * s.lfo_speed;
      lfo.freq(periods / static_cast<float>(n));
      auto shape = static_cast<LfoShapes>(static_cast<int>(s.lfo_type));
      const float att = 0.05f + 0.4f * s.lfo_attack;
      const bool sustain = s.lfo_decay > 0.99f;
      const float dec = 0.1f + 0.9f * s.lfo_decay;
      skia::Path wave;
      skia::Path env;
      for (int k = 0; k <= n; k++) {
        float t = static_cast<float>(k) / static_cast<float>(n);
        float e = t < att ? t / att : sustain ? 1.f : std::max(0.f, 1.f - (t - att) / dec);
        float v = lfo_take_graphics(lfo, shape);
        // gam shapes are bipolar except constant
        float x = r.x() + static_cast<float>(k) * 2;
        float y = r.centerY() - v * e * (r.height() / 2 - 4);
        float ey = r.centerY() - e * (r.height() / 2 - 4);
        if (k == 0) {
          wave.moveTo(x, y);
          env.moveTo(x, ey);
        } else {
          wave.lineTo(x, y);
          env.lineTo(x, ey);
        }
      }
      auto dash = paints::stroke(ui::col::yellow.fade(0.5f), 1);
      ctx.drawPath(env, dash);
      ui::glow(ctx, wave, ui::col::green, 2, 6);
    }

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const int page = std::clamp(s.active_idx, 0, 3);
      static constexpr std::array<const char*, 4> pages = {"VOLUME ENV", "FILTER ENV", "LFO", "LFO TARGETS"};
      ui::background(ctx);
      ui::header(ctx, {.title = "NUKE", .sub = pages[static_cast<std::size_t>(page)], .page = page, .pages = "ABCD"});

      const auto graph = skia::Rect::MakeXYWH(4, 26, 312, 140);
      ui::panel(ctx, graph);
      ui::grid(ctx, graph, graph.width() / 12, graph.height() / 4);
      const auto box = graph.makeInset(10, 12);

      auto dur = [](float v, float mul = 1) { return ui::fmt_time(mul * envelope_stage_duration(v)); };
      auto pct = [](float v) { return fmt::format("{}", static_cast<int>(std::round(v * 100))); };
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
          // Height of the curve shows how far the envelope opens the filter
          auto fbox = box;
          fbox.fTop = box.bottom() - box.height() * std::max(0.08f, static_cast<float>(s.filter_amount));
          ui::adsr(ctx, fbox, s.filter_attack, s.filter_decay, s.filter_sustain, 0.15f, ui::col::yellow, true);
          ui::label(ctx, "FILTER OPENS BY AMOUNT", {box.right(), box.y()}, ui::col::dim, 8, anchors::top_right);
          auto [at, au] = dur(s.filter_attack);
          auto [dt, du] = dur(s.filter_decay, 4);
          auto st = pct(s.filter_sustain);
          auto am = pct(s.filter_amount);
          ui::readouts(ctx, 173, {{{at, au, s.filter_attack, "ATTACK"}, {dt, du, s.filter_decay, "DECAY"},
                                   {st, "%", s.filter_sustain, "SUSTAIN"}, {am, "%", s.filter_amount, "AMOUNT"}}});
          ui::footer(ctx, {"ATTACK", "DECAY", "SUSTAIN", "AMOUNT"});
        } break;
        case 2: {
          draw_lfo(ctx, box, s);
          auto sp = pct(s.lfo_speed);
          const char* type = lfo_names[static_cast<std::size_t>(std::clamp<int>(s.lfo_type, 0, 7))];
          auto at = pct(s.lfo_attack);
          std::string dc = s.lfo_decay > 0.99f ? std::string("HOLD") : pct(s.lfo_decay);
          ui::readouts(ctx, 173, {{{sp, "", s.lfo_speed, "SPEED"},
                                   {type, "", static_cast<float>(s.lfo_type) / 7.f, "SHAPE", false, true},
                                   {at, "", s.lfo_attack, "FADE IN"},
                                   {dc, "", s.lfo_decay, "FADE OUT"}}});
          ui::footer(ctx, {"SPEED", "SHAPE", "FADE IN", "FADE OUT"});
        } break;
        default: {
          // One row per target, bipolar for pitch
          const std::array<float, 4> amounts = {s.lfo_pitch_amount, s.lfo_volume_amount, s.lfo_filter_amount,
                                                s.lfo_osc2_pitch_amount};
          const std::array<const char*, 4> names = {"PITCH", "VOLUME", "FILTER", "OSC 2"};
          for (int i = 0; i < 4; i++) {
            const float y = box.y() + 4 + static_cast<float>(i) * 29;
            const bool bip = i == 0;
            const float v = bip ? (amounts[static_cast<std::size_t>(i)] + 1) / 2 : amounts[static_cast<std::size_t>(i)];
            ui::label(ctx, names[static_cast<std::size_t>(i)], {box.x() + 4, y + 6}, ui::col::enc[static_cast<std::size_t>(i)], 10,
                      anchors::middle_left);
            ui::hbar(ctx, skia::Rect::MakeXYWH(box.x() + 70, y + 2, 160, 8), v, i, bip);
            auto txt = bip ? fmt::format("{:+}", static_cast<int>(std::round(amounts[0] * 100)))
                           : pct(amounts[static_cast<std::size_t>(i)]);
            ui::seg_text(ctx, txt, {box.right() - 4, y - 1},
                         {.height = 14, .width = 7, .thickness = 1.9f, .color = ui::col::enc[static_cast<std::size_t>(i)]},
                         anchors::top_right);
          }
          // Little LFO preview so it's clear what's being routed
          draw_lfo(ctx, skia::Rect::MakeXYWH(10, 176, 300, 36), s);
          ui::footer(ctx, {"PITCH", "VOLUME", "FILTER", "OSC 2"});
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

} // namespace otto::engines::nuke
