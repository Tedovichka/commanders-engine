// The macOS app: the app of AppKit, the game's window and its input (docs/macos/PLAN.md). The main thread of the
// program is the app's: it makes the window, whose view has a CAMetalLayer for the surface of the device
// (MacDevice.mm), and runs the events. The engine runs on a thread of its own, as in the Android app, and takes the
// input between its frames (MacWindow_takeInput): the mouse as the messages that the window procedure of Windows gives
// Win32Mouse, the keys as the scan codes of DirectInput, as the page and the Android app send them to
// web/device/WebInput.cpp.
//
// Under the app's shell (macos/shell, the engine started with -lobbyShell) the engine is the shell's helper: it has no
// icon in the Dock and no menu, and it ends with the shell. macOS lets no window of one process live inside a window of
// another, as the game's does on Windows, so the game's window is a window without borders that lies exactly over the
// lobby's page in the shell's window: the shell says where that is (MacWindow_place), LobbyFrontend shows the window
// while its match shows (MacWindow_show), and the window keeps the place right above the shell's window among all the
// windows of the screen, whichever app is in front. To the player it is one window.
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <pthread.h>
#include <pthread/qos.h>
#include <unistd.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <vector>

#include "MacPlatform.h"
#include "MacWindowInternal.h"

namespace
{

// The messages and the button bits of Windows that the mouse of the game takes.
const int WM_MOUSEMOVE = 0x0200;
const int WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202, WM_LBUTTONDBLCLK = 0x0203;
const int WM_RBUTTONDOWN = 0x0204, WM_RBUTTONUP = 0x0205, WM_RBUTTONDBLCLK = 0x0206;
const int WM_MBUTTONDOWN = 0x0207, WM_MBUTTONUP = 0x0208, WM_MBUTTONDBLCLK = 0x0209;
const int WM_MOUSEWHEEL = 0x020A;
const int MK_LBUTTON = 1, MK_RBUTTON = 2, MK_SHIFT = 4, MK_CONTROL = 8, MK_MBUTTON = 16;

// The scan code of DirectInput (DIK_*, KeyDefs.h) of a virtual key of the Mac (kVK_*, of the key's place on an ANSI
// keyboard, whatever the layout: the game's keys are places too). 0 for a key the game has none for.
const unsigned char SCAN_CODES[128] = {
	/* 0x00 A S D F H G Z X */ 0x1E, 0x1F, 0x20, 0x21, 0x23, 0x22, 0x2C, 0x2D,
	/* 0x08 C V § B Q W E R */ 0x2E, 0x2F, 0x56, 0x30, 0x10, 0x11, 0x12, 0x13,
	/* 0x10 Y T 1 2 3 4 6 5 */ 0x15, 0x14, 0x02, 0x03, 0x04, 0x05, 0x07, 0x06,
	/* 0x18 = 9 7 - 8 0 ] O */ 0x0D, 0x0A, 0x08, 0x0C, 0x09, 0x0B, 0x1B, 0x18,
	/* 0x20 U [ I P Return L J ' */ 0x16, 0x1A, 0x17, 0x19, 0x1C, 0x26, 0x24, 0x28,
	/* 0x28 K ; \ , / N M . */ 0x25, 0x27, 0x2B, 0x33, 0x35, 0x31, 0x32, 0x34,
	/* 0x30 Tab Space ` Backspace - Esc RCmd LCmd (the app's own keys) */ 0x0F, 0x39, 0x29, 0x0E, 0x00, 0x01, 0x00, 0x00,
	/* 0x38 LShift Caps LOption LControl RShift ROption RControl Fn */ 0x2A, 0x3A, 0x38, 0x1D, 0x36, 0xB8, 0x9D, 0x00,
	/* 0x40 F17 Keypad. - Keypad* - Keypad+ - Clear(NumLock) */ 0x00, 0x53, 0x00, 0x37, 0x00, 0x4E, 0x00, 0x45,
	/* 0x48 VolUp VolDown Mute Keypad/ KeypadEnter - Keypad- F18 */ 0x00, 0x00, 0x00, 0xB5, 0x9C, 0x00, 0x4A, 0x00,
	/* 0x50 F19 Keypad= Keypad0 1 2 3 4 5 */ 0x00, 0x00, 0x52, 0x4F, 0x50, 0x51, 0x4B, 0x4C,
	/* 0x58 Keypad6 7 F20 Keypad8 9 - - - */ 0x4D, 0x47, 0x00, 0x48, 0x49, 0x00, 0x00, 0x00,
	/* 0x60 F5 F6 F7 F3 F8 F9 - F11 */ 0x3F, 0x40, 0x41, 0x3D, 0x42, 0x43, 0x00, 0x57,
	/* 0x68 - F13(PrintScreen) F16 F14(ScrollLock) - F10 - F12 */ 0x00, 0xB7, 0x00, 0x46, 0x00, 0x44, 0x00, 0x58,
	/* 0x70 - F15 Help(Insert) Home PageUp Delete F4 End */ 0x00, 0x00, 0xD2, 0xC7, 0xC9, 0xD3, 0x3E, 0xCF,
	/* 0x78 F2 PageDown F1 Left Right Down Up - */ 0x3C, 0xD1, 0x3B, 0xCB, 0xCD, 0xD0, 0xC8, 0x00,
};

// The bits of the modifier keys of each side in the flags of an event (IOKit's NX_DEVICE*KEYMASK), by their virtual key.
unsigned modifierBit(unsigned short keyCode)
{
	switch (keyCode)
	{
	case 0x38: return 0x00000002;	// left shift
	case 0x3C: return 0x00000004;	// right shift
	case 0x3B: return 0x00000001;	// left control
	case 0x3E: return 0x00002000;	// right control
	case 0x3A: return 0x00000020;	// left option
	case 0x3D: return 0x00000040;	// right option
	default: return 0;
	}
}

NSWindow* theWindow = nil;
NSView* theView = nil;
CAMetalLayer* theLayer = nil;
// The cursor over the view: the game's (MacCursor.mm), or one that shows nothing.
NSCursor* theCursor = nil;
std::mutex theInputMutex;
std::vector<int> theInput;
std::atomic<bool> theQuit { false };
std::atomic<bool> theEngineEnded { false };
std::atomic<int> theGameWidth { 0 };
std::atomic<int> theGameHeight { 0 };
std::atomic<int> thePixelWidth { 0 };
std::atomic<int> thePixelHeight { 0 };
int theEngineResult = 0;
// Under the shell: the mode; whether the window is never shown (a check); the shell's process; whether the match shows;
// whether the shell gave the window a place.
bool theShell = false;
bool theNeverShown = false;
pid_t theParent = 0;
bool theShown = false;
bool thePlaced = false;
// Whether the window is on the screen now, whether it ever was, and whether the layer just gave no texture because it
// is not (CommandersLayer).
std::atomic<bool> theOnScreen { false };
std::atomic<bool> theWasOnScreen { false };
std::atomic<bool> theWithheld { false };
// How the frames reach the window. By default the engine draws as fast as it can and never waits for the window: a
// thread takes the layer's next texture ahead (texturesAhead), a frame whose texture is ready goes to the window, and
// the frames between are not shown. With COMMANDERS_GPU_VSYNC=1 the render thread waits for the layer's texture, and the
// engine draws the display's frames and no more.
bool theWaitsForDisplay = false;
std::mutex theAheadMutex;
std::condition_variable theAheadWanted;
id<CAMetalDrawable> theAhead = nil;

bool offScreen()
{
	return theWasOnScreen.load(std::memory_order_relaxed) && !theOnScreen.load(std::memory_order_relaxed);
}

void pushInput(int kind, int a = 0, int b = 0, int c = 0, int d = 0, int e = 0)
{
	std::lock_guard<std::mutex> lock(theInputMutex);
	const int event[MAC_INPUT_FIELDS] = { kind, a, b, c, d, e };
	theInput.insert(theInput.end(), event, event + MAC_INPUT_FIELDS);
}

struct EngineStart
{
	int (*engine)(void*);
	void* context;
};

void* engineThread(void* data)
{
	EngineStart* start = static_cast<EngineStart*>(data);
	pthread_setname_np("Engine");
	@autoreleasepool
	{
		theEngineResult = start->engine(start->context);
	}
	theEngineEnded = true;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (NSApp != nil && [NSApp isRunning])
		{
			[NSApp stop:nil];
			// stop: takes effect after the next event.
			[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
				windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:YES];
		}
	});
	return nullptr;
}

