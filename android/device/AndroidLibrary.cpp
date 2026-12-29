// The Android app: what the page gives the engine in the browser (web/device/web_library.js) that the app's engine does
// not have, or has elsewhere: the GL context is AndroidEgl.cpp's, the fonts AndroidFonts.cpp's, the sound AndroidAudio.cpp's.
#include <cstdint>

extern "C" {

/// No device of WebGPU: the app draws with GLES3.
int web_gpu_available()
{
	return 0;
}

// The cursor of the page: none for the fingers. A mouse of the device shows the system's pointer for now.
void web_cursor_set(const uint8_t*, int, int, int, int) {}
void web_cursor_show(int) {}
void web_cursor_file(int, const uint8_t*, int) {}
void web_cursor_use(int) {}
// The cursor of a pad, which the page draws.
void web_pad_cursor(int, int, int) {}

// The gamma ramp, which the page applies to its canvas; the app's frame is not ramped yet.
void web_gamma_ramp(const uint16_t*) {}

// The picture of a frame for the page's commanders.snapshot(), which the app never asks for.
void web_snapshot_ready(const uint8_t*, int, int) {}

} // extern "C"
