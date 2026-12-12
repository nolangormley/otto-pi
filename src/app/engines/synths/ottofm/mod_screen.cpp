#include <string>

#include <choreograph/Choreograph.h>
#include <fmt/format.h>

#include "lib/util/with_limits.hpp"

#include "lib/graphics/adsr.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"

#include "app/engines/synths/ottofm/state.hpp"
#include "app/input.hpp"
#include "app/services/config.hpp"
#include "app/services/graphics.hpp"
#include "app/services/ui_manager.hpp"

#include "ottofm.hpp"
#include "fm_draw.hpp"
#include "widgets.hpp"

namespace otto::engines::ottofm {

  struct ModHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return (key_groups::enc_clicks | key_groups::pages) + Key::shift;
    }

    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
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
          if (!state.shift) {
            state.current_op().envelope.attack += e.steps * 0.01;
          } else {
            for (auto& op : state.operators) op.envelope.attack += e.steps * 0.01;
          }
        } break;
        case Encoder::green: {
          if (!state.shift) {
            state.current_op().envelope.decay += e.steps * 0.01;
          } else {
            for (auto& op : state.operators) op.envelope.decay += e.steps * 0.01;
          }
        } break;
        case Encoder::yellow: {
          if (!state.shift) {
            state.current_op().envelope.sustain += e.steps * 0.01;
          } else {
            for (auto& op : state.operators) op.envelope.sustain += e.steps * 0.01;
          }
        } break;
        case Encoder::red: {
          if (!state.shift) {
            state.current_op().envelope.release += e.steps * 0.01;
          } else {
            for (auto& op : state.operators) op.envelope.release += e.steps * 0.01;
          }
        } break;
      }
    }
  };

  struct ModScreen final : itc::Consumer<State, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void on_state_change(const State& s) noexcept override {}
    void on_state_change(const AudioState&) noexcept override {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& audio = state<AudioState>();
      const int cur = s.cur_op_idx;
      const auto& env = s.operators[static_cast<std::size_t>(cur)].envelope;
      const char page_letter = static_cast<char>('A' + draw::page_of(cur));
      const auto sub = fmt::format("OPERATOR {}{}", page_letter, s.shift ? " + ALL" : "");

      ui::background(ctx);
      ui::header(ctx, {.title = "ENV", .sub = sub, .page = draw::page_of(cur), .pages = "ABCD"});

      // Algorithm, small, to show which operator this is
      const auto alg_box = skia::Rect::MakeXYWH(4, 26, 50, 140);
      ui::panel(ctx, alg_box);
      draw::algorithm(ctx, alg_box.makeInset(4, 8), s.algorithm_idx, cur, audio.activity);

      // Envelopes: the selected one big, the others faint behind it
      const auto graph = skia::Rect::MakeXYWH(58, 26, 258, 140);
      ui::panel(ctx, graph);
      ui::grid(ctx, graph, graph.width() / 8, graph.height() / 4);
      const auto curve_box = graph.makeInset(8, 10);
      for (int i = 0; i < 4; i++) {
        if (i == cur) continue;
        const auto& e = s.operators[static_cast<std::size_t>(i)].envelope;
        ui::adsr(ctx, curve_box, e.attack, e.decay, e.sustain, e.release,
                 draw::op_colors[static_cast<std::size_t>(i)].fade(s.shift ? 0.2f : 0.65f), false);
      }
      ui::adsr(ctx, curve_box, env.attack, env.decay, env.sustain, env.release,
               draw::op_colors[static_cast<std::size_t>(cur)], true, audio.stage[static_cast<std::size_t>(cur)]);

      // Readouts
      auto [at, au] = ui::fmt_time(envelope_stage_duration(env.attack));
      auto [dt, du] = ui::fmt_time(envelope_stage_duration(env.decay));
      auto st = fmt::format("{}", static_cast<int>(std::round(env.sustain * 100)));
      auto [rt, ru] = ui::fmt_time(envelope_stage_duration(env.release));
      ui::readouts(ctx, 173,
                   {{{at, au, env.attack, "ATTACK"},
                     {dt, du, env.decay, "DECAY"},
                     {st, "%", env.sustain, "SUSTAIN"},
                     {rt, ru, env.release, "RELEASE"}}});

      ui::footer(ctx, {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"});
    }

    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      return led_groups::pages;
    }

    void leds(LEDColorSet& colors) noexcept override
    {
      const auto& s = state<State>();
      for (int op = 0; op < 4; op++) {
        auto led = std::array{Led::page_d, Led::page_c, Led::page_b, Led::page_a}[static_cast<std::size_t>(op)];
        colors[led] = LEDColor::from_skia(draw::op_colors[static_cast<std::size_t>(op)].dim(op == s.cur_op_idx ? 0 : 0.5f));
      }
    }
  };

  ScreenWithHandler make_mod_screen(itc::Context& ctx)
  {
    return {
      .screen = std::make_unique<ModScreen>(ctx),
      .input = std::make_unique<ModHandler>(ctx),
    };
  }


} // namespace otto::engines::ottofm
