// The Android app: the few things of Emscripten that the device of web/ uses (web/device), from the NDK. The rest of
// Emscripten (EM_ASM, EM_JS, the main loop) belongs to the browser alone and has no place here.
#pragma once

#include <time.h>

#define EMSCRIPTEN_KEEPALIVE __attribute__((used, visibility("default")))

/// Milliseconds of a monotonic clock, as performance.now() of the page.
static inline double emscripten_get_now(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec * 1000.0 + (double)now.tv_nsec / 1000000.0;
}
