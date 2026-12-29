// The macOS app's shell: webview::webview (include/webview/webview.h) over a WKWebView in a window of AppKit. The app,
// its menu and its window; the scripts before the page's; the calls of the page (window.<name>(...) as upstream
// webview makes them, over a script message handler that answers the top document only); the game's files for the
// page under an address of its own; links to other sites in the system's browser.
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

#include "webview/webview.h"

#include "GameZip.h"
#include "json.hpp"

#include <objc/message.h>

#include <map>
#include <mutex>

using nlohmann::json;

namespace
{
bool theHidden = false;
/// The scheme of the game's files for the page (the previews of the maps), read only: commanders-game://zh/... and
/// ://generals/..., as the Linux shell has it.
NSString* const GAME_SCHEME = @"commanders-game";

/// An address for the system's browser: a link to another site, a file to download. A check with nothing on the screen
/// opens none.
void openOutside(NSURL* url)
{
	if (!theHidden && url != nil)
		[[NSWorkspace sharedWorkspace] openURL:url];
}

std::string originOf(NSURL* url)
{
	if (url == nil || url.scheme == nil || url.host == nil)
		return std::string();
	std::string origin = std::string(url.scheme.UTF8String) + "://" + url.host.UTF8String;
	if (url.port != nil)
		origin += ":" + std::to_string(url.port.intValue);
	return origin;
}
} // namespace

@interface CommandersShellController : NSObject <NSApplicationDelegate, NSWindowDelegate, WKScriptMessageHandler, WKNavigationDelegate,
	WKUIDelegate, WKURLSchemeHandler>
@property(nonatomic) webview::webview::Impl* impl;
@end

struct webview::webview::Impl
{
	NSWindow* window = nil;
	WKWebView* web = nil;
	CommandersShellController* controller = nil;
	std::map<std::string, std::pair<Binding, void*>> bindings;
	std::mutex lock; ///< For what the threads of WebKit read: the folders of the game
	std::string zeroHour;
	std::string generals;
	std::vector<std::string> origins;
	bool debug = false;
};

@implementation CommandersShellController

// ---- The calls of the page ----
- (void)userContentController:(WKUserContentController*)controller didReceiveScriptMessage:(WKScriptMessage*)message
{
	// The top document only: the frames of other sites that a page may hold get no answer.
	if (!message.frameInfo.isMainFrame || ![message.body isKindOfClass:[NSString class]])
		return;
	const json parsed = json::parse(std::string([(NSString*)message.body UTF8String]), nullptr, false);
	if (!parsed.is_object() || !parsed["id"].is_string() || !parsed["method"].is_string())
		return;
	const auto found = self.impl->bindings.find(parsed["method"].get<std::string>());
	if (found == self.impl->bindings.end())
		return;
	found->second.first(parsed["id"].get<std::string>(), parsed.value("params", json::array()).dump(), found->second.second);
}

// ---- Where the window goes ----
- (void)webView:(WKWebView*)webView decidePolicyForNavigationAction:(WKNavigationAction*)action
	decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler
{
	NSURL* url = action.request.URL;
	const bool web = url != nil && ([url.scheme isEqualToString:@"http"] || [url.scheme isEqualToString:@"https"]);
	const bool top = action.targetFrame == nil || action.targetFrame.isMainFrame;
	// A link that downloads a file (the lobby's line about a new version of the app): the window keeps no files, the
	// system's browser downloads it.
	if (web && action.shouldPerformDownload)
	{
		openOutside(url);
		decisionHandler(WKNavigationActionPolicyCancel);
		return;
	}
	if (web && top)
	{
		const std::string origin = originOf(url);
		const std::vector<std::string>& origins = self.impl->origins;
		// A link to another site, or one that wants a window of its own: the system's browser has it.
		if (action.targetFrame == nil || (!origins.empty() && std::find(origins.begin(), origins.end(), origin) == origins.end()))
		{
			openOutside(url);
			decisionHandler(WKNavigationActionPolicyCancel);
			return;
		}
	}
	decisionHandler(WKNavigationActionPolicyAllow);
}

