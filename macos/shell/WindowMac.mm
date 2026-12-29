// The macOS app's shell: its window beyond the webview (Shell.h's NativeWindow), and the program's main.
//
// The engine is a process of its own, as on the desktop, and macOS lets no window of one process live inside a window of
// another. So the game's window is a window without borders of the engine's process that lies over the page of the
// lobby in this window, exactly: the shell tells the engine where its page is on the screen (EngineHost::placeEngine,
// in pixels from the corner of the first screen) whenever this window moves, changes its size or goes away, and the
// engine shows its window there while its match shows (LobbyFrontend) and keeps it over this one while either app is
// in front (macos/platform/MacWindow.mm). To the player it is one window.
//
//   CommandersOnline [the arguments of Shell.cpp] [--hidden] [--game-zip <the player's zip of the game>]
// --engine is the engine beside this program unless given. --hidden: the window is made and never shown, and the app
// has no icon in the Dock, for an automated check. Started without arguments (the app opened from the Finder), the
// program takes them from Contents/Resources/arguments.txt of its bundle, one a line; the app of the site has no such
// file, opens the site's lobby and asks its player for the game.
//
// The game: the player names its folder, or a zip of that folder made without compression, which the app reads in place
// (GameZipMac.h). The app never updates itself (--no-update, always): the lobby's page tells its player to download the
// site's version once that is another one than the app's.
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <WebKit/WebKit.h>

#include "GameZipMac.h"
#include "Platform.h"
#include "Shell.h"

#include <mach-o/dyld.h>
#include <signal.h>

#include <atomic>

namespace
{

class MacNativeWindow;

} // namespace

/// What the window tells: it moved, changed its size or its screen, went away or came back, took the keys.
@interface CommandersWindowWatcher : NSObject
@property(nonatomic) MacNativeWindow* owner;
- (void)placeChanged:(NSNotification*)notification;
- (void)becameKey:(NSNotification*)notification;
@end

namespace
{

class MacNativeWindow : public NativeWindow
{
public:
	explicit MacNativeWindow(webview::webview& view)
		: m_view(view), m_window((__bridge NSWindow*)view.window()), m_web((__bridge WKWebView*)view.browser())
	{
	}

	~MacNativeWindow() override
	{
		if (m_watcher != nil)
		{
			[[NSNotificationCenter defaultCenter] removeObserver:m_watcher];
			m_watcher.owner = nullptr;
		}
	}

