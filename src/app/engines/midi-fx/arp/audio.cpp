#include <cmath>

#include <Gamma/Domain.h>

#include "app/services/audio.hpp"

#include "arp.hpp"

namespace otto::engines::arp {
  using namespace otto;
  struct Audio final : AudioDomain, itc::Consumer<State>, IMidiFXAudio {
    Audio(itc::Context& ch) : Consumer(ch) {}

    // Necessary state to store in the audio object
    ArpeggiatorState arp_state;
    NoteArray notes_;
    NoteVector current_notes_;
    PlayModeFunc playmode_func_ = play_modes::up;
    OctaveModeFunc octavemode_func_ = octave_modes::standard;
    /// Samples since the current step started, and whether a pattern is running (some notes held)
    double pos_ = 0;
    bool running_ = false;
    bool gate_open_ = false;
    std::size_t frames_ = 0;
    double sample_rate_ = 48000;
    /// The arp plays its notes at the velocity of the last key pressed
    float velocity_ = 0.5f;

    // Helper functions
    static void insert_note(NoteArray& notes, std::uint8_t note)
    {
      std::int8_t t = notes.empty() ? 0 : notes.back().t + 1;
      notes.push_back({note, t});
    }

    static void erase_note(NoteArray& notes, std::uint8_t note)
    {
      std::erase_if(notes, [&](NoteTPair& ntp) { return ntp.note == note; });
    }
    // Note On
    void handle(const midi::NoteOn ev) noexcept override
    {
      // TODO: Move this to the dispatcher!
      if (!state().active) {
        target().handle(ev);
        return;
      }
      insert_note(notes_, ev.note);
      velocity_ = static_cast<float>(ev.velocity);
      arp_state.invalidate_om_cache();
    }
    /// Note Off
    void handle(const midi::NoteOff ev) noexcept override
    {
      // TODO: Move this to the dispatcher!
      if (!state().active) {
        target().handle(ev);
        return;
      }
      erase_note(notes_, ev.note);
      arp_state.invalidate_om_cache();
    };

    void notes_off() noexcept
    {
      for (auto note : current_notes_) {
        target().handle(midi::NoteOff{.note = note});
      }
      current_notes_.clear();
      gate_open_ = false;
    }

    /// Called once per audio buffer, before the synth. Steps are timed in samples, so the tempo is exact on
    /// average; each note starts at the buffer boundary nearest its step (about 5 ms at 256 frames).
    void process() noexcept override
    {
      // TODO: Should be a part of the EngineDispatcher
      if (!state().active || notes_.empty()) {
        if (running_) notes_off();
        running_ = false;
        return;
      }
      if (frames_ == 0) {
        frames_ = buffer_pool().allocate().size();
        sample_rate_ = gam::Domain::master().spu();
      }
      const double step = sample_rate_ * 60.0 /
                          (static_cast<double>(state().tempo) *
                           rates[static_cast<std::size_t>(static_cast<int>(state().rate))].steps_per_beat);
      // The first key starts the pattern at once, instead of waiting for a free-running clock
      if (!running_) {
        running_ = true;
        pos_ = step;
      }
      const double gate = step * std::clamp(static_cast<double>(state().note_length), 0.02, 0.95);
      if (gate_open_ && pos_ >= gate) notes_off();
      if (pos_ >= step) {
        notes_off();
        pos_ = std::fmod(pos_, step);
        current_notes_ = octavemode_func_(arp_state, notes_, playmode_func_);
        midi::NoteOn on{};
        on.velocity = velocity_;
        for (auto note : current_notes_) {
          on.note = note;
          target().handle(on);
        }
        gate_open_ = true;
      }
      pos_ += static_cast<double>(frames_);
    }

    void on_state_change(const State& s) noexcept override
    {
      playmode_func_ = play_modes::func(s.playmode);
      if (octavemode_func_ != octave_modes::func(s.octavemode)) {
        octavemode_func_ = octave_modes::func(s.octavemode);
        arp_state.invalidate_om_cache();
      }
    }
  };

  std::unique_ptr<IMidiFXAudio> make_audio(itc::Context& ctx)
  {
    return std::make_unique<Audio>(ctx);
  }

} // namespace otto::engines::arp
