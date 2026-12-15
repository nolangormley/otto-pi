#include <cmath>
#include <string>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "granular.hpp"

namespace otto::engines::granular {

  namespace {
    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }

    std::string_view name_of(const Name& n)
    {
      return {n.data()};
    }

    float wrap01(float x)
    {
      return x - std::floor(x);
    }

    /// Waveform overview of the source, with the spray range, the play position and the grains on top
    void draw_wave(skia::Canvas& ctx,
                   skia::Rect r,
                   const SourceState& ss,
                   const AudioState* audio,
                   float position,
                   float spray)
    {
      ui::panel(ctx, r);
      if (ss.source == nullptr) {
        ui::label(ctx, ss.failed ? "CAN'T READ THIS FILE" : "NO SOURCE", {r.centerX(), r.centerY()}, ui::col::red, 10,
                  anchors::center);
        return;
      }
      const float x0 = r.x() + 2;
      const float w = r.width() - 4;
      const float mid = r.centerY();
      const float half = r.height() / 2 - 3;

      // Spray range, which can wrap around the ends
      if (audio != nullptr && spray > 0.001f) {
        const auto band = ui::col::amber.fade(0.72f);
        auto span = [&](float a, float b) {
          ctx.drawRect(skia::Rect::MakeLTRB(x0 + a * w, r.y() + 1, x0 + b * w, r.bottom() - 1), paints::fill(band));
        };
        const float centre = wrap01(position + audio->scan_offset);
        const float lo = centre - spray;
        const float hi = centre + spray;
        if (2 * spray >= 1) {
          span(0, 1);
        } else {
          span(std::max(lo, 0.f), std::min(hi, 1.f));
          if (lo < 0) span(1 + lo, 1);
          if (hi > 1) span(0, hi - 1);
        }
      }

      skia::Path wave;
      const float step = w / peak_points;
      for (int i = 0; i < peak_points; i++) {
        const float x = x0 + (static_cast<float>(i) + 0.5f) * step;
        const float h = std::max(0.5f, static_cast<float>(ss.peaks[static_cast<std::size_t>(i)]) / 255.f * half);
        wave.moveTo(x, mid - h);
        wave.lineTo(x, mid + h);
      }
      ctx.drawPath(wave, paints::stroke(ui::col::mid, 1.2f));

      const float pos = audio != nullptr ? wrap01(position + audio->scan_offset) : position;
      skia::Path marker;
      marker.moveTo(x0 + pos * w, r.y() + 2);
      marker.lineTo(x0 + pos * w, r.bottom() - 2);
      ui::glow(ctx, marker, ui::col::amber, 1.5f, 5);

      if (audio == nullptr) return;
      for (int i = 0; i < audio->grains; i++) {
        const auto k = static_cast<std::size_t>(i);
        const float gx = x0 + static_cast<float>(audio->grain_pos[k]) / 65535.f * w;
        const float lvl = static_cast<float>(audio->grain_level[k]) / 255.f;
        // Spread the dots vertically by index so overlapping grains stay visible
        const float gy = mid + (static_cast<float>(i % 7) - 3.f) * half / 4.f;
        ctx.drawCircle(gx, gy, 1.5f + 2.5f * lvl, paints::fill(ui::col::scope.fade(0.5f - 0.5f * lvl)));
      }
    }
  } // namespace

  // ---- Main screen (SYNTH): where and how the grains are taken ----

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      const float d = static_cast<float>(e.steps) * 0.01f;
      switch (e.encoder) {
        case Encoder::blue: s.position = wrap01(s.position + d); break;
        case Encoder::green: s.size += d; break;
        case Encoder::yellow: s.density += d; break;
        case Encoder::red: s.spray += d; break;
      }
    }
  };

  struct MainScreen final : itc::Consumer<State, SourceState, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& ss = state<SourceState>();
      const auto& a = state<AudioState>();

      ui::background(ctx);
      ui::header(ctx, {.title = "GRAIN", .sub = ss.source ? name_of(ss.name) : "NO SOURCE"});

      draw_wave(ctx, skia::Rect::MakeXYWH(4, 26, 312, 84), ss, &a, s.position, spray_fraction(s.spray));

      const auto scope_box = skia::Rect::MakeXYWH(4, 114, 312, 52);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 13);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      const auto pos = pct(s.position);
      const auto [size, size_unit] = ui::fmt_time(grain_seconds(s.size));
      const float hz = density_hz(s.density);
      const auto dens = hz < 10 ? fmt::format("{:.1f}", hz) : fmt::format("{}", static_cast<int>(std::round(hz)));
      const auto spray = pct(s.spray);
      ui::readouts(ctx, 173,
                   {{{pos, "%", s.position, "POSITION"},
                     {size, size_unit, s.size, "SIZE"},
                     {dens, "/S", s.density, "DENSITY"},
                     {spray, "%", s.spray, "SPRAY"}}});
      ui::footer(ctx, {"POSITION", "SIZE", "DENSITY", "SPRAY"});
    }
  };

  ScreenWithHandler make_main_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<MainScreen>(c), .input = std::make_unique<MainHandler>(c)};
  }

  // ---- Mod screen (ENVELOPE): note envelope, scan and pitch spread ----

  struct ModHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(KeyPress e, State& s) noexcept final
    {
      // Click yellow: stop scanning
      if (e.key == Key::yellow_enc_click) s.scan = 0.5f;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      const float d = static_cast<float>(e.steps) * 0.01f;
      switch (e.encoder) {
        case Encoder::blue: s.attack += d; break;
        case Encoder::green: s.release += d; break;
        case Encoder::yellow: {
          // Make the stand-still point easy to hit with the keys
          const float before = s.scan;
          s.scan += d;
          if ((before < 0.5f && s.scan > 0.5f) || (before > 0.5f && s.scan < 0.5f)) s.scan = 0.5f;
        } break;
        case Encoder::red: s.spread += d; break;
      }
    }
  };

  struct ModScreen final : itc::Consumer<State, SourceState, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& ss = state<SourceState>();
      const auto& a = state<AudioState>();

      ui::background(ctx);
      ui::header(ctx, {.title = "GRAIN", .sub = "SHAPE"});

      const auto env_box = skia::Rect::MakeXYWH(4, 26, 154, 84);
      ui::panel(ctx, env_box);
      ui::grid(ctx, env_box, 154.f / 8, 14);
      ui::adsr(ctx, env_box.makeInset(6, 8), s.attack, 0, 1, s.release, ui::col::blue, true);

      const auto scope_box = skia::Rect::MakeXYWH(162, 26, 154, 84);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 154.f / 8, 14);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      draw_wave(ctx, skia::Rect::MakeXYWH(4, 114, 312, 52), ss, &a, s.position, spray_fraction(s.spray));

      const auto [atk, atk_unit] = ui::fmt_time(attack_seconds(s.attack));
      const auto [rel, rel_unit] = ui::fmt_time(release_seconds(s.release));
      const float sp = scan_speed(s.scan);
      const auto scan = std::abs(sp) < 0.005f ? std::string("HOLD") : fmt::format("{:+.2f}", sp);
      const float st = spread_semitones(s.spread);
      const auto spread = st < 0.05f ? std::string("0") : fmt::format("{:.1f}", st);
      ui::readouts(ctx, 173,
                   {{{atk, atk_unit, s.attack, "ATTACK"},
                     {rel, rel_unit, s.release, "RELEASE"},
                     {scan, std::abs(sp) < 0.005f ? "" : "X", s.scan, "SCAN", true},
                     {spread, "ST", s.spread, "SPREAD"}}});
      ui::footer(ctx, {"ATTACK", "RELEASE", "SCAN", "SPREAD"});
    }
  };

  ScreenWithHandler make_mod_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<ModScreen>(c), .input = std::make_unique<ModHandler>(c)};
  }

  // ---- Voices screen (VOICES): pick the source ----

  struct SourcesHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(KeyPress e, State& s) noexcept final
    {
      // Any click: look for new takes
      if (key_groups::enc_clicks[e.key]) s.rescan++;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      if (e.encoder == Encoder::blue || e.encoder == Encoder::green) {
        // The logic clamps this to the sources it found, and looks for new takes on the way
        s.source += e.steps;
        s.rescan++;
      }
    }
  };

  struct SourcesScreen final : itc::Consumer<State, SourceListState, SourceState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& list = state<SourceListState>();
      const auto& ss = state<SourceState>();
      ui::background(ctx);
      ui::header(ctx, {.title = "SOURCE", .sub = fmt::format("{} SOUNDS  {} {}", list.count - list.takes, list.takes, list.takes == 1 ? "TAKE" : "TAKES")});

      constexpr int rows = 6;
      constexpr float row_h = 17;
      const int n = list.count;
      if (n == 0) {
        ui::label(ctx, "NO WAV FILES IN DATA/GRANULAR OR DATA/TAPE/TAKES", {160, 70}, ui::col::red, 9, anchors::center);
      }
      const int first = std::clamp(static_cast<int>(s.source) - rows / 2, 0, std::max(0, n - rows));
      for (int i = first; i < std::min(n, first + rows); i++) {
        const auto k = static_cast<std::size_t>(i);
        const float y = 26 + static_cast<float>(i - first) * row_h;
        const bool sel = i == s.source;
        if (sel) ui::panel(ctx, skia::Rect::MakeXYWH(4, y, 312, row_h - 2), ui::col::panel_hi, 3);
        ui::seg_text(ctx, fmt::format("{}", i + 1), {10, y + 3},
                     {.height = 9, .width = 5, .thickness = 1.5f, .color = sel ? ui::col::amber : ui::col::dim});
        ui::label(ctx, name_of(list.names[k]), {34, y + row_h / 2 - 1}, sel ? ui::col::amber : ui::col::mid, 10,
                  anchors::middle_left);
        if (list.is_take[k] != 0) {
          ui::label(ctx, "TAPE", {310, y + row_h / 2 - 1}, ui::col::red, 8, anchors::middle_right);
        }
      }

      draw_wave(ctx, skia::Rect::MakeXYWH(4, 132, 312, 52), ss, nullptr, s.position, 0);
      if (ss.source != nullptr) {
        ui::label(ctx, fmt::format("{}  {:.1f} S", name_of(ss.name), ss.seconds), {6, 190}, ui::col::text, 9);
      }
      ui::label(ctx, "CLICK: LOOK FOR NEW TAKES", {314, 190}, ui::col::dim, 8, anchors::top_right);
      ui::footer(ctx, {"SOURCE", "SOURCE", "", ""});
    }
  };

  ScreenWithHandler make_sources_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<SourcesScreen>(c), .input = std::make_unique<SourcesHandler>(c)};
  }

} // namespace otto::engines::granular
