#include "voice_manager.hpp"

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

namespace otto::voices {

  struct Handler final : LogicDomain, InputReducer<VoicesState>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks + Key::shift;
    }

    void reduce(EncoderEvent e, VoicesState& state) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: {
          state.play_mode += pm_divider(e);
        } break;
        case Encoder::green: {
          switch (state.play_mode) {
            case PlayMode::poly: state.rand += e.steps * 0.01f; break;
            case PlayMode::mono: state.sub += e.steps * 0.01f; break;
            case PlayMode::unison: state.detune += e.steps * 0.01f; break;
            case PlayMode::duo: state.interval += interval_divider(e); break;
          }
        } break;
        case Encoder::yellow: {
          state.portamento += e.steps * 0.01;
        } break;
        case Encoder::red: {
          if (e.steps < 0 && !state.legato && !state.retrig) break;
          if (e.steps > 0 && state.legato && state.retrig) break;
          if (e.steps > 0 && state.legato) {
            state.retrig = !state.retrig;
          } else if (e.steps < 0 && !state.legato) {
            state.retrig = !state.retrig;
          }
          state.legato = !state.legato;
        } break;
      }
    }

  private:
    otto::util::EventDivider<4> pm_divider;
    otto::util::EventDivider<4> interval_divider;
  };

  static std::string aux_setting(PlayMode pm) noexcept
  {
    switch (pm) {
      case PlayMode::poly: return "RANDOM";
      case PlayMode::mono: return "SUB OSC";
      case PlayMode::unison: return "DETUNE";
      case PlayMode::duo: return "INTERVAL";
    };
    return "";
  }



  static std::string playmode_string(PlayMode pm) noexcept
  {
    switch (pm) {
      case PlayMode::poly: return "POLY";
      case PlayMode::mono: return "MONO";
      case PlayMode::unison: return "UNISON";
      case PlayMode::duo: return "DUO";
    };
    return "";
  }

  struct VoicesScreen final : itc::Consumer<VoicesState>, ScreenBase {
    using Consumer::Consumer;

    void on_state_change(const VoicesState& s) noexcept override {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const int mode = static_cast<int>(s.play_mode.index());
      const auto pm = magic_enum::enum_value<PlayMode>(static_cast<std::size_t>(mode));
      ui::background(ctx);
      ui::header(ctx, {.title = "VOICES", .sub = playmode_string(pm)});

      // Play modes
      for (int i = 0; i < 4; i++) {
        const bool sel = i == mode;
        const auto r = skia::Rect::MakeXYWH(4, 26 + static_cast<float>(i) * 48, 96, 44);
        ui::panel(ctx, r, sel ? ui::col::blue : ui::col::panel);
        auto name = playmode_string(magic_enum::enum_value<PlayMode>(static_cast<std::size_t>(i)));
        ui::label(ctx, name, {r.x() + 10, r.centerY()}, sel ? ui::col::bg : ui::col::mid, 13, anchors::middle_left);
        // How many voices each mode plays with
        static constexpr std::array<int, 4> counts = {6, 1, 6, 2};
        for (int v = 0; v < counts[static_cast<std::size_t>(i)]; v++) {
          ctx.drawCircle(r.right() - 9 - static_cast<float>(v % 3) * 8, r.centerY() - 4 + static_cast<float>(v / 3) * 8, 2.5f,
                         paints::fill(sel ? ui::col::bg : ui::col::dim));
        }
      }

      auto row = [&](float y, int enc, std::string_view name, std::string_view value, float bar, bool bipolar = false) {
        const auto r = skia::Rect::MakeXYWH(104, y, 212, 60);
        ui::panel(ctx, r);
        const auto c = ui::col::enc[static_cast<std::size_t>(enc)];
        ui::label(ctx, name, {r.x() + 10, r.y() + 8}, c, 9);
        ui::seg_text(ctx, value, {r.right() - 10, r.y() + 8}, {.height = 20, .width = 10, .thickness = 2.4f, .color = c},
                     anchors::top_right);
        ui::hbar(ctx, skia::Rect::MakeXYWH(r.x() + 10, r.bottom() - 16, r.width() - 20, 6), bar, enc, bipolar);
      };

      // Mode setting
      switch (pm) {
        case PlayMode::poly: row(26, 1, "RANDOM", fmt::format("{}", static_cast<int>(std::round(s.rand * 100))), s.rand); break;
        case PlayMode::mono: row(26, 1, "SUB OSC", fmt::format("{}", static_cast<int>(std::round(s.sub * 100))), s.sub); break;
        case PlayMode::unison:
          row(26, 1, "DETUNE", fmt::format("{}", static_cast<int>(std::round(s.detune * 100))), s.detune);
          break;
        case PlayMode::duo:
          row(26, 1, "INTERVAL", s.interval == 0 ? std::string("0") : fmt::format("{:+}", static_cast<int>(s.interval)),
              (static_cast<float>(s.interval) + 12.f) / 24.f, true);
          break;
      }
      row(90, 2, "GLIDE", fmt::format("{}", static_cast<int>(std::round(s.portamento * 100))), s.portamento);

      // Legato
      const auto lr = skia::Rect::MakeXYWH(104, 154, 212, 60);
      ui::panel(ctx, lr);
      ui::label(ctx, "LEGATO", {lr.x() + 10, lr.y() + 8}, ui::col::red, 9);
      const int leg = static_cast<int>(s.legato) + 2 * static_cast<int>(s.retrig);
      static constexpr std::array<const char*, 4> opts = {"OFF", "ENV", "GLIDE", "BOTH"};
      for (int i = 0; i < 4; i++) {
        const auto o = skia::Rect::MakeXYWH(lr.x() + 10 + static_cast<float>(i) * 49, lr.y() + 26, 45, 24);
        const bool on = i == leg;
        ui::panel(ctx, o, on ? ui::col::red : ui::col::enc_dark[3], 3);
        ui::label(ctx, opts[static_cast<std::size_t>(i)], {o.centerX(), o.centerY() + 0.5f}, on ? ui::col::bg : ui::col::red, 9,
                  anchors::center);
      }

      ui::footer(ctx, {"MODE", aux_setting(pm), "GLIDE", "LEGATO"});
    }
  };

  ScreenWithHandler make_voices_screen(itc::Context& ctx)
  {
    return {
      .screen = std::make_unique<VoicesScreen>(ctx),
      .input = std::make_unique<Handler>(ctx),
    };
  }

} // namespace otto::voices
