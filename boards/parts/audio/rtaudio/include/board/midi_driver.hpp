#pragma once

#include <memory>

#include <RtMidi.h>

#include "lib/util/algorithm.hpp"

#include "lib/logging.hpp"
#include "lib/midi.hpp"

#include "app/services/audio.hpp"

namespace otto {

  struct RtMidiDriver {
    RtMidiDriver(drivers::MidiController& midi) : midi_(midi)
    {
      // MIDI is optional: a machine without an ALSA sequencer (/dev/snd/seq), e.g.
      // a container or a minimal Pi image, should still boot, just without MIDI.
      try {
        midi_in_ptr_ = std::make_unique<RtMidiIn>(RtMidi::Api::UNSPECIFIED, "OTTO");
      } catch (RtMidiError& e) {
        LOGW("MIDI disabled: {}", e.getMessage());
        return;
      }
      auto& midi_in_ = *midi_in_ptr_;
      midi_in_.openVirtualPort("OTTO in");
      for (auto i = 0U; i < midi_in_.getPortCount(); i++) {
        auto port = midi_in_.getPortName(i);
        LOGI("Found midi port {}", port);
        if (should_connect_to(port)) {
          midi_in_.openPort(i, "OTTO input");
          LOGI("Connected to midi port {}", port);
        }
      }

      midi_in_.setCallback(
        [](double timestamp, std::vector<std::uint8_t>* message, void* userdata) {
          auto& self = *static_cast<RtMidiDriver*>(userdata);
          try {
            auto e = midi::from_bytes(*message);
            self.midi_.send_event(e);
          } catch (std::exception& e) {
            LOGW("{}", e.what());
          }
        },
        this);
    }

    static bool should_connect_to(std::string_view port_name)
    {
      return !util::starts_with(port_name, "Midi Through:Midi Through");
    }

  private:
    drivers::MidiController& midi_;
    std::unique_ptr<RtMidiIn> midi_in_ptr_;
  };
} // namespace otto