// The engine's thread, with the stack of the game's main thread on Windows (its INI parsing recurses deeply), and at
// the priority of what the player looks at: the system then keeps it on the fast cores.
bool startEngine(EngineStart* start, pthread_t* thread)
{
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	pthread_attr_setstacksize(&attributes, 16u * 1024u * 1024u);
	pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
	const int created = pthread_create(thread, &attributes, engineThread, start);
	pthread_attr_destroy(&attributes);
	return created == 0;
}

} // namespace

namespace
{

// The number of the shell's window in front, among the windows of the screen; 0 when it has none there.
CGWindowID shellWindow()
{
	CGWindowID found = 0;
	CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
	if (windows == nullptr)
		return 0;
	// From the front to the back: the first window of the shell's process at the level of plain windows.
	for (CFIndex i = 0; i < CFArrayGetCount(windows) && found == 0; ++i)
	{
		NSDictionary* window = (__bridge NSDictionary*)CFArrayGetValueAtIndex(windows, i);
		if ([window[(__bridge NSString*)kCGWindowOwnerPID] intValue] == theParent && [window[(__bridge NSString*)kCGWindowLayer] intValue] == 0)
			found = [window[(__bridge NSString*)kCGWindowNumber] unsignedIntValue];
	}
	CFRelease(windows);
	return found;
}

// The game's window right above the shell's among all the windows of the screen, as a window inside it would be:
// behind what covers the shell's window, before what the shell's window covers. In the main thread.
void keepAboveShell()
{
	if (!theShell || theNeverShown || theWindow == nil || !theWindow.visible)
		return;
	if (const CGWindowID shell = shellWindow())
		[theWindow orderWindow:NSWindowAbove relativeTo:shell];
}

// Whether the window is on the screen, for the layer: in the main thread, whenever that may have changed.
void noteOnScreen()
{
	const bool onScreen = theWindow != nil && theWindow.visible && (theWindow.occlusionState & NSWindowOcclusionStateVisible) != 0;
	theOnScreen.store(onScreen, std::memory_order_relaxed);
	if (onScreen)
		theWasOnScreen.store(true, std::memory_order_relaxed);
	theAheadWanted.notify_one();
}

// The front and the keys from this app, which has them, to the shell. The app in front hands the front over itself
// (activateFromApplication), as the shell hands it to the game, which the system's log of 18 Nov 2026 shows granted a
// millisecond after it was asked. Only letting the shell take it (yieldActivationToApplication, MacWindow_yieldFront)
// was not enough: at the player's Esc that day the shell asked for the front twice and stayed "a non-active
// application" to the system, with no change of the app in front. Its page with the menu was under the game's window,
// which took no key and no click any more (the lobby covered the match, as far as the game knew), until the front
// changed by other ways, three seconds later in that match.
void frontToShell(const char* why)
{
	NSRunningApplication* shell = [NSRunningApplication runningApplicationWithProcessIdentifier:theParent];
	if (shell == nil || !NSApp.active)
		return;
	printf("MacWindow: the front goes to the shell: %s\n", why);
	[NSApp yieldActivationToApplication:shell];
	[shell activateFromApplication:[NSRunningApplication currentApplication] options:0];
}

// The window as the engine wants it now: on the screen while its match shows and the shell gave it a place.
void showOrHide()
{
	if (theNeverShown || theWindow == nil)
		return;
	if (theShown && (thePlaced || !theShell))
	{
		[theWindow orderFrontRegardless];
		keepAboveShell();
	}
	else
		[theWindow orderOut:nil];
	noteOnScreen();
}

// A check of the input without a person at the window (COMMANDERS_TEST_INPUT=<seconds>, with a window that is never
// shown): so many seconds after the start the window gets events as the system would send them: the pointer to the
// middle of the view, and the Esc key down and up; the view itself a click of the left button and a turn of the right
// one (a window that never showed takes no click from the system's way). COMMANDERS_INPUT_LOG=1 makes the engine
// print what reaches it (MacMain.cpp).
void testInput()
{
	const char* after = getenv("COMMANDERS_TEST_INPUT");
	if (after == nullptr || atof(after) <= 0)
		return;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(atof(after) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
		const NSPoint middle = [theView convertPoint:NSMakePoint(NSMidX(theView.bounds), NSMidY(theView.bounds)) toView:nil];
		const NSInteger window = theWindow.windowNumber;
		auto mouse = [&](NSEventType type, NSInteger clicks) {
			[theWindow sendEvent:[NSEvent mouseEventWithType:type location:middle modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
				windowNumber:window context:nil eventNumber:0 clickCount:clicks pressure:clicks > 0 ? 1.0f : 0.0f]];
		};
		auto key = [&](NSEventType type) {
			[theWindow sendEvent:[NSEvent keyEventWithType:type location:middle modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
				windowNumber:window context:nil characters:@"\x1b" charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:0x35]];
		};
		auto click = [&](NSEventType type, NSInteger clicks) {
			return [NSEvent mouseEventWithType:type location:middle modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
				windowNumber:window context:nil eventNumber:0 clickCount:clicks pressure:1.0f];
		};
		mouse(NSEventTypeMouseMoved, 0);
		[theView mouseDown:click(NSEventTypeLeftMouseDown, 1)];
		[theView mouseUp:click(NSEventTypeLeftMouseUp, 1)];
		[theView mouseDown:click(NSEventTypeLeftMouseDown, 2)];
		[theView mouseUp:click(NSEventTypeLeftMouseUp, 2)];
		[theView rightMouseDown:click(NSEventTypeRightMouseDown, 1)];
		[theView rightMouseUp:click(NSEventTypeRightMouseUp, 1)];
		key(NSEventTypeKeyDown);
		key(NSEventTypeKeyUp);
	});
}

