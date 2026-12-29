// The Android app: the extensions of WebGL that the device of web/ asks for, answered by those of GLES3 on the context
// of EGL (android/device/AndroidEgl.cpp).
#pragma once

#include <GLES3/gl3.h>

typedef int EMSCRIPTEN_WEBGL_CONTEXT_HANDLE;

/// True when the context has the GLES extension of the WebGL extension of that name: WEBGL_compressed_texture_s3tc,
/// EXT_texture_filter_anisotropic, EXT_disjoint_timer_query_webgl2.
#ifdef __cplusplus
extern "C"
#endif
int emscripten_webgl_enable_extension(EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context, const char* extension);
