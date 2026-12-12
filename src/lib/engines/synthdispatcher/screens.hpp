#pragma once

#include <functional>
#include <memory>

#include "lib/util/eventdivider.hpp"

#include "lib/engine.hpp"
#include "lib/engines/synthdispatcher/state.hpp"
#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/graphics.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/anim.hpp"
#include "lib/skia/skia.hpp"
#include "lib/graphics/ui.hpp"
#include "lib/widget.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"
#include "app/services/logic_thread.hpp"

namespace otto {

  // SELECTOR SCREEN //

  struct DispatcherSelectorScreen final : itc::Consumer<SynthDispatcherState>,
                                          ScreenBase,
                                          itc::Receiver<EncoderEvent>,
                                          itc::Sender<SynthDispatcherCommand> {
    using Consumer::Consumer;

    DispatcherSelectorScreen(itc::Context& c) : Consumer(c), Receiver(c), Sender(c) {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      auto state = this->state();
      auto active_idx = state.active_engine;
      anim_active.set_target(float(active_idx));
      ui::background(ctx);
      ui::header(ctx, {.title = "ENGINE", .sub = "PICK A SYNTH"});
      const auto list = skia::Rect::MakeXYWH(4, 26, 312, 192);
      ui::panel(ctx, list);
      // Highlight bar in the middle; the list scrolls under it
      const auto bar = skia::Rect::MakeXYWH(14, list.centerY() - 20, 292, 40);
      ui::panel(ctx, bar, ui::col::panel_hi);
      ctx.drawRoundRect(bar, 4, 4, paints::stroke(ui::col::amber, 1.5f));
      ctx.save();
      ctx.clipRect(list);
      for (int i = 0; i < state.all_engines.size(); i++) {
        auto& metadata = state.all_engines[i];
        float dist = std::clamp(std::abs(float(i) - anim_active), 0.f, 1.f);
        auto color = ui::col::amber.mix(ui::col::dim, dist);
        auto y = list.centerY() + (float(i) - anim_active) * 44.f;
        std::string name = metadata.name.c_str();
        for (auto& ch : name) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        ui::seg_text(ctx, name, {list.centerX(), y}, {.height = 20, .width = 11, .thickness = 2.6f, .color = color},
                     anchors::center);
      }
      ctx.restore();
      ui::footer(ctx, {"ENGINE", "", "", ""});
    }

    void receive(EncoderEvent e) noexcept override
    {
      switch (e.encoder) {
        case Encoder::blue: {
          int diff = divider(e);
          int index = state().active_engine + diff;
          if (diff != 0) send(synth_dispatcher_cmd::SelectEngine{index});
        } break;
        default: break;
      }
    }
    util::EventDivider<6> divider;
    skia::Anim<float> anim_active = {0, 0.25f};
  };

  // PROXIES //

  struct DispatcherMainScreen final : itc::Consumer<SynthDispatcherState>, ScreenBase {
    using Consumer::Consumer;

    DispatcherMainScreen(itc::Context& c) : Consumer(c) {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      if (auto scr = state().main_screen; scr != nullptr) scr.screen->draw(ctx);
    }
    
    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      if (auto scr = state().main_screen; scr != nullptr) return scr.screen->led_mask();
      return {};
    }
    
