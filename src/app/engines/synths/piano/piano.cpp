#include "piano.hpp"

#include "lib/itc/itc.hpp"

namespace otto::engines::piano {

  /// Loads the selected instrument off the audio thread
  struct Logic final : ILogic, itc::Producer<State, InstrumentState> {
    Logic(itc::Context& c) : Producer(c)
    {
      // Find the instruments now, so the screens can list them
      (void) InstrumentLibrary::instance();
      load(Producer<State>::state().instrument);
    }

    void on_state_change(const State& s) noexcept override
    {
      if (s.instrument != Producer<InstrumentState>::state().index) load(s.instrument);
    }

  private:
    void load(int index)
    {
      auto& lib = InstrumentLibrary::instance();
      const int n = static_cast<int>(lib.entries().size());
      if (n == 0) return;
      index = std::clamp(index, 0, n - 1);
      const Instrument* inst = lib.get(index);
      Producer<InstrumentState>::commit([&](InstrumentState& is) {
        is.instrument = inst;
        is.index = index;
      });
    }
  };

  std::unique_ptr<ILogic> make_logic(itc::Context& c)
  {
    return std::make_unique<Logic>(c);
  }

} // namespace otto::engines::piano
