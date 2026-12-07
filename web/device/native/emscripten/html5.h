// The Windows engine on WebGPU (NativeDevice.cpp): the contexts of WebGL of the page, which it has none of.
#pragma once

typedef int EMSCRIPTEN_WEBGL_CONTEXT_HANDLE;
inline int emscripten_webgl_enable_extension(EMSCRIPTEN_WEBGL_CONTEXT_HANDLE, const char*) { return 0; }
