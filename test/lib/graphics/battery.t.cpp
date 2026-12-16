#include "testing.t.hpp"

#include "lib/graphics/ui.hpp"

using namespace otto;

TEST_CASE ("battery_percent") {
  REQUIRE(ui::battery_percent(5000) == 0);
  REQUIRE(ui::battery_percent(6400) == 0);
  REQUIRE(ui::battery_percent(7500) == 50);
  REQUIRE(ui::battery_percent(8300) == 100);
  REQUIRE(ui::battery_percent(8400) == 100);
  int last = -1;
  for (int mv = 6000; mv <= 8600; mv += 20) {
    const int pct = ui::battery_percent(mv);
    REQUIRE(pct >= last);
    REQUIRE(pct <= 100);
    last = pct;
  }
}
