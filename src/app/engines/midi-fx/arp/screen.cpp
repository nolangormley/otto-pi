#include <algorithm>
#include <string>

#include <choreograph/Choreograph.h>
#include <fmt/format.h>

#include "lib/util/eventdivider.hpp"
#include "lib/util/with_limits.hpp"

#include "lib/itc/itc.hpp"
#include "lib/skia/anim.hpp"
#include "lib/skia/skia.hpp"
#include "lib/widget.hpp"
#include "lib/graphics/ui.hpp"

#include "app/input.hpp"
#include "app/services/config.hpp"
#include "app/services/graphics.hpp"
#include "app/services/ui_manager.hpp"

#include "arp.hpp"
#include "widgets.hpp"

namespace otto::engines::arp {

  util::string_ref display(PlayMode pm) noexcept
  {
    switch (pm) {
      case PlayMode::up: return "UP";
      case PlayMode::down: return "DOWN";
      case PlayMode::updown: return "UP/DOWN";
      case PlayMode::downup: return "DOWN/UP";
      case PlayMode::updowninc: return "UP/DOWN INC.";
      case PlayMode::downupinc: return "DOWN/UP INC.";
      case PlayMode::manual: return "MANUAL";
      case PlayMode::chord: return "CHORD";
      case PlayMode::random: return "RANDOM";
    };
    OTTO_UNREACHABLE();
  }
  util::string_ref display(OctaveMode om) noexcept
  {
    switch (om) {
      case OctaveMode::standard: return "STANDARD";
      case OctaveMode::octaveup: return "+1";
      case OctaveMode::doubleoctaveup: return "+2";
      case OctaveMode::octaveupunison: return "+1 UNISON";
      case OctaveMode::fifthunison: return "FIFTH";
      case OctaveMode::octavedownup: return "-1 & +1";
      case OctaveMode::multiply: return "TWICE";
    };
    OTTO_UNREACHABLE();
  }

