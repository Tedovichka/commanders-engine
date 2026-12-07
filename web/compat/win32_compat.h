// The part of the Windows API that the engine uses, for the browser port. Copied from linux-server/compat
// of feature/linux-server, with what the client needs beyond the server at the end (win32_web.cpp).
// Every Windows header of the engine resolves to a file in this folder that includes this one. Types
// have the sizes of Win32: wasm32 has the int, long and pointers of 32 bits of i686; wchar_t has two
// bytes (-fshort-wchar).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <cwchar>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <Utility/compat.h>

static_assert(sizeof(wchar_t) == 2, "The browser port is built with -fshort-wchar");

// Calling conventions and declarations of MSVC.
#define FAR
#define NEAR
#define PASCAL
#ifndef WINAPI
#define WINAPI
#endif
#ifndef CALLBACK
#define CALLBACK
#endif
#ifndef APIENTRY
#define APIENTRY
#endif
#ifndef __stdcall
#define __stdcall
#endif
#ifndef _stdcall
#define _stdcall
#endif
#ifndef __declspec
#define __declspec(x)
#endif

// Basic types. On x86_64 they keep the sizes of Win64 (LLP64): DWORD and LONG of four bytes, the
// _PTR types of the size of a pointer; long of Linux has eight bytes there.
typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
#if defined(__LP64__)
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef uint32_t ULONG;
#else
typedef unsigned long DWORD;
typedef long LONG;
typedef unsigned long ULONG;
#endif
typedef unsigned int UINT;
typedef int INT;
typedef short SHORT;
typedef unsigned short USHORT;
typedef char CHAR;
typedef unsigned char UCHAR;
typedef float FLOAT;
typedef long long LONGLONG;
typedef unsigned long long ULONGLONG;
typedef unsigned long long DWORD64;
typedef LONG HRESULT;
typedef DWORD* LPDWORD;
typedef void* LPVOID;
typedef const void* LPCVOID;
typedef char* LPSTR;
typedef const char* LPCSTR;
typedef BYTE* LPBYTE;
#if defined(__LP64__)
typedef intptr_t LPARAM;
typedef uintptr_t WPARAM;
typedef intptr_t LRESULT;
typedef intptr_t INT_PTR;
typedef uintptr_t UINT_PTR;
typedef intptr_t LONG_PTR;
typedef uintptr_t ULONG_PTR;
typedef uintptr_t DWORD_PTR;
#else
typedef long LPARAM;
typedef unsigned int WPARAM;
typedef long LRESULT;
typedef int INT_PTR;
typedef unsigned int UINT_PTR;
typedef long LONG_PTR;
typedef unsigned long ULONG_PTR;
typedef unsigned long DWORD_PTR;
#endif
typedef ULONG_PTR SIZE_T;
static_assert(sizeof(DWORD) == 4 && sizeof(LONG) == 4 && sizeof(ULONG_PTR) == sizeof(void*), "The types of Windows keep their sizes");

typedef void* HANDLE;
typedef HANDLE HWND;
typedef HANDLE HINSTANCE;
typedef HANDLE HMODULE;
typedef HANDLE HDC;
typedef HANDLE HKEY;
typedef HANDLE HICON;
typedef HANDLE HCURSOR;
typedef HANDLE HBITMAP;
typedef HANDLE HFONT;
typedef HANDLE HGLOBAL;
typedef HANDLE HMENU;
typedef HANDLE HBRUSH;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef MAX_PATH
#define MAX_PATH 260
#endif
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)
#define S_OK ((HRESULT)0)
#define E_FAIL ((HRESULT)0x80004005L)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)

#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define LOBYTE(w) ((BYTE)(((DWORD_PTR)(w)) & 0xff))
#define HIBYTE(w) ((BYTE)((((DWORD_PTR)(w)) >> 8) & 0xff))
#define MAKELONG(a, b) ((LONG)(((WORD)(((DWORD_PTR)(a)) & 0xffff)) | ((DWORD)((WORD)(((DWORD_PTR)(b)) & 0xffff))) << 16))
#define MAKEWORD(a, b) ((WORD)(((BYTE)(((DWORD_PTR)(a)) & 0xff)) | ((WORD)((BYTE)(((DWORD_PTR)(b)) & 0xff))) << 8))

