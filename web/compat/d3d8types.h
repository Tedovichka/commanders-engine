// The browser port: the header of DirectX 8 as the headers declare it for Windows, with the IIDs of the
// interfaces and the version of the driver as a LARGE_INTEGER, which the engine reads. The device on
// WebGL2 of device/ implements its interfaces.
#pragma once
#include "win32_compat.h"
#ifndef _WIN32
#define _WIN32 1
#define WEB_COMPAT_DEFINED_WIN32
#endif
// TheSuperHackers @bugfix tedovichka 15/11/2026 A 64-bit target (the Android app's arm64) as Win64: the headers pack their
// structures to four bytes only on 32-bit Windows (d3d8types.h), and a header of DirectX that includes them by its own
// path (d3dx8.h) does not get the _WIN32 above. Packed in some files and not in others, D3DLOCKED_RECT had its pointer at
// another offset in each, and the lock of a texture handed back a broken pointer.
#if defined(__LP64__) && !defined(_WIN64)
#define _WIN64 1
#define WEB_COMPAT_DEFINED_WIN64
#endif
#include_next <d3d8types.h>
#ifdef WEB_COMPAT_DEFINED_WIN64
#undef _WIN64
#undef WEB_COMPAT_DEFINED_WIN64
#endif
#ifdef WEB_COMPAT_DEFINED_WIN32
#undef _WIN32
#undef WEB_COMPAT_DEFINED_WIN32
#endif
