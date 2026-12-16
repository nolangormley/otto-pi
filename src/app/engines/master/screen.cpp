#include "lib/util/with_limits.hpp"

#include <numbers>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/util/gpio_line.hpp"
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
        switch (e.encoder) {
          case Encoder::blue: state.volume += util::narrow(e.steps) * 0.01f; break;
          case Encoder::green:
            if (e.steps != 0) state.speaker = e.steps > 0;
            break;
          default: break;
        }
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

      const bool speaker = state().speaker;
      ui::label(ctx, speaker ? "SPEAKER ON" : "SPEAKER OFF", {92, 202}, speaker ? ui::col::green : ui::col::red, 10,
                anchors::top_center);

      // Output
      const auto scope_box = skia::Rect::MakeXYWH(180, 34, 136, 150);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 34, 25);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 6));
      ui::label(ctx, "OUT", {scope_box.x() + 6, scope_box.y() + 5}, ui::col::dim, 8);

      ui::footer(ctx, {"VOLUME", "SPEAKER", "", ""});
    }
  };

  struct Logic final : ILogic, itc::Producer<MasterState> {
    Logic(itc::Context& ctx, drivers::IAudioMixer& mixer, const SpeakerConf& conf) : Producer(ctx), mixer_(mixer)
    {
      if (conf.line >= 0) speaker_switch_ = util::GpioLine(conf.gpio_chip, conf.line);
    }

    void on_state_change(const MasterState& state) noexcept override
    {
      mixer_.set_volume(state.volume);
      speaker_switch_.pull_low(!state.speaker);
    }

    drivers::IAudioMixer& mixer_;
    util::GpioLine speaker_switch_;
  };

  Master Master::make(itc::Context& ctx, drivers::IAudioMixer& mixer, SpeakerConf speaker_conf)
  {
    return {
      .logic = std::make_unique<Logic>(ctx, mixer, speaker_conf),
      .screen =
        {
          std::make_unique<MasterScreen>(ctx),
          std::make_unique<MasterScreen::Handler>(ctx),
        },
    };
  }

} // namespace otto::engines::master
