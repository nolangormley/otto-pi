#pragma once

#include "lib/util/smart_ptr.hpp"
#include "lib/util/visitor.hpp"
#include "lib/util/with_limits.hpp"

#include "app/drivers/midi_driver.hpp"
#include "app/input.hpp"
#include "app/layers.hpp"

namespace otto {
  /// How the piano keys are laid out on the hardware
  enum struct PianoLayout {
    /// OTTO hardware: seq keys are the white notes (B..D), channel keys the black notes
    otto,
    /// BEEPBOOP: one row of 16 keys, seq0..seq15 in pitch order C..D#' (white AND black keys).
    /// The channel keys sit on the FN layer and don't play notes.
    chromatic,
  };

#if defined(OTTO_CHROMATIC_PIANO_KEYS)
  inline constexpr PianoLayout default_piano_layout = PianoLayout::chromatic;
#else
  inline constexpr PianoLayout default_piano_layout = PianoLayout::otto;
#endif

  /// Key handler that sends midi events for the keyboard keys
  struct PianoKeyLayer final : IInputLayer, ILEDLayer {
    struct State {
      util::StaticallyBounded<int, -4, 4> octave = 0;
      DECL_VISIT(octave);
    };

    PianoKeyLayer(drivers::MidiController& midi, PianoLayout layout = default_piano_layout)
      : midi_(midi), layout_(layout)
    {}

    [[nodiscard]] KeySet key_mask() const noexcept override
    {
      const auto& keys = layout_ == PianoLayout::chromatic ? key_groups::seq : key_groups::piano;
      return keys + Key::plus + Key::minus;
    }

    [[nodiscard]] LedSet led_mask() const noexcept override
    {
      const auto& leds = layout_ == PianoLayout::chromatic ? led_groups::seq : led_groups::piano;
      return leds + Led::plus + Led::minus;
    }

    void leds(LEDColorSet& output) noexcept override;

    void handle(EncoderEvent) noexcept override {}
    void handle(KeyPress e) noexcept override;
    void handle(KeyRelease e) noexcept override;

  private:
    drivers::MidiController& midi_;
    PianoLayout layout_;
    std::array<std::uint8_t, 26> key_notes_ = {};
    State state_;
  };
} // namespace otto
