#include <fmt/format.h>

#include "lib/skia/skia.hpp"
#include "lib/graphics/ui.hpp"

#include "app/input.hpp"
#include "app/services/graphics.hpp"

#include "tape.hpp"

namespace otto::engines::tape {

  namespace {
    constexpr std::array<skia::Color, num_tracks> track_colors = ui::col::enc;

    Encoder encoder_of(Key k)
    {
      switch (k) {
        case Key::green_enc_click: return Encoder::green;
        case Key::yellow_enc_click: return Encoder::yellow;
        case Key::red_enc_click: return Encoder::red;
        default: return Encoder::blue;
      }
    }

    std::string format_time(std::int64_t frames, int sample_rate)
    {
      const auto tenths = frames * 10 / std::max(1, sample_rate);
      return fmt::format("{}:{:02}.{}", tenths / 600, (tenths / 10) % 60, tenths % 10);
    }
  } // namespace

  /// Tape screen keys (LOOPER opens it):
  ///  - Encoders: track 1-4 level. Encoder click: arm that track for recording.
  ///  - SHIFT + blue / green encoder: move the play head (fine / coarse).
  ///  - SHIFT + blue click: loop start here. SHIFT + green click: loop end here (switches the loop on).
  ///  - SHIFT + yellow click: loop on/off. SHIFT + red click: overdub / replace.
  struct Handler final : LogicDomain, InputReducer<TapeState>, IInputLayer {
    Handler(itc::Context& ctx, ActionSender& sender) : InputReducer(ctx), sender_(sender) {}

    [[nodiscard]] KeySet key_mask() const noexcept override
    {
      return key_groups::enc_clicks + Key::shift;
    }

    void reduce(KeyPress e, TapeState& state) noexcept override
    {
      if (e.key == Key::shift) {
        shift_ = true;
        return;
      }
      if (!key_groups::enc_clicks.test(e.key)) return;
      const auto enc = encoder_of(e.key);
      if (shift_) {
        switch (enc) {
          case Encoder::blue: sender_.send(action::SetLoopIn{}); break;
          case Encoder::green: sender_.send(action::SetLoopOut{}); break;
          case Encoder::yellow: sender_.send(action::ToggleLoop{}); break;
          case Encoder::red: state.overdub = !state.overdub; break;
        }
      } else {
        state.armed = static_cast<int>(enc);
      }
    }

    void reduce(KeyRelease e, TapeState&) noexcept override
    {
      if (e.key == Key::shift) shift_ = false;
    }

    void reduce(EncoderEvent e, TapeState& state) noexcept override
    {
      if (shift_) {
        if (e.encoder == Encoder::blue) sender_.send(action::Nudge{.seconds = 0.1f * static_cast<float>(e.steps)});
        if (e.encoder == Encoder::green) sender_.send(action::Nudge{.seconds = 2.f * static_cast<float>(e.steps)});
        return;
      }
      auto& level = state.levels[static_cast<int>(e.encoder)];
      level += static_cast<float>(e.steps) * 0.01f;
    }

  private:
    ActionSender& sender_;
    bool shift_ = false;
  };

  struct Screen final : ScreenBase, itc::Consumer<TapeState, TapeAudioState> {
    Screen(itc::Context& ctx, TapeStorage& storage) : Consumer(ctx), storage_(storage) {}

    /// Seconds of tape shown in the track lanes
    static constexpr float view_seconds = 8.f;
    /// Where the play head sits in the lanes, as a fraction of their width
    static constexpr float head_at = 0.3f;

