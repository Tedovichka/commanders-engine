// The shell of the native client: what it needs of its window beyond the webview (webview/webview is the same on Windows
// and Linux), WebView2 and a window of Win32 on Windows (WindowWin.cpp), WebKitGTK and GTK on Linux (WindowGtk.cpp).
#pragma once

#include "EngineHost.h"
#include "GameFiles.h"

#include "webview/webview.h"

#include <memory>
#include <string>
#include <vector>

class NativeWindow
{
public:
	virtual ~NativeWindow() = default;
	/// Once the webview is made: its title; the pages of other origins than the lobby's open in the system's browser, and
	/// new windows too; the menus of the page only with --debug.
	virtual void setUp(const std::vector<std::string>& origins, bool debug) = 0;
	/// The origin of the top document now: only it can call the shell.
	virtual std::string pageOrigin() = 0;
	/// The files of the game folder for the page, read only, under gameFilesBase.
	virtual void mapGameFiles(const shell::GameFolder& game) = 0;
	/// The address under which the page fetches the files of Zero Hour ("zh") or of Generals ("generals"), ending with /.
	virtual std::string gameFilesBase(const char* which) = 0;
	/// A picture of the page into a PNG, for tests that see no screen.
	virtual void screenshot(const std::wstring& path) = 0;
	/// The system's dialog for a folder; empty when the player chose none.
	virtual std::wstring chooseFolder(const std::wstring& title) = 0;
	/// Why the choice made last in chooseFolder cannot be the game, for the player, when the window itself knows: the macOS
	/// app takes the player's zip of the game there too (macos/shell/GameZipMac.h), and a zip may be none. Empty elsewhere.
	virtual std::string chooseProblem() { return std::string(); }
	/// The window of the lobby for each moment of a match. With the engine's window in this one: the game over the page while
	/// its match shows, the page over the game otherwise, the window as the player has it. Without (an engine of before): over
	/// the whole screen for a match (its load and its pages cover the game's window), to the front with a page over the
	/// match, as the player had it in the lobby.
	virtual void place(shell::EngineHost::Window what) = 0;
	/// The size of the screen in pixels, the resolution of the engine.
	virtual void screenSize(int& width, int& height) = 0;

	// One window: the engine's window lives in this one, as the engine page does in the tab of the browser (LobbyFrontend.h
	// of the engine).
	/// -parentWindow of the engine: this window's HWND (Windows), x11 (a window of X11 on Linux, whose engine runs under
	/// Wine); empty when the engine's window cannot live in this one (Wayland without XWayland). From any thread.
	virtual std::string engineParent() = 0;
	/// The engine's window lives in this one now (its HWND, its window of X11 under Wine), or no more (0, 0): the window
	/// takes it in, and places it and gives it the keyboard through host. In the main thread.
	virtual void embedEngine(shell::EngineHost* host, uint32_t hwnd, uint32_t x11Window) = 0;
	/// Over the whole screen or in a window, as the player chose in the settings of the lobby; a match leaves it so. In the
	/// main thread.
	virtual void setFullscreen(bool on) = 0;
	/// Before a new version of the shell starts in place of this one (self-update): the window's browser closed and gone,
	/// so that the new shell gets one of its own for the same data. WebView2 on Windows; nothing on Linux, whose new version
	/// replaces this process. In the main thread, after the window's loop.
	virtual void closeBrowser() {}
	/// The words of the help of the keys of the fingers over a match, in the lobby's language (commandersNative.setTouchHelp,
	/// a JSON object by the names of TOUCH_HELP_TEXTS of the engine page's main.js): the app for Android draws those keys
	/// (TouchHelp.java); the desktop has none.
	virtual void setTouchHelp(const std::string&) {}
};

std::unique_ptr<NativeWindow> makeNativeWindow(webview::webview& view);
/// A message to the player when the window of the lobby cannot open at all.
void showFatal(const std::string& text);
/// The shell: the arguments of its command line, without its own name. Returns the code of the process.
int runShell(const std::vector<std::wstring>& args);
