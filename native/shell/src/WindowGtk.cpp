// The shell on Linux: WebKitGTK in a window of GTK 3, what webview/webview does not wrap of it (Shell.h).
#include "Shell.h"

#include "Platform.h"

#include <gtk/gtk.h>
#include <libsoup/soup.h>
#include <webkit2/webkit2.h>
#ifdef GDK_WINDOWING_X11
#include <X11/Xatom.h>
#include <gdk/gdkx.h>
#endif

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <mutex>

namespace fs = std::filesystem;

namespace
{

/// The files of the game for the page (the previews of the maps), read only: commanders-game://zh/... and ://generals/...
const char* const GAME_SCHEME = "commanders-game";
/// The title of the game's window under the shell (GameEngine.cpp sets it with -lobbyShell), which is the shell's too. Its
/// class is Proton's (steam_proton, steam_app_2732960 of the SteamAppId it runs with), not the game's own.
const char* const GAME_WINDOW_TITLE = "Commanders Online";

#ifdef GDK_WINDOWING_X11
/// A window to the front as a taskbar asks for it (_NET_ACTIVE_WINDOW from a pager), which the window manager grants: KWin
/// refuses an application's own request whenever another window has had input since (focus stealing prevention).
void askFront(Display* display, ::Window window, Time time)
{
	XEvent event = {};
	event.xclient.type = ClientMessage;
	event.xclient.window = window;
	event.xclient.message_type = XInternAtom(display, "_NET_ACTIVE_WINDOW", False);
	event.xclient.format = 32;
	event.xclient.data.l[0] = 2;
	event.xclient.data.l[1] = static_cast<long>(time);
	XSendEvent(display, DefaultRootWindow(display), False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
	XFlush(display);
}

/// A window's property as text (_NET_WM_NAME of UTF-8, else WM_NAME), or its first number (_NET_WM_PID).
std::string textOf(Display* display, ::Window window, const char* name, Atom kind)
{
	Atom type = None;
	int format = 0;
	unsigned long count = 0, after = 0;
	unsigned char* data = nullptr;
	std::string text;
	if (XGetWindowProperty(display, window, XInternAtom(display, name, False), 0, 1024, False, kind, &type, &format, &count, &after, &data) == Success
		&& data != nullptr && format == 8)
		text.assign(reinterpret_cast<const char*>(data), count);
	XFree(data);
	return text;
}

unsigned long numberOf(Display* display, ::Window window, const char* name)
{
	Atom type = None;
	int format = 0;
	unsigned long count = 0, after = 0;
	unsigned char* data = nullptr;
	unsigned long number = 0;
	if (XGetWindowProperty(display, window, XInternAtom(display, name, False), 0, 1, False, XA_CARDINAL, &type, &format, &count, &after, &data) == Success
		&& data != nullptr && format == 32 && count == 1)
		number = *reinterpret_cast<const unsigned long*>(data);
	XFree(data);
	return number;
}

/// The game's window among those that the window manager lists (_NET_CLIENT_LIST): of the game's title and of another
/// process than the shell; 0 when it has none.
::Window gameWindow(Display* display)
{
	Atom type = None;
	int format = 0;
	unsigned long count = 0, after = 0;
	unsigned char* data = nullptr;
	::Window found = 0;
	if (XGetWindowProperty(display, DefaultRootWindow(display), XInternAtom(display, "_NET_CLIENT_LIST", False), 0, 4096, False, XA_WINDOW, &type,
			&format, &count, &after, &data) != Success || data == nullptr)
		return 0;
	const ::Window* windows = reinterpret_cast<const ::Window*>(data);
	const Atom utf8 = XInternAtom(display, "UTF8_STRING", False);
	for (unsigned long i = 0; i < count && found == 0; ++i)
	{
		std::string title = textOf(display, windows[i], "_NET_WM_NAME", utf8);
		if (title.empty())
			title = textOf(display, windows[i], "WM_NAME", XA_STRING);
		const unsigned long pid = numberOf(display, windows[i], "_NET_WM_PID");
		if (title == GAME_WINDOW_TITLE && pid != static_cast<unsigned long>(getpid()))
			found = windows[i];
	}
	XFree(data);
	return found;
}
#endif

std::string originOfAddress(const std::string& url)
{
	const size_t scheme = url.find("://");
	if (scheme == std::string::npos)
		return std::string();
	return url.substr(0, url.find('/', scheme + 3));
}

class GtkNativeWindow : public NativeWindow
{
public:
	explicit GtkNativeWindow(webview::webview& view)
	{
		m_window = GTK_WINDOW(view.window().value());
		m_web = WEBKIT_WEB_VIEW(view.widget().value());
	}

	void setUp(const std::vector<std::string>& origins, bool debug) override
	{
		keepScreenSize();
#ifdef GDK_WINDOWING_X11
		m_x11 = GDK_IS_X11_DISPLAY(gdk_display_get_default());
#endif
		g_signal_connect(m_window, "configure-event", G_CALLBACK(windowMoved), this);
#ifdef GDK_WINDOWING_X11
		g_signal_connect(m_window, "key-press-event", G_CALLBACK(keyToGame), this);
		g_signal_connect(m_window, "key-release-event", G_CALLBACK(keyToGame), this);
#endif
		g_signal_connect(m_web, "size-allocate", G_CALLBACK(pageSized), this);
		m_origins = origins;
		gtk_window_set_title(m_window, "Commanders Online");
		g_signal_connect(m_web, "decide-policy", G_CALLBACK(decide), this);
		WebKitSettings* settings = webkit_web_view_get_settings(m_web);
		webkit_settings_set_enable_developer_extras(settings, debug ? TRUE : FALSE);
		if (!debug)
			g_signal_connect(m_web, "context-menu", G_CALLBACK(noMenu), nullptr);
		WebKitWebContext* context = webkit_web_view_get_context(m_web);
		webkit_web_context_register_uri_scheme(context, GAME_SCHEME, serveGameFile, this, nullptr);
		WebKitSecurityManager* security = webkit_web_context_get_security_manager(context);
		webkit_security_manager_register_uri_scheme_as_cors_enabled(security, GAME_SCHEME);
		webkit_security_manager_register_uri_scheme_as_secure(security, GAME_SCHEME);
	}

	std::string pageOrigin() override
	{
		const gchar* uri = webkit_web_view_get_uri(m_web);
		return uri != nullptr ? originOfAddress(uri) : std::string();
	}

	void mapGameFiles(const shell::GameFolder& game) override
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_zeroHour = shell::narrow(game.zeroHour);
		m_generals = shell::narrow(game.generals);
	}

	std::string gameFilesBase(const char* which) override
	{
		return std::string(GAME_SCHEME) + "://" + which + "/";
	}

	void screenshot(const std::wstring& path) override
	{
		webkit_web_view_get_snapshot(m_web, WEBKIT_SNAPSHOT_REGION_VISIBLE, WEBKIT_SNAPSHOT_OPTIONS_NONE, nullptr, snapshotDone,
			new std::string(shell::narrow(path)));
	}

	std::wstring chooseFolder(const std::wstring& title) override
	{
		GtkFileChooserNative* dialog = gtk_file_chooser_native_new(shell::narrow(title).c_str(), m_window, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
			"Choose", "Cancel");
		std::wstring chosen;
		if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT)
		{
			gchar* path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
			if (path != nullptr)
			{
				chosen = shell::widen(path);
				g_free(path);
			}
		}
		g_object_unref(dialog);
		return chosen;
	}

