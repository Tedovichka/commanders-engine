// The macOS app: what the system's side (macos/platform, Objective-C++ against AppKit, Metal, CoreText and CoreAudio)
// gives the engine's side (macos/device), see docs/macos/PLAN.md. Plain C++ only: the two sides are compiled apart, the
// engine's with its headers of Windows and its wchar_t of two bytes, the system's with Apple's.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// ---- The app and its window (MacWindow.mm) ----

struct MacAppOptions
{
	/// No app and no window: the frames end in the back buffer of the device, which a snapshot reads back.
	bool headless = false;
	/// The window covers the screen (a full screen space of its own).
	bool fullscreen = false;
	/// The window is made and never shown, and the app has no icon in the Dock: for an automated check of the window's
	/// surface, which must show nothing on the screen of the person at the Mac.
	bool hidden = false;
	/// Under the app's shell (-lobbyShell, macos/shell): the engine is the shell's helper, with no icon in the Dock and no
	/// menu; its window has no borders, shows only while a match shows, where the shell has the lobby's page, and stays
	/// right over the shell's window. The engine ends with the shell.
	bool shell = false;
	/// The size of the window's picture in points; 0 for the default.
	int width = 0;
	int height = 0;
	const char* title = "Commanders Online";
};

/// The main thread of the program: makes the app and the window (not when headless), runs the engine on a thread of its
/// own with the stack of the game's main thread on Windows, and the events of the app until that thread ends. Returns
/// what the engine returned.
int MacApp_run(const MacAppOptions& options, int (*engine)(void*), void* context);

/// From any thread: the player closed the window or quit the app, and the engine should end its loop.
bool MacApp_quitRequested();

/// The CAMetalLayer of the window's view, for the surface of the device; null when headless.
void* MacWindow_layer();
/// The size of the window's view in pixels of the screen; zeros when headless.
void MacWindow_pixelSize(int* width, int* height);
/// The size of the game's picture, which the view stretches over itself: the mouse comes in its pixels.
void MacWindow_setGameSize(int width, int height);

/// The game's window under the shell, as LobbyFrontend asks for it through the calls of Windows (macos/compat/windows.h),
/// from any thread. Shown or hidden; to the front with the keys; the front given up to the shell's window; its place, in
/// pixels from the top left corner of the first screen (no size: the shell's window is away, and so is the game's).
void MacWindow_show(bool show);
void MacWindow_toFront();
void MacWindow_yieldFront();
void MacWindow_place(int x, int y, int width, int height);
/// The number by which the shell knows the game's window: the engine's process; 0 without the shell.
unsigned MacWindow_id();
/// Whether the layer gave the device no texture since the call before because the window is not on the screen (it
/// showed once and does not now): the frame stays in the back buffer, and the surface is as it was.
bool MacWindow_withheldTexture();
/// Whether the window showed once and is not on the screen now.
bool MacWindow_offScreen();
/// Whether the render thread waits for the layer's texture, so that the engine draws the display's frames
/// (COMMANDERS_GPU_VSYNC=1), or never waits and gives the window the frames whose texture is ready (the default).
bool MacWindow_waitsForDisplay();

/// The input of the window since the last call, six numbers an event (MacInputKind first), in their order.
void MacWindow_takeInput(std::vector<int>& events);

enum MacInputKind
{
	MAC_INPUT_MOUSE = 1,         ///< message (WM_*), x, y, buttons (MK_*), wheel
	MAC_INPUT_MOUSE_OUTSIDE = 2,
	MAC_INPUT_KEY = 3,           ///< scan code (DIK_*), down, caps lock
	MAC_INPUT_RELEASE_KEYS = 4,
};
const int MAC_INPUT_FIELDS = 6;

// ---- The device of WebGPU (MacDevice.mm) ----

/// Before the device starts: whether it has a window to present to.
void MacDevice_setHeadless(bool headless);
bool MacDevice_headless();
/// Where the frames of COMMANDERS_SNAPSHOT_SECONDS go, as snapshot-<seconds>.png.
void MacDevice_setSnapshotFolder(const char* folder);
/// On a thread that calls the device, at the end of each of its frames: the objects that Metal left to the thread's
/// pool of Objective-C go, and the next frame gets a pool of its own.
void MacDevice_endFrame();

/// What the window's surface took a frame since the call before: the wait for the texture of the frame (the layer's
/// next drawable, which the system gives when the window server has let one go) and the present. False without frames.
struct MacSurfaceTimes
{
	double textureMs;
	double presentMs;
	int frames;      ///< The frames that went to the window
	int notShown;    ///< Those that did not, for want of a texture of the layer
};
bool MacDevice_surfaceTimes(MacSurfaceTimes* times);
/// The layer of the window tells how long the device waited for its next drawable, or that none was ready for a frame.
void MacDevice_countTextureWait(double milliseconds);
void MacDevice_countNoTexture();

// ---- The sound (MacAudio.cpp) ----

/// On the engine's thread, each frame: the sounds that ended go to WebAudio.cpp.
void MacAudio_update();
/// The mixer's CPU time, callbacks and voices since the last report, to the engine's output.
void MacAudio_report();
/// No output of the system: the sounds are mixed by a clock and heard by nobody (a headless run).
void MacAudio_setSilent(bool silent);
