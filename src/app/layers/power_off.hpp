#pragma once

#include <atomic>

#include "lib/chrono.hpp"
#include "lib/skia/skia.hpp"

#include "app/input.hpp"
#include "app/services/config.hpp"
#include "app/services/runtime.hpp"

namespace otto {

  /// What the power-off screen shows
  enum struct PowerOffStage : int { none, saving, done };

  /// Hold SHIFT + MASTER for `hold_time` to save everything and switch the device off.
  ///
  /// Sits in front of the layer stack and passes every event on, so both keys keep their normal use.
  /// When the hold time passes, it stops OTTO with `ExitCode::power_off`. The service manager then
  /// powers the Pi off (see beepboop-otto.service).
  struct PowerOffChord final : IInputHandler {
    struct Conf : Config<Conf> {
      static constexpr auto name = "PowerOff";
      chrono::duration hold_time = 3s;
      DECL_VISIT(hold_time);
    };

    PowerOffChord(Conf conf, services::RuntimeController& rt, IInputHandler& next);

    void handle(KeyPress e) noexcept override;
    void handle(KeyRelease e) noexcept override;
    void handle(EncoderEvent e) noexcept override;

    /// Call once per frame from the graphics thread: checks the hold time.
    void tick() noexcept;

    [[nodiscard]] static PowerOffStage stage() noexcept
    {
      return stage_.load(std::memory_order_relaxed);
    }
    static void set_stage(PowerOffStage s) noexcept
    {
      stage_.store(s, std::memory_order_relaxed);
    }

    /// Draw the full-screen power-off message for `stage()`. Does nothing while the stage is `none`.
    static void draw(skia::Canvas& ctx) noexcept;

  private:
    Conf conf_;
    services::RuntimeController& rt_;
    IInputHandler& next_;
    /// Written and read on the graphics thread only
    bool shift_ = false;
    bool master_ = false;
    chrono::time_point held_since_;
    inline static std::atomic<PowerOffStage> stage_ = PowerOffStage::none;
  };

} // namespace otto