	/// The shell's window comes to the front as a taskbar asks for it, and hands the front to the game's window the same
	/// way: in KWin the requests of the windows themselves are refused once the other had input (measured with KWin
	/// 6.7.5, Plasma's: a page over the match stayed behind the game, both for a window of Wayland and of
	/// X11). Hence the shell is a window of X11 too, under XWayland (main): Wayland has no such request.
	void place(shell::EngineHost::Window what) override
	{
#ifdef GDK_WINDOWING_X11
		if (m_engineWindow != 0)
		{
			placeEmbedded(what);
			return;
		}
#endif
		// An engine of before, with a window of its own: the shell's window covers the whole screen from the start of a match
		// to its end, and hands the front to the game's window while its match shows.
		if (what == shell::EngineHost::WINDOW_GAME)
		{
			frontToGame();
			return;
		}
		keepScreenSize();
		if (what == shell::EngineHost::WINDOW_MATCH)
			m_matchMode = true;
		else if (what == shell::EngineHost::WINDOW_LOBBY)
			m_matchMode = false;
		applyFullscreen();
		if (what != shell::EngineHost::WINDOW_MATCH)
			toFront();
	}

	std::string engineParent() override
	{
		return m_x11 ? "x11" : "";
	}

	/// The engine runs under Wine, its window unmanaged (Wine's option Managed=N, EngineHost): Wine places its window of X11
	/// itself, in the coordinates of the screen. That window lives in a window of the shell's (the holder) whose origin is
	/// the screen's, so that the places Wine gives it are right in it; the shell gives the engine the place of its page on
	/// the screen (TO_GAME_PLACE). While no match shows, the holder shrinks to a pixel out of sight and the game's window,
	/// still drawing, is clipped away by it. A window of Wine that a window manager places goes wrong in another's window
	/// from Wine 9.22 on (its state and place, WineHQ bugs 57603, 57754): no window manager has this one.
	void embedEngine(shell::EngineHost* host, uint32_t, uint32_t x11Window) override
	{
		m_host = host;
#ifdef GDK_WINDOWING_X11
		m_gameShown = false;
		m_engineWindow = 0;
		GdkWindow* top = gtk_widget_get_window(GTK_WIDGET(m_window));
		if (x11Window == 0 || top == nullptr || !GDK_IS_X11_WINDOW(top))
		{
			updateHolder(false);
			return;
		}
		Display* display = GDK_WINDOW_XDISPLAY(top);
		GdkDisplay* gdkDisplay = gdk_window_get_display(top);
		if (m_holder == 0)
		{
			XSetWindowAttributes attributes = {};
			attributes.background_pixmap = None;
			attributes.border_pixel = 0;
			m_holder = XCreateWindow(display, GDK_WINDOW_XID(top), -1, -1, 1, 1, 0, CopyFromParent, InputOutput, CopyFromParent,
				CWBackPixmap | CWBorderPixel, &attributes);
			XMapWindow(display, m_holder);
			// The focus of X11 back to the shell's window from the game's, as a window manager gives it: the game takes it again
			// while its match shows (focusIn).
			gdk_window_add_filter(top, focusIn, this);
		}
		// At the place it has on the screen, which is where Wine has it: the holder's origin is the screen's.
		gdk_x11_display_error_trap_push(gdkDisplay);
		::Window root = 0;
		int x = 0, y = 0;
		unsigned int width = 0, height = 0, border = 0, depth = 0;
		XGetGeometry(display, static_cast<::Window>(x11Window), &root, &x, &y, &width, &height, &border, &depth);
		XReparentWindow(display, static_cast<::Window>(x11Window), m_holder, x, y);
		XSync(display, False);
		if (gdk_x11_display_error_trap_pop(gdkDisplay) != 0)
		{
			shell::logLine("the engine's window of X11 0x%x could not come into the shell's", x11Window);
			return;
		}
		m_engineWindow = x11Window;
		// The window as the player has it, not as an engine of before had it for a match.
		if (m_matchMode)
		{
			m_matchMode = false;
			applyFullscreen();
		}
		m_placed[2] = 0;
		updateHolder(true);
		shell::logLine("the engine's window of X11 0x%x is in the shell's", x11Window);
#else
		(void)x11Window;
#endif
	}