// What the window cannot show (a file of the site's downloads reached without the mark of a download): the system's
// browser has it.
- (void)webView:(WKWebView*)webView decidePolicyForNavigationResponse:(WKNavigationResponse*)response
	decisionHandler:(void (^)(WKNavigationResponsePolicy))decisionHandler
{
	NSURL* url = response.response.URL;
	const bool web = url != nil && ([url.scheme isEqualToString:@"http"] || [url.scheme isEqualToString:@"https"]);
	if (web && response.isForMainFrame && !response.canShowMIMEType)
	{
		openOutside(url);
		decisionHandler(WKNavigationResponsePolicyCancel);
		return;
	}
	decisionHandler(WKNavigationResponsePolicyAllow);
}

- (WKWebView*)webView:(WKWebView*)webView createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
	forNavigationAction:(WKNavigationAction*)action windowFeatures:(WKWindowFeatures*)features
{
	if (action.request.URL != nil)
		openOutside(action.request.URL);
	return nil;
}

// The process of the page ended (the system took its memory): the page loads again.
- (void)webViewWebContentProcessDidTerminate:(WKWebView*)webView
{
	[webView reload];
}

// ---- What a page asks of the window ----
- (void)webView:(WKWebView*)webView runJavaScriptAlertPanelWithMessage:(NSString*)message initiatedByFrame:(WKFrameInfo*)frame
	completionHandler:(void (^)(void))completionHandler
{
	if (!theHidden)
	{
		NSAlert* alert = [[NSAlert alloc] init];
		alert.messageText = message;
		[alert runModal];
	}
	completionHandler();
}

- (void)webView:(WKWebView*)webView runJavaScriptConfirmPanelWithMessage:(NSString*)message initiatedByFrame:(WKFrameInfo*)frame
	completionHandler:(void (^)(BOOL))completionHandler
{
	if (theHidden)
	{
		completionHandler(YES);
		return;
	}
	NSAlert* alert = [[NSAlert alloc] init];
	alert.messageText = message;
	[alert addButtonWithTitle:@"OK"];
	[alert addButtonWithTitle:@"Cancel"];
	completionHandler([alert runModal] == NSAlertFirstButtonReturn);
}

// A file field of the page (a custom map, a replay).
- (void)webView:(WKWebView*)webView runOpenPanelWithParameters:(WKOpenPanelParameters*)parameters initiatedByFrame:(WKFrameInfo*)frame
	completionHandler:(void (^)(NSArray<NSURL*>*))completionHandler
{
	if (theHidden)
	{
		completionHandler(nil);
		return;
	}
	NSOpenPanel* panel = [NSOpenPanel openPanel];
	panel.allowsMultipleSelection = parameters.allowsMultipleSelection;
	panel.canChooseDirectories = parameters.allowsDirectories;
	completionHandler([panel runModal] == NSModalResponseOK ? panel.URLs : nil);
}

