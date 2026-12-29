// The Android app: the Windows headers of web/compat, and what the engine's desktop paths call beyond them. The app's
// shell owns the window (android/, docs/android/PLAN.md), so the calls of LobbyFrontend's -lobbyShell path on the game's
// window of Windows (show, hide, the front, the focus, the cursor) do nothing here; the shell places the game's Surface
// from the protocol's messages, as the desktop shell does. The memory of the render thread is the C library's.
#pragma once

#include_next <windows.h>

#include <netinet/tcp.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>

#define ASFW_ANY ((DWORD)-1)
#define ENUM_CURRENT_SETTINGS ((DWORD)-1)
#define MAPVK_VK_TO_VSC 0
#define HTCLIENT 1
#define IDC_ARROW ((const char*)32512)
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_NOZORDER 0x0004
#define SWP_NOACTIVATE 0x0010
#define SWP_SHOWWINDOW 0x0040
#define SWP_HIDEWINDOW 0x0080
#define SWP_ASYNCWINDOWPOS 0x4000
#ifndef WM_KILLFOCUS
#define WM_KILLFOCUS 0x0008
#endif
#ifndef WM_SYSKEYDOWN
#define WM_SYSKEYDOWN 0x0104
#endif
#ifndef WM_SYSKEYUP
#define WM_SYSKEYUP 0x0105
#endif

typedef struct _devicemodeW
{
	WORD dmSize;
	DWORD dmDisplayFrequency;
	DWORD dmPelsWidth;
	DWORD dmPelsHeight;
} DEVMODEW;

static inline BOOL SetFocus(HWND) { return TRUE; }
static inline BOOL AllowSetForegroundWindow(DWORD) { return TRUE; }
static inline HANDLE GetPropW(HWND, const wchar_t*) { return nullptr; }
/// No mode of a screen of Windows: the callers take 60 pictures a second.
static inline BOOL EnumDisplaySettingsW(const wchar_t*, DWORD, DEVMODEW*) { return FALSE; }
static inline HCURSOR LoadCursor(HINSTANCE, const char*) { return nullptr; }
static inline UINT MapVirtualKeyW(UINT, UINT) { return 0; }
static inline BOOL SetWindowPos(HWND, HWND, int, int, int, int, UINT) { return TRUE; }
static inline BOOL IsWindow(HWND) { return FALSE; }

#define MEM_COMMIT 0x00001000
#define MEM_RESERVE 0x00002000
#define MEM_RELEASE 0x00008000
#define PAGE_READWRITE 0x04

/// Zeroed memory on a page, as VirtualAlloc gives it; VirtualFree(MEM_RELEASE) frees it.
static inline void* VirtualAlloc(void*, size_t size, DWORD, DWORD)
{
	const size_t page = 4096;
	const size_t rounded = (size + page - 1) / page * page;
	void* memory = nullptr;
	if (posix_memalign(&memory, page, rounded > 0 ? rounded : page) != 0)
		return nullptr;
	memset(memory, 0, rounded);
	return memory;
}
static inline BOOL VirtualFree(void* memory, size_t, DWORD)
{
	free(memory);
	return TRUE;
}

static inline void YieldProcessor() { __asm__ __volatile__("yield"); }
static inline HANDLE GetCurrentThread() { return (HANDLE)(intptr_t)-2; }