	void setFullscreen(bool on) override
	{
		m_userFullscreen = on;
		applyFullscreen();
	}

	/// The game's window to the front, as a taskbar asks for it.
	void frontToGame()
	{
#ifdef GDK_WINDOWING_X11
		GdkWindow* window = gtk_widget_get_window(GTK_WIDGET(m_window));
		if (window == nullptr || !GDK_IS_X11_WINDOW(window))
			return;
		Display* display = GDK_WINDOW_XDISPLAY(window);
		const ::Window game = gameWindow(display);
		if (game != 0)
			askFront(display, game, gdk_x11_get_server_time(window));
		shell::logLine(game != 0 ? "the game's window (0x%lx) to the front" : "no window of the game to hand the front to", static_cast<unsigned long>(game));
#endif
	}

	void toFront()
	{
		gtk_window_present(m_window);
#ifdef GDK_WINDOWING_X11
		GdkWindow* window = gtk_widget_get_window(GTK_WIDGET(m_window));
		if (window != nullptr && GDK_IS_X11_WINDOW(window))
			askFront(GDK_WINDOW_XDISPLAY(window), GDK_WINDOW_XID(window), gdk_x11_get_server_time(window));
#endif
	}

	/// Over the whole screen when the player chose it, or for the match of an engine of before; in a window otherwise.
	void applyFullscreen()
	{
		if (m_userFullscreen || m_matchMode)
			gtk_window_fullscreen(m_window);
		else
			gtk_window_unfullscreen(m_window);
	}

#ifdef GDK_WINDOWING_X11
	/// The game over the page while its match shows, with the keys; the page with the keys otherwise.
	void placeEmbedded(shell::EngineHost::Window what)
	{
		keepScreenSize();
		m_gameShown = what == shell::EngineHost::WINDOW_GAME;
		updateHolder(false);
		if (what != shell::EngineHost::WINDOW_MATCH)
			toFront();
		if (m_gameShown)
		{
			m_host->focusEngine();
			return;
		}
		// The focus of X11 back from the game's window to the shell's, then to the page.
		GdkWindow* top = gtk_widget_get_window(GTK_WIDGET(m_window));
		if (top != nullptr && GDK_IS_X11_WINDOW(top))
		{
			GdkDisplay* gdkDisplay = gdk_window_get_display(top);
			gdk_x11_display_error_trap_push(gdkDisplay);
			XSetInputFocus(GDK_WINDOW_XDISPLAY(top), GDK_WINDOW_XID(top), RevertToParent, CurrentTime);
			XFlush(GDK_WINDOW_XDISPLAY(top));
			gdk_x11_display_error_trap_pop_ignored(gdkDisplay);
		}
		gtk_widget_grab_focus(GTK_WIDGET(m_web));
	}