// A check of the window that leaves the screen, without a window on it (COMMANDERS_TEST_OFFSCREEN=<from>,<to>, seconds
// after the start, with a window that is never shown): from the first moment the layer takes its window for one that
// showed and shows no more, so the device gets no texture and its frames stay in the back buffer; from the second the
// window counts as on the screen again.
void testOffScreen()
{
	const char* times = getenv("COMMANDERS_TEST_OFFSCREEN");
	if (times == nullptr)
		return;
	char* end = nullptr;
	const double from = strtod(times, &end);
	const double to = *end == ',' ? strtod(end + 1, nullptr) : 0;
	if (from <= 0)
		return;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(from * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
		printf("MacWindow: the check takes the window off the screen\n");
		theWasOnScreen.store(true, std::memory_order_relaxed);
		theOnScreen.store(false, std::memory_order_relaxed);
	});
	if (to > from)
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(to * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
			printf("MacWindow: the check puts the window on the screen again\n");
			theOnScreen.store(true, std::memory_order_relaxed);
		});
}

// A check of the STOP of the benchmark's strip, which the game draws at the top of its picture under the shell
// (COMMANDERS_TEST_STOP=<seconds> after the start): the left button goes down and up at points along the strip's row,
// from the middle of the picture to its right, as the view passes the clicks of a person; one of them is on STOP.
void testStop()
{
	const char* after = getenv("COMMANDERS_TEST_STOP");
	if (after == nullptr || atof(after) <= 0)
		return;
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(atof(after) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
		// The strip is 12 pixels of the page under the top and 48 high, the page's pixel two of the screen's here.
		const int width = theGameWidth.load();
		const int y = static_cast<int>(36 * (theWindow != nil ? theWindow.backingScaleFactor : 2.0));
		printf("MacWindow: the check clicks along the strip's row, y %d\n", y);
		for (int x = width / 2; x < width / 2 + 800 && x < width; x += 16)
		{
			pushInput(MAC_INPUT_MOUSE, 0x0200, x, y, 0, 0);          // WM_MOUSEMOVE
			pushInput(MAC_INPUT_MOUSE, 0x0201, x, y, MK_LBUTTON, 0); // WM_LBUTTONDOWN
			pushInput(MAC_INPUT_MOUSE, 0x0202, x, y, 0, 0);          // WM_LBUTTONUP
		}
	});
}

