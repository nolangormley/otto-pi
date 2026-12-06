# Raspberry Pi 2B build: JustBoom DAC (ALSA/JACK via RtAudio), SPI screen via Linux fbdev.
# Input: none yet (milestone 4 adds the Pico). MIDI in works through the ALSA sequencer.
otto_include_board(parts/audio/rtaudio)
otto_include_board(parts/ui/fbdev)
