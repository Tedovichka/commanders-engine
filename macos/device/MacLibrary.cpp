// The macOS app: what the page gives the engine in the browser (web/device/web_library.js) that the app's engine has no
// use for. The device is macos/platform/MacDevice.mm's, the fonts MacFonts.mm's, the sound MacAudio.cpp's, the cursors of
// the game MacCursor.mm's.
#include <cstdint>

extern "C" {

// The cursor of Direct3D, which the game does not use: it sets the cursors of Windows (web/device/WebCursor.cpp).
void web_cursor_set(const uint8_t*, int, int, int, int) {}
void web_cursor_show(int) {}
// The cursor of a pad, which the page draws: the app reads no pad.
void web_pad_cursor(int, int, int) {}

// The gamma ramp: the device draws its picture through the ramp itself at its Present on WebGPU.
void web_gamma_ramp(const uint16_t*) {}

} // extern "C"
