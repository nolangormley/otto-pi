#include <string>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/itc/itc.hpp"
#include "lib/skia/skia.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "piano.hpp"

namespace otto::engines::piano {

  namespace {
    int instrument_count()
    {
      return static_cast<int>(InstrumentLibrary::instance().entries().size());
    }

    std::string pct(float v)
    {
      return fmt::format("{}", static_cast<int>(std::round(v * 100)));
    }

    constexpr bool is_black(int note) noexcept
    {
      const int pc = note % 12;
      return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }

    /// Note levels from the audio thread, held a little on screen so short notes still show
    struct KeyGlow {
      std::array<float, 128> level = {};

      void update(const AudioState& a) noexcept
      {
        for (std::size_t i = 0; i < level.size(); i++) {
          const float target = std::min(1.f, static_cast<float>(a.level[i]) / 255.f * 2.f);
          level[i] = std::max(target, level[i] * 0.75f);
        }
      }
    };

    /// The 88 keys, A0 to C8, lit by how loud each note sounds. `transpose` shifts which key lights up, so the
    /// keyboard shows the pitch that sounds.
    void draw_keyboard(skia::Canvas& ctx, const KeyGlow& glow, int transpose, skia::Rect r)
    {
      constexpr int lo = 21;
      constexpr int hi = 108;
      constexpr int whites = 52;
      const float w = r.width() / whites;
      ui::panel(ctx, r.makeOutset(2, 2));

      auto lit = [&](int note) {
        const int n = note - transpose;
        return n >= 0 && n < 128 ? glow.level[static_cast<std::size_t>(n)] : 0.f;
      };

      skia::Paint p;
      p.setAntiAlias(true);
      int wi = 0;
      for (int n = lo; n <= hi; n++) {
        if (is_black(n)) continue;
        auto k = skia::Rect::MakeXYWH(r.x() + static_cast<float>(wi) * w + 0.5f, r.y(), w - 1, r.height());
        const float l = lit(n);
        p.setColor(l > 0.02f ? ui::col::amber.mix(ui::col::mid, 1.f - l) : (n == 60 ? ui::col::mid : ui::col::dim));
        ctx.drawRoundRect(k, 1, 1, p);
        wi++;
      }
      wi = 0;
      for (int n = lo; n <= hi; n++) {
        if (!is_black(n)) {
          wi++;
          continue;
        }
        const float x = r.x() + static_cast<float>(wi) * w - w * 0.35f;
        auto k = skia::Rect::MakeXYWH(x, r.y(), w * 0.7f, r.height() * 0.6f);
        const float l = lit(n);
        p.setColor(l > 0.02f ? ui::col::amber.mix(ui::col::panel, 1.f - l) : ui::col::bg);
        ctx.drawRect(k, p);
      }
    }

    std::string_view layer_name(int layer, int layers)
    {
      if (layers <= 1) return "ONE LAYER";
      if (layer == 0) return "SOFT";
      if (layer == layers - 1) return "HARD";
      return "MEDIUM";
    }
  } // namespace

  // ---- Main screen (SYNTH key): instrument, touch, release, tone ----

