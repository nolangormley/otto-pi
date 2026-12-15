#include <chrono>
#include <mutex>

#include <fmt/format.h>

#include "lib/graphics/ui.hpp"
#include "lib/skia/skia.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "tape.hpp"

namespace otto::engines::tape {

  namespace {
    std::string format_time(std::int64_t frames, int sample_rate = 48000)
    {
      const auto tenths = frames * 10 / std::max(1, sample_rate);
      return fmt::format("{}:{:02}.{}", tenths / 600, (tenths / 10) % 60, tenths % 10);
    }

    constexpr std::array<std::string_view, 3> click_names = {"OFF", "REC", "ON"};
    constexpr std::array<std::string_view, num_actions> action_names = {"TRACK 1", "TRACK 2", "TRACK 3", "TRACK 4",
                                                                        "DELETE"};

    using clock = std::chrono::steady_clock;
  } // namespace

  /// What the TAKES screen's keys change, shared by the handler and the screen
  struct TakesUi {
    explicit TakesUi(Takes& t) : takes(t) {}
    Takes& takes;
    std::mutex mutex;
    /// The top row (tape tempo and click) is selected instead of a take
    bool tape_row = false;
    int action = 0;
    int action_for = -1;
    clock::time_point confirm_delete = {};

    /// The selected take id, or -1 when the tape row is selected or there are no takes
    int take_id()
    {
      return tape_row ? -1 : takes.selected();
    }
  };

  /// TAKES screen keys (SAMPLER opens it; with no encoders, PLUS / MINUS turn the selected encoder,
  /// SAMPLER again selects the next one, SHIFT + SAMPLER clicks it):
  ///
  /// | encoder | turn | click |
  /// |---|---|---|
  /// | blue | select a take (the top row is the tape's tempo and click) | play / stop the take on its own |
  /// | green | tempo of the take (tape row: tape tempo) | back to the tempo it was played at |
  /// | yellow | quantize grid (tape row: click off / rec / on) | quantize strength 100 / 75 / 50 % |
  /// | red | where it goes: track 1-4, or delete | do it (delete asks for a second click) |
  struct TakesHandler final : IInputLayer {
    explicit TakesHandler(TakesUi& ui) : ui_(ui) {}

    [[nodiscard]] KeySet key_mask() const noexcept override
    {
      return key_groups::enc_clicks;
    }

    void handle(KeyRelease) noexcept override {}

    void handle(KeyPress e) noexcept override
    {
      auto l = std::scoped_lock(ui_.mutex);
      auto& takes = ui_.takes;
      if (takes.count() == 0) ui_.tape_row = true;
      if (ui_.tape_row) {
        if (e.key == Key::blue_enc_click || e.key == Key::yellow_enc_click) {
          // Quick click toggle: off <-> rec
          takes.click = takes.click.load() == ClickMode::off ? ClickMode::rec : ClickMode::off;
          takes.settings_changed();
        }
        return;
      }
      const int id = takes.selected();
      auto info = takes.info(id);
      if (!info) return;
      switch (e.key) {
        case Key::blue_enc_click: takes.audition(!takes.auditioning()); break;
        case Key::green_enc_click: {
          auto edit = info->edit;
          edit.bpm = info->source_bpm;
          takes.set_edit(id, edit);
          takes.audition(true);
        } break;
        case Key::yellow_enc_click: {
          auto edit = info->edit;
          edit.strength = (edit.strength + 1) % static_cast<int>(strengths.size());
          takes.set_edit(id, edit);
          takes.audition(true);
        } break;
        case Key::red_enc_click: {
          sync_action(*info);
          if (ui_.action == static_cast<int>(TakeAction::del)) {
            if (clock::now() < ui_.confirm_delete) {
              ui_.confirm_delete = {};
              takes.audition(false);
              takes.remove(id);
            } else {
              ui_.confirm_delete = clock::now() + std::chrono::seconds(3);
            }
          } else {
            takes.put_on_track(id, ui_.action);
          }
        } break;
        default: break;
      }
    }

