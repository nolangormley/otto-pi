#include "lib/util/with_limits.hpp"

#include <numbers>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/widget.hpp"

#include "app/domains/logic.hpp"
#include "app/drivers/audio_driver.hpp"

#include "master.hpp"

namespace otto::engines::master {

  /// Big arc dial in the encoder's colour, with a glow on the lit part
  inline void dial(skia::Canvas& ctx, skia::Point c, float r, float value, skia::Color col)
  {
    const float start = 135;
    const float sweep = 270;
    const auto box = skia::Rect::MakeXYWH(c.x() - r, c.y() - r, 2 * r, 2 * r);
    skia::Path track;
    track.addArc(box, start, sweep);
    auto tp = paints::stroke(col.fade(0.82f), 6);
    ctx.drawPath(track, tp);
    skia::Path lit;
    lit.addArc(box, start, sweep * std::clamp(value, 0.f, 1.f));
    ui::glow(ctx, lit, col, 6, 13);
    // Ticks
    for (int i = 0; i <= 10; i++) {
      float a = (start + sweep * static_cast<float>(i) / 10.f) * std::numbers::pi_v<float> / 180.f;
      float r1 = r + 8;
      float r2 = r + (i % 5 == 0 ? 14 : 11);
      ctx.drawLine(c.x() + r1 * std::cos(a), c.y() + r1 * std::sin(a), c.x() + r2 * std::cos(a),
                   c.y() + r2 * std::sin(a), paints::stroke(ui::col::dim, 1.5f));
    }
  }

  struct MasterScreen : ScreenBase, itc::Consumer<MasterState> {
    struct Handler : LogicDomain, InputReducer<MasterState>, IInputLayer {
      using InputReducer::InputReducer;

      [[nodiscard]] KeySet key_mask() const noexcept override
      {
        return key_groups::enc_clicks;
      }

      void reduce(EncoderEvent e, MasterState& state) noexcept override
      {
        state.volume += util::narrow(e.steps) * 0.01f;
      }
    };

    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const float v = state().volume;
      ui::background(ctx);
      ui::header(ctx, {.title = "MASTER", .sub = "OUTPUT"});
      dial(ctx, {92, 116}, 56, v, ui::col::blue);
      ui::seg_text(ctx, fmt::format("{}", static_cast<int>(std::round(v * 100))), {92, 116},
                   {.height = 24, .width = 12, .thickness = 2.8f, .color = ui::col::blue}, anchors::center);
      ui::label(ctx, "VOLUME", {92, 186}, ui::col::dim, 9, anchors::top_center);

      // Output
      const auto scope_box = skia::Rect::MakeXYWH(180, 34, 136, 150);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 34, 25);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 6));
      ui::label(ctx, "OUT", {scope_box.x() + 6, scope_box.y() + 5}, ui::col::dim, 8);

      if (const int mv = ui::status().battery_mv.load(std::memory_order_relaxed); mv > 0) {
        const int pct = ui::battery_percent(mv);
        ui::label(ctx, fmt::format("BATTERY {:.2f} V  {}%", static_cast<float>(mv) / 1000.f, pct),
                  {scope_box.centerX(), scope_box.bottom() + 4}, ui::battery_color(pct), 9, anchors::top_center);
      }

      ui::footer(ctx, {"VOLUME", "", "", ""});
    }
  };

  struct Logic final : ILogic, itc::Producer<MasterState> {
    Logic(itc::Context& ctx, drivers::IAudioMixer& mixer) : Producer(ctx), mixer_(mixer) {}

    void on_state_change(const MasterState& state) noexcept override
    {
      mixer_.set_volume(state.volume);
    }

    drivers::IAudioMixer& mixer_;
  };

  Master Master::make(itc::Context& ctx, drivers::IAudioMixer& mixer)
  {
    return {
      .logic = std::make_unique<Logic>(ctx, mixer),
      .screen =
        {
          std::make_unique<MasterScreen>(ctx),
          std::make_unique<MasterScreen::Handler>(ctx),
        },
    };
  }

} // namespace otto::engines::master