typedef struct tagPOINT { LONG x; LONG y; } POINT;
typedef struct tagRECT { LONG left; LONG top; LONG right; LONG bottom; } RECT;
typedef struct tagSIZE { LONG cx; LONG cy; } SIZE;

// Strings of the C runtime of MSVC.
#ifndef _snprintf
#define _snprintf snprintf
#endif
#ifndef _vsnprintf
#define _vsnprintf vsnprintf
#endif

// Errors.
#define ERROR_SUCCESS 0L
#define NO_ERROR 0L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_ALREADY_EXISTS 183L
DWORD GetLastError();

// Time.
typedef struct _SYSTEMTIME {
	WORD wYear; WORD wMonth; WORD wDayOfWeek; WORD wDay;
	WORD wHour; WORD wMinute; WORD wSecond; WORD wMilliseconds;
} SYSTEMTIME, *LPSYSTEMTIME;
typedef union _LARGE_INTEGER {
	struct { DWORD LowPart; LONG HighPart; };
	struct { DWORD LowPart; LONG HighPart; } u;
	LONGLONG QuadPart;
} LARGE_INTEGER;
typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME;
void GetLocalTime(SYSTEMTIME* time);
void GetSystemTime(SYSTEMTIME* time);
// GetTickCount, timeGetTime and Sleep: Utility/time_compat.h and thread_compat.h.
BOOL QueryPerformanceCounter(LARGE_INTEGER* count);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency);

// Threads and their locks.
typedef struct _CRITICAL_SECTION { void* mutex; } CRITICAL_SECTION, *LPCRITICAL_SECTION;
void InitializeCriticalSection(CRITICAL_SECTION* section);
void DeleteCriticalSection(CRITICAL_SECTION* section);
void EnterCriticalSection(CRITICAL_SECTION* section);
void LeaveCriticalSection(CRITICAL_SECTION* section);
BOOL TryEnterCriticalSection(CRITICAL_SECTION* section);
BOOL CloseHandle(HANDLE handle);
DWORD GetCurrentProcessId();

// Memory and strings of the Windows API, as the loaders of the models use them. lstrcmpi compares
// without case, which is all its callers ask of it.
inline void ZeroMemory(void* dest, size_t length) { memset(dest, 0, length); }
inline void CopyMemory(void* dest, const void* source, size_t length) { memcpy(dest, source, length); }
inline char* lstrcpy(char* dest, const char* source) { return strcpy(dest, source); }
inline char* lstrcpyn(char* dest, const char* source, int length)
{
	if (length > 0)
	{
		strncpy(dest, source, length - 1);
		dest[length - 1] = '\0';
	}
	return dest;
}
inline char* lstrcat(char* dest, const char* source) { return strcat(dest, source); }
inline int lstrlen(const char* text) { return text != nullptr ? (int)strlen(text) : 0; }
inline int lstrcmp(const char* a, const char* b) { return strcmp(a, b); }
inline int lstrcmpi(const char* a, const char* b) { return strcasecmp(a, b); }
inline char* _strdup(const char* text) { return strdup(text); }

// The C runtime of MSVC.
#ifndef __max
#define __max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#ifndef __min
#define __min(a, b) (((a) < (b)) ? (a) : (b))
#endif
#define _isnan(x) __builtin_isnan(x)
#define _finite(x) __builtin_isfinite(x)
char* itoa(int value, char* buffer, int radix);
char* _itoa(int value, char* buffer, int radix);
char* ltoa(long value, char* buffer, int radix);
char* _ltoa(long value, char* buffer, int radix);
char* ultoa(unsigned long value, char* buffer, int radix);

// Wide string types.
typedef wchar_t* PWSTR;
typedef const wchar_t* PCWSTR;