    void handle(EncoderEvent e) noexcept override
    {
      auto l = std::scoped_lock(ui_.mutex);
      auto& takes = ui_.takes;
      if (e.encoder == Encoder::blue) {
        // Rows: tape, then the takes newest first
        auto list = takes.list();
        int row = 0;
        if (!ui_.tape_row) {
          const int sel = takes.selected();
          for (std::size_t i = 0; i < list.size(); i++)
            if (list[i].id == sel) row = static_cast<int>(i) + 1;
        }
        row = std::clamp(row + e.steps, 0, static_cast<int>(list.size()));
        ui_.tape_row = row == 0;
        if (row > 0) takes.select(list[static_cast<std::size_t>(row - 1)].id);
        ui_.confirm_delete = {};
        return;
      }
      if (takes.count() == 0) ui_.tape_row = true;
      if (ui_.tape_row) {
        if (e.encoder == Encoder::green) {
          takes.bpm = std::clamp(takes.bpm.load() + e.steps, 30, 300);
          takes.settings_changed();
        } else if (e.encoder == Encoder::yellow) {
          const int c = std::clamp(static_cast<int>(takes.click.load()) + e.steps, 0, 2);
          takes.click = static_cast<ClickMode>(c);
          takes.settings_changed();
        }
        return;
      }
      const int id = takes.selected();
      auto info = takes.info(id);
      if (!info) return;
      auto edit = info->edit;
      switch (e.encoder) {
        case Encoder::green:
          edit.bpm = std::clamp(std::round(edit.bpm) + static_cast<float>(e.steps), 30.f, 300.f);
          takes.set_edit(id, edit);
          takes.audition(true);
          break;
        case Encoder::yellow:
          edit.grid = std::clamp(edit.grid + e.steps, 0, static_cast<int>(grids.size()) - 1);
          takes.set_edit(id, edit);
          takes.audition(true);
          break;
        case Encoder::red:
          sync_action(*info);
          ui_.action = std::clamp(ui_.action + e.steps, 0, num_actions - 1);
          ui_.confirm_delete = {};
          break;
        default: break;
      }
    }

  private:
    /// A newly selected take starts out pointing at the track it was recorded on
    void sync_action(const TakeInfo& t)
    {
      if (ui_.action_for == t.id) return;
      ui_.action_for = t.id;
      ui_.action = t.track;
    }

    TakesUi& ui_;
  };

  struct TakesScreen final : ScreenBase {
    explicit TakesScreen(TakesUi& ui) : ui_(ui) {}

