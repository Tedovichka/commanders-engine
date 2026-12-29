// The Android app: what the shell of native/shell (Shell.cpp, SelfUpdate.cpp) uses of webview/webview, over the WebView of
// the app's Activity (ShellBridge.java) instead of WebView2 or WebKitGTK. Calls of the page come over a message port that
// only the main frame of the lobby's origin gets; the bound function answers them with resolve (docs/android/PLAN.md).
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

	void set_size(int, int, int) {}
	void set_title(const std::string&) {}
	/// The page and its scripts, in the WebView's thread.
	void navigate(const std::string& url);
	void set_html(const std::string& html);
	/// The scripts before the page's own: the bridge, which the page asks for (index.html, ShellBridge.bridgeScript()).
	void init(const std::string& js);
	void eval(const std::string& js);
	/// The function the page calls as window.<name>(...args), with the JSON of the arguments; its promise ends with resolve.
	void bind(const std::string& name, Binding fn, void* arg);
	void resolve(const std::string& id, int status, const std::string& result);
	/// The work in the WebView's thread, the main thread of the app.
	void dispatch(std::function<void()> work);
	void terminate();
	/// Android runs the loop of the app: nothing waits here.
	void run() {}

	// For AndroidShell.cpp.
	/// The scripts of init, with the message port's glue before them, as the page's index.html evaluates them.
	std::string bridgeScript() const;
	/// A call of the page, from the WebView's thread.
	void call(const std::string& id, const std::string& name, const std::string& request);
	/// The work dispatch queued, in the WebView's thread.
	void runDispatched();

private:
	struct Impl;
	Impl* m_impl;
};
} // namespace webview