// Files and folders. Paths go to the system as they are; the engine writes them with / or \.
#define _stat stat
#define _S_IFDIR S_IFDIR
#define _S_IFREG S_IFREG
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_NORMAL 0x80
DWORD GetCurrentDirectory(DWORD size, char* buffer);
BOOL SetCurrentDirectory(const char* path);
BOOL CreateDirectory(const char* path, void* security);
BOOL DeleteFile(const char* path);
BOOL CopyFile(const char* from, const char* to, BOOL failIfExists);
BOOL MoveFile(const char* from, const char* to);
DWORD GetFileAttributes(const char* path);
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define GetCurrentDirectoryA GetCurrentDirectory
#define SetCurrentDirectoryA SetCurrentDirectory
#define CreateDirectoryA CreateDirectory
#define DeleteFileA DeleteFile

// The program: its arguments, set by main, and its file.
extern int __argc;
extern char** __argv;
DWORD GetModuleFileName(HMODULE module, char* buffer, DWORD size);
#define GetModuleFileNameA GetModuleFileName
HMODULE GetModuleHandle(const char* name);

// Libraries: there is one, d3d8.dll, whose Direct3DCreate8 is the device of device/ on WebGL2.
typedef int (*FARPROC)();
HMODULE LoadLibrary(const char* name);
FARPROC GetProcAddress(HMODULE module, const char* name);
BOOL FreeLibrary(HMODULE module);
#define LoadLibraryA LoadLibrary

// Memory.
#define GMEM_FIXED 0x0000
#define GMEM_ZEROINIT 0x0040
#define GPTR (GMEM_FIXED | GMEM_ZEROINIT)
HGLOBAL GlobalAlloc(UINT flags, SIZE_T bytes);
HGLOBAL GlobalFree(HGLOBAL memory);

// The floating point unit.
inline void _fpreset() {}

// The registry: the keys that the page sets for the game (web_registry_set), in memory.
#define HKEY_CLASSES_ROOT ((HKEY)(ULONG_PTR)0x80000000)
#define HKEY_CURRENT_USER ((HKEY)(ULONG_PTR)0x80000001)
#define HKEY_LOCAL_MACHINE ((HKEY)(ULONG_PTR)0x80000002)
#define KEY_READ 0x20019
#define KEY_WRITE 0x20006
#define KEY_ALL_ACCESS 0xF003F
#define REG_NONE 0
#define REG_SZ 1
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_OPTION_NON_VOLATILE 0
typedef DWORD REGSAM;
typedef HKEY* PHKEY;
LONG RegOpenKeyEx(HKEY key, const char* subKey, DWORD options, REGSAM access, PHKEY result);
LONG RegCreateKeyEx(HKEY key, const char* subKey, DWORD reserved, char* className, DWORD options, REGSAM access, void* security, PHKEY result, LPDWORD disposition);
LONG RegQueryValueEx(HKEY key, const char* name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD size);
LONG RegSetValueEx(HKEY key, const char* name, DWORD reserved, DWORD type, const BYTE* data, DWORD size);
LONG RegCloseKey(HKEY key);
#define RegOpenKeyExA RegOpenKeyEx
#define RegCreateKeyExA RegCreateKeyEx
#define RegQueryValueExA RegQueryValueEx
#define RegSetValueExA RegSetValueEx

// Windows and messages: the server has no window; a message box goes to the error output.
#define SW_HIDE 0
#define SW_SHOW 5
#define SW_SHOWNORMAL 1
#define MB_OK 0x0
#define MB_OKCANCEL 0x1
#define MB_YESNO 0x4
#define MB_ICONERROR 0x10
#define MB_ICONWARNING 0x30
#define MB_ICONINFORMATION 0x40
#define MB_SYSTEMMODAL 0x1000
#define MB_TASKMODAL 0x2000
#define MB_APPLMODAL 0x0
#define MB_SETFOREGROUND 0x10000
#define IDOK 1
#define IDCANCEL 2
#define IDYES 6
#define IDNO 7
int MessageBox(HWND window, const char* text, const char* caption, UINT type);
int MessageBoxW(HWND window, const wchar_t* text, const wchar_t* caption, UINT type);
#define MessageBoxA MessageBox
inline UINT GetDoubleClickTime() { return 500; }

