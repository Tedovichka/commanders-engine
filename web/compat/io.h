// The browser port: Windows header io.h, see win32_compat.h: the file handles of the C runtime of MSVC.
#pragma once
#include "win32_compat.h"
#include <fcntl.h>
#include <unistd.h>
#ifndef _O_RDONLY
#define _O_RDONLY O_RDONLY
#define _O_WRONLY O_WRONLY
#define _O_RDWR O_RDWR
#define _O_CREAT O_CREAT
#define _O_TRUNC O_TRUNC
#define _O_APPEND O_APPEND
#define _O_EXCL O_EXCL
#define _O_BINARY 0
#define _O_TEXT 0
#endif
#ifndef _S_IREAD
#define _S_IREAD S_IRUSR
#define _S_IWRITE S_IWUSR
#endif
inline int _open(const char* path, int flags, int mode = 0) { return open(path, flags, mode); }
inline int _close(int handle) { return close(handle); }
inline int _read(int handle, void* buffer, unsigned int count) { return static_cast<int>(read(handle, buffer, count)); }
inline int _write(int handle, const void* buffer, unsigned int count) { return static_cast<int>(write(handle, buffer, count)); }
inline long _lseek(int handle, long offset, int origin) { return static_cast<long>(lseek(handle, offset, origin)); }
