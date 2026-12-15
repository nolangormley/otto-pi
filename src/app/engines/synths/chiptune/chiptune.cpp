#include "chiptune.hpp"

#include "lib/engine.hpp"
#include "lib/itc/itc.hpp"
#include "lib/voices/voice_manager.hpp"

namespace otto::engines::chiptune {

  struct Logic final : ILogic, itc::Producer<State> {
    using Producer::Producer;

    Logic(itc::Context& c) : Producer(c), voices_logic(voices::make_voices_logic(c)) {}

  private:
    std::unique_ptr<ILogic> voices_logic;
  };

  std::unique_ptr<ILogic> make_logic(itc::Context& c)
  {
    return std::make_unique<Logic>(c);
  }

  ScreenWithHandler make_voices_screen(itc::Context& c)
  {
    return voices::make_voices_screen(c);
  }

} // namespace otto::engines::chiptune