// The search of files, case-blind as on Windows.
typedef struct _WIN32_FIND_DATAA
{
	DWORD dwFileAttributes;
	FILETIME ftCreationTime;
	FILETIME ftLastAccessTime;
	FILETIME ftLastWriteTime;
	DWORD nFileSizeHigh;
	DWORD nFileSizeLow;
	DWORD dwReserved0;
	DWORD dwReserved1;
	char cFileName[MAX_PATH];
	char cAlternateFileName[14];
} WIN32_FIND_DATA, WIN32_FIND_DATAA, *LPWIN32_FIND_DATA;
HANDLE FindFirstFile(const char* pattern, WIN32_FIND_DATA* data);
BOOL FindNextFile(HANDLE search, WIN32_FIND_DATA* data);
BOOL FindClose(HANDLE search);
#define FindFirstFileA FindFirstFile
#define FindNextFileA FindNextFile

// Mutexes and events of one process: the server is alone, nothing waits for them.
HANDLE CreateMutex(void* security, BOOL initialOwner, const char* name);
BOOL ReleaseMutex(HANDLE mutex);
#define CreateMutexA CreateMutex
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258L
#define INFINITE 0xFFFFFFFF
DWORD WaitForSingleObject(HANDLE handle, DWORD milliseconds);

// Windows of the desktop and the keyboard.
inline BOOL ShowWindow(HWND, int) { return TRUE; }
inline BOOL SetForegroundWindow(HWND) { return TRUE; }
inline HWND GetForegroundWindow() { return nullptr; }
inline BOOL IsIconic(HWND) { return FALSE; }
typedef HANDLE HKL;
inline HKL GetKeyboardLayout(DWORD) { return nullptr; }
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_DELETE 0x2E
#define VK_CAPITAL 0x14
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
inline short GetKeyState(int) { return 0; }
inline short GetAsyncKeyState(int) { return 0; }
inline int AddFontResource(const char*) { return 1; }
inline BOOL RemoveFontResource(const char*) { return TRUE; }
#define AddFontResourceA AddFontResource
#define RemoveFontResourceA RemoveFontResource

// Memory of the system.
typedef struct _MEMORYSTATUS
{
	DWORD dwLength;
	DWORD dwMemoryLoad;
	SIZE_T dwTotalPhys;
	SIZE_T dwAvailPhys;
	SIZE_T dwTotalPageFile;
	SIZE_T dwAvailPageFile;
	SIZE_T dwTotalVirtual;
	SIZE_T dwAvailVirtual;
} MEMORYSTATUS, *LPMEMORYSTATUS;
void GlobalMemoryStatus(MEMORYSTATUS* status);

// The version of the system: an NT, as the server does not care.
typedef struct _OSVERSIONINFOA
{
	DWORD dwOSVersionInfoSize;
	DWORD dwMajorVersion;
	DWORD dwMinorVersion;
	DWORD dwBuildNumber;
	DWORD dwPlatformId;
	char szCSDVersion[128];
} OSVERSIONINFO, OSVERSIONINFOA, *LPOSVERSIONINFO;
#define VER_PLATFORM_WIN32s 0
#define VER_PLATFORM_WIN32_WINDOWS 1
#define VER_PLATFORM_WIN32_NT 2
BOOL GetVersionEx(OSVERSIONINFO* info);
#define GetVersionExA GetVersionEx

// The program file as wide text.
DWORD GetModuleFileNameW(HMODULE module, wchar_t* buffer, DWORD size);

// Wide characters.
#ifndef iswascii
#define iswascii(c) (((unsigned)(c)) < 0x80)
#endif

// Access to a file, as access() of POSIX.
int _access(const char* path, int mode);

// COM, as the headers of DirectX 8 declare their interfaces. The server has the types of Direct3D
// for the data code of the models and the terrain, and no Direct3D behind them.
#ifndef interface
#define interface struct
#endif
#define CONST const
#define DECLARE_HANDLE(name) struct name##__ { int unused; }; typedef struct name##__* name
#define WINVER 0x0500
DECLARE_HANDLE(HMONITOR);
#define HMONITOR_DECLARED
typedef struct _GUID
{
	DWORD Data1;
	WORD Data2;
	WORD Data3;
	BYTE Data4[8];
} GUID, IID, CLSID;
typedef const GUID& REFGUID;
typedef const IID& REFIID;
typedef const CLSID& REFCLSID;
inline bool operator==(const GUID& a, const GUID& b) { return memcmp(&a, &b, sizeof(GUID)) == 0; }
inline bool operator!=(const GUID& a, const GUID& b) { return !(a == b); }
#define DEFINE_GUID(name, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
	static const GUID name = { l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }
