// The part of the Windows API that the game server uses, for the Linux server. Every Windows header
// of the engine resolves to a file in this folder that includes this one. Types have the sizes of
// Win32 on i686 and of Win64 on x86_64; wchar_t has two bytes (-fshort-wchar).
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

static_assert(sizeof(wchar_t) == 2, "The Linux server is built with -fshort-wchar");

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

// Libraries: the server loads none.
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

// The registry: the server has none, every key is missing.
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
