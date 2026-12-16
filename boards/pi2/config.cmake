# Raspberry Pi 2B build: JustBoom DAC (ALSA/JACK via RtAudio), SPI screen via Linux fbdev.
# Input: any evdev keyboard (USB keyboard, or the Pico running QMK). MIDI in via the ALSA sequencer.
otto_include_board(parts/audio/rtaudio)
otto_include_board(parts/ui/fbdev)
otto_include_board(parts/controller/evdev)
# BEEPBOOP: the 16 piano keys are one chromatic row (QMK sends seq0..seq15 in pitch order C..D#'),
# not OTTO's white = seq / black = channel layout. See src/app/layers/piano_key_layer.hpp.
target_compile_definitions(otto_src PUBLIC OTTO_CHROMATIC_PIANO_KEYS)
