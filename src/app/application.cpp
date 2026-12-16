#include "application.hpp"

#include <unistd.h>

#include <fstream>

#include <argparse/argparse.hpp>

#include "lib/engines/synthdispatcher/synthdispatcher.hpp"
#include "lib/globals.hpp"
#include "lib/graphics/ui.hpp"
#include "lib/voices/voice_manager.hpp"

#include "app/engines/master/master.hpp"
#include "app/engines/midi-fx/arp/arp.hpp"
#include "app/engines/slots/slots.hpp"
#include "app/engines/synths/drums/drums.hpp"
#include "app/engines/synths/piano/piano.hpp"
#include "app/engines/synths/chiptune/chiptune.hpp"
#include "app/engines/synths/granular/granular.hpp"
#include "app/engines/synths/nuke/nuke.hpp"
#include "app/engines/synths/organ/organ.hpp"
#include "app/engines/synths/ottofm/ottofm.hpp"
#include "app/engines/synths/wavetable/wavetable.hpp"
#include "app/engines/synths/pluck/pluck.hpp"
#include "app/engines/tape/tape.hpp"
#include "app/layers/key_encoder_layer.hpp"
#include "app/layers/navigator.hpp"
#include "app/layers/piano_key_layer.hpp"
#include "app/layers/power_off.hpp"
#include "app/services/audio.hpp"
#include "app/services/config.hpp"
#include "app/services/controller.hpp"
#include "app/services/dev_console.hpp"
#include "app/services/graphics.hpp"
#include "app/services/led_manager.hpp"
#include "app/services/logic_thread.hpp"
#include "app/services/runtime.hpp"
#include "app/services/state.hpp"
#include "app/services/ui_manager.hpp"

#include "board/midi_driver.hpp"

#ifdef OTTO_BOARD_PARTS_CONTROLLER_EMULATOR
#include "board/emulator.hpp"
#endif

namespace otto {
  using namespace services;