	void setUp(const std::vector<std::string>& origins, bool) override
	{
		m_view.setOrigins(origins);
		m_window.title = @"Commanders Online";
		keepScreenSize();
		m_watcher = [[CommandersWindowWatcher alloc] init];
		m_watcher.owner = this;
		NSNotificationCenter* center = [NSNotificationCenter defaultCenter];
		for (NSNotificationName name in @[ NSWindowDidMoveNotification, NSWindowDidResizeNotification, NSWindowDidChangeScreenNotification,
				 NSWindowDidMiniaturizeNotification, NSWindowDidDeminiaturizeNotification, NSWindowDidEnterFullScreenNotification,
				 NSWindowDidExitFullScreenNotification, NSWindowDidChangeBackingPropertiesNotification ])
			[center addObserver:m_watcher selector:@selector(placeChanged:) name:name object:m_window];
		[center addObserver:m_watcher selector:@selector(becameKey:) name:NSWindowDidBecomeKeyNotification object:m_window];
		[center addObserver:m_watcher selector:@selector(placeChanged:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
	}

	std::string pageOrigin() override
	{
		NSURL* url = m_web.URL;
		if (url == nil || url.scheme == nil || url.host == nil)
			return std::string();
		std::string origin = std::string(url.scheme.UTF8String) + "://" + url.host.UTF8String;
		if (url.port != nil)
			origin += ":" + std::to_string(url.port.intValue);
		return origin;
	}

	void mapGameFiles(const shell::GameFolder& game) override
	{
		m_view.setGameFolders(shell::narrow(game.zeroHour), shell::narrow(game.generals));
	}

	std::string gameFilesBase(const char* which) override { return webview::webview::gameFilesBase(which); }

	void screenshot(const std::wstring& path) override
	{
		NSString* file = [NSString stringWithUTF8String:shell::narrow(path).c_str()];
		[m_web takeSnapshotWithConfiguration:nil completionHandler:^(NSImage* image, NSError* error) {
			if (image == nil)
			{
				shell::logLine("no picture of the page: %s", error != nil ? error.localizedDescription.UTF8String : "?");
				return;
			}
			NSBitmapImageRep* bitmap = [[NSBitmapImageRep alloc] initWithData:image.TIFFRepresentation];
			[[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:file atomically:YES];
		}];
	}

	/// The folder of the game, or the player's zip of it: the zip then is the game folder that the shell hears of
	/// (GameZipMac.h), and a zip that cannot be one leaves its reason in chooseProblem.
	std::wstring chooseFolder(const std::wstring&) override
	{
		m_chooseProblem.clear();
		std::string chosen;
		if (webview::isHidden())
		{
			// A check has no panel: the choices that it names, one a line, each taken once.
			const char* given = getenv("COMMANDERS_TEST_CHOICE");
			if (given == nullptr || *given == 0)
				return std::wstring();
			const std::string all = given;
			const size_t end = all.find('\n');
			chosen = all.substr(0, end);
			setenv("COMMANDERS_TEST_CHOICE", end == std::string::npos ? "" : all.substr(end + 1).c_str(), 1);
			if (chosen.empty())
				return std::wstring();
		}
		else
		{
			NSOpenPanel* panel = [NSOpenPanel openPanel];
			panel.message = @"The folder of Command & Conquer Generals Zero Hour, or a zip of that folder made without compression";
			panel.prompt = @"Choose";
			panel.canChooseDirectories = YES;
			panel.canChooseFiles = YES;
			panel.allowedContentTypes = @[ UTTypeZIP ];
			panel.allowsMultipleSelection = NO;
			if ([panel runModal] != NSModalResponseOK || panel.URL == nil)
				return std::wstring();
			chosen = panel.URL.path.UTF8String;
		}
		if (shell::folderExists(shell::widen(chosen)) || !mac_game_zip::named(chosen))
			return shell::widen(chosen);
		m_chooseProblem = mac_game_zip::use(chosen);
		return m_chooseProblem.empty() ? mac_game_zip::folder() : std::wstring();
	}

	std::string chooseProblem() override { return m_chooseProblem; }

	/// The game's window over the page while its match shows, with the keys; the page with the keys otherwise.
	///
	/// A page of the lobby over the match (the menu of Esc, the chat, the players, a pause): the game's window is a
	/// window of another process that lies over this one's page, so it has no place while the page shows, as the shell
	/// of Windows puts the game's window under its page. The game then hands this app the front itself
	/// (macos/platform/MacWindow.mm, frontToShell). Asking for it from here was not enough: at the player's Esc in the
	/// matches of 18 Nov 2026 the system's log has this window "ordered front from a non-active application" and no
	/// change of the app in front, so the page opened under the game's window, which took no key and no click any more.
	void place(shell::EngineHost::Window what) override
	{
		m_gameShown = what == shell::EngineHost::WINDOW_GAME;
		const bool covered = what == shell::EngineHost::WINDOW_PAGE;
		if (covered != m_covered)
		{
			m_covered = covered;
			shell::logLine(covered ? "a page of the lobby covers the match: the game's window makes way" : "the page over the match is gone");
			// (The match that shows again places its window below.)
			if (!m_gameShown)
				updatePlace(true);
		}
		if (m_gameShown)
		{
			updatePlace(true);
			frontToGame();
			return;
		}
		// The page of a match that loads comes without a change of the front; the lobby and a page over the match take it.
		if (what == shell::EngineHost::WINDOW_MATCH || webview::isHidden())
			return;
		[m_window makeKeyAndOrderFront:nil];
		[NSApp activate];
		[m_window makeFirstResponder:m_web];
		// Asked again a moment later while this app is still not the one in front and the page still shows: the game
		// lets this app take the front (MacWindow_yieldFront) and hands it over (frontToShell) on its own thread, either
		// of which may come after the question above.
		CommandersWindowWatcher* watcher = m_watcher;
		for (const int64_t ms : { 120, 500 })
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, ms * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
				if (watcher.owner != nullptr)
					watcher.owner->frontAgain();
			});
	}

	/// The front for the lobby's page once more, when the first question for it was not answered.
	void frontAgain()
	{
		if (m_gameShown || NSApp.active || webview::isHidden())
			return;
		shell::logLine("the lobby's page has not the front yet: asked for again");
		[m_window makeKeyAndOrderFront:nil];
		[NSApp activate];
		[m_window makeFirstResponder:m_web];
	}

	void screenSize(int& width, int& height) override
	{
		width = m_screenWidth;
		height = m_screenHeight;
	}

	/// The engine's window is a window of its own process that the shell places on the screen.
	std::string engineParent() override { return "mac"; }

	/// The engine is up, with its window (the shell knows it by the engine's process), or it went (0).
	void embedEngine(shell::EngineHost* host, uint32_t, uint32_t engine) override
	{
		m_host = host;
		m_engine = static_cast<pid_t>(engine);
		m_placed[2] = -1;
		if (m_engine != 0)
			updatePlace(true);
	}

	void setFullscreen(bool on) override
	{
		const bool full = (m_window.styleMask & NSWindowStyleMaskFullScreen) != 0;
		if (full != on && !webview::isHidden())
			[m_window toggleFullScreen:nil];
	}

	/// Where the page is on the screen, to the engine, when it changed (force: in any case): in pixels, from the top left
	/// corner of the first screen. Nowhere (no size) while this window is away or a page of the lobby covers the match,
	/// which hides the game's.
	void updatePlace(bool force)
	{
		keepScreenSize();
		if (m_host == nullptr || m_engine == 0)
			return;
		int placed[4] = { 0, 0, 0, 0 };
		if (!m_covered && !m_window.miniaturized && (m_window.visible || webview::isHidden()) && NSScreen.screens.count > 0)
		{
			NSScreen* first = NSScreen.screens[0];
			const CGFloat scale = first.backingScaleFactor;
			const NSRect page = [m_window convertRectToScreen:[m_web convertRect:m_web.bounds toView:nil]];
			placed[0] = (int)lround(page.origin.x * scale);
			placed[1] = (int)lround((first.frame.size.height - NSMaxY(page)) * scale);
			placed[2] = (int)lround(page.size.width * scale);
			placed[3] = (int)lround(page.size.height * scale);
		}
		if (!force && std::equal(placed, placed + 4, m_placed))
			return;
		std::copy(placed, placed + 4, m_placed);
		m_host->placeEngine(placed[0], placed[1], placed[2], placed[3]);
		shell::logLine("the game's place: %d,%d %dx%d in pixels of the screen", placed[0], placed[1], placed[2], placed[3]);
	}

	/// This window took the keys while the match shows (the player moved it by its title, or came back to the app): the
	/// game's window takes them again, once no button of the mouse is down any more.
	void keysBackToGame()
	{
		if (!m_gameShown || m_engine == 0)
			return;
		if ([NSEvent pressedMouseButtons] != 0)
		{
			CommandersWindowWatcher* watcher = m_watcher;
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
				if (watcher.owner != nullptr)
					watcher.owner->keysBackToGame();
			});
			return;
		}
		updatePlace(false);
		frontToGame();
	}

private:
	/// The engine's app to the front: this one, in front now, yields to it and activates it; the engine takes the keys.
	void frontToGame()
	{
		if (m_engine == 0 || webview::isHidden())
			return;
		NSRunningApplication* engine = [NSRunningApplication runningApplicationWithProcessIdentifier:m_engine];
		if (engine != nil)
		{
			[NSApp yieldActivationToApplication:engine];
			[engine activateFromApplication:[NSRunningApplication currentApplication] options:0];
		}
		if (m_host != nullptr)
			m_host->focusEngine();
	}