// A check that drives the game step by step without a person at the window (COMMANDERS_TEST_ORDERS=<file>): each line added
// to the file is taken once, "click <x> <y>" in thousandths of the picture's width and height, or "esc".
void testOrders()
{
	const char* path = getenv("COMMANDERS_TEST_ORDERS");
	if (path == nullptr || path[0] == 0)
		return;
	static const std::string file = path;
	static long taken = 0;
	static dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
	dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC, 50 * NSEC_PER_MSEC);
	dispatch_source_set_event_handler(timer, ^{
		FILE* orders = fopen(file.c_str(), "r");
		if (orders == nullptr)
			return;
		fseek(orders, taken, SEEK_SET);
		char line[128];
		while (fgets(line, sizeof(line), orders) != nullptr && strchr(line, '\n') != nullptr)
		{
			taken = ftell(orders);
			int px = 0, py = 0;
			if (sscanf(line, "click %d %d", &px, &py) == 2)
			{
				const int x = theGameWidth.load() * px / 1000, y = theGameHeight.load() * py / 1000;
				printf("MacWindow: the check clicks at %d, %d\n", x, y);
				pushInput(MAC_INPUT_MOUSE, 0x0200, x, y, 0, 0);          // WM_MOUSEMOVE
				pushInput(MAC_INPUT_MOUSE, 0x0201, x, y, MK_LBUTTON, 0); // WM_LBUTTONDOWN
				pushInput(MAC_INPUT_MOUSE, 0x0202, x, y, 0, 0);          // WM_LBUTTONUP
			}
			else if (strncmp(line, "esc", 3) == 0)
			{
				auto key = [](NSEventType type) {
					[theWindow sendEvent:[NSEvent keyEventWithType:type location:NSZeroPoint modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
						windowNumber:theWindow.windowNumber context:nil characters:@"\x1b" charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:0x35]];
				};
				key(NSEventTypeKeyDown);
				key(NSEventTypeKeyUp);
			}
		}
		fclose(orders);
	});
	dispatch_resume(timer);
}

// The engine ends with the shell: when the process that started it is gone, so is this one.
void watchParent()
{
	static dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)theParent, DISPATCH_PROC_EXIT,
		dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
	dispatch_source_set_event_handler(source, ^{
		_exit(0);
	});
	dispatch_resume(source);
	// It went before the watch began.
	if (getppid() != theParent)
		_exit(0);
}

} // namespace

// The window of the game. One without borders (under the shell) takes the keys all the same.
@interface CommandersWindow : NSWindow
@end

@implementation CommandersWindow
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return YES; }
@end

// ----------------------------------------------------------------------------------------------
// The view of the game: a layer of Metal, and the mouse and the keys of the window
// ----------------------------------------------------------------------------------------------
// The layer of the game's picture, which says how long the device waited for each of its textures: the system gives
// the next one when the window server has let one go, so a wait here is the window server's pace, not the game's.
@interface CommandersLayer : CAMetalLayer
- (id<CAMetalDrawable>)waitForNext;
@end

@implementation CommandersLayer

// The layer's next texture, when the window server has let one go: it may wait.
- (id<CAMetalDrawable>)waitForNext
{
	return [super nextDrawable];
}

// What the device asks for at the end of each frame (Dawn, in the render thread).
- (id<CAMetalDrawable>)nextDrawable
{
	// A window that showed and does not show now (the lobby has the screen, another window covers it, it is in the
	// Dock): a frame presented with the display waits there for a frame of the display that never comes, and the next
	// texture would come after a second. No texture then, and the frame stays in the back buffer. A window that never
	// showed gets its textures at once.
	if (offScreen())
	{
		theWithheld.store(true, std::memory_order_relaxed);
		return nil;
	}
	if (theWaitsForDisplay)
	{
		const CFTimeInterval start = CACurrentMediaTime();
		id<CAMetalDrawable> drawable = [super nextDrawable];
		MacDevice_countTextureWait((CACurrentMediaTime() - start) * 1000.0);
		return drawable;
	}
	// The texture taken ahead, if one is there; the thread takes the next. One of the size before the window changed
	// its size is of no use.
	id<CAMetalDrawable> drawable = nil;
	{
		std::lock_guard<std::mutex> lock(theAheadMutex);
		drawable = theAhead;
		theAhead = nil;
	}
	theAheadWanted.notify_one();
	const CGSize size = self.drawableSize;
	if (drawable != nil && (drawable.texture.width != static_cast<NSUInteger>(size.width) || drawable.texture.height != static_cast<NSUInteger>(size.height)))
		drawable = nil;
	if (drawable == nil)
	{
		theWithheld.store(true, std::memory_order_relaxed);
		MacDevice_countNoTexture();
	}
	return drawable;
}

@end