    void draw(skia::Canvas& ctx) noexcept override
    {
      auto& takes = ui_.takes;
      bool tape_row;
      int action;
      int action_for;
      bool confirming;
      {
        auto l = std::scoped_lock(ui_.mutex);
        tape_row = ui_.tape_row;
        action = ui_.action;
        action_for = ui_.action_for;
        confirming = clock::now() < ui_.confirm_delete;
      }
      const auto list = takes.list();
      // A new take was just recorded: show it
      if (list.size() > last_count_) {
        auto l = std::scoped_lock(ui_.mutex);
        ui_.tape_row = tape_row = false;
      }
      last_count_ = list.size();
      const int sel = takes.selected();
      const TakeInfo* take = nullptr;
      for (const auto& t : list)
        if (t.id == sel) take = &t;
      if (take != nullptr && action_for != take->id) action = take->track;
      if (list.empty()) tape_row = true;
      const auto render = takes.render_info();

      ui::background(ctx);
      auto msg = takes.message();
      if (confirming) msg = "CLICK AGAIN TO DELETE";
      const auto count = fmt::format("{} TAKE{}", list.size(), list.size() == 1 ? "" : "S");
      ui::header(ctx, {.title = "TAKES", .sub = msg.empty() ? std::string_view(count) : std::string_view(msg)});

      // ---- The selected take, as edited ----
      const auto view = skia::Rect::MakeXYWH(8, 27, 304, 62);
      ui::panel(ctx, view);
      if (tape_row || take == nullptr) {
        draw_tape_info(ctx, view, list.empty());
      } else {
        draw_take(ctx, view, *take, render);
      }

      // ---- Readouts ----
      if (tape_row) {
        const auto bpm = fmt::format("{}", takes.bpm.load());
        const auto click = static_cast<int>(takes.click.load());
        ui::readouts(ctx, 95,
                     {{
                       {"TAPE", {}, 0, "ROW", false, true},
                       {bpm, "BPM", static_cast<float>(takes.bpm.load() - 30) / 270.f, "TAPE TEMPO"},
                       {click_names[static_cast<std::size_t>(click)], {}, static_cast<float>(click) / 2.f, "CLICK", false,
                        true},
                       {},
                     }});
      } else if (take != nullptr) {
        const auto id = fmt::format("{:02}", take->id);
        const auto bpm = fmt::format("{}", static_cast<int>(std::round(take->edit.bpm)));
        const auto pct = static_cast<int>(std::round(100.f * take->edit.bpm / take->source_bpm));
        const auto tempo_name = pct == 100 ? std::string("TEMPO") : fmt::format("TEMPO {}%", pct);
        const auto& grid = grids[static_cast<std::size_t>(take->edit.grid)];
        const auto quant_name =
          take->edit.grid == 0 ? std::string("QUANTIZE")
                               : fmt::format("QUANT {}%", strengths[static_cast<std::size_t>(take->edit.strength)]);
        ui::readouts(ctx, 95,
                     {{
                       {id, {}, 0, takes.auditioning() ? "PLAYING" : "TAKE"},
                       {bpm, "BPM", (take->edit.bpm - 30.f) / 270.f, tempo_name},
                       {grid.name, {}, static_cast<float>(take->edit.grid) / static_cast<float>(grids.size() - 1),
                        quant_name, false, true},
                       {action_names[static_cast<std::size_t>(action)], {},
                        static_cast<float>(action) / static_cast<float>(num_actions - 1), "SEND TO", false, true},
                     }});
      }

      // ---- The list ----
      draw_list(ctx, list, tape_row ? -1 : sel);

      if (tape_row) {
        ui::footer(ctx, {"SELECT", "BPM", "CLICK", ""});
      } else {
        ui::footer(ctx, {takes.auditioning() ? "STOP" : "PLAY", "TEMPO", "QUANT", "SEND"});
      }
    }

  private:
    void draw_tape_info(skia::Canvas& ctx, skia::Rect r, bool empty)
    {
      if (empty) {
        ui::label(ctx, "NO TAKES YET", {r.centerX(), r.y() + 18}, ui::col::mid, 12, anchors::center);
        ui::label(ctx, "EVERY PASS YOU RECORD ON THE TAPE IS KEPT HERE", {r.centerX(), r.y() + 36}, ui::col::dim, 8,
                  anchors::center);
        ui::label(ctx, "TURN ON THE CLICK TO RECORD IN TIME", {r.centerX(), r.y() + 48}, ui::col::dim, 8,
                  anchors::center);
        return;
      }
      ui::label(ctx, "TAPE TEMPO AND CLICK", {r.centerX(), r.y() + 18}, ui::col::mid, 11, anchors::center);
      ui::label(ctx, "NEW TAKES ARE RECORDED AT THIS TEMPO", {r.centerX(), r.y() + 36}, ui::col::dim, 8,
                anchors::center);
      ui::label(ctx, "CLICK REC = ONLY WHILE RECORDING", {r.centerX(), r.y() + 48}, ui::col::dim, 8, anchors::center);
    }

