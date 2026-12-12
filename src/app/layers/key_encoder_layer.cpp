#include "key_encoder_layer.hpp"

#include "app/domains/graphics.hpp"

namespace otto {

  KeyEncoderLayer::KeyEncoderLayer(Conf conf, NavKeyMap& nav, IInputLayer& layers, IInputLayer& next,
                                   IInputLayer& octave)
    : conf_(conf), nav_(nav), layers_(layers), next_(next), octave_(octave)
  {
    active_ = conf_.enabled;
  }

  KeySet KeyEncoderLayer::key_mask() const noexcept
  {
    if (!conf_.enabled) return {};
    return key_groups::screens + Key::plus + Key::minus + Key::shift;
  }

  void KeyEncoderLayer::handle(KeyPress e) noexcept
  {
    // Everything runs on the graphics thread, like the navigator, so reading the current screen is safe
    GraphicsDomain::static_executor().execute([this, e] {
      switch (e.key) {
        case Key::shift:
          shift_ = true;
          next_.handle(e);
          return;
        case Key::plus:
        case Key::minus:
          if (shift_) {
            octave_.handle(e);
            return;
          }
          held_dir_ = e.key == Key::plus ? 1 : -1;
          held_since_ = chrono::clock::now();
          next_repeat_ = held_since_ + conf_.repeat_delay;
          step(held_dir_);
          return;
        default: break;
      }
      // A screen key. SHIFT + SYNTH opens the engine selector: leave SHIFT binds alone.
      if (shift_ && nav_.bound_screen(e.key, true) != nullptr) {
        next_.handle(e);
        return;
      }
      auto bound = nav_.bound_screen(e.key, false);
      bool is_current = bound != nullptr && bound == nav_.nav().current_screen();
      // An overlay's own key closes it; only SHIFT + that key is ours (the click)
      if (is_current && !shift_ && bound.screen->is_overlay()) is_current = false;
      if (!is_current) {
        next_.handle(e);
        return;
      }
      swallowed_ += e.key;
      if (shift_) {
        // A plain click: lift SHIFT around it, or screens would treat it as SHIFT + click
        auto click = click_for(selected());
        next_.handle(KeyRelease{{{Key::shift}}});
        layers_.handle(KeyPress{{{click}}});
        layers_.handle(KeyRelease{{{click}}});
        next_.handle(KeyPress{{{Key::shift}}});
      } else {
        selected_ = static_cast<Encoder>((static_cast<int>(selected()) + 1) % 4);
      }
    });
  }

  void KeyEncoderLayer::handle(KeyRelease e) noexcept
  {
    GraphicsDomain::static_executor().execute([this, e] {
      switch (e.key) {
        case Key::shift:
          shift_ = false;
          next_.handle(e);
          return;
        case Key::plus:
        case Key::minus:
          if ((e.key == Key::plus ? 1 : -1) == held_dir_) {
            held_dir_ = 0;
          } else {
            octave_.handle(e);
          }
          return;
        default:
          if (swallowed_.test(e.key)) {
            swallowed_ -= e.key;
            return;
          }
          next_.handle(e);
          return;
      }
    });
  }

  void KeyEncoderLayer::handle(EncoderEvent e) noexcept
  {
    next_.handle(e);
  }

  void KeyEncoderLayer::tick() noexcept
  {
    if (held_dir_ == 0) return;
    auto now = chrono::clock::now();
    if (now < next_repeat_) return;
    next_repeat_ = now + conf_.repeat_interval;
    // Speed up the longer the key is held: 1 step, then 2 after 1.5 s, then 5 after 3 s
    auto held = now - held_since_;
    int steps = held > 3s ? 5 : held > 1500ms ? 2 : 1;
    step(held_dir_ * steps);
  }

  void KeyEncoderLayer::step(int steps) noexcept
  {
    layers_.handle(EncoderEvent{{selected(), steps, true}});
  }

} // namespace otto