namespace
{

// The thread that takes the layer's next texture ahead of the frame that will use it, so that the render thread never
// waits for the window server: it waits here, while no texture is in hand and the window is not off the screen.
void* texturesAhead(void*)
{
	pthread_setname_np("Textures");
	for (;;)
	{
		{
			std::unique_lock<std::mutex> lock(theAheadMutex);
			theAheadWanted.wait(lock, [] { return theAhead == nil && !offScreen(); });
		}
		bool none = false;
		@autoreleasepool
		{
			// Nothing after a second without one: asked again.
			id<CAMetalDrawable> drawable = [(CommandersLayer*)theLayer waitForNext];
			none = drawable == nil;
			std::lock_guard<std::mutex> lock(theAheadMutex);
			theAhead = drawable;
		}
		// A layer that the device has not taken yet (the engine's start), or one without a size, gives none at once,
		// with a line in the system's log each time: not asked again in the same instant.
		if (none)
			usleep(10000);
	}
	return nullptr;
}

} // namespace

@interface CommandersView : NSView
@end

@implementation CommandersView
{
	NSTrackingArea* _tracking;
	double _wheel;
}

- (CALayer*)makeBackingLayer
{
	CAMetalLayer* layer = [CommandersLayer layer];
	layer.opaque = YES;
	// The picture of the game, of its own resolution, as large as the view allows in its proportions.
	layer.contentsGravity = kCAGravityResizeAspect;
	layer.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
	return layer;
}

- (BOOL)wantsUpdateLayer { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
- (BOOL)isOpaque { return YES; }

- (void)updateTrackingAreas
{
	if (_tracking != nil)
		[self removeTrackingArea:_tracking];
	// Always, not only in the window that has the keys: under the shell the game's window is another app's than the one
	// the player started, and the system may refuse it the front; the pointer still moves in the game then, and the
	// first click there (acceptsFirstMouse) brings the keys.
	_tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
		options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveAlways | NSTrackingInVisibleRect
		owner:self userInfo:nil];
	[self addTrackingArea:_tracking];
	[super updateTrackingAreas];
}

- (void)viewDidChangeBackingProperties
{
	[super viewDidChangeBackingProperties];
	[self measure];
}

- (void)setFrameSize:(NSSize)size
{
	[super setFrameSize:size];
	[self measure];
}

- (void)measure
{
	const NSSize pixels = [self convertSizeToBacking:self.bounds.size];
	thePixelWidth = (int)pixels.width;
	thePixelHeight = (int)pixels.height;
}

- (void)resetCursorRects
{
	[super resetCursorRects];
	if (theCursor != nil)
		[self addCursorRect:self.bounds cursor:theCursor];
}

// The place of the event in the pixels of the game's picture, which the layer shows in the middle of the view, as
// large as the view allows.
- (void)place:(NSEvent*)event x:(int*)x y:(int*)y
{
	const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
	const NSSize size = self.bounds.size;
	const int width = theGameWidth > 0 ? theGameWidth.load() : thePixelWidth.load();
	const int height = theGameHeight > 0 ? theGameHeight.load() : thePixelHeight.load();
	*x = *y = 0;
	if (size.width <= 0 || size.height <= 0 || width <= 0 || height <= 0)
		return;
	const double scale = MIN(size.width / width, size.height / height);
	const int px = (int)floor((point.x - (size.width - width * scale) / 2) / scale);
	const int py = (int)floor((size.height - point.y - (size.height - height * scale) / 2) / scale);
	*x = px < 0 ? 0 : px >= width ? width - 1 : px;
	*y = py < 0 ? 0 : py >= height ? height - 1 : py;
}

// The buttons that are down with the event, as Windows names them with a message of the mouse: those the system has
// down now, and the event's own (a press that is handled late may find its button up again; a release, still down).
- (int)buttons:(NSEvent*)event
{
	NSUInteger pressed = [NSEvent pressedMouseButtons];
	switch (event.type)
	{
	case NSEventTypeLeftMouseDown: case NSEventTypeLeftMouseDragged: pressed |= 1; break;
	case NSEventTypeLeftMouseUp: pressed &= ~(NSUInteger)1; break;
	case NSEventTypeRightMouseDown: case NSEventTypeRightMouseDragged: pressed |= 2; break;
	case NSEventTypeRightMouseUp: pressed &= ~(NSUInteger)2; break;
	case NSEventTypeOtherMouseDown: case NSEventTypeOtherMouseDragged: if (event.buttonNumber == 2) pressed |= 4; break;
	case NSEventTypeOtherMouseUp: if (event.buttonNumber == 2) pressed &= ~(NSUInteger)4; break;
	default: break;
	}
	const NSEventModifierFlags flags = event.modifierFlags;
	return ((pressed & 1) ? MK_LBUTTON : 0) | ((pressed & 2) ? MK_RBUTTON : 0) | ((pressed & 4) ? MK_MBUTTON : 0)
		| ((flags & NSEventModifierFlagShift) ? MK_SHIFT : 0) | ((flags & NSEventModifierFlagControl) ? MK_CONTROL : 0);
}

- (void)mouse:(int)message event:(NSEvent*)event wheel:(int)wheel
{
	int x = 0, y = 0;
	[self place:event x:&x y:&y];
	pushInput(MAC_INPUT_MOUSE, message, x, y, [self buttons:event], wheel);
}