// ---- The game's files for the page ----
- (void)webView:(WKWebView*)webView startURLSchemeTask:(id<WKURLSchemeTask>)task
{
	NSURL* url = task.request.URL;
	std::string folder;
	{
		std::lock_guard<std::mutex> lock(self.impl->lock);
		if ([url.host isEqualToString:@"zh"])
			folder = self.impl->zeroHour;
		else if ([url.host isEqualToString:@"generals"])
			folder = self.impl->generals;
	}
	NSString* path = url.path;
	NSFileHandle* file = nil;
	// A file of the game from the player's zip, read in place (GameZipMac.h): a slice of the zip.
	game_zip::Entry zipped;
	bool inZip = false;
	unsigned long long size = 0;
	if (!folder.empty() && path.length > 1 && [path rangeOfString:@".."].location == NSNotFound)
	{
		NSString* full = [[NSString stringWithUTF8String:folder.c_str()] stringByAppendingPathComponent:[path substringFromIndex:1]];
		inZip = game_zip::active() && game_zip::find(full.UTF8String, zipped);
		if (inZip)
			size = zipped.size;
		else
		{
			NSDictionary* attributes = [[NSFileManager defaultManager] attributesOfItemAtPath:full error:nil];
			if ([attributes[NSFileType] isEqualToString:NSFileTypeRegular])
			{
				size = [attributes[NSFileSize] unsignedLongLongValue];
				file = [NSFileHandle fileHandleForReadingAtPath:full];
			}
		}
	}
	NSMutableDictionary* headers = [@{ @"Access-Control-Allow-Origin" : @"*", @"Cross-Origin-Resource-Policy" : @"cross-origin",
		@"Content-Type" : @"application/octet-stream", @"Accept-Ranges" : @"bytes" } mutableCopy];
	if (file == nil && !inZip)
	{
		[task didReceiveResponse:[[NSHTTPURLResponse alloc] initWithURL:url statusCode:404 HTTPVersion:@"HTTP/1.1" headerFields:headers]];
		[task didFinish];
		return;
	}
	// A part of the file, as the page reads the previews of the maps out of an archive: Range: bytes=first-last.
	unsigned long long first = 0, last = size > 0 ? size - 1 : 0;
	int status = 200;
	NSString* range = [task.request valueForHTTPHeaderField:@"Range"];
	if (range != nil && [range hasPrefix:@"bytes="] && size > 0)
	{
		NSArray<NSString*>* ends = [[range substringFromIndex:6] componentsSeparatedByString:@"-"];
		if (ends.count == 2 && ends[0].length > 0)
		{
			first = strtoull(ends[0].UTF8String, nullptr, 10);
			if (ends[1].length > 0)
				last = std::min<unsigned long long>(strtoull(ends[1].UTF8String, nullptr, 10), size - 1);
			if (first <= last)
			{
				status = 206;
				headers[@"Content-Range"] = [NSString stringWithFormat:@"bytes %llu-%llu/%llu", first, last, size];
			}
			else
				first = 0, last = size - 1;
		}
	}
	const unsigned long long length = size > 0 ? last - first + 1 : 0;
	headers[@"Content-Length"] = [NSString stringWithFormat:@"%llu", length];
	[task didReceiveResponse:[[NSHTTPURLResponse alloc] initWithURL:url statusCode:status HTTPVersion:@"HTTP/1.1" headerFields:headers]];
	@try
	{
		if (!inZip)
			[file seekToFileOffset:first];
		unsigned long long left = length;
		while (left > 0)
		{
			const NSUInteger want = (NSUInteger)std::min<unsigned long long>(left, 4u << 20);
			NSData* piece = nil;
			if (inZip)
			{
				NSMutableData* slice = [NSMutableData dataWithLength:want];
				const int64_t got = game_zip::read(zipped, first + (length - left), slice.mutableBytes, want);
				if (got > 0)
				{
					slice.length = (NSUInteger)got;
					piece = slice;
				}
			}
			else
				piece = [file readDataOfLength:want];
			if (piece.length == 0)
				break;
			[task didReceiveData:piece];
			left -= piece.length;
		}
		[task didFinish];
	}
	@catch (NSException*)
	{
		// The page went on to another one meanwhile: its task is stopped.
	}
	[file closeFile];
}

- (void)webView:(WKWebView*)webView stopURLSchemeTask:(id<WKURLSchemeTask>)task
{
}

// ---- The end: the window closed, or the app was asked to quit. run returns, and the shell ends its engine. ----
- (void)stop
{
	[NSApp stop:nil];
	// stop: takes effect after the next event.
	[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
		windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:YES];
}