    void draw(skia::Canvas& ctx) noexcept override
    {
      const auto& st = state<TapeState>();
      const auto& as = state<TapeAudioState>();
      const float sr = static_cast<float>(std::max(1, as.sample_rate));

      for (int t = 0; t < num_tracks; t++) {
        meters_[t] = std::max(as.peaks[t], meters_[t] * 0.85f);
      }

      // Header, then transport + big time
      const bool recording = as.transport == Transport::recording;
      std::string_view label = "STOP";
      skia::Color label_color = ui::col::dim;
      if (as.wind > 0) {
        label = "FF";
        label_color = ui::col::text;
      } else if (as.wind < 0) {
        label = "REW";
        label_color = ui::col::text;
      } else if (recording) {
        label = "REC";
        label_color = ui::col::red;
      } else if (as.transport == Transport::playing) {
        label = "PLAY";
        label_color = ui::col::green;
      }
      ui::background(ctx);
      ui::header(ctx, {.title = "TAPE", .sub = st.overdub ? "OVERDUB" : "REPLACE"});
      ui::seg_text(ctx, label, {8, 28}, {.height = 16, .width = 8, .thickness = 2.2f, .color = label_color});
      if (as.loop_on) {
        ui::panel(ctx, skia::Rect::MakeXYWH(70, 30, 36, 13), ui::col::green, 3);
        ui::label(ctx, "LOOP", {88, 37}, ui::col::bg, 9, anchors::center);
      }
      ui::seg_text(ctx, format_time(as.position, as.sample_rate), {312, 27},
                   {.height = 18, .width = 9, .thickness = 2.3f, .color = recording ? ui::col::red : ui::col::text},
                   anchors::top_right);

      // Lanes
      constexpr float lane_top = 52;
      constexpr float lane_h = 34;
      constexpr float wave_x = 52;
      constexpr float wave_w = 314 - wave_x;
      const float frames_per_px = view_seconds * sr / wave_w;
      const float head_x = wave_x + wave_w * head_at;
      const double view_start = static_cast<double>(as.position) - static_cast<double>(head_at * wave_w * frames_per_px);
      auto x_of = [&](std::int64_t frame) {
        return wave_x + static_cast<float>((static_cast<double>(frame) - view_start) / frames_per_px);
      };
      ui::panel(ctx, skia::Rect::MakeXYWH(wave_x - 2, lane_top - 2, wave_w + 4, num_tracks * lane_h + 2));

      // Loop region behind the lanes
      if (as.loop_out > as.loop_in) {
        float x0 = std::clamp(x_of(as.loop_in), wave_x, wave_x + wave_w);
        float x1 = std::clamp(x_of(as.loop_out), wave_x, wave_x + wave_w);
        if (x1 > x0) {
          ctx.drawRect(skia::Rect::MakeLTRB(x0, lane_top - 2, x1, lane_top + num_tracks * lane_h),
                       paints::fill(as.loop_on ? ui::col::green.fade(0.85f) : ui::col::panel_hi));
        }
      }

      const auto overview_size = static_cast<std::int64_t>(storage_.overview_size());
      for (int t = 0; t < num_tracks; t++) {
        const float y = lane_top + static_cast<float>(t) * lane_h;
        const float mid = y + lane_h / 2.f;
        const auto color = track_colors[t];
        const bool armed = st.armed == t;

        // Track number, red ring when armed
        if (armed) {
          ctx.drawCircle(16, mid, 12, paints::fill(recording ? ui::col::red : ui::col::red.fade(0.6f)));
        }
        ui::seg_text(ctx, std::to_string(t + 1), {16, mid},
                     {.height = 14, .width = 7, .thickness = 2, .color = armed ? ui::col::text : color, .ghost = false},
                     anchors::center);

        // Level bar with the meter inside it
        const float bar_x = 36, bar_w = 8, bar_top = y + 4, bar_h = lane_h - 8;
        ctx.drawRect(skia::Rect::MakeXYWH(bar_x, bar_top, bar_w, bar_h), paints::fill(ui::col::enc_dark[static_cast<std::size_t>(t)]));
        const float lvl = st.levels[t];
        ctx.drawRect(skia::Rect::MakeXYWH(bar_x, bar_top + bar_h * (1 - lvl), bar_w, bar_h * lvl),
                     paints::fill(color.fade(0.5f)));
        const float m = std::min(1.f, meters_[t]);
        ctx.drawRect(skia::Rect::MakeXYWH(bar_x + 2, bar_top + bar_h * (1 - m), bar_w - 4, bar_h * m),
                     paints::fill(ui::col::text));

        // Waveform from the overview
        skia::Path path;
        for (int px = 0; px < static_cast<int>(wave_w); px++) {
          const double f0 = view_start + static_cast<double>(px) * frames_per_px;
          const double f1 = f0 + frames_per_px;
          if (f1 <= 0 || f0 >= static_cast<double>(as.tape_end)) continue;
          auto b0 = std::max<std::int64_t>(0, static_cast<std::int64_t>(f0) / std::int64_t{TapeStorage::overview_block});
          auto b1 = std::min<std::int64_t>(overview_size - 1,
                                           static_cast<std::int64_t>(f1) / std::int64_t{TapeStorage::overview_block});
          int peak = 0;
          for (auto b = b0; b <= b1; b++) peak = std::max<int>(peak, storage_.overview(t)[b]);
          if (peak == 0) continue;
          // sqrt so quiet parts stay visible
          const float h = std::max(1.f, (lane_h - 6) * 0.5f * std::sqrt(static_cast<float>(peak) / 255.f));
          const float x = wave_x + static_cast<float>(px) + 0.5f;
          path.moveTo(x, mid - h);
          path.lineTo(x, mid + h);
        }
        auto wave_paint = paints::stroke(armed && recording ? color : color.dim(0.25f), 1.f);
        wave_paint.setStrokeCap(SkPaint::kButt_Cap);
        wave_paint.setAntiAlias(false);
        ctx.drawPath(path, wave_paint);
        ctx.drawLine(wave_x, mid, wave_x + wave_w, mid, paints::stroke(ui::col::grid, 1.f));
      }

      // Play head
      ctx.drawLine(head_x, lane_top - 2, head_x, lane_top + num_tracks * lane_h,
                   paints::stroke(recording ? ui::col::red : ui::col::text, 2.f));

      // Whole-tape bar
      constexpr float bar_y = 194, bar_h = 8, bar_x0 = 52, bar_x1 = 314;
      const float len = static_cast<float>(std::max<std::int64_t>(1, as.length));
      auto tx = [&](std::int64_t frame) { return bar_x0 + (bar_x1 - bar_x0) * static_cast<float>(frame) / len; };
      ui::panel(ctx, skia::Rect::MakeLTRB(bar_x0, bar_y, bar_x1, bar_y + bar_h), ui::col::panel_hi, 2);
      ui::panel(ctx, skia::Rect::MakeLTRB(bar_x0, bar_y, std::max(bar_x0 + 2, tx(as.tape_end)), bar_y + bar_h), ui::col::dim, 2);
      if (as.loop_out > as.loop_in) {
        ctx.drawRect(skia::Rect::MakeLTRB(tx(as.loop_in), bar_y - 2, tx(as.loop_out), bar_y + bar_h + 2),
                     paints::stroke(as.loop_on ? ui::col::green : ui::col::text, 1.5f));
      }
      ctx.drawLine(tx(as.position), bar_y - 3, tx(as.position), bar_y + bar_h + 3,
                   paints::stroke(recording ? ui::col::red : ui::col::text, 2.f));
      ui::label(ctx, "TAPE", {8, bar_y + bar_h / 2}, ui::col::dim, 8, anchors::middle_left);
      ui::label(ctx, format_time(as.tape_end, as.sample_rate), {bar_x0, bar_y + bar_h + 3}, ui::col::dim, 7);
      ui::label(ctx, format_time(as.length, as.sample_rate), {bar_x1, bar_y + bar_h + 3}, ui::col::dim, 7,
                anchors::top_right);

      ui::footer(ctx, {"TRACK 1", "TRACK 2", "TRACK 3", "TRACK 4"});
    }

