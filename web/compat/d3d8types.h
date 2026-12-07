// The browser port: the header of DirectX 8 as the headers declare it for Windows, with the IIDs of the
// interfaces and the version of the driver as a LARGE_INTEGER, which the engine reads. The device on
// WebGL2 of device/ implements its interfaces.
#pragma once
#include "win32_compat.h"
#ifndef _WIN32
#define _WIN32 1
#define WEB_COMPAT_DEFINED_WIN32
#endif
#include_next <d3d8types.h>
#ifdef WEB_COMPAT_DEFINED_WIN32
#undef _WIN32
#undef WEB_COMPAT_DEFINED_WIN32
#endif
