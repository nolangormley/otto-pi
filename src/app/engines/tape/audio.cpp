#include <cmath>

#include "lib/graphics/ui.hpp"

#include "app/services/audio.hpp"

#include "tape.hpp"

namespace otto::engines::tape {

  struct Audio final : AudioDomain,
                       ITapeAudio,
                       itc::Consumer<TapeState>,
                       itc::Producer<TapeAudioState>,
                       itc::Receiver<action::Type> {
    Audio(itc::Context& ctx, TapeStorage& storage, Takes& takes)
      : Consumer(ctx),
        Producer(ctx),
        Receiver(ctx),
        storage_(storage),
        takes_(takes),
        length_(static_cast<std::int64_t>(storage.length()))
    {
      loop_in_ = storage_.loop_in;
      loop_out_ = storage_.loop_out;
      loop_on_ = storage_.loop_on;
      tape_end_ = storage_.tape_end;
    }

    void receive(action::Type a) noexcept override
    {
      std::visit([this](auto& act) { apply(act); }, a);
    }

    void apply(action::TogglePlay) noexcept
    {
      transport_ = transport_ == Transport::stopped ? Transport::playing : Transport::stopped;
    }
    void apply(action::Stop) noexcept
    {
      transport_ = Transport::stopped;
    }
    void apply(action::ToggleRecord) noexcept
    {
      if (transport_ == Transport::recording) {
        transport_ = Transport::playing;
      } else {
        transport_ = Transport::recording;
        if (!Consumer::state().overdub) {
          // The overview block we start in is about to be overwritten: forget its old peak
          storage_.overview(armed())[static_cast<std::size_t>(position_) / TapeStorage::overview_block] = 0;
        }
      }
    }
    void apply(action::ReturnToStart) noexcept
    {
      position_ = loop_on_ ? loop_in_ : 0;
    }
    void apply(action::Nudge n) noexcept
    {
      seek(position_ + static_cast<std::int64_t>(n.seconds * static_cast<float>(storage_.sample_rate())));
    }
    void apply(action::Wind w) noexcept
    {
      wind_ = w.speed;
    }
    void apply(action::SetLoopIn) noexcept
    {
      loop_in_ = position_;
      if (loop_out_ <= loop_in_) loop_on_ = false;
      publish_loop();
    }
    void apply(action::SetLoopOut) noexcept
    {
      if (position_ <= loop_in_) return;
      loop_out_ = position_;
      loop_on_ = true;
      position_ = loop_in_;
      publish_loop();
    }
    void apply(action::ToggleLoop) noexcept
    {
      if (loop_out_ > loop_in_) loop_on_ = !loop_on_;
      publish_loop();
    }

    void process(util::audio_buffer& io) noexcept override
    {
      const auto& st = Consumer::state();
      const int arm = armed();
      std::array<float, num_tracks> peaks = {};
      // Bar lines (for the click and the takes' quantize grid) count from the loop start when looping
      const std::int64_t grid_origin = loop_on_ ? loop_in_ : 0;
      const std::int64_t start_pos = position_;
      const bool capturing = wind_ == 0 && transport_ == Transport::recording && !storage_.clearing[arm];
      // Keep a clean copy of what is recorded as a take (before the tape adds its tracks)
      takes_.capture({io.data(), io.size()}, capturing, arm, position_, grid_origin);

      if (wind_ != 0) {
        // Winding: the tape is silent, the head just moves
        seek(position_ + static_cast<std::int64_t>(wind_ * static_cast<float>(io.size())));
        if (transport_ == Transport::recording) transport_ = Transport::playing;
      } else if (transport_ != Transport::stopped) {
        const bool rec = transport_ == Transport::recording && !storage_.clearing[arm];
        const bool overdub = st.overdub;
        std::array<float, num_tracks> gain;
        for (int t = 0; t < num_tracks; t++) {
          gain[t] = st.levels[t] * (1.f / 32768.f);
          // Mute a track while it is being erased, and the track we are replacing
          if (storage_.clearing[t] || (rec && !overdub && t == arm)) gain[t] = 0;
        }
        std::int16_t* const rec_track = storage_.track(arm);
        std::uint8_t* const rec_overview = storage_.overview(arm);

        for (float& sample : io) {
          if (position_ >= length_) {
            // End of tape
            transport_ = Transport::stopped;
            position_ = length_ - 1;
            break;
          }
          const auto pos = static_cast<std::size_t>(position_);
          const float live = sample;
          float mix = 0;
          for (int t = 0; t < num_tracks; t++) {
            const float v = static_cast<float>(storage_.track(t)[pos]) * gain[t];
            peaks[t] = std::max(peaks[t], std::abs(v));
            mix += v;
          }
          if (rec) {
            float in = live * 32767.f;
            if (overdub) in += static_cast<float>(rec_track[pos]);
            const auto s = static_cast<std::int16_t>(std::clamp(std::lrint(in), -32768L, 32767L));
            rec_track[pos] = s;
            const std::size_t block = pos / TapeStorage::overview_block;
            if (!overdub && pos % TapeStorage::overview_block == 0) rec_overview[block] = 0;
            const auto a = static_cast<std::uint8_t>(std::min(255, std::abs(static_cast<int>(s)) >> 7));
            if (a > rec_overview[block]) rec_overview[block] = a;
          }
          sample = live + mix;
          position_++;
          if (loop_on_ && position_ == loop_out_) position_ = loop_in_;
          if (rec && position_ > tape_end_) tape_end_ = position_;
        }
        if (rec) {
          storage_.dirty[arm] = true;
          // Covers the case where we looped before reaching the old end
          storage_.tape_end = std::max(tape_end_, storage_.tape_end.load());
          tape_end_ = storage_.tape_end;
        }
      }

      // Audition and click go to the output only: they are never recorded
      takes_.mix({io.data(), io.size()}, wind_ == 0 && transport_ != Transport::stopped,
                 transport_ == Transport::recording, start_pos, grid_origin);

      storage_.transport = transport_;
      storage_.armed = arm;
      storage_.position = position_;
      storage_.overdub = st.overdub;
      // For the status bar on every screen
      ui::status().tape_transport.store(static_cast<int>(transport_), std::memory_order_relaxed);
      ui::status().tape_seconds.store(static_cast<float>(position_) / static_cast<float>(storage_.sample_rate()),
                                      std::memory_order_relaxed);
      Producer::commit([&](TapeAudioState& s) {
        s.transport = transport_;
        s.position = position_;
        s.loop_in = loop_in_;
        s.loop_out = loop_out_;
        s.loop_on = loop_on_;
        s.tape_end = std::max(tape_end_, storage_.tape_end.load());
        s.length = length_;
        s.sample_rate = storage_.sample_rate();
        s.wind = wind_;
        s.peaks = peaks;
      });
    }

  private:
    [[nodiscard]] int armed() const noexcept
    {
      return std::clamp<int>(Consumer::state().armed, 0, num_tracks - 1);
    }

    void seek(std::int64_t pos) noexcept
    {
      position_ = std::clamp<std::int64_t>(pos, 0, length_ - 1);
    }

    void publish_loop() noexcept
    {
      storage_.loop_in = loop_in_;
      storage_.loop_out = loop_out_;
      storage_.loop_on = loop_on_;
      storage_.meta_dirty = true;
    }

    TapeStorage& storage_;
    Takes& takes_;
    const std::int64_t length_;
    Transport transport_ = Transport::stopped;
    std::int64_t position_ = 0;
    std::int64_t loop_in_ = 0;
    std::int64_t loop_out_ = 0;
    bool loop_on_ = false;
    std::int64_t tape_end_ = 0;
    float wind_ = 0;
  };

  std::unique_ptr<ITapeAudio> make_audio(itc::Context& ctx, TapeStorage& storage, Takes& takes)
  {
    return std::make_unique<Audio>(ctx, storage, takes);
  }

} // namespace otto::engines::tape
