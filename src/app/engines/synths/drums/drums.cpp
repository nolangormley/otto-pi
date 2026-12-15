#include "drums.hpp"

#include "lib/itc/itc.hpp"
#include "lib/util/change_checker.hpp"

namespace otto::engines::drums {

  /// Loads the selected kit (off the audio thread) and makes the selected pad follow the pads being played.
  struct Logic final : ILogic, itc::Producer<State, KitState>, itc::Consumer<AudioState> {
    Logic(itc::Context& c) : Producer(c), Consumer(c)
    {
      // Find the kits now, so the screens can list them
      (void) KitLibrary::instance();
      load(Producer<State>::state().kit);
    }

    void on_state_change(const State& s) noexcept override
    {
      if (s.kit != Producer<KitState>::state().index) load(s.kit);
    }

    void on_state_change(const AudioState& a) noexcept override
    {
      if (a.last_pad >= 0 && a.last_pad != Producer<State>::state().pad) {
        Producer<State>::commit([&](State& s) { s.pad = a.last_pad; });
      }
    }

  private:
    void load(int index)
    {
      auto& lib = KitLibrary::instance();
      const int n = static_cast<int>(lib.entries().size());
      if (n == 0) return;
      index = std::clamp(index, 0, n - 1);
      const Kit* kit = lib.get(index);
      Producer<KitState>::commit([&](KitState& ks) {
        ks.kit = kit;
        ks.index = index;
      });
    }
  };

  std::unique_ptr<ILogic> make_logic(itc::Context& c)
  {
    return std::make_unique<Logic>(c);
  }

} // namespace otto::engines::drums