#define STDMETHODCALLTYPE
#define STDAPI extern "C" HRESULT
#define STDMETHOD(method) virtual HRESULT STDMETHODCALLTYPE method
#define STDMETHOD_(type, method) virtual type STDMETHODCALLTYPE method
#define STDMETHODIMP HRESULT STDMETHODCALLTYPE
#define STDMETHODIMP_(type) type STDMETHODCALLTYPE
#define PURE = 0
#define THIS_
#define THIS void
#define DECLARE_INTERFACE(iface) interface iface
#define DECLARE_INTERFACE_(iface, base) interface iface : public base
interface IUnknown
{
	virtual HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) = 0;
	virtual ULONG STDMETHODCALLTYPE AddRef() = 0;
	virtual ULONG STDMETHODCALLTYPE Release() = 0;
};
typedef IUnknown* LPUNKNOWN;
#define MAKE_HRESULT(sev, fac, code) ((HRESULT)(((unsigned long)(sev) << 31) | ((unsigned long)(fac) << 16) | ((unsigned long)(code))))
#define E_NOTIMPL ((HRESULT)0x80004001L)
#define E_NOINTERFACE ((HRESULT)0x80004002L)
#define E_OUTOFMEMORY ((HRESULT)0x8007000EL)
#define E_INVALIDARG ((HRESULT)0x80070057L)
#define S_FALSE ((HRESULT)1L)

// The GDI types that the headers of Direct3D name.
typedef struct tagPALETTEENTRY { BYTE peRed; BYTE peGreen; BYTE peBlue; BYTE peFlags; } PALETTEENTRY;
typedef struct _RGNDATAHEADER { DWORD dwSize; DWORD iType; DWORD nCount; DWORD nRgnSize; RECT rcBound; } RGNDATAHEADER;
typedef struct _RGNDATA { RGNDATAHEADER rdh; char Buffer[1]; } RGNDATA;
typedef struct _LUID { DWORD LowPart; LONG HighPart; } LUID;

// More of the types of Windows that the headers of D3DX name.
typedef void VOID;
typedef void* PVOID;
typedef BYTE* PBYTE;
typedef GUID* LPGUID;
typedef RECT* LPRECT;
typedef POINT* LPPOINT;
interface IStream;
interface IDispatch;
typedef IDispatch* LPDISPATCH;
typedef struct tagLOGFONTA
{
	LONG lfHeight; LONG lfWidth; LONG lfEscapement; LONG lfOrientation; LONG lfWeight;
	BYTE lfItalic; BYTE lfUnderline; BYTE lfStrikeOut; BYTE lfCharSet; BYTE lfOutPrecision;
	BYTE lfClipPrecision; BYTE lfQuality; BYTE lfPitchAndFamily; char lfFaceName[32];
} LOGFONT, LOGFONTA;
typedef struct _POINTFLOAT { FLOAT x; FLOAT y; } POINTFLOAT;
typedef struct _GLYPHMETRICSFLOAT
{
	FLOAT gmfBlackBoxX; FLOAT gmfBlackBoxY; POINTFLOAT gmfptGlyphOrigin; FLOAT gmfCellIncX; FLOAT gmfCellIncY;
} GLYPHMETRICSFLOAT, *LPGLYPHMETRICSFLOAT;

// ----------------------------------------------------------------------------------------------
// The browser port: what the client needs beyond the server, see win32_web.cpp.
// ----------------------------------------------------------------------------------------------

// The registry in memory: the install paths and the language of the game, which the page sets.
void web_registry_set(const char* key, const char* name, const char* value);
void web_registry_set_dword(const char* key, const char* name, DWORD value);
#define GetModuleHandleA GetModuleHandle