  // NOLINTNEXTLINE
  int main(int argc, char* argv[])
  {
    argparse::ArgumentParser args("otto-core");

    args
      .add_argument("-l", "--log-level") //
      .help("Set log level. Options: trace, debug, info, warning, error, critical, off")
      .default_value(std::string("info"));

    args
      .add_argument("-d", "--data-dir") //
      .help("Set the data directory")
      .default_value(std::filesystem::path("./data"))
      .action([](const std::string& s) { return std::filesystem::path(s); });

    args
      .add_argument("-r", "--resources-dir") //
      .help("Set the location of resource files")
      .default_value(std::filesystem::path("./resources"))
      .action([](const std::string& s) { return std::filesystem::path(s); });

#ifdef OTTO_BOARD_PARTS_CONTROLLER_EMULATOR
    args
      .add_argument("-e", "--emulator") //
      .help("Show emulator")
      .default_value(false)
      .implicit_value(true);
#endif

    args
      .add_argument("--dev-console") //
      .help("Start with dev console")
      .default_value(false)
      .implicit_value(true);

    args
      .add_argument("-o", "--option") //
      .default_value<std::vector<std::string>>({})
      .append()
      .help("Set a config option. format: /option/path=json_value");

    args
      .add_argument("-c", "--config") //
      .help("Config file path");

    args
      .add_argument("--write-config") //
      .help("Write config file on exit. This will include options set in the file when read, default options, and "
            "options passed on the command line")
      .default_value(false)
      .implicit_value(true);

    try {
      args.parse_args(argc, argv);
    } catch (std::runtime_error& e) {
      std::cerr << e.what() << std::endl;
      std::cerr << args;
      return 1;
    }

    // Before any other thread starts: it blocks SIGINT / SIGTERM / SIGUSR1 in this thread and in every thread
    // started later, so only its waiter thread gets them. A thread started earlier would take a SIGTERM and die.
    RuntimeController rt;
    log::init();
    log::set_level(log::level::from_str(args.get<std::string>("--log-level")));

    auto data_dir = args.get<std::filesystem::path>("--data-dir");
    auto resources_dir = args.get<std::filesystem::path>("--resources-dir");
    globals::init::data_dir(data_dir);
    globals::init::resource_dir(resources_dir);

    std::unique_ptr<drivers::IGraphicsDriver> graphics_driver;
#ifdef OTTO_BOARD_PARTS_CONTROLLER_EMULATOR
    if (args.get<bool>("--emulator")) {
      graphics_driver = std::make_unique<board::Emulator>();
    } else
#endif
    {
      graphics_driver = drivers::IGraphicsDriver::make_default();
    }

    // Services
    auto confman = [&] {
      if (auto conf = args.present("--config")) {
        return ConfigManager(std::filesystem::path(*conf));
      }
      return ConfigManager::make_default();
    }();
    for (const auto& opt : args.get<std::vector<std::string>>("--option")) {
      auto [path, val] = util::split_string(opt, '=');
      confman.set_option(json::pointer(std::string(path)), json::value::parse(val));
    }

    LogicThread logic_thread;
    Controller controller(rt, confman);
    Graphics graphics(rt, std::move(graphics_driver));
    Audio audio(drivers::IAudioDriver::make_default(confman));
    StateManager stateman(data_dir / "state.json");
    tl::optional<DevConsole> dev_console;
    if (args.get<bool>("--dev-console")) {
      dev_console.emplace(rt);
    }

    // Key/LED Layers
    LayerStack layers;
    auto piano = layers.make_layer<PianoKeyLayer>(audio.midi());
    auto nav_km = layers.make_layer<NavKeyMap>(confman);
    stateman.add("navigation", std::ref(nav_km));

    // Context
    itc::Context ctx;
    itc::PersistanceProvider persistance(ctx);
    stateman.add("context", std::ref(persistance));

    // Sound slots
    auto sound_slots = engines::slots::SoundSlots::make(ctx);
    nav_km.bind_nav_key(Key::slots, sound_slots.overlay_screen);

    // Synth Dispatcher
    auto synth = otto::make_synthdispatcher(sound_slots.logic->managed_ctx());
    synth.logic->register_engine(std::move(engines::ottofm::factory));
    synth.logic->register_engine(std::move(engines::nuke::factory));
    synth.logic->register_engine(std::move(engines::drums::factory));
    synth.logic->register_engine(std::move(engines::piano::factory));
    synth.logic->register_engine(std::move(engines::chiptune::factory));
    synth.logic->register_engine(std::move(engines::wavetable::factory));
    synth.logic->register_engine(std::move(engines::organ::factory));
    synth.logic->register_engine(std::move(engines::pluck::factory));
    synth.logic->register_engine(std::move(engines::granular::factory));

    nav_km.bind_nav_key(Key::synth, synth.main_screen);
    nav_km.bind_nav_key(Key::envelope, synth.mod_screen);
    nav_km.bind_nav_key(Key::voices, synth.voices_screen);

    nav_km.bind_nav_key(Key::synth, synth.selector_screen, true);

    // ARP
    auto midifx_eng = engines::arp::factory.make_all(sound_slots.logic->managed_ctx());
    midifx_eng.audio->set_target(&synth.audio->midi_handler());
    nav_km.bind_nav_key(Key::arp, midifx_eng.screen);

    // Master
    auto master = engines::master::Master::make(ctx["master"], audio.driver().mixer());
    nav_km.bind_nav_key(Key::master, master.screen);

    // Tape (4-track recorder). Lives outside the sound slots: the tape is not part of a sound.
    auto tape = engines::tape::Tape::make(ctx["tape"], confman, confman, static_cast<int>(audio.driver().sample_rate()),
                                          data_dir / "tape");
    nav_km.bind_nav_key(Key::looper, tape.screen);
    // TAKES (record screen): every recorded pass, with tempo and quantize
    nav_km.bind_nav_key(Key::sampler, tape.takes_screen);
    // Notes on their way to the synth go past the takes, so each take knows where its notes start
    tape.takes->tap.target = &synth.audio->midi_handler();
    midifx_eng.audio->set_target(&tape.takes->tap);
    // PLAY/RECORD work on every screen. Added after the navigator so it takes priority for its keys.
    engines::tape::TransportLayer tape_keys(tape, nav_km);
    layers.add_layer(tape_keys);
    // No encoders fitted yet: PLUS / MINUS turn the selected encoder. Topmost layer, so it sees those keys first.
    KeyEncoderLayer key_encoders(confman, nav_km, layers, tape_keys, piano);
    layers.add_layer(key_encoders);
    // SHIFT + MASTER held: save and power off. In front of the whole stack, so it sees the keys every layer gets.
    PowerOffChord power_off(confman, rt, layers);

    // Drivers
    RtMidiDriver rt_midi_driver(audio.midi());
    LedManager ledman(controller.port_writer());

    // Start services
    auto stop_midi = audio.set_midi_handler(&*midifx_eng.audio);
    auto stop_audio = audio.set_process_callback([&](Audio::CallbackData data) {
      midifx_eng.audio->process();
      auto res = synth.audio->process();
      tape.audio->process(res);
      ui::Scope::push({res.data(), res.size()});
      stdr::copy(util::zip(res, res), data.output.begin());
    });
    auto stop_input = controller.set_input_handler(power_off);
    if (dev_console) dev_console->set_input_handler(&layers);

    auto stop_graphics = graphics.show([&](skia::Canvas& ctx) {
      key_encoders.tick();
      power_off.tick();
      ledman.process(layers);
      if (PowerOffChord::stage() != PowerOffStage::none) {
        PowerOffChord::draw(ctx);
        return;
      }
      ctx.save();
      nav_km.nav().draw(ctx);
      ctx.restore();
    });

    stateman.read_from_file();
    // Start on the synth screen when no screen was saved, instead of a blank display
    GraphicsDomain::static_executor().execute([&] {
      if (nav_km.nav().current_screen() == nullptr) nav_km.nav().navigate_to(synth.main_screen);
    });

    // Run
    // The state is serialized on the logic thread, which owns it, and written here.
    // Only a changed state is written, so an idle device does not wear the SD card.
    auto save_state = [&] { stateman.write_if_changed(logic_thread.executor().block_on([&] { return stateman.dump(); })); };

    // Pack voltage from beepboop-keys (the Pico's battery sense), for the status bar. Stays 0 without it.
    auto read_battery = [] {
      std::ifstream f("/run/beepboop/battery");
      int mv = 0;
      if (f >> mv) ui::status().battery_mv.store(mv, std::memory_order_relaxed);
    };

    LOGI("Init done!");
    read_battery();
    // Autosave, so a power cut loses at most the last few seconds of sound edits
    constexpr auto autosave_interval = 3s;
    while (!rt.wait_for_stop_for(autosave_interval)) {
      save_state();
      read_battery();
    }
    const bool powering_off = rt.exit_code() == ExitCode::power_off;
    if (powering_off) PowerOffChord::set_stage(PowerOffStage::saving);
    LOGI("Shutting down");
    if (dev_console) dev_console->set_input_handler(nullptr);

    save_state();


    if (args.get<bool>("--write-config")) {
      confman.write_to_file();
    }

    // Orderly teardown. State commits queue lambdas on the other threads that point into each state's provider,
    // and a provider is freed together with the last engine using it. So stop input, audio and drawing first,
    // then let every thread run what is still queued, and only then let the engines go out of scope.
    // Without this, OTTO crashed on exit with heap corruption (seen with AddressSanitizer).
    stop_input.run_now();
    stop_audio.run_now();
    stop_midi.run_now();
    if (powering_off) {
      // Save the takes and the tape now rather than in their destructors, so the screen can say when it is safe
      tape.takes->stop();
      tape.storage->stop_saver();
      ::sync();
      PowerOffChord::set_stage(PowerOffStage::done);
      LOGI("Saved. OK to switch off.");
      // Let the graphics thread draw the message. The framebuffer keeps it after OTTO exits.
      std::this_thread::sleep_for(300ms);
    }
    stop_graphics.run_now();
    for (int i = 0; i < 2; i++) {
      audio.executor().sync();
      logic_thread.executor().sync();
      graphics.executor().sync();
    }
    return static_cast<int>(rt.exit_code());
  }

} // namespace otto