	/// The holder of the game's window: from the screen's origin to the end of the page while the match shows, a pixel out
	/// of sight otherwise; and the place of the page on the screen to the engine when it changed (force: in any case).
	void updateHolder(bool force)
	{
		GdkWindow* top = gtk_widget_get_window(GTK_WIDGET(m_window));
		if (m_holder == 0 || top == nullptr || !GDK_IS_X11_WINDOW(top))
			return;
		Display* display = GDK_WINDOW_XDISPLAY(top);
		GdkDisplay* gdkDisplay = gdk_window_get_display(top);
		const int scale = gdk_window_get_scale_factor(top);
		int originX = 0, originY = 0;
		gdk_window_get_origin(top, &originX, &originY);
		int pageX = 0, pageY = 0;
		gtk_widget_translate_coordinates(GTK_WIDGET(m_web), GTK_WIDGET(m_window), 0, 0, &pageX, &pageY);
		GtkAllocation page = {};
		gtk_widget_get_allocation(GTK_WIDGET(m_web), &page);
		// In pixels of the screen.
		const int x = (originX + pageX) * scale;
		const int y = (originY + pageY) * scale;
		const int width = std::max(1, page.width * scale);
		const int height = std::max(1, page.height * scale);
		gdk_x11_display_error_trap_push(gdkDisplay);
		if (m_gameShown && m_engineWindow != 0)
		{
			XMoveResizeWindow(display, m_holder, -originX * scale, -originY * scale, static_cast<unsigned>(x + width), static_cast<unsigned>(y + height));
			XRaiseWindow(display, m_holder);
		}
		else
			XMoveResizeWindow(display, m_holder, -1, -1, 1, 1);
		XFlush(display);
		gdk_x11_display_error_trap_pop_ignored(gdkDisplay);
		if (m_engineWindow == 0 || m_host == nullptr)
			return;
		// The engine places its window in the coordinates of Windows, which Wine counts from the primary monitor's corner,
		// not from the root's of X11 as x and y are: a primary monitor away from the root's corner put the game that far
		// off (a primary output 531 pixels down beside a turned one at the top, and the game 531 pixels down).
		int wineX = 0, wineY = 0;
		wineOrigin(gdk_window_get_display(top), scale, wineX, wineY);
		const int placed[4] = { x - wineX, y - wineY, width, height };
		if (force || !std::equal(placed, placed + 4, m_placed))
		{
			std::copy(placed, placed + 4, m_placed);
			m_host->placeEngine(placed[0], placed[1], width, height);
			shell::logLine("the game's place: %d,%d %dx%d of Windows (%d,%d of X11, Wine's origin %d,%d)", placed[0], placed[1],
				width, height, x, y, wineX, wineY);
		}
	}