// The window of the game is the canvas of the page, of the size of the screen of the game.
void web_window_set_size(int width, int height);
BOOL GetClientRect(HWND window, RECT* rect);
BOOL GetWindowRect(HWND window, RECT* rect);
inline BOOL ClientToScreen(HWND, POINT*) { return TRUE; }
inline BOOL ScreenToClient(HWND, POINT*) { return TRUE; }
inline BOOL ClipCursor(const RECT*) { return TRUE; }
BOOL GetCursorPos(POINT* point);
inline BOOL SetCursorPos(int, int) { return TRUE; }
// The animated cursors of Windows, which the page shows as the cursor of the canvas (web/device/WebCursor.cpp).
HCURSOR SetCursor(HCURSOR cursor);
HCURSOR LoadCursorFromFile(const char* path);
#define LoadCursorFromFileA LoadCursorFromFile
inline int ShowCursor(BOOL show) { return show ? 0 : -1; }
inline HWND GetActiveWindow() { return nullptr; }
inline HWND SetCapture(HWND) { return nullptr; }
inline BOOL ReleaseCapture() { return TRUE; }
inline BOOL SetWindowText(HWND, const char*) { return TRUE; }
inline BOOL SetWindowTextW(HWND, const wchar_t*) { return TRUE; }
#define SetWindowTextA SetWindowText

// The messages of the window, as the page sends the mouse to Win32Mouse.
#define WM_SETCURSOR 0x0020
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MBUTTONDBLCLK 0x0209
#define WM_MOUSEWHEEL 0x020A
#define MK_LBUTTON 0x0001
#define MK_RBUTTON 0x0002
#define MK_SHIFT 0x0004
#define MK_CONTROL 0x0008
#define MK_MBUTTON 0x0010
#define WHEEL_DELTA 120
#define GET_WHEEL_DELTA_WPARAM(wParam) ((short)HIWORD(wParam))
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#define MAKELPARAM(l, h) ((LPARAM)(DWORD)MAKELONG(l, h))
#define MAKEWPARAM(l, h) ((WPARAM)(DWORD)MAKELONG(l, h))

// The keys of Windows that the engine names beyond those above.
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_PAUSE 0x13
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_INSERT 0x2D
#define VK_NUMPAD0 0x60
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3

// The text of an error of the system.
#define FORMAT_MESSAGE_ALLOCATE_BUFFER 0x00000100
#define FORMAT_MESSAGE_IGNORE_INSERTS 0x00000200
#define FORMAT_MESSAGE_FROM_STRING 0x00000400
#define FORMAT_MESSAGE_FROM_SYSTEM 0x00001000
#define LANG_NEUTRAL 0x00
#define SUBLANG_DEFAULT 0x01
#define MAKELANGID(p, s) ((((WORD)(s)) << 10) | (WORD)(p))
DWORD FormatMessage(DWORD flags, const void* source, DWORD messageId, DWORD languageId, char* buffer, DWORD size, void* arguments);
DWORD FormatMessageW(DWORD flags, const void* source, DWORD messageId, DWORD languageId, wchar_t* buffer, DWORD size, void* arguments);
#define FormatMessageA FormatMessage
typedef HANDLE HLOCAL;
HLOCAL LocalFree(HLOCAL memory);

// Dates and times as text, in the format of the C locale.
typedef DWORD LCID;
#define LOCALE_USER_DEFAULT 0x0400
#define LOCALE_SYSTEM_DEFAULT 0x0800
#define DATE_SHORTDATE 0x00000001
#define DATE_LONGDATE 0x00000002
#define TIME_NOSECONDS 0x00000002
#define TIME_FORCE24HOURFORMAT 0x00000008
int GetDateFormat(LCID locale, DWORD flags, const SYSTEMTIME* date, const char* format, char* buffer, int size);
int GetTimeFormat(LCID locale, DWORD flags, const SYSTEMTIME* time, const char* format, char* buffer, int size);
int GetDateFormatW(LCID locale, DWORD flags, const SYSTEMTIME* date, const wchar_t* format, wchar_t* buffer, int size);
int GetTimeFormatW(LCID locale, DWORD flags, const SYSTEMTIME* time, const wchar_t* format, wchar_t* buffer, int size);
#define GetDateFormatA GetDateFormat
#define GetTimeFormatA GetTimeFormat