	/// The size of the screen in pixels, the resolution the engine starts with: kept, for the threads of the shell.
	void keepScreenSize()
	{
		NSScreen* screen = m_window.screen != nil ? m_window.screen : NSScreen.mainScreen;
		if (screen == nil)
			return;
		m_screenWidth = (int)lround(screen.frame.size.width * screen.backingScaleFactor);
		m_screenHeight = (int)lround(screen.frame.size.height * screen.backingScaleFactor);
	}

	webview::webview& m_view;
	NSWindow* m_window;
	WKWebView* m_web;
	CommandersWindowWatcher* m_watcher = nil;
	shell::EngineHost* m_host = nullptr;
	pid_t m_engine = 0;
	bool m_gameShown = false;
	bool m_covered = false; ///< A page of the lobby covers the match: the game's window has no place meanwhile
	std::string m_chooseProblem; ///< Why the zip chosen last cannot be the game, for the player
	int m_placed[4] = { 0, 0, -1, 0 };
	std::atomic<int> m_screenWidth{ 0 };
	std::atomic<int> m_screenHeight{ 0 };
};

} // namespace

@implementation CommandersWindowWatcher

- (void)placeChanged:(NSNotification*)notification
{
	if (self.owner != nullptr)
		self.owner->updatePlace(false);
}