- (BOOL)windowShouldClose:(NSWindow*)sender
{
	[self stop];
	return NO;
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender
{
	[self stop];
	return NSTerminateCancel;
}

@end

namespace webview
{

void setHidden(bool hidden)
{
	theHidden = hidden;
}

bool isHidden()
{
	return theHidden;
}

namespace
{
void makeMenu()
{
	NSMenu* bar = [[NSMenu alloc] init];
	NSMenuItem* appItem = [[NSMenuItem alloc] init];
	[bar addItem:appItem];
	NSMenu* appMenu = [[NSMenu alloc] init];
	[appMenu addItemWithTitle:@"Hide Commanders Online" action:@selector(hide:) keyEquivalent:@"h"];
	[appMenu addItem:[NSMenuItem separatorItem]];
	[appMenu addItemWithTitle:@"Quit Commanders Online" action:@selector(terminate:) keyEquivalent:@"q"];
	appItem.submenu = appMenu;
	// The keys of a text field (the sign-in, the chat) are those of this menu.
	NSMenuItem* editItem = [[NSMenuItem alloc] init];
	[bar addItem:editItem];
	NSMenu* edit = [[NSMenu alloc] initWithTitle:@"Edit"];
	[edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
	[edit addItemWithTitle:@"Redo" action:@selector(redo:) keyEquivalent:@"Z"];
	[edit addItem:[NSMenuItem separatorItem]];
	[edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
	[edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
	[edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
	[edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
	editItem.submenu = edit;
	NSMenuItem* windowItem = [[NSMenuItem alloc] init];
	[bar addItem:windowItem];
	NSMenu* windowMenu = [[NSMenu alloc] initWithTitle:@"Window"];
	[windowMenu addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
	[windowMenu addItemWithTitle:@"Zoom" action:@selector(performZoom:) keyEquivalent:@""];
	windowItem.submenu = windowMenu;
	NSApp.mainMenu = bar;
	NSApp.windowsMenu = windowMenu;
}

/// What a page calls the shell with, as upstream webview has it: window.__webview__ with call, onReply and onBind, its
/// messages to the handler of the app.
NSString* const GLUE = @"(function() {\n"
	"  'use strict';\n"
	"  if (window.__webview__) return;\n"
	"  var promises = {};\n"
	"  var seq = 0;\n"
	"  window.__webview__ = {\n"
	"    call: function(method) {\n"
	"      var id = String(++seq) + '-' + Math.random().toString(36).slice(2);\n"
	"      var params = Array.prototype.slice.call(arguments, 1);\n"
	"      var promise = new Promise(function(resolve, reject) { promises[id] = { resolve: resolve, reject: reject }; });\n"
	"      window.webkit.messageHandlers.commanders.postMessage(JSON.stringify({ id: id, method: method, params: params }));\n"
	"      return promise;\n"
	"    },\n"
	"    onReply: function(id, status, result) {\n"
	"      var promise = promises[id];\n"
	"      if (!promise) return;\n"
	"      delete promises[id];\n"
	"      if (result !== undefined) {\n"
	"        try { result = JSON.parse(result); } catch (e) { promise.reject(new Error('Failed to parse binding result as JSON')); return; }\n"
	"      }\n"
	"      if (status === 0) promise.resolve(result); else promise.reject(result);\n"
	"    },\n"
	"    onBind: function(name) {\n"
	"      window[name] = function() { return window.__webview__.call.apply(null, [name].concat(Array.prototype.slice.call(arguments))); };\n"
	"    }\n"
	"  };\n"
	"})()";

void addScript(WKWebView* web, NSString* source)
{
	[web.configuration.userContentController addUserScript:[[WKUserScript alloc] initWithSource:source
		injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
}
} // namespace

webview::webview(bool debug, void*) : m_impl(new Impl)
{
	m_impl->debug = debug;
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:theHidden ? NSApplicationActivationPolicyProhibited : NSApplicationActivationPolicyRegular];
	makeMenu();
	CommandersShellController* controller = [[CommandersShellController alloc] init];
	controller.impl = m_impl;
	m_impl->controller = controller;
	NSApp.delegate = controller;

	WKWebViewConfiguration* configuration = [[WKWebViewConfiguration alloc] init];
	[configuration.userContentController addScriptMessageHandler:controller name:@"commanders"];
	[configuration setURLSchemeHandler:controller forURLScheme:GAME_SCHEME];
	// The game's files come from this Mac: for a page over https their scheme is no less safe than https, and WebKit
	// refuses the page a fetch from any other. WebKit's way to say so is not among its public headers; without it the
	// page gets no file of the game (no previews of the maps), and nothing else changes.
	const SEL secure = NSSelectorFromString(@"_registerURLSchemeAsSecure:");
	if ([configuration.processPool respondsToSelector:secure])
		((void (*)(id, SEL, id))objc_msgSend)(configuration.processPool, secure, GAME_SCHEME);
	if (debug)
		[configuration.preferences setValue:@YES forKey:@"developerExtrasEnabled"];
	// A check keeps nothing of its pages (its sign-in, its settings): what the player's app keeps stays the player's.
	if (theHidden)
	{
		configuration.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
		// WebKit puts a page to sleep whose window does not show, its timers first: the page of a check plays all the same.
		configuration.preferences.inactiveSchedulingPolicy = WKInactiveSchedulingPolicyNone;
		for (NSString* what in @[ @"_setHiddenPageDOMTimerThrottlingEnabled:", @"_setPageVisibilityBasedProcessSuppressionEnabled:" ])
			if ([configuration.preferences respondsToSelector:NSSelectorFromString(what)])
				((void (*)(id, SEL, BOOL))objc_msgSend)(configuration.preferences, NSSelectorFromString(what), NO);
	}
	const NSRect frame = NSMakeRect(0, 0, 1280, 800);
	WKWebView* web = [[WKWebView alloc] initWithFrame:frame configuration:configuration];
	web.navigationDelegate = controller;
	web.UIDelegate = controller;
	if (debug)
		web.inspectable = YES;
	m_impl->web = web;
	addScript(web, GLUE);

	NSWindow* window = [[NSWindow alloc] initWithContentRect:frame
		styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		backing:NSBackingStoreBuffered defer:NO];
	window.releasedWhenClosed = NO;
	window.delegate = controller;
	window.contentView = web;
	window.collectionBehavior = NSWindowCollectionBehaviorFullScreenPrimary;
	window.minSize = NSMakeSize(800, 600);
	[window center];
	m_impl->window = window;
}

webview::~webview()
{
	[m_impl->web.configuration.userContentController removeAllScriptMessageHandlers];
	[m_impl->window orderOut:nil];
	m_impl->controller.impl = nullptr;
	delete m_impl;
}

void webview::set_size(int width, int height, int)
{
	[m_impl->window setContentSize:NSMakeSize(width, height)];
	[m_impl->window center];
}

void webview::set_title(const std::string& title)
{
	m_impl->window.title = [NSString stringWithUTF8String:title.c_str()];
}

void webview::navigate(const std::string& url)
{
	NSURL* address = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
	if (address != nil)
		[m_impl->web loadRequest:[NSURLRequest requestWithURL:address]];
}

void webview::set_html(const std::string& html)
{
	[m_impl->web loadHTMLString:[NSString stringWithUTF8String:html.c_str()] baseURL:nil];
}

void webview::init(const std::string& js)
{
	addScript(m_impl->web, [NSString stringWithUTF8String:js.c_str()]);
}

void webview::eval(const std::string& js)
{
	[m_impl->web evaluateJavaScript:[NSString stringWithUTF8String:js.c_str()] completionHandler:nil];
}

void webview::bind(const std::string& name, Binding fn, void* arg)
{
	m_impl->bindings[name] = { std::move(fn), arg };
	addScript(m_impl->web, [NSString stringWithFormat:@"window.__webview__.onBind(%s)", json(name).dump().c_str()]);
}

void webview::resolve(const std::string& id, int status, const std::string& result)
{
	// The result is JSON, handed to the page as the text of it, which the page parses.
	const std::string js = "window.__webview__ && window.__webview__.onReply(" + json(id).dump() + ", " + std::to_string(status) + ", "
		+ (result.empty() ? std::string("undefined") : json(result).dump()) + ")";
	dispatch([this, js] { eval(js); });
}

void webview::dispatch(std::function<void()> work)
{
	dispatch_async(dispatch_get_main_queue(), ^{
		work();
	});
}

void webview::terminate()
{
	CommandersShellController* controller = m_impl->controller;
	dispatch_async(dispatch_get_main_queue(), ^{
		[controller stop];
	});
}

void webview::run()
{
	if (!theHidden)
	{
		[m_impl->window makeKeyAndOrderFront:nil];
		[m_impl->window makeFirstResponder:m_impl->web];
		[NSApp activate];
	}
	[NSApp run];
}

void* webview::window() const
{
	return (__bridge void*)m_impl->window;
}

void* webview::browser() const
{
	return (__bridge void*)m_impl->web;
}

void webview::setGameFolders(const std::string& zeroHour, const std::string& generals)
{
	std::lock_guard<std::mutex> lock(m_impl->lock);
	m_impl->zeroHour = zeroHour;
	m_impl->generals = generals;
}

std::string webview::gameFilesBase(const char* which)
{
	return std::string(GAME_SCHEME.UTF8String) + "://" + which + "/";
}

void webview::setOrigins(const std::vector<std::string>& origins)
{
	m_impl->origins = origins;
}

} // namespace webview