    void leds(LEDColorSet& colors) noexcept override {
      if (auto scr = state().main_screen; scr != nullptr) scr.screen->leds(colors);
    }
  };

  struct DispatcherModScreen final : itc::Consumer<SynthDispatcherState>, ScreenBase {
    using Consumer::Consumer;

    DispatcherModScreen(itc::Context& c) : Consumer(c) {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      if (auto scr = state().mod_screen; scr != nullptr) scr.screen->draw(ctx);
    }
    
    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      if (auto scr = state().mod_screen; scr != nullptr) return scr.screen->led_mask();
      return {};
    }
    
    void leds(LEDColorSet& colors) noexcept override {
      if (auto scr = state().mod_screen; scr != nullptr) scr.screen->leds(colors);
    }
  };

  struct DispatcherVoicesScreen final : itc::Consumer<SynthDispatcherState>, ScreenBase {
    using Consumer::Consumer;

    DispatcherVoicesScreen(itc::Context& c) : Consumer(c) {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      if (auto scr = state().voices_screen; scr != nullptr) scr.screen->draw(ctx);
    }
    
    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      if (auto scr = state().voices_screen; scr != nullptr) return scr.screen->led_mask();
      return {};
    }
    
    void leds(LEDColorSet& colors) noexcept override {
      if (auto scr = state().voices_screen; scr != nullptr) scr.screen->leds(colors);
    }
  };

  // Handlers //

  /// Stands in for the engine's handler while engines are being switched (the dispatcher state has no
  /// screens then). Without it, a key or encoder event during the switch dereferenced a null handler.
  inline IInputLayer& or_null_layer(IInputLayer* layer) noexcept
  {
    struct NullLayer final : IInputLayer {
      void handle(KeyPress) noexcept override {}
      void handle(KeyRelease) noexcept override {}
      void handle(EncoderEvent) noexcept override {}
      [[nodiscard]] KeySet key_mask() const noexcept override
      {
        return {};
      }
    };
    static NullLayer null_layer;
    return layer != nullptr ? *layer : null_layer;
  }

  struct DispatcherMainHandler final : LogicDomain,
                                       itc::Consumer<SynthDispatcherState>,
                                       EventHandlerProxy<DispatcherMainHandler, KeyPress, KeyRelease, EncoderEvent>,
                                       IInputLayer {
    using EventHandlerProxy::handle;

    DispatcherMainHandler(itc::Context& c) : Consumer(c) {}

    IInputLayer& proxy_target() const
    {
      return or_null_layer(state().main_screen.input);
    }
    KeySet key_mask() const noexcept override
    {
      return proxy_target().key_mask();
    };
  };

  struct DispatcherModHandler final : LogicDomain,
                                      itc::Consumer<SynthDispatcherState>,
                                      EventHandlerProxy<DispatcherModHandler, KeyPress, KeyRelease, EncoderEvent>,
                                      IInputLayer {
    using EventHandlerProxy::handle;

    DispatcherModHandler(itc::Context& c) : Consumer(c) {}

    IInputLayer& proxy_target() const
    {
      return or_null_layer(state().mod_screen.input);
    }
    KeySet key_mask() const noexcept override
    {
      return proxy_target().key_mask();
    };
  };

  struct DispatcherVoicesHandler final : LogicDomain,
                                         itc::Consumer<SynthDispatcherState>,
                                         EventHandlerProxy<DispatcherVoicesHandler, KeyPress, KeyRelease, EncoderEvent>,
                                         IInputLayer {
    using EventHandlerProxy::handle;

    DispatcherVoicesHandler(itc::Context& c) : Consumer(c) {}

    IInputLayer& proxy_target() const
    {
      return or_null_layer(state().voices_screen.input);
    }
    KeySet key_mask() const noexcept override
    {
      return proxy_target().key_mask();
    };
  };

  inline ScreenWithHandler make_synthdispatcher_main_screen(itc::Context& c)
  {
    return {
      .screen = std::make_unique<DispatcherMainScreen>(c),
      .input = std::make_unique<DispatcherMainHandler>(c),
    };
  }

  inline ScreenWithHandler make_synthdispatcher_mod_screen(itc::Context& c)
  {
    return {
      .screen = std::make_unique<DispatcherModScreen>(c),
      .input = std::make_unique<DispatcherModHandler>(c),
    };
  }

  inline ScreenWithHandler make_synthdispatcher_voices_screen(itc::Context& c)
  {
    return {
      .screen = std::make_unique<DispatcherVoicesScreen>(c),
      .input = std::make_unique<DispatcherVoicesHandler>(c),
    };
  }

} // namespace otto