	/// Where Wine has 0,0 of the coordinates of Windows, in pixels of the root of X11. Wine puts the primary monitor's corner
	/// at 0,0 and a window of Windows at x, y at x - left, y - top of the root, left and top the corner of all the monitors in
	/// the coordinates of Windows (winex11, virtual_screen_to_root): 0,0 is the primary monitor's corner less the corner of
	/// all the monitors on the root. GDK's monitors and primary are those of RandR, as Wine's are. With one monitor, or the
	/// primary at the corner, it is 0,0, as the shell had it before.
	static void wineOrigin(GdkDisplay* display, int scale, int& x, int& y)
	{
		x = 0;
		y = 0;
		const int count = gdk_display_get_n_monitors(display);
		GdkMonitor* primary = gdk_display_get_primary_monitor(display);
		if (primary == nullptr && count > 0)
			primary = gdk_display_get_monitor(display, 0);
		if (primary == nullptr)
			return;
		GdkRectangle corner = {};
		gdk_monitor_get_geometry(primary, &corner);
		int left = corner.x, top = corner.y;
		for (int i = 0; i < count; ++i)
		{
			GdkRectangle geometry = {};
			gdk_monitor_get_geometry(gdk_display_get_monitor(display, i), &geometry);
			left = std::min(left, geometry.x);
			top = std::min(top, geometry.y);
		}
		x = (corner.x - left) * scale;
		y = (corner.y - top) * scale;
	}

	static GdkFilterReturn focusIn(GdkXEvent* xevent, GdkEvent*, gpointer data)
	{
		auto* self = static_cast<GtkNativeWindow*>(data);
		const XEvent* event = static_cast<const XEvent*>(xevent);
		if (event->type == FocusIn && event->xfocus.detail != NotifyPointer && event->xfocus.mode == NotifyNormal && self->m_gameShown
			&& self->m_engineWindow != 0 && self->m_host != nullptr)
			self->m_host->focusEngine();
		return GDK_FILTER_CONTINUE;
	}

	/// The keys to the game's window while its match shows, as XEmbed hands them to an embedded window: the shell keeps the
	/// focus of X11 and sends each key to the game's window of X11 (XSendEvent), which Wine takes as its own keyboard, the
	/// page none of them. Under KWin the focus of X11 cannot go to the game's window inside the shell's (Wine does not take
	/// it for a window it does not manage, and XSetInputFocus to it from the shell was undone at once): the keys went to the
	/// page, no chat line and no hotkeys in a match (in a KWin of two outputs). gamescope gives the
	/// focus to any window that asks, so the suite's runs there never saw it.
	static gboolean keyToGame(GtkWidget*, GdkEventKey* key, gpointer data)
	{
		auto* self = static_cast<GtkNativeWindow*>(data);
		GdkWindow* top = gtk_widget_get_window(GTK_WIDGET(self->m_window));
		if (!self->m_gameShown || self->m_engineWindow == 0 || top == nullptr || !GDK_IS_X11_WINDOW(top))
			return FALSE;
		Display* display = GDK_WINDOW_XDISPLAY(top);
		GdkDisplay* gdkDisplay = gdk_window_get_display(top);
		XKeyEvent event = {};
		event.type = key->type == GDK_KEY_PRESS ? KeyPress : KeyRelease;
		event.display = display;
		event.window = static_cast<::Window>(self->m_engineWindow);
		event.root = GDK_ROOT_WINDOW();
		event.subwindow = None;
		event.time = key->time;
		event.state = key->state & 0x1fff; // the modifiers and buttons of X11, as GdkModifierType has them in its low bits
		event.keycode = key->hardware_keycode;
		event.same_screen = True;
		gdk_x11_display_error_trap_push(gdkDisplay);
		XSendEvent(display, event.window, False, key->type == GDK_KEY_PRESS ? KeyPressMask : KeyReleaseMask,
			reinterpret_cast<XEvent*>(&event));
		XFlush(display);
		gdk_x11_display_error_trap_pop_ignored(gdkDisplay);
		if (!self->m_keysSaid)
		{
			self->m_keysSaid = true;
			shell::logLine("the keys go to the game's window of X11 (0x%x) while its match shows", self->m_engineWindow);
		}
		return TRUE;
	}
#endif

	static gboolean windowMoved(GtkWidget*, GdkEvent*, gpointer data)
	{
#ifdef GDK_WINDOWING_X11
		static_cast<GtkNativeWindow*>(data)->updateHolder(false);
#endif
		return FALSE;
	}

	static void pageSized(GtkWidget*, GdkRectangle*, gpointer data)
	{
#ifdef GDK_WINDOWING_X11
		static_cast<GtkNativeWindow*>(data)->updateHolder(false);
#endif
	}

