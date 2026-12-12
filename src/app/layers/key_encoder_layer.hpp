#pragma once

#include <atomic>

#include "lib/chrono.hpp"

#include "app/input.hpp"
#include "app/layers.hpp"
#include "app/layers/navigator.hpp"
#include "app/services/config.hpp"

namespace otto {

  /// Lets every screen be used without encoders (BEEPBOOP ships before its encoders are fitted).
  ///
  /// - PLUS / MINUS turn the *selected* encoder one step. Hold to repeat (it speeds up the longer you hold).
  /// - Press the key of the screen you are on again to select the next encoder (blue, green, yellow, red).
  /// - SHIFT + the key of the screen you are on clicks the selected encoder.
  /// - SHIFT + PLUS / MINUS changes the keyboard octave (what PLUS / MINUS did before).
  ///
  /// Real encoders keep working alongside. Set `/KeyEncoders/enabled` to false in the config to give
  /// PLUS / MINUS back to the octave.
  struct KeyEncoderLayer final : IInputLayer, ILEDLayer {
    struct Conf : Config<Conf> {
      static constexpr auto name = "KeyEncoders";
      bool enabled = true;
      chrono::duration repeat_delay = 350ms;
      chrono::duration repeat_interval = 60ms;
      DECL_VISIT(enabled, repeat_delay, repeat_interval);
    };

    /// @param layers   the whole stack, used to send the encoder events
    /// @param next     layer that gets the keys this one doesn't use (shift and screen keys)
    /// @param octave   layer that gets SHIFT + PLUS / MINUS
    KeyEncoderLayer(Conf conf, NavKeyMap& nav, IInputLayer& layers, IInputLayer& next, IInputLayer& octave);

    [[nodiscard]] KeySet key_mask() const noexcept override;
    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      return {};
    }
    void leds(LEDColorSet&) noexcept override {}

    void handle(KeyPress e) noexcept override;
    void handle(KeyRelease e) noexcept override;
    void handle(EncoderEvent e) noexcept override;

    /// Call once per frame from the graphics thread: drives key repeat.
    void tick() noexcept;

    /// The encoder PLUS / MINUS currently turn. Screens read this to highlight it.
    [[nodiscard]] static Encoder selected() noexcept
    {
      return selected_.load(std::memory_order_relaxed);
    }
    /// Whether keys stand in for the encoders (so screens should show which one is selected)
    [[nodiscard]] static bool active() noexcept
    {
      return active_.load(std::memory_order_relaxed);
    }

  private:
    void step(int steps) noexcept;

    Conf conf_;
    NavKeyMap& nav_;
    IInputLayer& layers_;
    IInputLayer& next_;
    IInputLayer& octave_;
    bool shift_ = false;
    /// Screen keys whose press was used here, so their release must not reach the navigator
    KeySet swallowed_;
    int held_dir_ = 0;
    chrono::time_point held_since_;
    chrono::time_point next_repeat_;
    inline static std::atomic<Encoder> selected_ = Encoder::blue;
    inline static std::atomic<bool> active_ = false;
  };

} // namespace otto
