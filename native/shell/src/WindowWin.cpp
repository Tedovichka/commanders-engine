// The shell on Windows: WebView2 in a window of Win32, what webview/webview does not wrap of it (Shell.h).
#include "Shell.h"

#include "Platform.h"

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <functional>
#include <mutex>

namespace
{

/// The files of the game for the page (the previews of the maps), read only: Zero Hour and Generals.
const wchar_t* const ZH_HOST = L"zh.game.commanders.invalid";
const wchar_t* const GENERALS_HOST = L"generals.game.commanders.invalid";

const GUID IID_NewWindowRequested = { 0xd4c185fe, 0xc81c, 0x4989, { 0x97, 0xaf, 0x2d, 0x3f, 0xa7, 0xab, 0x56, 0x51 } };
const GUID IID_NavigationStarting = { 0x9adbe429, 0xf36d, 0x432b, { 0x9d, 0xdc, 0xf8, 0x88, 0x1f, 0xbd, 0x76, 0xe3 } };
#ifdef SHELL_TEST_HOOKS
const GUID IID_CapturePreviewCompleted = { 0x697e05e9, 0x3d8f, 0x45fa, { 0x96, 0xf4, 0x8f, 0xfe, 0x1e, 0xde, 0xda, 0xf5 } };
#endif
const GUID IID_WebResourceRequested = { 0xab00b74c, 0x15f1, 0x4646, { 0x80, 0xe8, 0xe7, 0x63, 0x41, 0xd2, 0x5d, 0x71 } };
const GUID IID_WebView2_2 = { 0x9e8f0cf8, 0xe670, 0x4b5e, { 0xb2, 0xbc, 0x73, 0xe0, 0x61, 0xe3, 0x18, 0x4c } };

/// An address with each %XX made the byte it stands for.
std::string percentDecoded(const std::string& text)
{
	std::string out;
	for (size_t i = 0; i < text.size(); ++i)
	{
		if (text[i] == '%' && i + 2 < text.size() && isxdigit(static_cast<unsigned char>(text[i + 1])) && isxdigit(static_cast<unsigned char>(text[i + 2])))
		{
			out += static_cast<char>(std::stoi(text.substr(i + 1, 2), nullptr, 16));
			i += 2;
		}
		else
			out += text[i];
	}
	return out;
}

/// A COM handler of WebView2 around a function.
template <typename Interface, typename... Args>
class Handler : public Interface
{
public:
	Handler(const GUID& iid, std::function<HRESULT(Args...)> invoke) : m_iid(iid), m_invoke(std::move(invoke)), m_refs(1) {}
	ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
	ULONG STDMETHODCALLTYPE Release() override
	{
		const ULONG refs = --m_refs;
		if (refs == 0)
			delete this;
		return refs;
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
	{
		if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, m_iid))
		{
			*out = this;
			AddRef();
			return S_OK;
		}
		*out = nullptr;
		return E_NOINTERFACE;
	}
	HRESULT STDMETHODCALLTYPE Invoke(Args... args) override { return m_invoke(args...); }

private:
	GUID m_iid;
	std::function<HRESULT(Args...)> m_invoke;
	std::atomic<ULONG> m_refs;
};


std::string originOfAddress(const std::string& url)
{
	const size_t scheme = url.find("://");
	if (scheme == std::string::npos)
		return std::string();
	return url.substr(0, url.find('/', scheme + 3));
}

class WindowsWindow : public NativeWindow
{
public:
	explicit WindowsWindow(webview::webview& view) : m_view(view)
	{
		m_window = static_cast<HWND>(m_view.window().value());
		m_controller = static_cast<ICoreWebView2Controller*>(m_view.browser_controller().value());
		ICoreWebView2* webview = nullptr;
		if (m_controller != nullptr && SUCCEEDED(m_controller->get_CoreWebView2(&webview)))
			m_webview = webview;
	}