  struct Handler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks | key_groups::pages;
    }

    // TODO: Move this to the dispatcher!
    void reduce(KeyPress e, State& state) noexcept final
    {
      switch (e.key) {
        case Key::blue_enc_click: [[fallthrough]];
        case Key::green_enc_click: [[fallthrough]];
        case Key::yellow_enc_click: [[fallthrough]];
        case Key::red_enc_click: state.active = !state.active; break;
        case Key::page_a: state.page = 0; break;
        case Key::page_b: state.page = 1; break;
        default: break;
      }
    }

    void reduce(EncoderEvent e, State& state) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: {
          state.playmode += pm_divider(e);
        } break;
        case Encoder::green: {
          state.octavemode += om_divider(e);
        } break;
        case Encoder::yellow: {
          state.tempo += e.steps;
        } break;
        case Encoder::red: {
          if (state.page == 1) {
            state.note_length += e.steps * 0.01;
          } else {
            state.rate += rate_divider(e);
          }
        } break;
      }
    }

  private:
    otto::util::EventDivider<4> pm_divider;
    otto::util::EventDivider<4> om_divider;
    otto::util::EventDivider<4> rate_divider;
  };

  struct Screen final : itc::Consumer<State>, ScreenBase {
    using Consumer::Consumer;

    static constexpr float fade_in_time = 0.15f;
    static constexpr float hold_time = 1.f;
    static constexpr float fade_back_time = 0.4f;

    PlayMode old_playmode = PlayMode::up;
    skia::KeyValueFade<float> blue_fade = {fade_in_time, hold_time, fade_back_time};

    OctaveMode old_octavemode = OctaveMode::standard;
    skia::KeyValueFade<float> green_fade = {fade_in_time, hold_time, fade_back_time};

    // int old_subdivision = 1;
    // Subdivision subdivision_widget;
    int old_tempo = 120;
    skia::KeyValueFade<float> yellow_fade = {fade_in_time, hold_time, fade_back_time};

    float old_note_length = 0.3;
    NoteLength note_length_widget;
    skia::KeyValueFade<float> red_fade = {fade_in_time, hold_time, fade_back_time};

    VisualDots visual_dots;

    Screen(itc::Context& c) : Consumer(c)
    {
      // Insert notes to visualize
      visual_dots.notes.push_back({44, 0});
      visual_dots.notes.push_back({40, 1});
      visual_dots.notes.push_back({47, 2});
    }

    void on_state_change(const State& s) noexcept override
    {
      // Playmode
      if (old_playmode != s.playmode) {
        blue_fade.trigger();
        old_playmode = s.playmode;
        visual_dots.playmode_func_ = play_modes::func(s.playmode);
      }
      // Octavemode
      if (old_octavemode != s.octavemode) {
        green_fade.trigger();
        old_octavemode = s.octavemode;
        visual_dots.octavemode_func_ = octave_modes::func(s.octavemode);
      }
      // Subdivision
      // if (old_subdivision != s.subdivision) {
      //   yellow_fade.trigger();
      //   subdivision_widget.num_dots_ = s.subdivision;
      //   old_subdivision = s.subdivision;
      // }
      if (old_tempo != s.tempo) {
        yellow_fade.trigger();
        old_tempo = s.tempo;
      }
      // Note length
      if (old_note_length != s.note_length) {
        red_fade.trigger();
        note_length_widget.length_ = s.note_length;
        old_note_length = s.note_length;
      }
      visual_dots.update_dots();
    }

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state();
      const bool on = s.active;
      ui::background(ctx);
      ui::header(ctx, {.title = "ARP", .sub = on ? "ON" : "OFF", .page = s.page, .pages = "AB"});

      // Pattern: one column per step, one dot per note
      const auto pat = skia::Rect::MakeXYWH(4, 26, 312, 128);
      ui::panel(ctx, pat);
      ui::grid(ctx, pat, 30, 32);
      skia::saved(ctx, [&] {
        // update_dots lays the pattern out for y 65..175; move it into the panel
        ctx.translate(0, -26);
        for (auto& [p, special] : visual_dots.dots_coords) {
          const auto c = ui::col::amber;
          (void) special;
          ctx.drawCircle(p.x(), p.y(), 6, paints::fill(c.fade(on ? 0.7f : 0.9f)));
          ctx.drawCircle(p.x(), p.y(), 3.5f, paints::fill(on ? c : ui::col::dim));
        }
      });
      if (!on) {
        // Stamp it, so it's obvious nothing will play
        const auto stamp = skia::Rect::MakeXYWH(pat.centerX() - 46, pat.centerY() - 16, 92, 32);
        ui::panel(ctx, stamp, ui::col::bg, 4);
        ctx.drawRoundRect(stamp, 4, 4, paints::stroke(ui::col::red, 2));
        ui::seg_text(ctx, "OFF", {stamp.centerX(), stamp.centerY()},
                     {.height = 18, .width = 10, .thickness = 2.4f, .color = ui::col::red}, anchors::center);
        ui::label(ctx, ui::key_focus() >= 0 ? "SHIFT + ARP TURNS IT ON" : "CLICK AN ENCODER TO TURN IT ON",
                  {pat.centerX(), stamp.bottom() + 8}, ui::col::dim, 8, anchors::top_center);
      }

      auto tempo = fmt::format("{}", static_cast<int>(s.tempo));
      const auto& rate = rates[static_cast<std::size_t>(static_cast<int>(s.rate))];
      auto len = fmt::format("{}", static_cast<int>(std::round(s.note_length * 100)));
      const bool length_page = s.page == 1;
      const ui::Readout last = length_page
                                 ? ui::Readout{len, "%", s.note_length, "LENGTH"}
                                 : ui::Readout{rate.name, "", static_cast<float>(s.rate) / 5.f, "RATE", false, true};
      ui::readouts(ctx, 162,
                   {{{display(s.playmode).c_str(), "", static_cast<float>(s.playmode.index()) / 8.f, "STYLE", false, true},
                     {display(s.octavemode).c_str(), "", static_cast<float>(s.octavemode.index()) / 6.f, "OCTAVE", false, true},
                     {tempo, "BPM", (static_cast<float>(s.tempo) - 40.f) / 260.f, "TEMPO"},
                     last}});
      ui::footer(ctx, {"STYLE", "OCTAVE", "TEMPO", length_page ? "LENGTH" : "RATE"});
    }
  };

  ScreenWithHandler make_screen(itc::Context& chan)
  {
    return {
      .screen = std::make_unique<Screen>(chan),
      .input = std::make_unique<Handler>(chan),
    };
  }

} // namespace otto::engines::arp