	/// From any thread (the preparation of the engine asks): the size the main thread found last, as GTK is for that
	/// thread only.
	void screenSize(int& width, int& height) override
	{
		std::lock_guard<std::mutex> lock(m_lock);
		width = m_screenWidth;
		height = m_screenHeight;
	}

private:
	/// The size of the screen in pixels, the resolution of the engine; in the main thread.
	void keepScreenSize()
	{
		GdkDisplay* display = gdk_display_get_default();
		GdkWindow* window = gtk_widget_get_window(GTK_WIDGET(m_window));
		GdkMonitor* monitor = window != nullptr ? gdk_display_get_monitor_at_window(display, window) : gdk_display_get_primary_monitor(display);
		if (monitor == nullptr)
			monitor = gdk_display_get_monitor(display, 0);
		GdkRectangle geometry = { 0, 0, 1920, 1080 };
		int scale = 1;
		if (monitor != nullptr)
		{
			gdk_monitor_get_geometry(monitor, &geometry);
			scale = gdk_monitor_get_scale_factor(monitor);
		}
		std::lock_guard<std::mutex> lock(m_lock);
		m_screenWidth = geometry.width * scale;
		m_screenHeight = geometry.height * scale;
	}

	GtkWindow* m_window = nullptr;
	std::atomic<bool> m_x11{ false }; ///< The window is of X11: the engine's window may live in it
	shell::EngineHost* m_host = nullptr;
	unsigned long m_holder = 0;       ///< The window of X11 that holds the engine's, in the shell's
	uint32_t m_engineWindow = 0;      ///< The engine's window of X11, while it lives in the shell's
	bool m_gameShown = false;         ///< Its match shows: the game is over the page
	bool m_keysSaid = false;          ///< That the keys go to the game's window is in the log
	int m_placed[4] = { 0, 0, 0, 0 }; ///< The place on the screen the engine had last
	bool m_matchMode = false;         ///< An engine of before plays a match: the whole screen
	bool m_userFullscreen = false;    ///< The player chose the whole screen
	int m_screenWidth = 1920;
	int m_screenHeight = 1080;
	WebKitWebView* m_web = nullptr;
	std::vector<std::string> m_origins;
	std::mutex m_lock;
	std::string m_zeroHour;
	std::string m_generals;

