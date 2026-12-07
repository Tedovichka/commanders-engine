// The browser port: Windows header process.h, see win32_compat.h: a browser starts no programs.
#pragma once
#include "win32_compat.h"
#define _P_WAIT 0
#define _P_NOWAIT 1
inline intptr_t _spawnl(int, const char*, const char*, ...) { return -1; }
