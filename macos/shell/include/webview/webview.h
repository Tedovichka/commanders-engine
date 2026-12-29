// The macOS app: what the shell of native/shell (Shell.cpp, SelfUpdate.cpp) uses of webview/webview, over a WKWebView in
// a window of AppKit (WebViewMac.mm), as android/shell has it over the WebView of its Activity. Upstream webview has a
// Cocoa backend too; this one is the app's own so that the app decides what a WKWebView is made with before it exists:
// the scripts before the page's, the address of the game's files for the page, a window that a check never shows.
// The calls of the page are those of upstream: window.<name>(...args) returns a promise, the bound function gets the
// JSON of the arguments, and resolve ends the promise with a JSON value.
#pragma once

#include <functional>
#include <string>
#include <vector>

#define WEBVIEW_HINT_NONE 0

namespace webview
{
class webview
{
public:
	using Binding = std::function<void(const std::string& id, const std::string& request, void* arg)>;

	webview(bool debug, void* window);
	~webview();

	/// The size of the window's page in points, before the window shows.
	void set_size(int width, int height, int hints);
	void set_title(const std::string& title);
	void navigate(const std::string& url);
	void set_html(const std::string& html);
	/// A script before the page's own, in the top document of every page from now on.
	void init(const std::string& js);
	void eval(const std::string& js);
	/// The function the page calls as window.<name>(...args), with the JSON of the arguments; its promise ends with resolve.
	void bind(const std::string& name, Binding fn, void* arg);
	void resolve(const std::string& id, int status, const std::string& result);
	/// The work in the main thread, the app's.
	void dispatch(std::function<void()> work);
	/// Ends run.
	void terminate();
	/// The events of the app, until terminate or the window closes.
	void run();

	// For WindowMac.mm.
	/// The NSWindow and the WKWebView, as pointers of Objective-C.
	void* window() const;
	void* browser() const;
	/// The folders that the page reads the game's files from (gameFilesBase): empty for none.
	void setGameFolders(const std::string& zeroHour, const std::string& generals);
	/// The address under which the page fetches a file of the folder "zh" or "generals", ending with /.
	static std::string gameFilesBase(const char* which);
	/// The origins whose pages stay in the window: a link to another one opens in the system's browser.
	void setOrigins(const std::vector<std::string>& origins);

	struct Impl; ///< Of AppKit and WebKit, whose callbacks reach it

private:
	Impl* m_impl;
};

/// Before the webview is made (main of the shell): the window is made and never shown, and the app has no icon in the
/// Dock, for an automated check, which must show nothing on the screen of the person at the Mac.
void setHidden(bool hidden);
bool isHidden();
} // namespace webview
