#include "power_off.hpp"

#include "lib/graphics/ui.hpp"

#include "app/domains/graphics.hpp"

namespace otto {

  PowerOffChord::PowerOffChord(Conf conf, services::RuntimeController& rt, IInputHandler& next)
    : conf_(conf), rt_(rt), next_(next)
  {}

  void PowerOffChord::handle(KeyPress e) noexcept
  {
    if (e.key == Key::shift || e.key == Key::master) {
      GraphicsDomain::static_executor().execute([this, key = e.key] {
        bool was_down = shift_ && master_;
        (key == Key::shift ? shift_ : master_) = true;
        if (!was_down && shift_ && master_) held_since_ = chrono::clock::now();
      });
    }
    next_.handle(e);
  }

  void PowerOffChord::handle(KeyRelease e) noexcept
  {
    if (e.key == Key::shift || e.key == Key::master) {
      GraphicsDomain::static_executor().execute([this, key = e.key] { (key == Key::shift ? shift_ : master_) = false; });
    }
    next_.handle(e);
  }

  void PowerOffChord::handle(EncoderEvent e) noexcept
  {
    next_.handle(e);
  }

  void PowerOffChord::tick() noexcept
  {
    if (!shift_ || !master_ || stage() != PowerOffStage::none) return;
    if (chrono::clock::now() - held_since_ < conf_.hold_time) return;
    LOGI("SHIFT + MASTER held: saving and powering off");
    set_stage(PowerOffStage::saving);
    rt_.request_stop(services::ExitCode::power_off);
  }

  void PowerOffChord::draw(skia::Canvas& ctx) noexcept
  {
    const auto s = stage();
    if (s == PowerOffStage::none) return;
    ui::background(ctx);
    const float cx = skia::width / 2;
    const float cy = skia::height / 2;
    if (s == PowerOffStage::saving) {
      ui::seg_text(ctx, "SAVING", {cx, cy}, {.height = 24, .color = ui::col::amber}, anchors::center);
      ui::label(ctx, "DO NOT SWITCH OFF YET", {cx, cy + 34}, ui::col::mid, 11, anchors::center);
    } else {
      ui::seg_text(ctx, "OK TO", {cx, cy - 18}, {.height = 24, .color = ui::col::green}, anchors::center);
      ui::seg_text(ctx, "SWITCH OFF", {cx, cy + 18}, {.height = 24, .color = ui::col::green}, anchors::center);
    }
  }

} // namespace otto
