# Renders with Skia's CPU raster backend and copies frames to a Linux framebuffer
# (e.g. /dev/fb1 from the PiTFT's fbtft/DRM driver). No GL, no X11.
# Falls back to headless (render and discard) if no framebuffer is available.
