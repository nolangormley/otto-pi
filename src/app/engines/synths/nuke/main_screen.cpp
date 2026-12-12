#include <string>

#include <choreograph/Choreograph.h>
#include <fmt/format.h>

#include "lib/util/eventdivider.hpp"
#include "lib/util/tweaks.hpp"
#include "lib/util/with_limits.hpp"

#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"
#include "lib/graphics/ui.hpp"

#include "app/input.hpp"
#include "app/services/config.hpp"
#include "app/services/graphics.hpp"
#include "app/services/ui_manager.hpp"

#include "nuke.hpp"
#include "widgets.hpp"

namespace otto::engines::nuke {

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
        case Key::page_a: state.mode = 0; break;
        case Key::page_b: state.mode = 1; break;
        case Key::page_c: state.mode = 2; break;
        case Key::page_d: state.mode = 3; break;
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
      switch (e.encoder) {
        case Encoder::blue: state.osc2_pitch += e.steps * 0.002; break;
        case Encoder::green: state.osc_mix += e.steps * 0.01; break;
        case Encoder::yellow: state.cutoff += e.steps * 0.01; break;
        case Encoder::red: state.resonance += e.steps * 0.01; break;
      }
    }

  private:
    otto::util::EventDivider<4> divider;
  };

  struct MainScreen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    void on_state_change(const State& s) noexcept override {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      static constexpr std::array<const char*, 4> modes = {"PLAIN", "RING MOD", "SYNC", "AM"};
      const int mode = std::clamp<int>(s.mode, 0, 3);
      ui::background(ctx);
      ui::header(ctx, {.title = "NUKE", .sub = modes[static_cast<std::size_t>(mode)], .page = mode, .pages = "ABCD"});

      // Live output
      const auto scope_box = skia::Rect::MakeXYWH(4, 26, 312, 48);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 24);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      // Osc 2: what it means depends on the mode
      std::string osc2;
      switch (mode) {
        case 2: osc2 = fmt::format("X{:.2f}", 1.f + s.osc2_pitch * 2.f); break;
        case 3: osc2 = fmt::format("{}", static_cast<int>(std::pow(2.f, 10.f * s.osc2_pitch))); break;
        default: {
          float oct = -3.f + 6.f * s.osc2_pitch;
          osc2 = std::abs(oct) < 0.05f ? std::string("0.0") : fmt::format("{:+.1f}", oct);
        } break;
      }
      const std::array<float, 4> vals = {s.osc2_pitch, s.osc_mix, s.cutoff, s.resonance};
      const std::array<std::string, 4> text = {
        osc2,
        fmt::format("{}", static_cast<int>(std::round(s.osc_mix * 100))),
        fmt::format("{}", static_cast<int>(std::round(s.cutoff * 100))),
        fmt::format("{}", static_cast<int>(std::round(s.resonance * 100))),
      };
      const std::array<const char*, 4> names = {mode == 3 ? "OSC2 HZ" : mode == 2 ? "OSC2 RATIO" : "OSC2 OCT",
                                                "MIX", "CUTOFF", "RESO"};
      for (int i = 0; i < 4; i++) {
        const auto ui_ = static_cast<std::size_t>(i);
        const float cx = 40 + static_cast<float>(i) * 80;
        ui::label(ctx, names[ui_], {cx, 80}, ui::col::enc[ui_], 9, anchors::top_center);
        ui::ladder(ctx, skia::Rect::MakeXYWH(cx - 12, 93, 24, 84), vals[ui_], i, 12);
        ui::seg_text(ctx, text[ui_], {cx, 184},
                     {.height = 16, .width = 8, .thickness = 2.1f, .color = ui::col::enc[ui_]}, anchors::top_center);
      }

      ui::footer(ctx, {"OSC 2", "MIX", "CUTOFF", "RESO"});
    }
  };

  ScreenWithHandler make_main_screen(itc::Context& chan)
  {
    return {
      .screen = std::make_unique<MainScreen>(chan),
      .input = std::make_unique<MainHandler>(chan),
    };
  }

} // namespace otto::engines::nuke