// Windows gives the second press of a double click as a message of its own, in place of the press.
- (void)press:(NSEvent*)event down:(int)down doubled:(int)doubled
{
	[self mouse:(event.clickCount > 1 && event.clickCount % 2 == 0 ? doubled : down) event:event wheel:0];
}

- (void)mouseMoved:(NSEvent*)event { [self mouse:WM_MOUSEMOVE event:event wheel:0]; }
- (void)mouseDragged:(NSEvent*)event { [self mouse:WM_MOUSEMOVE event:event wheel:0]; }
- (void)rightMouseDragged:(NSEvent*)event { [self mouse:WM_MOUSEMOVE event:event wheel:0]; }
- (void)otherMouseDragged:(NSEvent*)event { [self mouse:WM_MOUSEMOVE event:event wheel:0]; }
- (void)mouseEntered:(NSEvent*)event { [self mouse:WM_MOUSEMOVE event:event wheel:0]; }
- (void)mouseExited:(NSEvent*)event { pushInput(MAC_INPUT_MOUSE_OUTSIDE); }
- (void)mouseDown:(NSEvent*)event { [self press:event down:WM_LBUTTONDOWN doubled:WM_LBUTTONDBLCLK]; }
- (void)mouseUp:(NSEvent*)event { [self mouse:WM_LBUTTONUP event:event wheel:0]; }
- (void)rightMouseDown:(NSEvent*)event { [self press:event down:WM_RBUTTONDOWN doubled:WM_RBUTTONDBLCLK]; }
- (void)rightMouseUp:(NSEvent*)event { [self mouse:WM_RBUTTONUP event:event wheel:0]; }

- (void)otherMouseDown:(NSEvent*)event
{
	if (event.buttonNumber == 2)
		[self press:event down:WM_MBUTTONDOWN doubled:WM_MBUTTONDBLCLK];
}

- (void)otherMouseUp:(NSEvent*)event
{
	if (event.buttonNumber == 2)
		[self mouse:WM_MBUTTONUP event:event wheel:0];
}

// A notch of a wheel is 120 for Windows. A trackpad scrolls in points: 20 of them are a notch.
- (void)scrollWheel:(NSEvent*)event
{
	if (event.hasPreciseScrollingDeltas)
	{
		_wheel += event.scrollingDeltaY;
		while (_wheel >= 20.0 || _wheel <= -20.0)
		{
			const int notch = _wheel > 0 ? 120 : -120;
			_wheel -= _wheel > 0 ? 20.0 : -20.0;
			[self mouse:WM_MOUSEWHEEL event:event wheel:notch];
		}
	}
	else if (event.scrollingDeltaY != 0)
		[self mouse:WM_MOUSEWHEEL event:event wheel:(event.scrollingDeltaY > 0 ? 120 : -120)];
}

- (void)key:(NSEvent*)event down:(int)down
{
	const unsigned short code = event.keyCode;
	const int scan = code < 128 ? SCAN_CODES[code] : 0;
	if (scan != 0)
		pushInput(MAC_INPUT_KEY, scan, down, (event.modifierFlags & NSEventModifierFlagCapsLock) ? 1 : 0);
}

// The game repeats a held key itself (Keyboard::checkKeyRepeat), as with DirectInput.
- (void)keyDown:(NSEvent*)event
{
	if (!event.isARepeat)
		[self key:event down:1];
}

- (void)keyUp:(NSEvent*)event { [self key:event down:0]; }

// A modifier key went down or up: the event names the key, and its side's bit in the flags says which.
- (void)flagsChanged:(NSEvent*)event
{
	const unsigned short code = event.keyCode;
	if (code == 0x39)
	{
		// Caps lock: a press of the key each time the state turns.
		[self key:event down:1];
		[self key:event down:0];
	}
	else if (const unsigned bit = modifierBit(code))
		[self key:event down:((event.modifierFlags & bit) != 0 ? 1 : 0)];
}

@end

// ----------------------------------------------------------------------------------------------
// The app and the window
// ----------------------------------------------------------------------------------------------
@interface CommandersApp : NSObject <NSApplicationDelegate, NSWindowDelegate>
@end

@implementation CommandersApp

// The engine ends its loop and its thread first; the app ends after it (MacApp_run).
- (void)askToQuit
{
	theQuit = true;
	// An engine that does not end in a while (a load that hangs) does not keep the app.
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		if (!theEngineEnded)
			_exit(0);
	});
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender
{
	if (theEngineEnded)
		return NSTerminateNow;
	[self askToQuit];
	return NSTerminateCancel;
}

- (BOOL)windowShouldClose:(NSWindow*)sender
{
	[self askToQuit];
	return NO;
}

// The keys that are down come up when the window loses the keyboard, as when Windows takes it away, and the cursor is
// outside: the game does not scroll at the edge where the cursor was last.
- (void)windowDidResignKey:(NSNotification*)notification
{
	pushInput(MAC_INPUT_RELEASE_KEYS);
	pushInput(MAC_INPUT_MOUSE_OUTSIDE);
}

- (void)applicationDidResignActive:(NSNotification*)notification
{
	pushInput(MAC_INPUT_RELEASE_KEYS);
	pushInput(MAC_INPUT_MOUSE_OUTSIDE);
}

// Under the shell: another app came to the front (the shell's among them, when the player takes its window by the
// title): the game's window keeps its place right above the shell's.
- (void)appInFront:(NSNotification*)notification
{
	keepAboveShell();
}