	void setUp(const std::vector<std::string>& origins, bool debug) override
	{
		SetWindowTextW(m_window, L"Commanders Online");
		if (m_webview == nullptr)
			return;
		// Links to other sites open in the browser of the system, not in the window of the lobby.
		EventRegistrationToken token;
		m_webview->add_NewWindowRequested(new Handler<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs*>(
			IID_NewWindowRequested, [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) {
				LPWSTR uri = nullptr;
				if (SUCCEEDED(args->get_Uri(&uri)) && uri != nullptr)
				{
					if (wcsncmp(uri, L"https://", 8) == 0 || wcsncmp(uri, L"http://", 7) == 0)
						ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
					CoTaskMemFree(uri);
				}
				args->put_Handled(TRUE);
				return S_OK;
			}), &token);
		m_webview->add_NavigationStarting(new Handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs*>(
			IID_NavigationStarting, [origins](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
				LPWSTR uri = nullptr;
				if (FAILED(args->get_Uri(&uri)) || uri == nullptr)
					return S_OK;
				const std::string address = shell::narrow(uri);
				const std::string origin = originOfAddress(address);
				if (!origin.empty() && std::find(origins.begin(), origins.end(), origin) == origins.end() && address.rfind("about:", 0) != 0)
				{
					args->put_Cancel(TRUE);
					ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
				}
				CoTaskMemFree(uri);
				return S_OK;
			}), &token);
		ICoreWebView2Settings* settings = nullptr;
		if (SUCCEEDED(m_webview->get_Settings(&settings)) && settings != nullptr)
		{
			settings->put_AreDefaultContextMenusEnabled(debug ? TRUE : FALSE);
			settings->put_IsStatusBarEnabled(FALSE);
			settings->put_IsZoomControlEnabled(FALSE);
			settings->Release();
		}
		// The files of the game (gameFilesBase) come from the folders the shell has when the page asks for them, as on Linux
		// (WindowGtk.cpp). Not a virtual host mapped to the folder: the folder is found once the page has loaded and asked for
		// the engine, and WebView2 applies a mapping set then only to the pages loaded after it, so the lobby's had no previews.
		ICoreWebView2_2* webview2 = nullptr;
		if (SUCCEEDED(m_webview->QueryInterface(IID_WebView2_2, reinterpret_cast<void**>(&webview2))) && webview2 != nullptr)
		{
			webview2->get_Environment(&m_environment);
			webview2->Release();
		}
		for (const wchar_t* host : { ZH_HOST, GENERALS_HOST })
			m_webview->AddWebResourceRequestedFilter((std::wstring(L"https://") + host + L"/*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
		m_webview->add_WebResourceRequested(new Handler<ICoreWebView2WebResourceRequestedEventHandler, ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs*>(
			IID_WebResourceRequested, [this](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) {
				serveGameFile(args);
				return S_OK;
			}), &token);
	}

	std::string pageOrigin() override
	{
		if (m_webview == nullptr)
			return std::string();
		LPWSTR source = nullptr;
		if (FAILED(m_webview->get_Source(&source)) || source == nullptr)
			return std::string();
		const std::string origin = originOfAddress(shell::narrow(source));
		CoTaskMemFree(source);
		return origin;
	}

	/// The files of the game as https://zh.game.commanders.invalid/... for the page, read only (serveGameFile).
	void mapGameFiles(const shell::GameFolder& game) override
	{
		std::lock_guard<std::mutex> lock(m_filesLock);
		m_zeroHour = game.zeroHour;
		m_generals = game.generals;
	}

	std::string gameFilesBase(const char* which) override
	{
		return "https://" + shell::narrow(std::string(which) == "generals" ? GENERALS_HOST : ZH_HOST) + "/";
	}

	void screenshot(const std::wstring& path) override
	{
#ifndef SHELL_TEST_HOOKS
		// Only the suite's build (CommandersOnline-test.exe) takes pictures of the page, for --screenshot.
		(void)path;
#else
		if (m_webview == nullptr)
			return;
		IStream* stream = nullptr;
		if (FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE, FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream)))
			return;
		m_webview->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream,
			new Handler<ICoreWebView2CapturePreviewCompletedHandler, HRESULT>(IID_CapturePreviewCompleted, [stream, path](HRESULT result) {
				stream->Release();
				shell::logLine("a picture of the page: %s, %s", shell::narrow(path).c_str(), SUCCEEDED(result) ? "saved" : "failed");
				return S_OK;
			}));
#endif
	}

	std::wstring chooseFolder(const std::wstring& title) override
	{
		IFileOpenDialog* dialog = nullptr;
		std::wstring chosen;
		if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
		{
			DWORD options = 0;
			dialog->GetOptions(&options);
			dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
			dialog->SetTitle(title.c_str());
			IShellItem* item = nullptr;
			if (SUCCEEDED(dialog->Show(m_window)) && SUCCEEDED(dialog->GetResult(&item)))
			{
				PWSTR path = nullptr;
				if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
				{
					chosen = path;
					CoTaskMemFree(path);
				}
				item->Release();
			}
			dialog->Release();
		}
		return chosen;
	}

	void place(shell::EngineHost::Window what) override
	{
		if (m_window == nullptr)
			return;
		if (m_engine != nullptr)
		{
			placeEmbedded(what);
			return;
		}
		// An engine of before, with a window of its own: it takes the front itself, as the shell let it
		// (AllowSetForegroundWindow); the shell's window covers the whole screen from the start of a match to its end.
		if (what == shell::EngineHost::WINDOW_GAME)
			return;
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
		return m_window != nullptr ? std::to_string(reinterpret_cast<uintptr_t>(m_window)) : std::string();
	}

	/// The engine's window is a child of this one: over the webview while its match shows, under it otherwise, over the
	/// whole client area.
	void embedEngine(shell::EngineHost* host, uint32_t hwnd, uint32_t) override
	{
		m_host = host;
		HWND engine = reinterpret_cast<HWND>(static_cast<uintptr_t>(hwnd));
		if (engine != nullptr && GetParent(engine) != m_window)
		{
			shell::logLine("the engine's window 0x%x is no child of the shell's: it keeps a window of its own", hwnd);
			engine = nullptr;
		}
		m_engine = engine;
		m_gameShown = false;
		if (m_engine == nullptr)
			return;
		if (!m_subclassed)
			m_subclassed = SetWindowSubclass(m_window, subclassProc, 1, reinterpret_cast<DWORD_PTR>(this)) != FALSE;
		// The webview paints around the game's window when that is over it.
		HWND widget = static_cast<HWND>(m_view.widget().value());
		if (widget != nullptr)
			SetWindowLongPtrW(widget, GWL_STYLE, GetWindowLongPtrW(widget, GWL_STYLE) | WS_CLIPSIBLINGS);
		SetWindowPos(m_engine, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
		// The window as the player has it, not as an engine of before had it for a match.
		if (m_matchMode)
		{
			m_matchMode = false;
			applyFullscreen();
		}
		fitEngine();
	}

	void setFullscreen(bool on) override
	{
		m_userFullscreen = on;
		applyFullscreen();
	}

	void screenSize(int& width, int& height) override
	{
		width = GetSystemMetrics(SM_CXSCREEN);
		height = GetSystemMetrics(SM_CYSCREEN);
	}

	void closeBrowser() override
	{
		// WebView2's browser process of the app's data ends once no window uses it; a new shell that came while it ended
		// took it and ended with it (under Wine, 4 Nov). Its end is waited for, 5 s at most, with the window's messages.
		UINT32 pid = 0;
		if (m_webview != nullptr)
			m_webview->get_BrowserProcessId(&pid);
		if (m_controller != nullptr)
			m_controller->Close();
		HANDLE browser = pid != 0 ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
		if (browser == nullptr)
		{
			shell::logLine("the update: the window's browser is closed");
			return;
		}
		const ULONGLONG start = GetTickCount64();
		bool ended = false;
		for (ULONGLONG waited = 0; !ended && waited < 5000; waited = GetTickCount64() - start)
		{
			const DWORD result = MsgWaitForMultipleObjects(1, &browser, FALSE, static_cast<DWORD>(5000 - waited), QS_ALLINPUT);
			if (result == WAIT_OBJECT_0)
				ended = true;
			else if (result == WAIT_OBJECT_0 + 1)
			{
				MSG message;
				while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
				{
					TranslateMessage(&message);
					DispatchMessageW(&message);
				}
			}
			else
				break;
		}
		shell::logLine("the update: the window's browser (process %u) %s", pid, ended ? "ended" : "did not end within 5 s");
		CloseHandle(browser);
	}

private:
	/// The engine's child window over the webview while its match shows, with the keys; under it otherwise, the keys to
	/// the page. Its own thread has it: the shell neither waits on it (SWP_ASYNCWINDOWPOS) nor sets its focus itself.
	void placeEmbedded(shell::EngineHost::Window what)
	{
		m_gameShown = what == shell::EngineHost::WINDOW_GAME;
		SetWindowPos(m_engine, m_gameShown ? HWND_TOP : HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
		if (what != shell::EngineHost::WINDOW_MATCH)
			toFront();
		if (m_gameShown)
			m_host->focusEngine();
		else if (m_controller != nullptr)
			m_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
	}

	void toFront()
	{
		ShowWindow(m_window, IsIconic(m_window) ? SW_RESTORE : SW_SHOW);
		SetForegroundWindow(m_window);
	}

	/// The file of the game folder that an address of gameFilesBase names, when it is there; empty otherwise.
	std::wstring gameFilePath(const std::string& address)
	{
		const std::string zh = "https://" + shell::narrow(ZH_HOST) + "/";
		const std::string generals = "https://" + shell::narrow(GENERALS_HOST) + "/";
		std::wstring folder;
		std::string rest;
		{
			std::lock_guard<std::mutex> lock(m_filesLock);
			if (address.rfind(zh, 0) == 0)
			{
				folder = m_zeroHour;
				rest = address.substr(zh.size());
			}
			else if (address.rfind(generals, 0) == 0)
			{
				folder = m_generals;
				rest = address.substr(generals.size());
			}
		}
		std::string relative = percentDecoded(rest.substr(0, rest.find_first_of("?#")));
		if (folder.empty() || relative.empty() || relative.find("..") != std::string::npos || relative.find(':') != std::string::npos
			|| relative[0] == '/' || relative[0] == '\\')
			return std::wstring();
		std::replace(relative.begin(), relative.end(), '/', '\\');
		const std::wstring path = shell::join(folder, shell::widen(relative));
		return shell::fileExists(path) ? path : std::wstring();
	}

	/// https://zh.game.commanders.invalid/<file> or https://generals.game.commanders.invalid/<file>: a file of the game
	/// folder, read only, for any origin (the fetch of the page), as WindowGtk.cpp serves commanders-game://.
	void serveGameFile(ICoreWebView2WebResourceRequestedEventArgs* args)
	{
		if (m_environment == nullptr)
			return;
		ICoreWebView2WebResourceRequest* request = nullptr;
		if (FAILED(args->get_Request(&request)) || request == nullptr)
			return;
		LPWSTR uri = nullptr;
		const HRESULT got = request->get_Uri(&uri);
		request->Release();
		if (FAILED(got) || uri == nullptr)
			return;
		const std::wstring path = gameFilePath(shell::narrow(uri));
		CoTaskMemFree(uri);
		IStream* stream = nullptr;
		if (!path.empty() && FAILED(SHCreateStreamOnFileEx(path.c_str(), STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, &stream)))
			stream = nullptr;
		ICoreWebView2WebResourceResponse* response = nullptr;
		if (SUCCEEDED(m_environment->CreateWebResourceResponse(stream, stream != nullptr ? 200 : 404, stream != nullptr ? L"OK" : L"Not Found",
				L"Content-Type: application/octet-stream\nAccess-Control-Allow-Origin: *", &response)) && response != nullptr)
		{
			args->put_Response(response);
			response->Release();
		}
		if (stream != nullptr)
			stream->Release();
	}

	/// The engine's window over the client area, which the engine sets itself.
	void fitEngine()
	{
		RECT client = {};
		GetClientRect(m_window, &client);
		if (m_host != nullptr && client.right > client.left && client.bottom > client.top)
			m_host->placeEngine(0, 0, client.right - client.left, client.bottom - client.top);
	}

	/// Over the whole screen when the player chose it, or for the match of an engine of before; in a window otherwise.
	void applyFullscreen()
	{
		const bool wanted = m_userFullscreen || m_matchMode;
		if (wanted == m_fullscreen)
			return;
		m_fullscreen = wanted;
		if (wanted)
		{
			m_placement.length = sizeof(m_placement);
			GetWindowPlacement(m_window, &m_placement);
			m_style = GetWindowLongPtrW(m_window, GWL_STYLE);
			MONITORINFO monitor = { sizeof(monitor) };
			GetMonitorInfoW(MonitorFromWindow(m_window, MONITOR_DEFAULTTOPRIMARY), &monitor);
			SetWindowLongPtrW(m_window, GWL_STYLE, (m_style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
			const RECT& r = monitor.rcMonitor;
			SetWindowPos(m_window, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
		}
		else
		{
			SetWindowLongPtrW(m_window, GWL_STYLE, m_style);
			SetWindowPlacement(m_window, &m_placement);
			SetWindowPos(m_window, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
		}
	}

	/// The shell's window: its size goes to the engine's, and back to it, the keys go to the game while its match shows.
	static LRESULT CALLBACK subclassProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data)
	{
		auto* self = reinterpret_cast<WindowsWindow*>(data);
		const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
		if (self->m_engine != nullptr && self->m_host != nullptr)
		{
			if (message == WM_SIZE && wParam != SIZE_MINIMIZED)
				self->fitEngine();
			else if (message == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE && self->m_gameShown)
				self->m_host->focusEngine();
		}
		return result;
	}

	webview::webview& m_view;
	HWND m_window = nullptr;
	ICoreWebView2Controller* m_controller = nullptr;
	ICoreWebView2* m_webview = nullptr;
	ICoreWebView2Environment* m_environment = nullptr; ///< Of the webview: the responses of serveGameFile
	std::mutex m_filesLock;
	std::wstring m_zeroHour;       ///< The folders of the game for serveGameFile, empty while none was found
	std::wstring m_generals;
	WINDOWPLACEMENT m_placement = { sizeof(WINDOWPLACEMENT) };
	LONG_PTR m_style = 0;
	bool m_matchMode = false;      ///< An engine of before plays a match: the whole screen
	bool m_userFullscreen = false; ///< The player chose the whole screen
	bool m_fullscreen = false;     ///< The window covers the whole screen now
	shell::EngineHost* m_host = nullptr;
	HWND m_engine = nullptr;       ///< The engine's child window, while it lives in this one
	bool m_gameShown = false;      ///< Its match shows: it is over the webview
	bool m_subclassed = false;
};

} // namespace

std::unique_ptr<NativeWindow> makeNativeWindow(webview::webview& view)
{
	return std::unique_ptr<NativeWindow>(new WindowsWindow(view));
}

void showFatal(const std::string& text)
{
	MessageBoxW(nullptr, shell::widen(text + "\n\nCommanders Online needs the Microsoft Edge WebView2 Runtime.").c_str(), L"Commanders Online", MB_ICONERROR);
}

bool shell::findEngineRunner(const GameFolder&, std::vector<std::wstring>& runner, std::vector<std::pair<std::string, std::string>>& environment, std::string&)
{
	// The engine is a program of Windows: it runs by itself.
	runner.clear();
	environment.clear();
	return true;
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	int count = 0;
	LPWSTR* list = CommandLineToArgvW(GetCommandLineW(), &count);
	std::vector<std::wstring> args(list + (count > 0 ? 1 : 0), list + count);
	LocalFree(list);
	return runShell(args);
}