- (void)becameKey:(NSNotification*)notification
{
	if (self.owner != nullptr)
		self.owner->keysBackToGame();
}

@end

std::unique_ptr<NativeWindow> makeNativeWindow(webview::webview& view)
{
	return std::unique_ptr<NativeWindow>(new MacNativeWindow(view));
}

void showFatal(const std::string& text)
{
	fprintf(stderr, "%s\n", text.c_str());
	if (webview::isHidden())
		return;
	[NSApplication sharedApplication];
	NSAlert* alert = [[NSAlert alloc] init];
	alert.messageText = @"Commanders Online";
	alert.informativeText = [NSString stringWithUTF8String:text.c_str()];
	[alert runModal];
}

namespace
{
/// The lines of Contents/Resources/arguments.txt of the app's bundle, for an app opened without arguments.
std::vector<std::string> bundleArguments()
{
	std::vector<std::string> lines;
	std::string text;
	if (!shell::readFile(shell::join(shell::exeFolder(), L"../Resources/arguments.txt"), text))
		return lines;
	size_t start = 0;
	while (start < text.size())
	{
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
			line.pop_back();
		if (!line.empty() && line[0] != '#')
			lines.push_back(line);
		start = end + 1;
	}
	return lines;
}
} // namespace

int main(int argc, char** argv)
{
	// A socket that the other side closed is an error of its call, not the end of the shell.
	signal(SIGPIPE, SIG_IGN);
	std::vector<std::string> given(argv + 1, argv + argc);
	if (given.empty() || (given.size() == 1 && given[0].rfind("-psn_", 0) == 0))
		given = bundleArguments();
	std::vector<std::wstring> args;
	bool engineGiven = false;
	bool noUpdate = false;
	for (size_t i = 0; i < given.size(); ++i)
	{
		const std::string& arg = given[i];
		if (arg == "--hidden")
		{
			webview::setHidden(true);
			continue;
		}
		// The player's zip of the game, named by a check as the player names it in the panel: the game folder is its.
		if (arg == "--game-zip" && i + 1 < given.size())
		{
			const std::string problem = mac_game_zip::use(given[++i]);
			if (!problem.empty())
				fprintf(stderr, "%s\n", problem.c_str());
			args.push_back(L"--game");
			args.push_back(mac_game_zip::folder());
			continue;
		}
		engineGiven = engineGiven || arg == "--engine";
		noUpdate = noUpdate || arg == "--no-update";
		args.push_back(shell::widen(arg));
	}
	// The app for macOS does not update itself (SelfUpdate.cpp would take the files of another system for its own).
	if (!noUpdate)
		args.push_back(L"--no-update");
	// The engine of the app: the program beside this one. The site's builds of the engine are for Windows.
	if (!engineGiven)
	{
		args.push_back(L"--engine");
		args.push_back(shell::join(shell::exeFolder(), L"CommandersEngine"));
	}
	@autoreleasepool
	{
		return runShell(args);
	}
}
