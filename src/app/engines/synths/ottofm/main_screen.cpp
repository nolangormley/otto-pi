#include <string>

#include <choreograph/Choreograph.h>
#include <fmt/format.h>

#include "lib/util/eventdivider.hpp"
#include "lib/util/with_limits.hpp"

#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"
#include "lib/graphics/ui.hpp"

#include "app/input.hpp"
#include "app/services/config.hpp"
#include "app/services/graphics.hpp"
#include "app/services/ui_manager.hpp"

#include "ottofm.hpp"
#include "fm_draw.hpp"
#include "widgets.hpp"

namespace otto::engines::ottofm {

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return (key_groups::enc_clicks | key_groups::pages) + Key::shift;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
        // Operators are counted from the bottom
        case Key::page_a: state.cur_op_idx = 3; break;
        case Key::page_b: state.cur_op_idx = 2; break;
        case Key::page_c: state.cur_op_idx = 1; break;
        case Key::page_d: state.cur_op_idx = 0; break;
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
      switch (e.encoder) {
        case Encoder::blue: {
          state.algorithm_idx += divider(e);
        } break;
        case Encoder::green: {
          if (!state.shift) {
            state.current_op().ratio_idx += e.steps;
          } else {
            state.current_op().detune += e.steps * 0.01f;
          }
        } break;
        case Encoder::yellow: {
          if (!state.shift) {
            state.current_op().level += e.steps * 0.01f;
          } else {
            for (auto& op : state.operators) op.level += e.steps * 0.01f;
          }
        } break;
        case Encoder::red: {
          if (!state.shift) {
            state.current_op().shape += e.steps * 0.01;
          } else {
            for (auto& op : state.operators) op.shape += e.steps * 0.01;
          }
        } break;
      }
    }

  private:
    otto::util::EventDivider<4> divider;
  };

  struct MainScreen final : itc::Consumer<State, AudioState>, ScreenBase {
    using Consumer::Consumer;

    MainScreen(itc::Context& c) : Consumer(c) {}

    void on_state_change(const AudioState& s) noexcept override {}
    void on_state_change(const State& s) noexcept override {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = Consumer<State>::state();
      const auto& audio = Consumer<AudioState>::state();
      ui::background(ctx);
      ui::header(ctx, {.title = "FM", .sub = "OPERATORS", .page = draw::page_of(s.cur_op_idx), .pages = "ABCD"});

      // Algorithm
      const auto alg_box = skia::Rect::MakeXYWH(4, 26, 92, 192);
      ui::panel(ctx, alg_box);
      ui::label(ctx, "ALGO", {10, 31}, ui::col::dim, 8);
      ui::seg_text(ctx, fmt::format("{:02}", s.algorithm_idx + 1), {alg_box.right() - 6, 30},
                   {.height = 12, .width = 6.5f, .thickness = 1.8f, .color = ui::col::blue}, anchors::top_right);
      draw::algorithm(ctx, skia::Rect::MakeXYWH(14, 50, 76, 162), s.algorithm_idx, s.cur_op_idx, audio.activity);

      // Live output
      const auto scope_box = skia::Rect::MakeXYWH(100, 26, 216, 38);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 27, 19);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 2));

      // Operators, top (page A) to bottom
      for (int row = 0; row < 4; row++) {
        const int op_idx = 3 - row;
        const auto& op = s.operators[static_cast<std::size_t>(op_idx)];
        const bool sel = op_idx == s.cur_op_idx;
        const auto r = skia::Rect::MakeXYWH(100, 68 + static_cast<float>(row) * 38, 216, 35);
        ui::panel(ctx, r, sel ? ui::col::panel_hi : ui::col::panel);
        if (sel) ctx.drawRoundRect(r.makeInset(0.75f, 0.75f), 4, 4, paints::stroke(ui::col::amber, 1.5f));
        const auto opc = draw::op_colors[static_cast<std::size_t>(op_idx)];
        char page[2] = {static_cast<char>('A' + row), 0};
        ui::label(ctx, page, {r.x() + 10, r.centerY()}, sel ? ui::col::amber : opc.mix(ui::col::bg, 0.3f), 13,
                  anchors::center);

        // Ratio (or detune while shift is held)
        const auto ratio = fractions[static_cast<std::size_t>(op.ratio_idx)];
        const bool show_detune = s.shift && sel;
        std::string val = show_detune ? fmt::format("{:+.2f}", static_cast<float>(op.detune)) : ratio.to_string();
        ui::seg_text(ctx, val, {r.x() + 22, r.y() + 7},
                     {.height = 14, .width = 7, .thickness = 2,
                      .color = sel ? ui::col::green : ui::col::mid});
        ui::label(ctx, show_detune ? "DETUNE" : "RATIO", {r.x() + 22, r.bottom() - 4}, ui::col::dim, 7,
                  anchors::bottom_left);
        if (!show_detune && std::abs(op.detune) > 0.005f) {
          ui::label(ctx, fmt::format("{:+.2f}", static_cast<float>(op.detune)), {r.x() + 82, r.bottom() - 4}, ui::col::dim, 7,
                    anchors::bottom_right);
        }

        // Level
        const auto lvl = skia::Rect::MakeXYWH(r.x() + 92, r.y() + 11, 62, 6);
        if (sel || s.shift) {
          ui::hbar(ctx, lvl, op.level, 2);
        } else {
          ui::panel(ctx, lvl, ui::col::ghost, 3);
          ui::panel(ctx, skia::Rect::MakeXYWH(lvl.x(), lvl.y(), std::max(6.f, lvl.width() * op.level), 6),
                    ui::col::mid, 3);
        }
        ui::label(ctx, fmt::format("LEVEL {:>3}", static_cast<int>(std::round(op.level * 100))),
                  {lvl.x(), r.bottom() - 4}, ui::col::dim, 7, anchors::bottom_left);

        // Shape
        const auto wave_box = skia::Rect::MakeXYWH(r.right() - 52, r.y() + 6, 44, r.height() - 12);
        draw::wave(ctx, wave_box, op.shape, sel || s.shift ? ui::col::red : ui::col::mid);
      }

      ui::footer(ctx, {"ALGO", s.shift ? "DETUNE" : "RATIO", s.shift ? "ALL LVL" : "LEVEL",
                       s.shift ? "ALL SHP" : "SHAPE"});
    }

    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      return led_groups::pages;
    }

    void leds(LEDColorSet& colors) noexcept override
    {
      const auto& s = Consumer<State>::state();
      for (int op = 0; op < 4; op++) {
        auto led = std::array{Led::page_d, Led::page_c, Led::page_b, Led::page_a}[static_cast<std::size_t>(op)];
        colors[led] = LEDColor::from_skia(draw::op_colors[static_cast<std::size_t>(op)].dim(op == s.cur_op_idx ? 0 : 0.7f));
      }
    }
  };

  ScreenWithHandler make_main_screen(itc::Context& ctx)
  {
    return {
      .screen = std::make_unique<MainScreen>(ctx),
      .input = std::make_unique<MainHandler>(ctx),
    };
  }

} // namespace otto::engines::ottofm