// A GDI of fonts and bitmaps, as FontCharsClass draws its glyphs (render2dsentence.cpp): the 2D canvas
// of the worker draws the text with a font of the system of the same name (web_library.js).
typedef DWORD COLORREF;
typedef HANDLE HGDIOBJ;
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r) | ((WORD)((BYTE)(g)) << 8)) | (((DWORD)(BYTE)(b)) << 16)))
#define FW_NORMAL 400
#define FW_BOLD 700
#define DEFAULT_CHARSET 1
#define OUT_DEFAULT_PRECIS 0
#define CLIP_DEFAULT_PRECIS 0
#define ANTIALIASED_QUALITY 4
#define NONANTIALIASED_QUALITY 3
#define DEFAULT_QUALITY 0
#define VARIABLE_PITCH 2
#define DEFAULT_PITCH 0
#define FF_DONTCARE 0
#define ETO_OPAQUE 0x0002
#define BI_RGB 0L
#define DIB_RGB_COLORS 0
typedef struct tagTEXTMETRICA
{
	LONG tmHeight; LONG tmAscent; LONG tmDescent; LONG tmInternalLeading; LONG tmExternalLeading;
	LONG tmAveCharWidth; LONG tmMaxCharWidth; LONG tmWeight; LONG tmOverhang;
	LONG tmDigitizedAspectX; LONG tmDigitizedAspectY;
	BYTE tmFirstChar; BYTE tmLastChar; BYTE tmDefaultChar; BYTE tmBreakChar;
	BYTE tmItalic; BYTE tmUnderlined; BYTE tmStruckOut; BYTE tmPitchAndFamily; BYTE tmCharSet;
} TEXTMETRIC, TEXTMETRICA;
typedef struct tagBITMAPINFOHEADER
{
	DWORD biSize; LONG biWidth; LONG biHeight; WORD biPlanes; WORD biBitCount; DWORD biCompression;
	DWORD biSizeImage; LONG biXPelsPerMeter; LONG biYPelsPerMeter; DWORD biClrUsed; DWORD biClrImportant;
} BITMAPINFOHEADER;
typedef struct tagRGBQUAD { BYTE rgbBlue; BYTE rgbGreen; BYTE rgbRed; BYTE rgbReserved; } RGBQUAD;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
inline int MulDiv(int number, int numerator, int denominator)
{
	return denominator == 0 ? -1 : (int)(((long long)number * numerator + (denominator / 2) * ((number < 0) != (numerator < 0) ? -1 : 1)) / denominator);
}
HDC GetDC(HWND window);
int ReleaseDC(HWND window, HDC dc);
HDC CreateCompatibleDC(HDC dc);
BOOL DeleteDC(HDC dc);
HFONT CreateFont(int height, int width, int escapement, int orientation, int weight, DWORD italic, DWORD underline,
	DWORD strikeOut, DWORD charSet, DWORD outPrecision, DWORD clipPrecision, DWORD quality, DWORD pitchAndFamily, const char* face);
#define CreateFontA CreateFont
HGDIOBJ SelectObject(HDC dc, HGDIOBJ object);
BOOL DeleteObject(HGDIOBJ object);
BOOL GetTextMetrics(HDC dc, TEXTMETRIC* metrics);
#define GetTextMetricsA GetTextMetrics
HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO* info, UINT usage, void** bits, HANDLE section, DWORD offset);
COLORREF SetBkColor(HDC dc, COLORREF color);
COLORREF SetTextColor(HDC dc, COLORREF color);
BOOL ExtTextOutW(HDC dc, int x, int y, UINT options, const RECT* rect, const wchar_t* text, UINT count, const INT* dx);
BOOL GetTextExtentPoint32W(HDC dc, const wchar_t* text, int count, SIZE* size);
inline BOOL SetDeviceGammaRamp(HDC, void*) { return FALSE; }
inline HWND GetDesktopWindow() { return nullptr; }