// The window came onto the screen, or another covers all of it, or it went into the Dock.
- (void)windowDidChangeOcclusionState:(NSNotification*)notification
{
	noteOnScreen();
}

@end

namespace
{

void makeMenu(const char* title)
{
	NSString* name = [NSString stringWithUTF8String:title];
	NSMenu* bar = [[NSMenu alloc] init];
	NSMenuItem* appItem = [[NSMenuItem alloc] init];
	[bar addItem:appItem];
	NSMenu* appMenu = [[NSMenu alloc] init];
	[appMenu addItemWithTitle:[@"Hide " stringByAppendingString:name] action:@selector(hide:) keyEquivalent:@"h"];
	[appMenu addItem:[NSMenuItem separatorItem]];
	[appMenu addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:) keyEquivalent:@"q"];
	appItem.submenu = appMenu;
	NSMenuItem* windowItem = [[NSMenuItem alloc] init];
	[bar addItem:windowItem];
	NSMenu* windowMenu = [[NSMenu alloc] initWithTitle:@"Window"];
	[windowMenu addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
	NSMenuItem* full = [windowMenu addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
	full.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
	windowItem.submenu = windowMenu;
	NSApp.mainMenu = bar;
	NSApp.windowsMenu = windowMenu;
}

} // namespace

int MacApp_run(const MacAppOptions& options, int (*engine)(void*), void* context)
{
	static EngineStart start;
	start.engine = engine;
	start.context = context;
	pthread_t thread;
	if (options.headless)
	{
		// No app, no window: the engine's thread alone, and this one waits for it.
		if (!startEngine(&start, &thread))
			return 1;
		pthread_join(thread, nullptr);
		return theEngineResult;
	}
	@autoreleasepool
	{
		[NSApplication sharedApplication];
		static CommandersApp* app = nil;
		app = [[CommandersApp alloc] init];
		NSApp.delegate = app;
		theShell = options.shell;
		theNeverShown = options.hidden;
		theParent = getppid();
		[NSApp setActivationPolicy:options.hidden ? NSApplicationActivationPolicyProhibited
			: options.shell ? NSApplicationActivationPolicyAccessory : NSApplicationActivationPolicyRegular];
		// The helper of the shell has no menu: the app's is the shell's.
		if (!options.shell)
			makeMenu(options.title);

		const NSRect screen = NSScreen.mainScreen != nil ? NSScreen.mainScreen.visibleFrame : NSMakeRect(0, 0, 1440, 900);
		CGFloat width = options.width > 0 ? options.width : 1280;
		CGFloat height = options.height > 0 ? options.height : 720;
		// A window larger than the screen keeps its shape within it.
		const CGFloat fit = MIN(1.0, MIN(screen.size.width / width, (screen.size.height - 28) / height));
		width = floor(width * fit);
		height = floor(height * fit);
		theWindow = [[CommandersWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, height)
			styleMask:options.shell ? NSWindowStyleMaskBorderless
				: NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
			backing:NSBackingStoreBuffered defer:NO];
		theWindow.title = [NSString stringWithUTF8String:options.title];
		theWindow.delegate = app;
		theWindow.releasedWhenClosed = NO;
		theWindow.acceptsMouseMovedEvents = YES;
		theWindow.backgroundColor = NSColor.blackColor;
		if (options.shell)
		{
			// With the shell's window wherever it is: on its space, over its full screen, and no window of its own for the
			// system's lists of windows.
			theWindow.hasShadow = NO;
			theWindow.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorMoveToActiveSpace
				| NSWindowCollectionBehaviorTransient | NSWindowCollectionBehaviorIgnoresCycle;
			[[[NSWorkspace sharedWorkspace] notificationCenter] addObserver:app selector:@selector(appInFront:)
				name:NSWorkspaceDidActivateApplicationNotification object:nil];
			watchParent();
		}
		else
			theWindow.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
		CommandersView* view = [[CommandersView alloc] initWithFrame:NSMakeRect(0, 0, width, height)];
		view.wantsLayer = YES;
		theView = view;
		theLayer = (CAMetalLayer*)view.layer;
		theLayer.contentsScale = theWindow.backingScaleFactor;
		// The engine at the display's pace (COMMANDERS_GPU_VSYNC=1), or as fast as it can, with the newest frame for each
		// frame of the display. The layer's textures: three when the engine waits for them, so that a frame a little late
		// does not cost a frame of the display; two when it does not, so that the frame the display shows is the newest
		// one and not one that waited behind another (COMMANDERS_GPU_DRAWABLES=2|3 to try the other).
		const char* vsync = getenv("COMMANDERS_GPU_VSYNC");
		theWaitsForDisplay = vsync != nullptr && vsync[0] == '1';
		theLayer.maximumDrawableCount = theWaitsForDisplay ? 3 : 2;
		if (const char* drawables = getenv("COMMANDERS_GPU_DRAWABLES"))
		{
			if (drawables[0] == '2' || drawables[0] == '3')
				theLayer.maximumDrawableCount = drawables[0] - '0';
		}
		if (!theWaitsForDisplay)
		{
			pthread_t ahead;
			pthread_attr_t attributes;
			pthread_attr_init(&attributes);
			pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
			pthread_create(&ahead, &attributes, texturesAhead, nullptr);
			pthread_attr_destroy(&attributes);
		}
		theWindow.contentView = view;
		[view measure];
		[theWindow center];
		[theWindow makeFirstResponder:view];
		// Under the shell the window shows with its match, where the shell has its page.
		if (!options.hidden && !options.shell)
		{
			[theWindow makeKeyAndOrderFront:nil];
			[NSApp activateIgnoringOtherApps:YES];
			if (options.fullscreen)
				[theWindow toggleFullScreen:nil];
		}

		testInput();
		testOffScreen();
		testStop();
		testOrders();
		// A game is no work to put off while its window is covered.
		id activity = [[NSProcessInfo processInfo] beginActivityWithOptions:NSActivityUserInitiated | NSActivityLatencyCritical
			reason:@"The game runs"];
		if (!startEngine(&start, &thread))
			return 1;
		[NSApp run];
		// The app's loop ended with the engine's thread, or before it when the system ended the app.
		theQuit = true;
		pthread_join(thread, nullptr);
		[[NSProcessInfo processInfo] endActivity:activity];
		[theWindow orderOut:nil];
	}
	return theEngineResult;
}

bool MacApp_quitRequested()
{
	return theQuit;
}

void* MacWindow_layer()
{
	return (__bridge void*)theLayer;
}

void MacWindow_pixelSize(int* width, int* height)
{
	*width = thePixelWidth;
	*height = thePixelHeight;
}

void MacWindow_setGameSize(int width, int height)
{
	theGameWidth = width;
	theGameHeight = height;
}

void MacWindow_takeInput(std::vector<int>& events)
{
	events.clear();
	std::lock_guard<std::mutex> lock(theInputMutex);
	events.swap(theInput);
}

bool MacWindow_exists()
{
	return theView != nil;
}

void MacWindow_useCursor(NSCursor* cursor)
{
	if (theView == nil)
		return;
	if (cursor == nil)
	{
		// No cursor: one whose picture is a clear pixel, for the view alone.
		static NSCursor* none = nil;
		if (none == nil)
		{
			NSImage* clear = [[NSImage alloc] initWithSize:NSMakeSize(1, 1)];
			[clear lockFocus];
			[[NSColor clearColor] set];
			NSRectFill(NSMakeRect(0, 0, 1, 1));
			[clear unlockFocus];
			none = [[NSCursor alloc] initWithImage:clear hotSpot:NSZeroPoint];
		}
		cursor = none;
	}
	if (cursor == theCursor)
		return;
	theCursor = cursor;
	[theWindow invalidateCursorRectsForView:theView];
	// At once when the pointer is over the view: the rectangles of the cursors are looked at again only when it moves.
	const NSPoint point = [theView convertPoint:theWindow.mouseLocationOutsideOfEventStream fromView:nil];
	if (theWindow.isKeyWindow && NSPointInRect(point, theView.bounds))
		[cursor set];
}

// ----------------------------------------------------------------------------------------------
// The game's window under the shell
// ----------------------------------------------------------------------------------------------
void MacWindow_show(bool show)
{
	if (theWindow == nil)
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		const bool was = theShown;
		theShown = show;
		showOrHide();
		if (!theShell || theNeverShown)
			return;
		if (show)
		{
			// The match shows: the keys to the game. The shell, the app in front, let this one come there.
			[theWindow makeKeyWindow];
			[NSApp activate];
		}
		else if (was)
		{
			// The lobby shows again: the front back to the shell, which this app, in front now, hands it.
			frontToShell("the lobby shows again");
		}
	});
}