    void draw_take(skia::Canvas& ctx, skia::Rect r, const TakeInfo& t, const RenderInfo& rend)
    {
      const bool ready = rend.id == t.id && rend.edit == t.edit && rend.length > 0;
      const float x0 = r.x() + 8, x1 = r.right() - 8;
      const float mid = r.centerY() + 2;
      const float half = r.height() / 2 - 8;
      if (!ready) {
        // Still rendering: the recording as it was, dimmed
        draw_peaks(ctx, t.peaks, x0, x1, mid, half, ui::col::dim);
        ui::label(ctx, "WORKING...", {r.centerX(), r.y() + 4}, ui::col::amber, 8, anchors::top_center);
        return;
      }
      const float len = static_cast<float>(rend.length);
      auto x_of = [&](std::int64_t f) { return x0 + (x1 - x0) * static_cast<float>(f) / len; };
      // Grid: bar lines brighter
      for (std::size_t i = 0; i < rend.grid.size(); i++) {
        const float x = std::round(x_of(rend.grid[i])) + 0.5f;
        ctx.drawLine(x, r.y() + 3, x, r.bottom() - 3, paints::stroke(rend.bar[i] ? ui::col::dim : ui::col::panel_hi, 1));
      }
      const auto c = ui::col::enc[static_cast<std::size_t>(t.track)];
      draw_peaks(ctx, rend.peaks, x0, x1, mid, half, c);
      // Note starts
      for (auto n : rend.notes) {
        const float x = x_of(n);
        ctx.drawLine(x, r.y() + 3, x, r.y() + 8, paints::stroke(ui::col::amber, 1.5f));
      }
      // Audition play head
      const auto pos = ui_.takes.audition_pos.load();
      if (pos >= 0 && ui_.takes.auditioning()) {
        const float x = x_of(pos);
        ctx.drawLine(x, r.y() + 2, x, r.bottom() - 2, paints::stroke(ui::col::text, 1.5f));
      }
      const auto info = fmt::format("{} ON T{}  {}", format_time(rend.length), t.track + 1,
                                    t.from_notes ? "" : "(NOTES FROM AUDIO)");
      ui::label(ctx, info, {x1, r.bottom() - 2}, ui::col::dim, 7, anchors::bottom_right);
    }

    static void draw_peaks(skia::Canvas& ctx,
                           const std::vector<std::uint8_t>& peaks,
                           float x0,
                           float x1,
                           float mid,
                           float half,
                           skia::Color c)
    {
      if (peaks.empty()) return;
      skia::Path path;
      const float w = (x1 - x0) / static_cast<float>(peaks.size());
      for (std::size_t i = 0; i < peaks.size(); i++) {
        if (peaks[i] == 0) continue;
        const float h = std::max(0.5f, half * std::sqrt(static_cast<float>(peaks[i]) / 255.f));
        const float x = x0 + (static_cast<float>(i) + 0.5f) * w;
        path.moveTo(x, mid - h);
        path.lineTo(x, mid + h);
      }
      auto p = paints::stroke(c, std::max(1.f, w * 0.8f));
      p.setStrokeCap(SkPaint::kButt_Cap);
      ctx.drawPath(path, p);
      ctx.drawLine(x0, mid, x1, mid, paints::stroke(ui::col::grid, 1.f));
    }

