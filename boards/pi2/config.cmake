# Raspberry Pi 2B build: JustBoom DAC (ALSA/JACK via RtAudio), SPI screen via Linux fbdev.
# Input: any evdev keyboard (USB keyboard, or the Pico running QMK). MIDI in via the ALSA sequencer.
otto_include_board(parts/audio/rtaudio)
otto_include_board(parts/ui/fbdev)
otto_include_board(parts/controller/evdev)