  private:
    TapeStorage& storage_;
    std::array<float, num_tracks> meters_ = {};
  };

  ScreenWithHandler make_screen(itc::Context& ctx, TapeStorage& storage, ActionSender& sender)
  {
    return {
      .screen = std::make_unique<Screen>(ctx, storage),
      .input = std::make_unique<Handler>(ctx, sender),
    };
  }

  // TRANSPORT KEYS //

  void TransportLayer::handle(KeyPress e) noexcept
  {
    switch (e.key) {
      case Key::shift:
        shift_ = true;
        next_.handle(e);
        break;
      case Key::play:
        if (shift_) {
          tape_.sender->send(action::ReturnToStart{});
        } else {
          tape_.sender->send(action::TogglePlay{});
        }
        break;
      case Key::record:
        if (shift_) {
          // Erasing is only allowed while stopped, so it is hard to do by accident mid-take
          if (tape_.storage->transport == Transport::stopped) tape_.storage->request_clear(tape_.storage->armed);
        } else {
          tape_.sender->send(action::ToggleRecord{});
        }
        break;
      default: next_.handle(e); break;
    }
  }

  void TransportLayer::handle(KeyRelease e) noexcept
  {
    switch (e.key) {
      case Key::shift:
        shift_ = false;
        next_.handle(e);
        break;
      case Key::play: [[fallthrough]];
      case Key::record: break;
      default: next_.handle(e); break;
    }
  }

  void TransportLayer::leds(LEDColorSet& colors) noexcept
  {
    const auto t = tape_.storage->transport.load();
    colors[Led::play] = t != Transport::stopped ? led_colors::green : LEDColor{0x20, 0x20, 0x20};
    colors[Led::record] = t == Transport::recording ? led_colors::red : LEDColor{0x20, 0x20, 0x20};
  }

  // FACTORY //

  Tape Tape::make(itc::Context& ctx, Conf conf, TakesConf takes_conf, int sample_rate, const std::filesystem::path& dir)
  {
    auto storage = std::make_unique<TapeStorage>(conf, sample_rate, dir);
    storage->load();
    storage->start_saver();
    auto takes = std::make_unique<Takes>(takes_conf, sample_rate, dir / "takes", *storage);
    takes->start();
    auto sender = std::make_unique<ActionSender>(ctx);
    auto audio = make_audio(ctx, *storage, *takes);
    auto screen = make_screen(ctx, *storage, *sender);
    auto takes_screen = make_takes_screen(*takes);
    return {
      .storage = std::move(storage),
      .takes = std::move(takes),
      .sender = std::move(sender),
      .audio = std::move(audio),
      .screen = std::move(screen),
      .takes_screen = std::move(takes_screen),
    };
  }

} // namespace otto::engines::tape
