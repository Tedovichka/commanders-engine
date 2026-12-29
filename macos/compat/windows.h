// The macOS app: the Windows headers of web/compat, and what the engine's desktop paths call beyond them, as the
// Android app has them (android/compat/windows.h, of which this began as the copy for macOS). The game's window is
// the app's own (macos/platform/MacWindow.mm): the calls of LobbyFrontend's -lobbyShell path on the game's window of
// Windows (show, hide, the front, its place) go to it. The memory of the render thread is the C library's.
#pragma once

#include_next <windows.h>

#include <netinet/in.h>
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

// The game's window of the app (macos/platform/MacPlatform.h). Under the shell LobbyFrontend shows it while its match
// shows and hides it in the lobby, brings it to the front, lets the shell's window come to the front, and puts it where
// the shell has its page.
void MacWindow_show(bool show);
void MacWindow_toFront();
void MacWindow_yieldFront();
void MacWindow_place(int x, int y, int width, int height);
unsigned MacWindow_id();

static inline BOOL MacCompat_ShowWindow(HWND, int how) { MacWindow_show(how != SW_HIDE); return TRUE; }
static inline BOOL MacCompat_SetForegroundWindow(HWND) { MacWindow_toFront(); return TRUE; }
// web/compat has both as functions that do nothing: their names go to these from here on.
#define ShowWindow MacCompat_ShowWindow
#define SetForegroundWindow MacCompat_SetForegroundWindow
static inline BOOL SetFocus(HWND) { return TRUE; }
static inline BOOL AllowSetForegroundWindow(DWORD) { MacWindow_yieldFront(); return TRUE; }
/// The window of X11 that Wine has for the game's window, by which the shell of Linux takes it into its own: here the
/// number by which the shell of macOS knows the game's window, its process; 0 without the shell.
static inline HANDLE GetPropW(HWND, const wchar_t*) { return (HANDLE)(uintptr_t)MacWindow_id(); }
/// No mode of a screen of Windows: the callers take 60 pictures a second.
static inline BOOL EnumDisplaySettingsW(const wchar_t*, DWORD, DEVMODEW*) { return FALSE; }
static inline HCURSOR LoadCursor(HINSTANCE, const char*) { return nullptr; }
static inline UINT MapVirtualKeyW(UINT, UINT) { return 0; }
/// The place the shell gives the game's window (TO_GAME_PLACE): in pixels, from the top left corner of the first screen.
static inline BOOL SetWindowPos(HWND, HWND, int x, int y, int width, int height, UINT flags)
{
	if (!(flags & (SWP_NOSIZE | SWP_NOMOVE)))
		MacWindow_place(x, y, width, height);
	return TRUE;
}
static inline BOOL IsWindow(HWND) { return FALSE; }

#define MEM_COMMIT 0x00001000
#define MEM_RESERVE 0x00002000
#define MEM_RELEASE 0x00008000
#define PAGE_READWRITE 0x04

/// Zeroed memory on a page, as VirtualAlloc gives it; VirtualFree(MEM_RELEASE) frees it.
static inline void* VirtualAlloc(void*, size_t size, DWORD, DWORD)
{
	const size_t page = 16384;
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
