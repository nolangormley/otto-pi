#include "piano_key_layer.hpp"
#include <span>

namespace otto {
  constexpr std::array<Key, 26> piano_keys{{
    Key::seq0,     Key::seq1,  Key::channel0, Key::seq2,  Key::channel1, Key::seq3,     Key::seq4,
    Key::channel2, Key::seq5,  Key::channel3, Key::seq6,  Key::channel4, Key::seq7,     Key::seq8,
    Key::channel5, Key::seq9,  Key::channel6, Key::seq10, Key::seq11,    Key::channel7, Key::seq12,
    Key::channel8, Key::seq13, Key::channel9, Key::seq14, Key::seq15,
  }};

  constexpr std::array<LEDColor, 4> octave_colors = {{
    led_colors::blue,
    led_colors::green,
    led_colors::yellow,
    led_colors::red,
  }};

  /// BEEPBOOP: the QMK firmware sends seq0..seq15 in pitch order, starting at C
  constexpr std::array<Key, 16> chromatic_keys{{
    Key::seq0, Key::seq1, Key::seq2,  Key::seq3,  Key::seq4,  Key::seq5,  Key::seq6,  Key::seq7,
    Key::seq8, Key::seq9, Key::seq10, Key::seq11, Key::seq12, Key::seq13, Key::seq14, Key::seq15,
  }};

  namespace {
    /// Lowest note of each layout: B2 on OTTO, C3 on BEEPBOOP
    constexpr int base_note(PianoLayout l) noexcept
    {
      return l == PianoLayout::chromatic ? 48 : 47;
    }

    std::span<const Key> keys_of(PianoLayout l) noexcept
    {
      if (l == PianoLayout::chromatic) return chromatic_keys;
      return piano_keys;
    }

    tl::optional<int> index_of(PianoLayout l, Key k)
    {
      auto keys = keys_of(l);
      const auto found = stdr::find(keys, k);
      if (found == keys.end()) return tl::nullopt;
      return found - keys.begin();
    }

    tl::optional<int> note_of(PianoLayout l, Key k, int octave = 0) noexcept
    {
      return index_of(l, k)                                         //
        .map([&](int i) { return base_note(l) + i + octave * 12; }) //
        .and_then([](int i) -> tl::optional<int> {
          if (i < 128 && i > 0) return i;
          return tl::nullopt;
        });
    }

    Key key_of(PianoLayout l, int note, int octave) noexcept
    {
      auto keys = keys_of(l);
      return keys[math::modulo(note - (base_note(l) + octave * 12), static_cast<int>(keys.size()))];
    }

  } // namespace

  void PianoKeyLayer::handle(KeyPress e) noexcept
  {
    if (e.key == Key::plus) {
      state_.octave++;
    } else if (e.key == Key::minus) {
      state_.octave--;
    } else if (auto note = note_of(layout_, e.key, state_.octave)) {
      key_notes_[index_of(layout_, e.key).value()] = *note;
      midi_.send_event(midi::NoteOn{.note = static_cast<uint8_t>(*note), .velocity = 0x40, .channel = 0});
    }
  }
  void PianoKeyLayer::handle(KeyRelease e) noexcept
  {
    if (auto idx = index_of(layout_, e.key)) {
      midi_.send_event(midi::NoteOff{.note = key_notes_[*idx], .velocity = 0x00, .channel = 0});
    }
  }
  void PianoKeyLayer::leds(LEDColorSet& output) noexcept
  {
    for (int i = 0; i < 128; i++) {
      Led led = *led_from(key_of(layout_, i, state_.octave));
      if (midi_.key_states()[i]) {
        output[led] = led_colors::white;
      }
    }
    output[Led::plus] = led_colors::inactive;
    output[Led::minus] = led_colors::inactive;

    if (state_.octave > 0) {
      output[Led::plus] = octave_colors[state_.octave - 1];
    } else if (state_.octave < 0) {
      output[Led::minus] = octave_colors[-state_.octave - 1];
    }
  }
} // namespace otto
