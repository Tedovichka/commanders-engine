// The browser port (from linux-server/compat): ddraw.h of DirectX, for the header of DDS files. Without WIN32 it declares
// HRESULT as long, which on x86_64 is not the HRESULT of four bytes that compat has: its own
// HRESULT goes under another name, for the callbacks it declares with it.
#pragma once
#include "win32_compat.h"
#define HRESULT DDRAW_HRESULT
#include_next <ddraw.h>
#undef HRESULT