void MacWindow_toFront()
{
	if (theWindow == nil || theNeverShown)
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (theShell && !(theShown && thePlaced))
			return;
		keepAboveShell();
		if (!theShell)
			[theWindow orderFrontRegardless];
		[theWindow makeKeyWindow];
		[NSApp activate];
	});
}

void MacWindow_yieldFront()
{
	if (theWindow == nil || !theShell || theNeverShown)
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		NSRunningApplication* shell = [NSRunningApplication runningApplicationWithProcessIdentifier:theParent];
		if (shell != nil)
			[NSApp yieldActivationToApplication:shell];
	});
}

void MacWindow_place(int x, int y, int width, int height)
{
	if (theWindow == nil || !theShell)
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		// No size: the shell's window is away (in the Dock), or a page of the lobby covers the match (the shell's
		// WindowMac.mm: the page is in the shell's window, under this one), and the game's has no place. A window that
		// showed its match gives the front to the shell before it goes: the page takes the keys, and no app is in front
		// without a window.
		const bool placed = width > 0 && height > 0 && NSScreen.screens.count > 0;
		if (theShown && thePlaced && !placed && !theNeverShown)
			frontToShell("the game's window makes way for the shell's");
		thePlaced = placed;
		if (thePlaced)
		{
			NSScreen* first = NSScreen.screens[0];
			const CGFloat scale = first.backingScaleFactor;
			[theWindow setFrame:NSMakeRect(x / scale, first.frame.size.height - (y + height) / scale, width / scale, height / scale) display:YES];
		}
		showOrHide();
	});
}

bool MacWindow_withheldTexture()
{
	return theWithheld.exchange(false, std::memory_order_relaxed);
}

bool MacWindow_offScreen()
{
	return offScreen();
}

bool MacWindow_waitsForDisplay()
{
	return theWaitsForDisplay;
}

unsigned MacWindow_id()
{
	return theShell ? static_cast<unsigned>(getpid()) : 0;
}