    void draw_list(skia::Canvas& ctx, const std::vector<TakeInfo>& list, int sel)
    {
      constexpr float top = 139, row_h = 16;
      constexpr int rows = 5;
      // Row 0 is the tape; keep the selected row in view
      int sel_row = 0;
      for (std::size_t i = 0; i < list.size(); i++)
        if (list[i].id == sel) sel_row = static_cast<int>(i) + 1;
      const int total = static_cast<int>(list.size()) + 1;
      const int first = std::clamp(sel_row - rows / 2, 0, std::max(0, total - rows));
      for (int r = 0; r < rows && first + r < total; r++) {
        const int row = first + r;
        const float y = top + static_cast<float>(r) * row_h;
        const bool selected = row == sel_row;
        const auto box = skia::Rect::MakeXYWH(8, y, 304, row_h - 2);
        ui::panel(ctx, box, selected ? ui::col::panel_hi : ui::col::panel, 3);
        if (selected) ctx.drawRect(skia::Rect::MakeXYWH(8, y, 3, row_h - 2), paints::fill(ui::col::amber));
        const float cy = y + (row_h - 2) / 2;
        const auto tc = selected ? ui::col::text : ui::col::mid;
        if (row == 0) {
          ui::label(ctx, "TAPE", {16, cy}, selected ? ui::col::amber : ui::col::mid, 9, anchors::middle_left);
          const auto s = fmt::format("{} BPM   CLICK {}", ui_.takes.bpm.load(),
                                     click_names[static_cast<std::size_t>(ui_.takes.click.load())]);
          ui::label(ctx, s, {70, cy}, tc, 9, anchors::middle_left);
          continue;
        }
        const auto& t = list[static_cast<std::size_t>(row - 1)];
        const auto c = ui::col::enc[static_cast<std::size_t>(t.track)];
        ui::label(ctx, fmt::format("{:02}", t.id), {16, cy}, selected ? ui::col::amber : ui::col::mid, 9,
                  anchors::middle_left);
        ui::label(ctx, fmt::format("T{}", t.track + 1), {38, cy}, c, 9, anchors::middle_left);
        ui::label(ctx, format_time(t.length), {58, cy}, tc, 9, anchors::middle_left);
        draw_peaks(ctx, t.peaks, 106, 206, cy, (row_h - 6) / 2, selected ? c : c.dim(0.3f));
        std::string edit = fmt::format("{}", static_cast<int>(std::round(t.edit.bpm)));
        if (t.edit.grid > 0) edit += fmt::format("  {}", grids[static_cast<std::size_t>(t.edit.grid)].name);
        ui::label(ctx, edit, {306, cy}, tc, 9, anchors::middle_right);
      }
      // Scroll hints
      if (first > 0) ui::label(ctx, "^", {316, top}, ui::col::dim, 8, anchors::top_right);
      if (first + rows < total) ui::label(ctx, "v", {316, top + rows * row_h - 4}, ui::col::dim, 8, anchors::bottom_right);
    }

    TakesUi& ui_;
    std::size_t last_count_ = 0;
  };

  namespace {
    struct TakesInput final : IInputLayer {
      // Owns the shared UI state, so the pair can live in a ScreenWithHandler
      explicit TakesInput(std::shared_ptr<TakesUi> ui) : ui_(std::move(ui)), handler_(*ui_) {}
      [[nodiscard]] KeySet key_mask() const noexcept override
      {
        return handler_.key_mask();
      }
      void handle(KeyPress e) noexcept override
      {
        handler_.handle(e);
      }
      void handle(KeyRelease e) noexcept override
      {
        handler_.handle(e);
      }
      void handle(EncoderEvent e) noexcept override
      {
        handler_.handle(e);
      }
      std::shared_ptr<TakesUi> ui_;
      TakesHandler handler_;
    };

    struct TakesScreenOwner final : ScreenBase {
      explicit TakesScreenOwner(std::shared_ptr<TakesUi> ui) : ui_(std::move(ui)), screen_(*ui_) {}
      void draw(skia::Canvas& ctx) noexcept override
      {
        screen_.draw(ctx);
      }
      std::shared_ptr<TakesUi> ui_;
      TakesScreen screen_;
    };
  } // namespace

  ScreenWithHandler make_takes_screen(Takes& takes)
  {
    auto ui = std::make_shared<TakesUi>(takes);
    return {
      .screen = std::make_unique<TakesScreenOwner>(ui),
      .input = std::make_unique<TakesInput>(ui),
    };
  }

} // namespace otto::engines::tape
