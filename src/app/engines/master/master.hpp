#pragma once

#include "lib/util/with_limits.hpp"

#include "lib/engine.hpp"
#include "lib/graphics.hpp"
#include "lib/itc/state/producer.hpp"

#include "app/drivers/audio_driver.hpp"
#include "app/services/config.hpp"

namespace otto::engines::master {

  struct MasterState {
    // 1 matches the output gain before the volume is first touched (the driver starts at full)
    util::Bounded<float, util::bounds<0, 1>> volume = 1;
    /// The built-in speaker. Off mutes the speaker amp; the headphone jack keeps playing.
    bool speaker = true;
    DECL_VISIT(volume, speaker);
  };

  /// The GPIO line wired to the speaker amp's shutdown pin (MAX98357A SD): low mutes it,
  /// high impedance lets it play. `line` below 0 means no switch is wired.
  struct SpeakerConf : Config<SpeakerConf> {
    static constexpr auto name = "Speaker";
    std::string gpio_chip = "/dev/gpiochip0";
    int line = -1;
    DECL_VISIT(gpio_chip, line);
  };

  struct Master {
    std::unique_ptr<ILogic> logic;
    ScreenWithHandler screen;

    static Master make(itc::Context& ctx, drivers::IAudioMixer&, SpeakerConf speaker_conf);
  };

} // namespace otto::engines::master