// The heap of the process, the folder of the system and the folders of the shell: none of them in a
// browser; the files of a BMP header.
inline HANDLE GetProcessHeap() { return reinterpret_cast<HANDLE>(1); }
#define HEAP_ZERO_MEMORY 0x00000008
inline void* HeapAlloc(HANDLE, DWORD flags, SIZE_T bytes) { return (flags & HEAP_ZERO_MEMORY) ? calloc(1, bytes) : malloc(bytes); }
inline BOOL HeapFree(HANDLE, DWORD, void* memory) { free(memory); return TRUE; }
inline UINT GetSystemDirectory(char*, UINT) { return 0; }
#define GetSystemDirectoryA GetSystemDirectory
#define TIME_NOMINUTESORSECONDS 0x00000001
#define TIME_NOTIMEMARKER 0x00000004
typedef struct _ITEMIDLIST* LPITEMIDLIST;
typedef const struct _ITEMIDLIST* LPCITEMIDLIST;
#define CSIDL_DESKTOPDIRECTORY 0x0010
#define CSIDL_PERSONAL 0x0005
#define CSIDL_APPDATA 0x001a
#define CSIDL_LOCAL_APPDATA 0x001c
inline HRESULT SHGetSpecialFolderLocation(HWND, int, LPITEMIDLIST* list) { *list = nullptr; return E_FAIL; }
inline BOOL SHGetPathFromIDList(LPCITEMIDLIST, char* path) { path[0] = '\0'; return FALSE; }
#define SHGetPathFromIDListA SHGetPathFromIDList
#pragma pack(push, 2)
typedef struct tagBITMAPFILEHEADER { WORD bfType; DWORD bfSize; WORD bfReserved1; WORD bfReserved2; DWORD bfOffBits; } BITMAPFILEHEADER;
#pragma pack(pop)
#define GetFileAttributesA GetFileAttributes
#ifndef IN
#define IN
#endif
#ifndef OUT
#define OUT
#endif
inline int _wtoi(const wchar_t* text)
{
	// The wide functions of the C library take four bytes, these strings have two.
	int sign = 1;
	int value = 0;
	while (*text == L' ' || *text == L'\t')
		++text;
	if (*text == L'-' || *text == L'+')
		sign = (*text++ == L'-') ? -1 : 1;
	while (*text >= L'0' && *text <= L'9')
		value = value * 10 + (*text++ - L'0');
	return sign * value;
}
#ifndef _MCW_RC
// The control word of the floating point unit of x86: WebAssembly rounds to nearest, in the precision
// of its types, as SSE2 does.
#define _MCW_RC 0x00000300
#define _RC_NEAR 0x00000000
#define _RC_CHOP 0x00000300
#define _MCW_PC 0x00030000
#define _PC_24 0x00020000
#define _PC_53 0x00010000
#define _PC_64 0x00000000
#define _MCW_EM 0x0008001F
inline unsigned int _statusfp() { return 0; }
inline unsigned int _controlfp(unsigned int, unsigned int) { return 0; }
inline unsigned int _clearfp() { return 0; }
#endif

// Threads of Windows: a browser page of one thread starts none, and the callers fall back as when
// Windows refuses one.
typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID parameter);
inline HANDLE CreateThread(void*, SIZE_T, LPTHREAD_START_ROUTINE, LPVOID, DWORD, LPDWORD id)
{
	if (id != nullptr)
		*id = 0;
	return nullptr;
}
inline BOOL TerminateThread(HANDLE, DWORD) { return FALSE; }
#define SEVERITY_SUCCESS 0
#define SEVERITY_ERROR 1
#define FACILITY_ITF 4
inline int _chmod(const char* path, int mode) { return chmod(path, mode); }
void _splitpath(const char* path, char* drive, char* dir, char* name, char* ext);

// The exceptions of Windows, which the dumps of the stack of the debug log name.
typedef struct _EXCEPTION_POINTERS EXCEPTION_POINTERS, *PEXCEPTION_POINTERS;
#define MB_ABORTRETRYIGNORE 0x2
#define MB_RETRYCANCEL 0x5
#define MB_DEFBUTTON1 0x0
#define MB_DEFBUTTON2 0x100
#define MB_DEFBUTTON3 0x200
#define IDABORT 3
#define IDRETRY 4
#define IDIGNORE 5
inline void DebugBreak() {}
