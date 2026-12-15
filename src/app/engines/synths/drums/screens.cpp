#include <string>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "drums.hpp"

namespace otto::engines::drums {

  namespace {
    int kit_count()
    {
      return static_cast<int>(KitLibrary::instance().entries().size());
    }

    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }

    std::string semitones(float tune)
    {
      const int st = static_cast<int>(std::round(tune * 12));
      return st == 0 ? std::string("0") : fmt::format("{:+}", st);
    }

    std::string_view pad_name(const Kit* kit, int pad)
    {
      if (kit == nullptr) return "";
      return kit->pads[static_cast<std::size_t>(pad)].name;
    }

    /// Flash brightness per pad, from the hit counters the audio thread publishes
    struct HitFlash {
      std::array<float, num_pads> level = {};
      std::array<std::uint16_t, num_pads> seen = {};

      void update(const AudioState& a) noexcept
      {
        for (std::size_t i = 0; i < num_pads; i++) {
          if (a.hits[i] != seen[i]) {
            seen[i] = a.hits[i];
            level[i] = 1.f;
          } else {
            level[i] *= 0.8f;
          }
        }
      }
    };

    /// The 12 pads laid out like one octave of the keyboard: naturals below, sharps above
    void draw_pads(skia::Canvas& ctx, const State& s, const Kit* kit, const HitFlash& flash, float top)
    {
      static constexpr std::array<int, 7> naturals = {0, 2, 4, 5, 7, 9, 11};
      static constexpr std::array<int, 5> sharps = {1, 3, 6, 8, 10};
      static constexpr std::array<float, 5> sharp_after = {0, 1, 3, 4, 5}; // natural index the sharp sits after
      constexpr float x0 = 6;
      constexpr float w = (320 - 2 * x0) / 7;
      constexpr float h = 30;
      constexpr float gap = 3;

      auto cell = [&](int pad, skia::Rect r, bool sharp) {
        const auto pi = static_cast<std::size_t>(pad);
        const bool sel = s.pad == pad;
        const float f = flash.level[pi];
        auto base = sharp ? ui::col::panel : ui::col::panel_hi;
        ui::panel(ctx, r, f > 0.05f ? ui::col::amber.fade(1.f - 0.85f * f) : base, 3);
        if (sel) {
          skia::Paint p;
          p.setAntiAlias(true);
          p.setStyle(skia::Paint::kStroke_Style);
          p.setStrokeWidth(1.5f);
          p.setColor(ui::col::amber);
          ctx.drawRoundRect(r.makeInset(0.75f, 0.75f), 3, 3, p);
        }
        std::string_view name = pad_name(kit, pad);
        float size = 8;
        while (size > 5.5f && ui::measure_label(name, size) > r.width() - 4) size -= 0.5f;
        const auto c = sel ? ui::col::amber : (f > 0.3f ? ui::col::text : ui::col::mid);
        ui::label(ctx, name, {r.centerX(), r.centerY() + 3}, c, size, anchors::center);
        ui::label(ctx, note_name(pad), {r.x() + 3, r.y() + 2}, ui::col::dim, 6);
      };

      for (std::size_t i = 0; i < naturals.size(); i++) {
        auto r = skia::Rect::MakeXYWH(x0 + static_cast<float>(i) * w + gap / 2, top + h + gap, w - gap, h);
        cell(naturals[i], r, false);
      }
      for (std::size_t i = 0; i < sharps.size(); i++) {
        const float cx = x0 + (sharp_after[i] + 1) * w;
        auto r = skia::Rect::MakeXYWH(cx - w * 0.45f, top, w * 0.9f, h);
        cell(sharps[i], r, true);
      }
    }
  } // namespace

  // ---- Main screen: kit + the selected pad ----

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      auto& pad = s.pads[static_cast<std::size_t>(static_cast<int>(s.pad))];
      switch (e.encoder) {
        case Encoder::blue: s.kit = std::clamp(s.kit + e.steps, 0, std::max(0, kit_count() - 1)); break;
        case Encoder::green: pad.tune += static_cast<float>(e.steps) / 12.f; break;
        case Encoder::yellow: pad.decay += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::red: pad.level += static_cast<float>(e.steps) * 0.02f; break;
      }
    }
  };

  struct MainScreen final : itc::Consumer<State, KitState, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const Kit* kit = state<KitState>().kit;
      flash_.update(state<AudioState>());

      ui::background(ctx);
      ui::header(ctx, {.title = "DRUMS", .sub = kit ? std::string_view(kit->name) : "NO KITS"});

      if (kit == nullptr) {
        ui::label(ctx, "NO DRUM KITS FOUND IN DATA/DRUMS", {160, 110}, ui::col::red, 10, anchors::center);
        ui::footer(ctx, {"KIT", "", "", ""});
        return;
      }

      draw_pads(ctx, s, kit, flash_, 27);

      const auto scope_box = skia::Rect::MakeXYWH(4, 97, 312, 36);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 18);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      const auto& pad = s.pads[static_cast<std::size_t>(static_cast<int>(s.pad))];
      ui::label(ctx, fmt::format("PAD {}  {}", note_name(s.pad), pad_name(kit, s.pad)), {6, 140}, ui::col::amber, 9);
      const int n = std::max(1, kit_count());
      const auto kit_num = fmt::format("{}", s.kit + 1);
      const auto tune = semitones(pad.tune);
      const auto decay = pad.decay >= 0.995f ? std::string("NAT") : pct(pad.decay);
      const auto level = pct(pad.level);
      ui::readouts(ctx, 173,
                   {{{kit_num, "", n > 1 ? static_cast<float>(s.kit) / static_cast<float>(n - 1) : 1.f, "KIT"},
                     {tune, "ST", (pad.tune + 1.f) / 2.f, "TUNE", true},
                     {decay, pad.decay >= 0.995f ? "" : "%", pad.decay, "DECAY"},
                     {level, "%", pad.level, "LEVEL"}}});
      ui::footer(ctx, {"KIT", "TUNE", "DECAY", "LEVEL"});
    }

  private:
    HitFlash flash_;
  };

  ScreenWithHandler make_main_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<MainScreen>(c), .input = std::make_unique<MainHandler>(c)};
  }

  // ---- Mod screen (ENVELOPE key): the kit's mix ----

  struct MixHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: s.volume += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::green: s.tone += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::yellow: s.drive += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::red: s.pad = math::modulo(s.pad + e.steps, num_pads); break;
      }
    }
  };

  struct MixScreen final : itc::Consumer<State, KitState, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const Kit* kit = state<KitState>().kit;
      flash_.update(state<AudioState>());

      ui::background(ctx);
      ui::header(ctx, {.title = "DRUMS", .sub = "MIX"});
      draw_pads(ctx, s, kit, flash_, 27);

      const auto scope_box = skia::Rect::MakeXYWH(4, 97, 312, 64);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 16);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      const float t = s.tone;
      std::string tone = "FLAT";
      if (t < 0.48f) tone = fmt::format("LP{}", static_cast<int>(std::round((0.48f - t) / 0.48f * 9)));
      if (t > 0.52f) tone = fmt::format("HP{}", static_cast<int>(std::round((t - 0.52f) / 0.48f * 9)));
      ui::readouts(ctx, 173,
                   {{{pct(s.volume), "%", s.volume, "VOLUME"},
                     {tone, "", t, "TONE", true},
                     {pct(s.drive), "%", s.drive, "DRIVE"},
                     {note_name(s.pad), "", static_cast<float>(s.pad) / (num_pads - 1), "PAD"}}});
      ui::footer(ctx, {"VOLUME", "TONE", "DRIVE", "PAD"});
    }

  private:
    HitFlash flash_;
  };

  ScreenWithHandler make_mod_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<MixScreen>(c), .input = std::make_unique<MixHandler>(c)};
  }

  // ---- Voices screen (VOICES key): kit browser ----

  struct KitsHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      if (e.encoder == Encoder::blue || e.encoder == Encoder::green) {
        s.kit = std::clamp(s.kit + e.steps, 0, std::max(0, kit_count() - 1));
      }
    }
  };

  struct KitsScreen final : itc::Consumer<State, KitState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& ks = state<KitState>();
      const auto& entries = KitLibrary::instance().entries();
      ui::background(ctx);
      ui::header(ctx, {.title = "KITS", .sub = fmt::format("{} FOUND", entries.size())});

      constexpr int rows = 7;
      constexpr float row_h = 18;
      const int n = static_cast<int>(entries.size());
      const int first = std::clamp(static_cast<int>(s.kit) - rows / 2, 0, std::max(0, n - rows));
      for (int i = first; i < std::min(n, first + rows); i++) {
        const float y = 27 + static_cast<float>(i - first) * row_h;
        const bool sel = i == s.kit;
        if (sel) ui::panel(ctx, skia::Rect::MakeXYWH(4, y, 312, row_h - 2), ui::col::panel_hi, 3);
        ui::seg_text(ctx, fmt::format("{}", i + 1), {10, y + 3},
                     {.height = 10, .width = 5, .thickness = 1.5f, .color = sel ? ui::col::amber : ui::col::dim});
        ui::label(ctx, entries[static_cast<std::size_t>(i)].name, {30, y + row_h / 2 - 1},
                  sel ? ui::col::amber : ui::col::mid, 10, anchors::middle_left);
      }

      if (const Kit* kit = ks.kit) {
        const float y = 158;
        ui::label(ctx, fmt::format("{}  /  {}  /  {:.1f} MB", kit->name, kit->license.empty() ? "?" : kit->license,
                                   static_cast<double>(kit->bytes) / 1e6),
                  {6, y}, ui::col::text, 9);
        // The source line can be long: wrap at about 60 characters
        std::string_view src = kit->source;
        float line_y = y + 14;
        while (!src.empty() && line_y < 215) {
          std::size_t len = std::min<std::size_t>(src.size(), 62);
          if (len < src.size()) {
            auto sp = src.substr(0, len).find_last_of(' ');
            if (sp != std::string_view::npos && sp > 30) len = sp + 1;
          }
          ui::label(ctx, src.substr(0, len), {6, line_y}, ui::col::dim, 8);
          src.remove_prefix(len);
          line_y += 12;
        }
      }
      ui::footer(ctx, {"KIT", "", "", ""});
    }
  };

  ScreenWithHandler make_kits_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<KitsScreen>(c), .input = std::make_unique<KitsHandler>(c)};
  }

} // namespace otto::engines::drums
