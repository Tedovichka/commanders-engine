// The Windows engine on WebGPU (NativeDevice.cpp): what the device of the browser port asks of Emscripten.
#pragma once

#include <webgpu/webgpu.h>

#define EMSCRIPTEN_KEEPALIVE

#ifdef __cplusplus
extern "C" {
#endif
// Milliseconds, as performance.now() of the page.
double emscripten_get_now(void);
// The device of WebGPU: the page gave the browser's; here NativeDevice.cpp makes one of the native library.
WGPUDevice emscripten_webgpu_get_device(void);
#ifdef __cplusplus
}
#endif
