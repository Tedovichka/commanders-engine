// The browser port: Windows header direct.h, see win32_compat.h.
#pragma once
#include "win32_compat.h"
#include <sys/stat.h>
#include <unistd.h>
inline int _mkdir(const char* path) { return mkdir(path, 0755); }
inline int _rmdir(const char* path) { return rmdir(path); }
inline int _chdir(const char* path) { return chdir(path); }
inline char* _getcwd(char* buffer, int size) { return getcwd(buffer, size); }