	/// Pages of other origins than the lobby's open in the system's browser, and new windows too.
	static gboolean decide(WebKitWebView*, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, gpointer data)
	{
		if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
			return FALSE;
		auto* self = static_cast<GtkNativeWindow*>(data);
		auto* navigation = WEBKIT_NAVIGATION_POLICY_DECISION(decision);
		WebKitNavigationAction* action = webkit_navigation_policy_decision_get_navigation_action(navigation);
		const gchar* address = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
		const std::string uri = address != nullptr ? address : "";
		// A frame of the page is the page's own matter; the top document must be of the lobby.
		G_GNUC_BEGIN_IGNORE_DEPRECATIONS
		const bool frame = type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && webkit_navigation_policy_decision_get_frame_name(navigation) != nullptr;
		G_GNUC_END_IGNORE_DEPRECATIONS
		const std::string origin = originOfAddress(uri);
		const bool lobby = origin.empty() || uri.rfind("about:", 0) == 0
			|| std::find(self->m_origins.begin(), self->m_origins.end(), origin) != self->m_origins.end();
		if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION && (lobby || frame))
			return FALSE;
		if (uri.rfind("https://", 0) == 0 || uri.rfind("http://", 0) == 0)
			g_app_info_launch_default_for_uri(uri.c_str(), nullptr, nullptr);
		webkit_policy_decision_ignore(decision);
		return TRUE;
	}

	static gboolean noMenu(WebKitWebView*, WebKitContextMenu*, GdkEvent*, WebKitHitTestResult*, gpointer)
	{
		return TRUE;
	}

	/// commanders-game://zh/<file> or ://generals/<file>: a file of the game folder, for any origin (fetch of the page).
	static void serveGameFile(WebKitURISchemeRequest* request, gpointer data)
	{
		auto* self = static_cast<GtkNativeWindow*>(data);
		const std::string uri = webkit_uri_scheme_request_get_uri(request);
		const size_t start = uri.find("://");
		const size_t slash = start == std::string::npos ? std::string::npos : uri.find('/', start + 3);
		std::string folder;
		std::string relative;
		if (slash != std::string::npos)
		{
			const std::string which = uri.substr(start + 3, slash - start - 3);
			gchar* decoded = g_uri_unescape_string(uri.substr(slash + 1, uri.find('?', slash) - slash - 1).c_str(), nullptr);
			relative = decoded != nullptr ? decoded : "";
			g_free(decoded);
			std::lock_guard<std::mutex> lock(self->m_lock);
			folder = which == "generals" ? self->m_generals : which == "zh" ? self->m_zeroHour : std::string();
		}
		if (folder.empty() || relative.empty() || relative.find("..") != std::string::npos)
		{
			GError* error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "no such file of the game");
			webkit_uri_scheme_request_finish_error(request, error);
			g_error_free(error);
			return;
		}
		GFile* file = g_file_new_for_path((folder + "/" + relative).c_str());
		GError* error = nullptr;
		GFileInputStream* in = g_file_read(file, nullptr, &error);
		if (in == nullptr)
		{
			webkit_uri_scheme_request_finish_error(request, error);
			g_error_free(error);
			g_object_unref(file);
			return;
		}
		GFileInfo* info = g_file_query_info(file, G_FILE_ATTRIBUTE_STANDARD_SIZE, G_FILE_QUERY_INFO_NONE, nullptr, nullptr);
		const gint64 size = info != nullptr ? g_file_info_get_size(info) : -1;
		if (info != nullptr)
			g_object_unref(info);
		WebKitURISchemeResponse* response = webkit_uri_scheme_response_new(G_INPUT_STREAM(in), size);
		webkit_uri_scheme_response_set_content_type(response, "application/octet-stream");
		SoupMessageHeaders* headers = soup_message_headers_new(SOUP_MESSAGE_HEADERS_RESPONSE);
		soup_message_headers_append(headers, "Access-Control-Allow-Origin", "*");
		webkit_uri_scheme_response_set_http_headers(response, headers);
		webkit_uri_scheme_request_finish_with_response(request, response);
		g_object_unref(response);
		g_object_unref(in);
		g_object_unref(file);
	}

	static void snapshotDone(GObject* source, GAsyncResult* result, gpointer data)
	{
		std::unique_ptr<std::string> path(static_cast<std::string*>(data));
		GError* error = nullptr;
		cairo_surface_t* surface = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(source), result, &error);
		bool saved = false;
		if (surface != nullptr)
		{
			saved = cairo_surface_write_to_png(surface, path->c_str()) == CAIRO_STATUS_SUCCESS;
			cairo_surface_destroy(surface);
		}
		g_clear_error(&error);
		shell::logLine("a picture of the page: %s, %s", path->c_str(), saved ? "saved" : "failed");
	}
};

} // namespace

std::unique_ptr<NativeWindow> makeNativeWindow(webview::webview& view)
{
	return std::unique_ptr<NativeWindow>(new GtkNativeWindow(view));
}

void showFatal(const std::string& text)
{
	std::fprintf(stderr, "%s\nCommanders Online needs WebKitGTK 4.1.\n", text.c_str());
}

