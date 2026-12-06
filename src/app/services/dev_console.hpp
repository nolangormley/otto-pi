#pragma once

#include <thread>

#include "app/input.hpp"
#include "app/services/runtime.hpp"

namespace otto::services {

  struct DevConsole {
    DevConsole(RuntimeController& runtime);

    /// Where the `key`, `press`, `release` and `enc` commands send input events
    void set_input_handler(IInputHandler* h) noexcept
    {
      input_ = h;
    }

  private:
    void run_command(util::string_ref);

    std::jthread thread;
    RuntimeController& rt;
    std::atomic<IInputHandler*> input_ = nullptr;
  };
} // namespace otto::services