  struct MainHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue:
          s.instrument = std::clamp(s.instrument + e.steps, 0, std::max(0, instrument_count() - 1));
          break;
        case Encoder::green: s.hardness += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::yellow: s.release += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::red: s.tone += static_cast<float>(e.steps) * 0.02f; break;
      }
    }
  };

  struct MainScreen final : itc::Consumer<State, InstrumentState, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& a = state<AudioState>();
      const Instrument* inst = state<InstrumentState>().instrument;
      glow_.update(a);

      ui::background(ctx);
      ui::header(ctx, {.title = "PIANO", .sub = inst ? std::string_view(inst->name) : "NO INSTRUMENTS"});

      if (inst == nullptr) {
        ui::label(ctx, "NO INSTRUMENTS FOUND IN DATA/INSTRUMENTS", {160, 110}, ui::col::red, 10, anchors::center);
        ui::footer(ctx, {"INSTR", "", "", ""});
        return;
      }

      draw_keyboard(ctx, glow_, s.transpose, skia::Rect::MakeXYWH(6, 29, 308, 40));

      const auto scope_box = skia::Rect::MakeXYWH(4, 76, 312, 56);
      ui::panel(ctx, scope_box);
      ui::grid(ctx, scope_box, 312.f / 12, 14);
      ui::Scope::draw(ctx, scope_box.makeInset(2, 3));

      // What the keys play at this HARDNESS, and the pedal
      const float vel = effective_velocity(0.5f, s.hardness);
      const int layer = inst->layer_of(static_cast<int>(std::lround(vel * 127.f)));
      ui::label(ctx, fmt::format("KEYS PLAY {}  {}/{}", layer_name(layer, inst->layers), layer + 1, inst->layers),
                {6, 140}, ui::col::amber, 9);
      ui::label(ctx, s.sustain ? "PEDAL DOWN" : fmt::format("{} VOICES", a.voices), {314, 140},
                s.sustain ? ui::col::yellow : ui::col::dim, 9, anchors::top_right);

      const int n = std::max(1, instrument_count());
      const auto num = fmt::format("{}", s.instrument + 1);
      const auto [rel, rel_unit] = ui::fmt_time(release_seconds(s.release));
      const auto tone = s.tone >= 0.99f ? std::string("OPEN") : pct(s.tone);
      ui::readouts(ctx, 173,
                   {{{num, "", n > 1 ? static_cast<float>(s.instrument) / static_cast<float>(n - 1) : 1.f, "INSTR"},
                     {pct(s.hardness), "%", s.hardness, "HARDNESS"},
                     {rel, rel_unit, s.release, "RELEASE"},
                     {tone, s.tone >= 0.99f ? "" : "%", s.tone, "TONE"}}});
      ui::footer(ctx, {"INSTR", "HARDNESS", "RELEASE", "TONE"});
    }

  private:
    KeyGlow glow_;
  };

  ScreenWithHandler make_main_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<MainScreen>(c), .input = std::make_unique<MainHandler>(c)};
  }

  // ---- Mod screen (ENVELOPE key): volume, decay, sustain pedal, transpose ----

  struct ShapeHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      switch (e.encoder) {
        case Encoder::blue: s.volume += static_cast<float>(e.steps) * 0.02f; break;
        case Encoder::green: s.decay += static_cast<float>(e.steps) * 0.02f; break;
        // PLUS / clockwise = pedal down, MINUS / counter-clockwise = pedal up
        case Encoder::yellow:
          if (e.steps != 0) s.sustain = e.steps > 0;
          break;
        case Encoder::red: s.transpose += e.steps; break;
      }
    }
  };

  struct ShapeScreen final : itc::Consumer<State, InstrumentState, AudioState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      glow_.update(state<AudioState>());

      ui::background(ctx);
      ui::header(ctx, {.title = "PIANO", .sub = "SHAPE"});
      draw_keyboard(ctx, glow_, s.transpose, skia::Rect::MakeXYWH(6, 29, 308, 24));

      // Loudness of one note: held for the first 60 % (natural ring or DECAY), then let go (RELEASE)
      const auto box = skia::Rect::MakeXYWH(4, 60, 312, 104);
      ui::panel(ctx, box);
      ui::grid(ctx, box, 312.f / 12, 26);
      const auto r = box.makeInset(8, 10);
      const float split = r.x() + r.width() * 0.6f;
      // Seconds across the held part (a mid-range piano note rings for about 6 s)
      constexpr float held_span = 3.f;
      constexpr float natural_tau = 2.5f;
      const float tau = s.decay >= 0.995f ? natural_tau : 1.f / (1.f / natural_tau + 6.9f / decay_seconds(s.decay));
      const float rel_span = 2.f;
      auto y_of = [&](float level) { return r.bottom() - level * r.height(); };
      skia::Path path;
      path.moveTo(r.x(), r.bottom());
      path.lineTo(r.x() + 2, y_of(1));
      float level = 1;
      for (int i = 1; i <= 40; i++) {
        const float t = held_span * static_cast<float>(i) / 40.f;
        level = std::exp(-t / tau);
        path.lineTo(r.x() + 2 + (split - r.x() - 2) * static_cast<float>(i) / 40.f, y_of(level));
      }
      const float held_end = level;
      const float rtau = release_seconds(s.release) / 6.9f;
      for (int i = 1; i <= 30; i++) {
        const float t = rel_span * static_cast<float>(i) / 30.f;
        // With the pedal down, letting go of the key changes nothing: the note keeps its held decay
        const float l = held_end * std::exp(-t / (s.sustain ? tau : rtau));
        path.lineTo(split + (r.right() - split) * static_cast<float>(i) / 30.f, y_of(l));
      }
      ui::glow(ctx, path, ui::col::green);
      skia::Paint dash;
      dash.setColor(ui::col::dim);
      dash.setStrokeWidth(1);
      ctx.drawLine(split, r.y(), split, r.bottom(), dash);
      ui::label(ctx, s.sustain ? "PEDAL HOLDS" : "KEY UP", {split + 4, r.y()}, s.sustain ? ui::col::yellow : ui::col::dim,
                7);
      ui::label(ctx, "KEY DOWN", {(r.x() + split) / 2, r.y()}, ui::col::dim, 7, anchors::top_center);

      const auto [dec, dec_unit] = ui::fmt_time(decay_seconds(s.decay));
      const auto st = s.transpose == 0 ? std::string("0") : fmt::format("{:+}", static_cast<int>(s.transpose));
      ui::readouts(ctx, 173,
                   {{{pct(s.volume), "%", s.volume, "VOLUME"},
                     {s.decay >= 0.995f ? std::string("NAT") : dec, s.decay >= 0.995f ? "" : dec_unit, s.decay, "DECAY"},
                     {s.sustain ? "ON" : "OFF", "", s.sustain ? 1.f : 0.f, "PEDAL"},
                     {st, "ST", (static_cast<float>(s.transpose) + 24.f) / 48.f, "TRANSPOSE", true}}});
      ui::footer(ctx, {"VOLUME", "DECAY", "PEDAL", "TRANSPOSE"});
    }

  private:
    KeyGlow glow_;
  };

  ScreenWithHandler make_mod_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<ShapeScreen>(c), .input = std::make_unique<ShapeHandler>(c)};
  }

  // ---- Voices screen (VOICES key): instrument browser ----

  struct InstrumentsHandler final : LogicDomain, InputReducer<State>, IInputLayer {
    using InputReducer::InputReducer;

    [[nodiscard]] util::enum_bitset<Key> key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void reduce(EncoderEvent e, State& s) noexcept final
    {
      if (e.encoder == Encoder::blue || e.encoder == Encoder::green) {
        s.instrument = std::clamp(s.instrument + e.steps, 0, std::max(0, instrument_count() - 1));
      }
    }
  };

  struct InstrumentsScreen final : itc::Consumer<State, InstrumentState>, ScreenBase {
    using Consumer::Consumer;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& s = state<State>();
      const auto& is = state<InstrumentState>();
      const auto& entries = InstrumentLibrary::instance().entries();
      ui::background(ctx);
      ui::header(ctx, {.title = "INSTRUMENTS", .sub = fmt::format("{} FOUND", entries.size())});

      constexpr int rows = 7;
      constexpr float row_h = 18;
      const int n = static_cast<int>(entries.size());
      const int first = std::clamp(static_cast<int>(s.instrument) - rows / 2, 0, std::max(0, n - rows));
      for (int i = first; i < std::min(n, first + rows); i++) {
        const float y = 27 + static_cast<float>(i - first) * row_h;
        const bool sel = i == s.instrument;
        if (sel) ui::panel(ctx, skia::Rect::MakeXYWH(4, y, 312, row_h - 2), ui::col::panel_hi, 3);
        ui::seg_text(ctx, fmt::format("{}", i + 1), {10, y + 3},
                     {.height = 10, .width = 5, .thickness = 1.5f, .color = sel ? ui::col::amber : ui::col::dim});
        ui::label(ctx, entries[static_cast<std::size_t>(i)].name, {30, y + row_h / 2 - 1},
                  sel ? ui::col::amber : ui::col::mid, 10, anchors::middle_left);
      }

      if (const Instrument* inst = is.instrument) {
        const float y = 158;
        ui::label(ctx,
                  fmt::format("{}  /  {}  /  {} SAMPLES, {} LAYERS  /  {:.1f} MB", inst->name,
                              inst->license.empty() ? "?" : inst->license, inst->zones.size(), inst->layers,
                              static_cast<double>(inst->bytes) / 1e6),
                  {6, y}, ui::col::text, 9);
        std::string_view src = inst->source;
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
      ui::footer(ctx, {"INSTR", "", "", ""});
    }
  };

  ScreenWithHandler make_instruments_screen(itc::Context& c)
  {
    return {.screen = std::make_unique<InstrumentsScreen>(c), .input = std::make_unique<InstrumentsHandler>(c)};
  }

} // namespace otto::engines::piano