namespace
{
/// The variables the bundle sets for its own libraries. Their values of before are kept in COMMANDERS_HOST_<name>, and
/// the engine gets those back (ChildProcess of PlatformLinux.cpp).
const char* const BUNDLE_VARIABLES[] = { "GIO_MODULE_DIR", "GSETTINGS_SCHEMA_DIR", "GSETTINGS_BACKEND", "GDK_PIXBUF_MODULE_FILE",
	"GST_PLUGIN_SYSTEM_PATH_1_0", "GST_PLUGIN_PATH_1_0", "GST_REGISTRY_1_0", "GST_REGISTRY_FORK", "GTK_USE_PORTAL", "GTK_MODULES",
	"GTK3_MODULES", "GTK_PATH", "WEBKIT_DISABLE_DMABUF_RENDERER" };

/// The bundle for players (native/kit/bundle-shell-linux.sh): this program in usr/bin, with the WebKitGTK, GTK and GLib it
/// was built with in usr/lib. Before GLib reads them: its modules, settings and image loaders of the bundle, no GStreamer
/// plugins and no GTK modules of the system's, and usr/ as the working folder, from which WebKitGTK starts its processes
/// (././/lib/x86_64-linux-gnu/webkit2gtk-4.1). The arguments that name files of the folder of before become absolute.
void enterBundle(std::vector<std::wstring>& args)
{
	std::error_code error;
	const fs::path usr = fs::read_symlink("/proc/self/exe", error).parent_path().parent_path();
	if (error || !fs::exists(usr / "lib" / "gio" / "modules" / "libgiognutls.so", error)
		|| !fs::exists(usr / "lib" / "x86_64-linux-gnu" / "webkit2gtk-4.1" / "WebKitWebProcess", error))
		return;
	std::string names;
	for (const char* name : BUNDLE_VARIABLES)
	{
		if (const char* before = std::getenv(name))
			setenv((std::string("COMMANDERS_HOST_") + name).c_str(), before, 1);
		names += names.empty() ? name : std::string(" ") + name;
	}
	setenv("COMMANDERS_BUNDLE_ENV", names.c_str(), 1);
	const std::string lib = (usr / "lib").string();
	setenv("GIO_MODULE_DIR", (lib + "/gio/modules").c_str(), 1);
	setenv("GSETTINGS_SCHEMA_DIR", (usr / "share" / "glib-2.0" / "schemas").c_str(), 1);
	setenv("GSETTINGS_BACKEND", "memory", 1);
	setenv("GDK_PIXBUF_MODULE_FILE", (lib + "/gdk-pixbuf-loaders.cache").c_str(), 1);
	setenv("GST_PLUGIN_SYSTEM_PATH_1_0", (lib + "/gstreamer-1.0").c_str(), 1);
	setenv("GST_PLUGIN_PATH_1_0", (lib + "/gstreamer-1.0").c_str(), 1);
	const char* cache = std::getenv("XDG_CACHE_HOME");
	const char* home = std::getenv("HOME");
	const std::string caches = cache != nullptr && *cache != 0 ? cache : std::string(home != nullptr ? home : "/tmp") + "/.cache";
	setenv("GST_REGISTRY_1_0", (caches + "/CommandersOnline/gstreamer-registry.bin").c_str(), 1);
	setenv("GST_REGISTRY_FORK", "no", 1);
	// The folder dialog of the desktop (its portal) when there is one.
	setenv("GTK_USE_PORTAL", "1", 1);
	unsetenv("GTK_MODULES");
	unsetenv("GTK3_MODULES");
	unsetenv("GTK_PATH");
	// The DMA-BUF renderer of WebKitGTK shows nothing with some NVIDIA drivers.
	if (fs::exists("/proc/driver/nvidia/version", error))
		setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 1);
	for (std::wstring& arg : args)
	{
		const fs::path path(shell::narrow(arg));
		if (!arg.empty() && arg[0] != L'-' && path.is_relative() && fs::exists(path, error))
			arg = shell::widen(fs::absolute(path, error).string());
	}
	if (chdir(usr.c_str()) != 0)
		std::fprintf(stderr, "the folder of the bundle %s cannot be entered\n", usr.c_str());
}

/// WebKit keeps the site's data (the sign-in of the lobby: localStorage, IndexedDB) in $XDG_DATA_HOME/<the program's
/// name>, which GLib took from argv[0]: the link CommandersOnline of the bundle made it the shell's own folder, and
/// another way to start it another place, without the sign-in. A name of its own keeps it apart from the shell's data,
/// as WebView2's is on Windows. What WebKit kept in the shell's folder (the bundles up to v141) moves there once.
void nameProgram()
{
	g_set_prgname("commanders-online");
	std::error_code error;
	const fs::path web = fs::path(g_get_user_data_dir()) / "commanders-online";
	const fs::path own = shell::narrow(shell::dataFolder());
	if (fs::exists(web, error))
		return;
	for (const char* name : { "localstorage", "storage", "databases", "indexeddb", "mediakeys", "deviceidhashsalts", "itp",
			 "serviceworkers", "hsts-storage.sqlite", "cookies.sqlite" })
	{
		if (!fs::exists(own / name, error))
			continue;
		fs::create_directories(web, error);
		fs::rename(own / name, web / name, error);
		shell::logLine("WebKit's %s moved from the shell's folder to %s: %s", name, web.c_str(), error ? error.message().c_str() : "done");
	}
}
}

int main(int argc, char** argv)
{
	std::vector<std::wstring> args;
	for (int i = 1; i < argc; ++i)
		args.push_back(shell::widen(argv[i]));
	enterBundle(args);
	nameProgram();
	// A window of X11 under XWayland where the desktop is of Wayland (place: the front between it and the game), of Wayland
	// where it has no XWayland.
	gdk_set_allowed_backends("x11,wayland");
	return runShell(args);
}
