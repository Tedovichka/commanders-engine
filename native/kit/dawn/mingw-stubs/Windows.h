// mingw-w64 names this header windows.h, and the Linux file system of the cross build tells the two apart.
// Dawn/Tint include <Windows.h> in a few files (the Windows SDK on Windows does not care about the case).
#include <windows.h>
