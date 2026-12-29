// The shell of the native client of Commanders Online: the site, the lobby as it is, in a webview of the system
// (WebView2 on Windows, WebKitGTK on Linux), with window.commandersNative for its page in place of the frame of the
// engine page, and the engine of the site's build as a native process (EngineHost). docs/native-client/DESIGN.md has
// the why. What differs between the systems is in WindowWin.cpp and WindowGtk.cpp.
//   CommandersOnline.exe [--url <lobby>] [--engine <exe>] [--game <Zero Hour folder>] [--resolution WxH]
//                        [--debug] [--screenshot <png> <seconds>] [--engine-args "<more>"] [--test-script <js>]
//                        [--user-data <folder>] [--tunnel-origin <origin> [--tunnel-key-file <file>]] [--separate-window]
//                        [--no-update]
// --screenshot and --test-script only in the suite's build (SHELL_TEST_HOOKS: CommandersOnline-test.exe on Windows, the
// Linux shell), not in the CommandersOnline.exe of the site.
#include "Shell.h"

#include "Platform.h"
#include "SelfUpdate.h"
#include "json.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <cwchar>
#include <thread>

using nlohmann::json;

namespace
{

const char* const DEFAULT_URL = "https://play.commanders-online.net/app/";
const char* const SITE_ORIGIN = "https://play.commanders-online.net";
/// The version of window.commandersNative: a page that needs more says so to the player. 2: useGame, keptGames,
/// removeGame and the game in the view. 3: shellVersion, and update in the view with its event (SelfUpdate.h).
const int BRIDGE_VERSION = 3;
/// The macOS app, whose engine has no registry that names the folder of Generals: a folder of Zero Hour alone is no game.
const char* const NO_GENERALS = "This folder has Zero Hour, and Generals was not found: its archives (INI.big) belong in "
	"ZH_Generals of this folder, as Steam has them, or in a folder Command and Conquer Generals beside it.";
#ifdef _WIN32
const char* const PLATFORM = "windows";
#elif defined(__ANDROID__)
// TheSuperHackers @feature tedovichka 15/11/2026 The app for Android (android/shell, docs/android/PLAN.md).
const char* const PLATFORM = "android";
#elif defined(__APPLE__)
// TheSuperHackers @feature tedovichka 17/11/2026 The test build for macOS (macos/shell, docs/macos/PLAN.md).
const char* const PLATFORM = "macos";
#else
const char* const PLATFORM = "linux";
#endif
/// What draws the game, as the page shows it with a benchmark: Direct3D 8 (through DXVK under Proton), or on macOS the
/// engine's own device on Metal.
#if defined(__APPLE__)
const char* const RENDERER = "metal";
const char* const SYSTEM_NAME = "macOS";
#else
const char* const RENDERER = "d3d8";
const char* const SYSTEM_NAME = nullptr;
#endif
std::string originOf(const std::string& url)
{
	const size_t scheme = url.find("://");
	if (scheme == std::string::npos)
		return std::string();
	const size_t end = url.find('/', scheme + 3);
	return url.substr(0, end);
}

/// The build of an engine's address, <site>/engine/<commit>/: its last part.
std::string buildOf(const std::string& engineUrl)
{
	std::string path = engineUrl.substr(0, engineUrl.find_first_of("?#"));
	while (!path.empty() && path.back() == '/')
		path.pop_back();
	const size_t slash = path.find_last_of('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string base64Decode(const std::string& text)
{
	static int table[256];
	static bool made = false;
	if (!made)
	{
		for (int& value : table)
			value = -1;
		const char* letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		for (int i = 0; i < 64; ++i)
			table[static_cast<unsigned char>(letters[i])] = i;
		made = true;
	}
	std::string out;
	out.reserve(text.size() * 3 / 4);
	int bits = 0;
	int count = 0;
	for (unsigned char c : text)
	{
		if (table[c] < 0)
			continue;
		bits = (bits << 6) | table[c];
		count += 6;
		if (count >= 8)
		{
			count -= 8;
			out.push_back(static_cast<char>((bits >> count) & 0xFF));
		}
	}
	return out;
}

/// Text for JSON: the bytes that are no UTF-8 become question marks (a log of Wine has some).
std::string validUtf8(const std::string& text)
{
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size();)
	{
		const unsigned char c = static_cast<unsigned char>(text[i]);
		const size_t length = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
		bool valid = length > 0 && i + length <= text.size();
		for (size_t k = 1; valid && k < length; ++k)
			valid = (static_cast<unsigned char>(text[i + k]) & 0xC0) == 0x80;
		if (valid)
		{
			out.append(text, i, length);
			i += length;
		}
		else
		{
			out += '?';
			++i;
		}
	}
	return out;
}

/// A log for a report, without the tickets of the matches (token=...), as the page leaves them out of its address.
std::string withoutTokens(std::string text)
{
	for (size_t at = text.find("token="); at != std::string::npos; at = text.find("token=", at + 6))
	{
		const size_t end = text.find_first_of("&\" \t\r\n", at + 6);
		text.replace(at + 6, (end == std::string::npos ? text.size() : end) - (at + 6), "...");
	}
	return text;
}

const char* const DETAIL_NAMES[] = { "Low", "Medium", "High", "Very High" };

/// The detail level of a benchmark as the page gives it, 0 to 3 or low, medium, high, very high: -1 for the player's.
int detailOf(const json& value)
{
	int detail = -1;
	if (value.is_number_integer())
		detail = value.get<int>();
	else if (value.is_string())
	{
		std::string name;
		for (char c : value.get<std::string>())
		{
			if (c != ' ' && c != '_' && c != '-')
				name += static_cast<char>(tolower(static_cast<unsigned char>(c)));
		}
		detail = name == "low" ? 0 : name == "medium" ? 1 : name == "high" ? 2 : name == "veryhigh" ? 3 : -1;
	}
	return detail >= 0 && detail <= 3 ? detail : -1;
}

/// The keys of a game server's benchmark in the config text of the lobby (startMatch): benchmark=, recordedSeconds=,
/// cameraHeight=, cameraOrbit= and detail=, as lines for the engine's config, those of plain values only, and only when the
/// text names a benchmark; detail, its level (-1 none). The shell writes the rest of the config itself, from the ticket
/// (a cameraHeight of the options before, which the text's then follows).
std::string benchmarkLinesOf(const std::string& text, int& detail)
{
	detail = -1;
	auto plain = [](const std::string& value, const char* allowed, size_t longest) {
		return !value.empty() && value.size() <= longest && value.find_first_not_of(allowed) == std::string::npos;
	};
	std::string lines;
	size_t start = 0;
	while (start < text.size())
	{
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		start = end + 1;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		const size_t equals = line.find('=');
		if (equals == std::string::npos)
			continue;
		const std::string key = line.substr(0, equals);
		const std::string value = line.substr(equals + 1);
		const char* const digits = "0123456789";
		bool take = false;
		if (key == "benchmark")
			take = plain(value, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-", 64);
		else if (key == "recordedSeconds")
			take = plain(value, digits, 5);
		else if (key == "cameraHeight")
			take = plain(value, digits, 3);
		else if (key == "cameraOrbit")
			take = plain(value, "0123456789.-", 12);
		else if (key == "detail" && plain(value, "0123", 1))
		{
			take = true;
			detail = value[0] - '0';
		}
		if (take)
			lines += key + "=" + value + "\n";
	}
	// Not a benchmark: nothing of the text.
	if (lines.find("benchmark=") != 0 && lines.find("\nbenchmark=") == std::string::npos)
	{
		detail = -1;
		return std::string();
	}
	return lines;
}

/// The name of the recording of a benchmark, the last part of its path without .gz: a file name of letters, digits and . _ -.
std::string benchmarkName(const std::string& url)
{
	std::string path = url.substr(0, url.find_first_of("?#"));
	path = path.substr(path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
	if (path.size() > 3 && path.compare(path.size() - 3, 3, ".gz") == 0)
		path.resize(path.size() - 3);
	std::string name;
	for (char c : path)
		name += isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-' ? c : '_';
	return name.empty() || name[0] == '.' ? "benchmark.bin" : name;
}

/// The result of a benchmark on one line, to show and to copy, as the engine page has it.
std::string benchmarkText(const json& result)
{
	auto number = [](const json& value) { return value.is_number() ? value.dump() : std::string("?"); };
	auto of = [&](const char* name, const char* field) {
		return result.contains(name) && result[name].is_object() && result[name].contains(field) ? number(result[name][field]) : std::string("?");
	};
	auto text = [&](const char* name) { return result.contains(name) && result[name].is_string() ? result[name].get<std::string>() : std::string("?"); };
	return text("benchmark") + ": " + number(result.value("fps", json())) + " fps, 1% low " + number(result.value("low1", json())) + ", 0.1% low "
		+ number(result.value("low01", json())) + "; frame " + of("frameMs", "avg") + " ms (p99 " + of("frameMs", "p99") + "), CPU " + of("cpuMs", "avg")
		+ " ms; " + number(result.value("width", json())) + "x" + number(result.value("height", json())) + ", " + text("detail") + ", "
		+ text("renderer") + " on " + text("gpu") + "; " + text("browser") + "; engine " + text("engine");
}

/// The script that the page gets before its own: window.commandersNative, for the origins of the lobby only. Its
/// shellVersion is the commit of the site's engine that the app is for, on every system: the lobby compares it with the
/// version of the site's /download/index.json and tells an app of before to download the site's (nativeUpdate.ts). The app
/// for Android names it since 28/12/2026; one that names none is of before.
std::string bridgeScript(const std::vector<std::string>& origins)
{
	return R"JS((() => {
  const allowed = )JS" + json(origins).dump() + R"JS(;
  if (window.top !== window || !allowed.includes(location.origin) || window.commandersNative) return;
  const call = (method, ...args) => window.__native(method, args);
  const toBase64 = async (data) => {
    const bytes = data instanceof Blob ? new Uint8Array(await data.arrayBuffer()) : data instanceof ArrayBuffer ? new Uint8Array(data)
      : new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
    let text = '';
    for (let i = 0; i < bytes.length; i += 0x8000) text += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    return btoa(text);
  };
  // Reports that the shell sends by itself, as the engine page does: a zip of what the page knows and of the logs of the
  // engine and the shell to the lobby (POST /api/reports, the form of ReportUpload), with the sign-in of the player.
  let reportToken = null;
  let lastBenchmark = null;
  const reported = new Set();
  const crcTable = new Uint32Array(256).map((_, n) => {
    let c = n;
    for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
    return c >>> 0;
  });
  const crc32 = (bytes) => {
    let c = 0xFFFFFFFF;
    for (let i = 0; i < bytes.length; i++) c = crcTable[(c ^ bytes[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  };
  const storedZip = (files) => {
    const encoder = new TextEncoder();
    const parts = [], central = [];
    let offset = 0;
    for (const [name, text] of files) {
      const nameBytes = encoder.encode(name), data = encoder.encode(text), crc = crc32(data);
      const local = new DataView(new ArrayBuffer(30));
      local.setUint32(0, 0x04034B50, true); local.setUint16(4, 20, true); local.setUint32(14, crc, true);
      local.setUint32(18, data.length, true); local.setUint32(22, data.length, true); local.setUint16(26, nameBytes.length, true);
      parts.push(local.buffer, nameBytes, data);
      const entry = new DataView(new ArrayBuffer(46));
      entry.setUint32(0, 0x02014B50, true); entry.setUint16(4, 20, true); entry.setUint16(6, 20, true); entry.setUint32(16, crc, true);
      entry.setUint32(20, data.length, true); entry.setUint32(24, data.length, true); entry.setUint16(28, nameBytes.length, true);
      entry.setUint32(42, offset, true);
      central.push(entry.buffer, nameBytes);
      offset += 30 + nameBytes.length + data.length;
    }
    const size = central.reduce((n, p) => n + p.byteLength, 0);
    const end = new DataView(new ArrayBuffer(22));
    end.setUint32(0, 0x06054B50, true); end.setUint16(8, files.length, true); end.setUint16(10, files.length, true);
    end.setUint32(12, size, true); end.setUint32(16, offset, true);
    return new Blob([...parts, ...central, end.buffer], { type: 'application/zip' });
  };
  const sendReport = async (reason, text, moreFiles) => {
    const logs = await call('reportLogs', reason).catch(() => ({}));
    const facts = { reason, text, time: new Date().toISOString(), kind: 'native', platform: api.platform, bridgeVersion: api.bridgeVersion,
      shellVersion: api.shellVersion, update: api.update, userAgent: navigator.userAgent, language: navigator.language,
      screen: { width: screen.width, height: screen.height, devicePixelRatio: window.devicePixelRatio }, renderer: api.renderer,
      logicHz: api.logicHz, state: api.state, dataChecksum: api.dataChecksum, protocolVersion: api.protocolVersion, match: api.match,
      build: api.build, game: api.game };
    const files = [['report.json', JSON.stringify(facts, null, 1)], ['engine-log.txt', logs.engine || ''], ['shell-log.txt', logs.shell || '']];
    if (logs.match) files.push(['match-log.txt', logs.match]);
    const form = new FormData();
    form.append('report', storedZip([...files, ...moreFiles]), 'report.zip');
    form.append('note', `Sent by the native client by itself: ${reason}. ${text}`.slice(0, 1000));
    const headers = { 'X-Client-Version': `native-${api.platform} ${api.build || ''}`.trim() };
    if (reportToken) headers.Authorization = 'Bearer ' + reportToken;
    try {
      const response = await fetch(location.origin + '/api/reports', { method: 'POST', body: form, credentials: 'include', headers });
      const answer = response.ok ? await response.json().catch(() => ({})) : null;
      call('log', response.ok ? `the report went to the lobby: ${answer.id || answer.Id || ''}` : `the report did not go: ${response.status}`);
      const detail = { reason, id: answer ? (answer.id || answer.Id || '') : '', status: response.status };
      api.dispatchEvent(new CustomEvent('problemreported', { detail }));
      return detail;
    } catch (e) {
      call('log', 'the report did not go: ' + e);
      return null;
    }
  };
  const api = new EventTarget();
  Object.assign(api, {
    kind: 'native', bridgeVersion: )JS" + std::to_string(BRIDGE_VERSION) + R"JS(, platform: ')JS" + PLATFORM + R"JS(', version: 1,
    // The build of the app, and the update it could not make or that waits for its next start: { status: 'failed' |
    // 'later', version, current, url, message }, the line for the player in message; null when there is none.
    shellVersion: )JS" + json(std::string(shell::shellVersion())).dump() + R"JS(, update: null,
    state: 'none', dataChecksum: '', protocolVersion: 0, logicHz: 0, match: null, build: null, canSpectate: true, renderer: ')JS" + RENDERER + R"JS(', game: null, gameError: null,
    fullscreen: false, oneWindow: false, benchmarkMatch: true,
    FRONTEND: { TO_LOBBY: { HELLO: 1, MATCH_ENDED: 7, RESIZE: 8, SHOW_PAGE: 9, SETTINGS: 10, LOADING: 11, WAITING: 12 },
      TO_GAME: { QUIT: 3, LEAVE_MATCH: 4, OVERLAY: 5, SETTINGS: 6, SURRENDER: 7, CHAT: 8, VOTE: 9 } },
    useEngine: (engineUrl, patchUrl) => call('useEngine', String(engineUrl), String(patchUrl)),
    useGame: (game) => call('useGame', game || {}),
    keptGames: () => call('keptGames'),
    removeGame: (id) => call('removeGame', String(id)),
    gameFolder: () => call('gameFolder'),
    chooseGameFolder: () => call('chooseGameFolder'),
    restart: () => call('restart'),
    startMatch: (ticket, clientConfigText, options) =>
      call('startMatch', typeof ticket === 'string' ? JSON.parse(ticket) : ticket, clientConfigText || '', options || {}, location.origin),
    leaveMatch: (options) => call('leaveMatch', options || {}),
    frontendSend: (kind, payload) => call('frontendSend', kind, Array.from(typeof payload === 'string' ? new TextEncoder().encode(payload)
      : payload instanceof ArrayBuffer ? new Uint8Array(payload) : payload || [])),
    addMaps: async (files) => call('addMaps', await Promise.all(files.map(async (f) => ({ path: f.path, data: await toBase64(f.data) })))),
    listMaps: () => call('listMaps'),
    readGameFile: async (path) => {
      const url = await call('gameFileUrl', String(path));
      if (!url) return null;
      const answer = await fetch(url);
      return answer.ok ? answer.blob() : null;
    },
    selfCheck: () => call('selfCheck'),
    setLobby: () => {},
    setReportAuth: (token) => { reportToken = token ? String(token) : null; },
    // The words of the help of the keys of the fingers in the lobby's language, as the engine page's setTouchHelp: the app
    // for Android draws those keys over a match.
    setTouchHelp: (texts) => { call('setTouchHelp', texts && typeof texts === 'object' ? texts : {}); },
    // The shell's window over the whole screen or in a window: the state it reached; the event fullscreen { on } says it.
    setFullscreen: (on) => call('setFullscreen', !!on),
    // A report of a problem with the logs, as the engine page's: { reason, id, status }, or null when it did not go, or one
    // of the same reason the shell sent by itself went already (the player's and the benchmark's always go).
    reportProblem: async (reason, text) => {
      reason = String(reason || 'player');
      if (reason !== 'player' && reason !== 'benchmark') {
        if (reported.has(reason)) return null;
        reported.add(reason);
      }
      return sendReport(reason, String(text || ''), []);
    },
    // The benchmark of the engine page: the recording at url (of the lobby's site) that the engine plays, measured; options
    // detail (0 to 3, or low, medium, high, very high; the player's by default) and report (true: the result goes to the
    // lobby as a report). Events benchmarkprogress { seconds, of, fps } and benchmarkresult. The engine stays up after it.
    runBenchmark: async (url, options) => {
      const result = await call('runBenchmark', String(url), options || {}, location.origin)
        .catch((e) => { throw e instanceof Error ? e : new Error(String(e)); });
      lastBenchmark = result;
      api.lastBenchmark = result;
      if (!options || options.report !== false)
        sendReport('benchmark', result.text, [['benchmark.json', JSON.stringify(result, null, 1)]]);
      return result;
    },
    // Ends the benchmark that runs, from its download on: runBenchmark rejects with Error('stopped'). Esc in the game, or STOP
    // on the strip that the game draws over the run, does the same, with Error('stopped in the game before its end').
    stopBenchmark: () => { call('stopBenchmark'); },
    copyBenchmark: async () => {
      if (!lastBenchmark) return;
      try {
        await navigator.clipboard.writeText(lastBenchmark.text);
      } catch (e) {
        const area = document.createElement('textarea');
        area.value = lastBenchmark.text;
        area.style.position = 'fixed';
        area.style.opacity = '0';
        document.body.appendChild(area);
        area.select();
        document.execCommand('copy');
        area.remove();
      }
    },
    pause: () => false,
    resume: () => {},
    focus: () => { call('focus'); },
    whenReady: () => new Promise((resolve) => {
      if (api.state === 'ready') resolve(api.dataChecksum);
      else api.addEventListener('ready', () => resolve(api.dataChecksum), { once: true });
    }),
    log: (text) => { call('log', String(text)); },
    quit: () => call('quit'),
    __event(name, detail, view) {
      if (view) Object.assign(api, view);
      api.dispatchEvent(new CustomEvent(name, { detail }));
    },
  });
  window.commandersNative = api;
  // An update the shell decided before this page (at its start): in the view, and its event, as one decided later comes.
  try {
    call('update').then((update) => { if (update) api.__event('update', update, { update }); }, () => {});
  } catch (e) {}
})();)JS";
}

struct Settings
{
	std::wstring gameFolder;
	bool fullscreen = false; ///< The player's choice in the settings of the lobby (setFullscreen)

	static std::wstring path() { return shell::join(shell::dataFolder(), L"shell.json"); }

	void load()
	{
		std::string text;
		if (!shell::readFile(path(), text))
			return;
		const json parsed = json::parse(text, nullptr, false);
		if (parsed.is_object())
		{
			gameFolder = shell::widen(parsed.value("gameFolder", std::string()));
			fullscreen = parsed.value("fullscreen", false);
		}
	}

	void save() const { shell::replaceFile(path(), json{ { "gameFolder", shell::narrow(gameFolder) }, { "fullscreen", fullscreen } }.dump(2)); }
};

class LobbyShell
{
public:
	LobbyShell(webview::webview& view, NativeWindow& window, const std::string& url, bool debug)
		: m_view(view), m_window(window), m_url(url), m_debug(debug), m_preparing(false)
	{
		m_host.reset(new shell::EngineHost(
			[this](const std::string& name, const json& detail) { emit(name, detail); },
			[this](shell::EngineHost::Window what) { m_view.dispatch([this, what] { raise(what); }); }));
		// One window: the engine's window, as its hello says, into this one (the main thread has the window).
		m_host->setEmbed([this](uint32_t hwnd, uint32_t x11Window) {
			m_view.dispatch([this, hwnd, x11Window] { m_window.embedEngine(m_host.get(), hwnd, x11Window); });
		});
		// A game server's benchmark, which the engine runs in a match: its progress and its result as the engine page gives
		// them; the engine leaves the match at its end.
		m_host->setMatchBenchmark([this](const json& message, bool done) {
			if (!done)
			{
				if (message.contains("progress") && message["progress"].is_object())
					emit("benchmarkprogress", message["progress"]);
				return;
			}
			if (message.contains("error"))
			{
				shell::logLine("the benchmark of the match has no result: %s", message.dump().substr(0, 200).c_str());
				return;
			}
			const json result = benchmarkResult(message, m_matchBenchmarkDetail);
			shell::logLine("the benchmark of the match: %s", result["text"].get<std::string>().c_str());
			emit("benchmarkresult", result);
		});
		m_settings.load();
	}

	~LobbyShell()
	{
		// A download that runs ends at its next piece.
		++m_choices;
		m_host->stop();
	}

	void setTunnel(const std::string& origin, const std::vector<std::pair<std::string, std::string>>& headers) { m_host->setTunnel(origin, headers); }

	/// An update of the app that the shell could not make, or that waits for the next start (SelfUpdate.h): in the view,
	/// with the event update, for the page's line. From any thread.
	void setUpdate(const json& update)
	{
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_update = update;
		}
		emit("update", update);
	}

	/// The site's version of the app asked again while the shell runs (SelfUpdate::laterCheck), when the page asks for an
	/// engine of another build than the shell's.
	std::function<void()> checkUpdate;

	std::string localEngine;
	std::wstring gameOverride;
	std::vector<std::wstring> engineArgs;
	std::wstring userDataOverride;
	int width = 0;
	int height = 0;
	/// --separate-window: the engine keeps a window of its own, as before one window (a way out if its window does not live
	/// in the shell's on some system).
	bool separateWindow = false;

	void bind()
	{
		m_view.bind("__native", [this](const std::string& id, const std::string& request, void*) { dispatch(id, request); }, nullptr);
	}

	void setUpWebView()
	{
		m_window.setUp(allowedOrigins(), m_debug);
		mapGameFiles();
		// Over the whole screen, as the player had it the last time.
		if (m_settings.fullscreen)
			m_window.setFullscreen(true);
	}

	/// The origins whose pages get window.commandersNative, by their exact origin: the site over https, and the lobby that
	/// --url names when it is https too, or a stand on this machine (http://127.0.0.1:<port>, http://localhost:<port>).
	/// The bridge drives local processes and reads the game folder: no other page may reach it.
	std::vector<std::string> allowedOrigins() const
	{
		std::vector<std::string> origins = { SITE_ORIGIN };
		const std::string own = originOf(m_url);
		const bool local = own.rfind("http://127.0.0.1:", 0) == 0 || own.rfind("http://localhost:", 0) == 0;
		if (!own.empty() && own != SITE_ORIGIN && (own.rfind("https://", 0) == 0 || local))
			origins.push_back(own);
		return origins;
	}

	/// Whether the page that calls is one of the lobby: the top document of the webview at the time of the call, as only it
	/// can call the shell (WebView2 gives frames no way to the host).
	bool callerAllowed()
	{
		const std::string origin = m_window.pageOrigin();
		const std::vector<std::string> origins = allowedOrigins();
		return std::find(origins.begin(), origins.end(), origin) != origins.end();
	}

	/// Saves the picture of the page, for tests that see no screen: a headless gamescope.
	void screenshot(const std::wstring& path) { m_window.screenshot(path); }

private:
	webview::webview& m_view;
	NativeWindow& m_window;
	std::string m_url;
	bool m_debug;
	std::unique_ptr<shell::EngineHost> m_host;
	Settings m_settings;
	shell::GameFolder m_game;
	std::atomic<bool> m_preparing;
	std::string m_engineUrl;
	std::string m_patchUrl;
	std::string m_folderError;
	std::string m_engineError;
	std::wstring m_userData;
	bool m_userDataInGame = false;
	std::mutex m_lock;

	/// The game of the engine (useGame): the lobby's id; its kind, the Community Patch ("patch"), a mod of the site ("mod")
	/// or Zero Hour 1.04 ("none"); the index of its archives (empty for the patch of useEngine); the version it got.
	struct GameChoice
	{
		std::string id = "community-patch";
		std::string kind = "patch";
		std::string index;
		std::string name = "Community Patch";
		std::string version;
	};
	GameChoice m_choice;
	/// The number of the last preparation asked for: one that sees another after it ends, and its call fails.
	std::atomic<uint64_t> m_choices{ 0 };
	/// The number of the last preparation that ended, when it was the last asked for: until then the engine the view says is
	/// not the one of the game chosen, and the view says loading. The page took the old engine's ready with the new game
	/// for the new game's (v157, step C: Contra "ready" with the data of the patch, B649B667).
	std::atomic<uint64_t> m_choicesDone{ 0 };
	/// Held by the preparation that runs: the next one waits for the one before to end.
	std::mutex m_prepareTurn;
	/// The calls for the game that is being prepared, answered with it.
	std::vector<std::string> m_waiting;
	/// Why the game useGame asked for last could not be had: { id, name, message }, null when it could, or until another
	/// is asked for. The page shows it in place of the game's loading, which would wait for good.
	json m_gameError;
	/// The update of the app the page shows a line of (setUpdate), null when there is none.
	json m_update;
	/// A benchmark runs, from the download of its recording to its result; stopBenchmark asks it to end.
	std::atomic<bool> m_benchmarkRuns{ false };
	/// The detail level of the benchmark of the match that started last (detail= of the lobby's config), -1 the player's.
	std::atomic<int> m_matchBenchmarkDetail{ -1 };
	std::atomic<bool> m_benchmarkStop{ false };

	json gameOfView()
	{
		return json{ { "id", m_choice.id }, { "version", m_choice.version } };
	}

	/// What window.commandersNative says of the engine: the engine's own state, or loading while the shell prepares it,
	/// idle without the game.
	json view()
	{
		json state = m_host->view();
		std::lock_guard<std::mutex> lock(m_lock);
		if (m_preparing || m_choices != m_choicesDone)
			state["state"] = "loading";
		else if (m_game.zeroHour.empty())
			state["state"] = "idle";
		state["gameFolderPath"] = shell::narrow(m_game.zeroHour);
		state["userDataFolder"] = shell::narrow(m_userData);
		state["userDataInGame"] = m_userDataInGame;
		state["folderError"] = m_folderError;
		state["engineError"] = m_engineError;
		state["game"] = gameOfView();
		state["gameError"] = m_gameError;
		state["fullscreen"] = m_settings.fullscreen;
		state["update"] = m_update;
		return state;
	}

	void emit(const std::string& name, const json& detail)
	{
		const std::string js = "window.commandersNative && window.commandersNative.__event(" + json(name).dump() + ", " + detail.dump() + ", "
			+ view().dump() + ")";
		m_view.dispatch([this, js] { m_view.eval(js); });
	}

	void reply(const std::string& id, const json& result) { m_view.resolve(id, 0, result.dump()); }
	void fail(const std::string& id, const std::string& error) { m_view.resolve(id, 1, json(error).dump()); }

	void dispatch(const std::string& id, const std::string& request)
	{
		const json parsed = json::parse(request, nullptr, false);
		if (!parsed.is_array() || parsed.size() < 1 || !parsed[0].is_string())
		{
			fail(id, "a broken call of the shell");
			return;
		}
		const std::string method = parsed[0].get<std::string>();
		if (!callerAllowed())
		{
			shell::logLine("a call of the shell from a page that is not of the lobby: %s", method.c_str());
			fail(id, "the shell answers the pages of the lobby only");
			return;
		}
		const json args = parsed.size() > 1 && parsed[1].is_array() ? parsed[1] : json::array();
		auto arg = [&](size_t i) -> json { return i < args.size() ? args[i] : json(); };
		try
		{
			if (method == "useEngine")
			{
				const std::string engineUrl = arg(0).is_string() ? arg(0).get<std::string>() : "";
				const std::string patchUrl = arg(1).is_string() ? arg(1).get<std::string>() : "";
				bool same;
				bool newEngine;
				{
					std::lock_guard<std::mutex> lock(m_lock);
					same = engineUrl == m_engineUrl && patchUrl == m_patchUrl;
					newEngine = engineUrl != m_engineUrl;
					m_engineUrl = engineUrl;
					m_patchUrl = patchUrl;
				}
				// An engine of another build than the shell's: the site may have a new version of the app, for the next start.
				if (newEngine && !engineUrl.empty() && buildOf(engineUrl) != shell::shellVersion() && checkUpdate)
					checkUpdate();
				// A page loaded again names the same build: its engine stays as it is, a match that runs included.
				const std::string state = m_host->view()["state"].get<std::string>();
				if (same && (m_preparing || state == "ready" || state == "match" || state == "loading"))
				{
					shell::logLine("the page asks for the engine it has: it stays");
					emit("state", json::object());
					m_host->replaySettings();
					std::lock_guard<std::mutex> lock(m_lock);
					reply(id, json{ { "build", m_host->launch().build }, { "kept", true }, { "game", gameOfView() } });
				}
				else
					prepare(id);
			}
			else if (method == "restart")
				prepare(id);
			else if (method == "useGame")
				useGame(id, arg(0));
			else if (method == "keptGames")
			{
				json games = json::array();
				for (const shell::ModFolder& mod : shell::keptMods())
					games.push_back(json{ { "id", mod.id }, { "version", mod.version }, { "bytes", mod.bytes }, { "folder", shell::narrow(mod.folder) } });
				reply(id, games);
			}
			else if (method == "removeGame")
			{
				const std::string game = arg(0).is_string() ? arg(0).get<std::string>() : "";
				std::string error;
				bool running;
				{
					std::lock_guard<std::mutex> lock(m_lock);
					running = m_choice.id == game;
				}
				if (running)
					fail(id, "The engine runs this game: choose another before removing it.");
				else if (shell::removeMod(game, error))
					reply(id, nullptr);
				else
					fail(id, error);
			}
			else if (method == "gameFolder")
				reply(id, gameFolder());
			else if (method == "chooseGameFolder")
				chooseGameFolder(id);
			else if (method == "startMatch")
			{
				const std::string origin = arg(3).is_string() ? arg(3).get<std::string>() : originOf(m_url);
				// The config the shell writes from the ticket, with the keys of a game server's benchmark of the lobby's text.
				int detail = -1;
				const std::string more = benchmarkLinesOf(arg(1).is_string() ? arg(1).get<std::string>() : std::string(), detail);
				m_matchBenchmarkDetail = detail;
				m_host->startMatch(arg(0), arg(2), origin, [this, id](const json& match, const std::string& error) {
					if (error.empty())
						reply(id, match);
					else
						fail(id, error);
				}, more);
			}
			else if (method == "leaveMatch")
			{
				const json options = arg(0);
				m_host->leaveMatch(options.is_object() && options.value("surrender", false), [this, id](const json& detail) { reply(id, detail); });
			}
			else if (method == "frontendSend")
			{
				std::vector<uint8_t> payload;
				if (arg(1).is_array())
				{
					for (const json& byte : arg(1))
						payload.push_back(static_cast<uint8_t>(byte.get<int>()));
				}
				m_host->frontendSend(arg(0).get<int>(), payload);
				reply(id, nullptr);
			}
			else if (method == "addMaps")
			{
				int written = 0;
				std::string error;
				if (arg(0).is_array())
				{
					for (const json& file : arg(0))
					{
						if (shell::writeMapFile(file.value("path", std::string()), base64Decode(file.value("data", std::string())), error))
							++written;
						else
							shell::logLine("a map file was not written: %s", error.c_str());
					}
				}
				shell::logLine("the lobby gave %d files of custom maps", written);
				m_host->mapsChanged();
				reply(id, json{ { "written", written } });
			}
			else if (method == "listMaps")
				reply(id, shell::listMaps());
			else if (method == "gameFileUrl")
				reply(id, gameFileUrl(arg(0).is_string() ? arg(0).get<std::string>() : ""));
			else if (method == "selfCheck")
			{
				const json state = view();
				const bool ok = state["state"] == "ready" || state["state"] == "match";
				json problems = json::array();
				if (!ok)
					problems.push_back("the engine is " + state["state"].get<std::string>());
				reply(id, json{ { "ok", ok }, { "problems", problems }, { "protocol", state["protocolVersion"] }, { "renderer", RENDERER },
					{ "dataChecksum", state["dataChecksum"] } });
			}
			else if (method == "focus")
			{
				m_host->allowEngineFront();
				reply(id, nullptr);
			}
			else if (method == "setReportAuth")
				reply(id, nullptr);
			else if (method == "setTouchHelp")
			{
				m_window.setTouchHelp(arg(0).is_object() ? arg(0).dump() : std::string("{}"));
				reply(id, nullptr);
			}
			else if (method == "setFullscreen")
			{
				// The player's choice, kept for the next start; a match leaves it as it is.
				const bool on = arg(0).is_boolean() && arg(0).get<bool>();
				m_window.setFullscreen(on);
				{
					std::lock_guard<std::mutex> lock(m_lock);
					m_settings.fullscreen = on;
					m_settings.save();
				}
				shell::logLine("the player chose %s", on ? "the whole screen" : "a window");
				reply(id, on);
				emit("fullscreen", json{ { "on", on } });
			}
			else if (method == "runBenchmark")
				runBenchmark(id, arg(0).is_string() ? arg(0).get<std::string>() : "", arg(1), arg(2).is_string() ? arg(2).get<std::string>() : originOf(m_url));
			else if (method == "stopBenchmark")
			{
				m_benchmarkStop = true;
				const bool running = m_host->stopBenchmark() || m_benchmarkRuns;
				reply(id, running);
			}
			else if (method == "reportLogs")
				reply(id, reportLogs(arg(0).is_string() ? arg(0).get<std::string>() : ""));
			else if (method == "log")
			{
				shell::logLine("page: %s", arg(0).is_string() ? arg(0).get<std::string>().c_str() : "");
				reply(id, nullptr);
			}
			else if (method == "hello")
				reply(id, view());
			else if (method == "update")
			{
				json update;
				{
					std::lock_guard<std::mutex> lock(m_lock);
					update = m_update;
				}
				reply(id, update);
			}
			else if (method == "quit")
			{
				// The shell ends as when its window closes: the engine gets Quit and ends by itself.
				shell::logLine("the page closes the shell");
				reply(id, nullptr);
				m_view.dispatch([this] { m_view.terminate(); });
			}
			else
				fail(id, "the shell has no call " + method);
		}
		catch (const std::exception& error)
		{
			fail(id, std::string("the shell failed in ") + method + ": " + error.what());
		}
	}

	/// The benchmark of the engine page (runBenchmark of the bridge): the recording comes from the lobby's site, into the
	/// shell's data, where it stays for the next run of the same address (the page puts the build of the site in it), and
	/// the engine plays it. The call resolves with the result, as the engine page has it, or fails with why there is none.
	void runBenchmark(const std::string& id, const std::string& url, const json& options, const std::string& origin)
	{
		bool idle = false;
		if (!m_benchmarkRuns.compare_exchange_strong(idle, true))
		{
			fail(id, "a benchmark runs already");
			return;
		}
		m_benchmarkStop = false;
		std::thread([this, id, url, options, origin] {
			auto finish = [this, id](const json& result, const std::string& error) {
				m_benchmarkRuns = false;
				if (error.empty())
					reply(id, result);
				else
					fail(id, error);
			};
			const std::string state = view()["state"].get<std::string>();
			if (state != "ready")
			{
				finish(json(), state == "match" ? "not during a match" : "the game is not ready yet");
				return;
			}
			// A file of the lobby's site only: its path, or its whole address at an origin of the lobby.
			const std::vector<std::string> origins = allowedOrigins();
			auto allowed = [&](const std::string& o) { return std::find(origins.begin(), origins.end(), o) != origins.end(); };
			std::string address;
			if (url.size() > 1 && url[0] == '/' && url[1] != '/' && allowed(origin))
				address = origin + url;
			else if ((url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0) && allowed(originOf(url)))
				address = url;
			if (address.empty())
			{
				finish(json(), "the benchmark is a file of the lobby's site, not " + url);
				return;
			}
			const int detail = detailOf(options.is_object() && options.contains("detail") ? options["detail"] : json());
			const std::wstring folder = shell::join(shell::dataFolder(), L"benchmark");
			shell::makeFolders(folder);
			const std::wstring file = shell::join(folder, shell::widen(benchmarkName(address)));
			const std::wstring source = file + L".url";
			std::string kept;
			std::string bytes;
			if (shell::readFile(source, kept) && kept == address && shell::readFile(file, bytes))
				shell::logLine("the benchmark %s: its recording is here from before, %.1f MB", address.c_str(), bytes.size() / 1048576.0);
			else
			{
				shell::logLine("the benchmark %s: its recording comes", address.c_str());
				const shell::HttpResult got = shell::httpGet(address, {}, file, {}, [this] { return m_benchmarkStop.load(); });
				if (m_benchmarkStop)
				{
					finish(json(), "stopped");
					return;
				}
				if (!got.ok() || !shell::readFile(file, bytes))
				{
					finish(json(), "the recording of the benchmark did not come: " + (got.error.empty() ? "status " + std::to_string(got.status) : got.error));
					return;
				}
				shell::writeFile(source, address);
			}
			// WinHTTP asks for no gzip and libsoup unpacks it: the site's file comes as it is.
			if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0x1F && static_cast<unsigned char>(bytes[1]) == 0x8B)
			{
				finish(json(), "the recording of the benchmark came packed with gzip, which the app does not unpack");
				return;
			}
			if (bytes.find("\n#broadcast") == std::string::npos)
			{
				finish(json(), "the file of the benchmark is no recording");
				return;
			}
			if (m_benchmarkStop)
			{
				finish(json(), "stopped");
				return;
			}
			// The rate of the logic that the recording was made at, from its config lines.
			int logicHz = 0;
			const size_t rate = bytes.find("\nlogicFramesPerSecond=");
			if (rate != std::string::npos && rate < bytes.find("\n#broadcast"))
				logicHz = std::atoi(bytes.c_str() + rate + 22);
			m_host->runBenchmark(bytes,
				detail,
				logicHz,
				[this] { return m_benchmarkStop.load(); },
				[this](const json& progress) { emit("benchmarkprogress", progress); },
				[this, finish, detail](const json& engine, const std::string& error) {
					if (!error.empty())
					{
						finish(json(), error);
						return;
					}
					const json result = benchmarkResult(engine, detail);
					shell::logLine("the benchmark: %s", result["text"].get<std::string>().c_str());
					emit("benchmarkresult", result);
					finish(result, "");
				});
			// Stopped while the engine took it.
			if (m_benchmarkStop)
				m_host->stopBenchmark();
		}).detach();
	}

	/// The result of a benchmark as the engine page gives it: what the engine measured, and what the page adds, what drew it,
	/// the detail (its level, -1 the player's), the build.
	json benchmarkResult(const json& engine, int detail)
	{
		json result = engine;
		for (const char* none : { "gpuMs", "drawsPerFrame", "uploadKBPerFrame", "engineMsPerFrame" })
			result[none] = nullptr;
		if (!result.contains("gpu") || !result["gpu"].is_string() || result["gpu"].get<std::string>().empty())
			result["gpu"] = "?";
		result["renderer"] = RENDERER;
		result["browser"] = std::string("the app on ") + (SYSTEM_NAME != nullptr ? SYSTEM_NAME
			: std::string(PLATFORM) == "linux" ? "Linux" : std::string(PLATFORM) == "android" ? "Android" : "Windows");
		result["detail"] = detail >= 0 && detail <= 3 ? DETAIL_NAMES[detail] : "of the player";
		result["page"] = std::string("native-") + PLATFORM;
		// The commit of the engine, as it says it, or as the shell got it.
		if (result.value("engine", std::string()).empty())
			result["engine"] = m_host->launch().build;
		result["build"] = json{ { "short", result.value("engine", std::string()) }, { "uncommitted", false }, { "branch", "" } };
		result["text"] = benchmarkText(result);
		return result;
	}

	/// The logs of a report: the tails of the engine's output and of the shell's log, and the log of the benchmark's match
	/// for one of the benchmark; without the tickets of the matches.
	json reportLogs(const std::string& reason)
	{
		auto tail = [](const std::wstring& path) {
			std::string text;
			if (!shell::readFile(path, text))
				return std::string();
			const size_t limit = 512 * 1024;
			if (text.size() > limit)
				text = text.substr(text.size() - limit);
			return validUtf8(withoutTokens(text));
		};
		json logs = { { "engine", tail(shell::join(shell::dataFolder(), L"engine-out.log")) }, { "shell", tail(shell::join(shell::dataFolder(), L"shell.log")) } };
		if (reason == "benchmark")
			logs["match"] = tail(shell::join(shell::join(shell::dataFolder(), L"tickets"), L"benchmark.cfg.log"));
		return logs;
	}

	json gameFolder()
	{
		std::lock_guard<std::mutex> lock(m_lock);
		return json{ { "folder", shell::narrow(m_game.zeroHour) }, { "generals", shell::narrow(m_game.generals) }, { "language", m_game.language },
			{ "source", m_game.source }, { "found", !m_game.zeroHour.empty() }, { "error", m_folderError } };
	}

	/// The engine on another game (the room's): its archives are brought while the engine runs on, then it starts again
	/// with them. The game it runs, or is being prepared, is kept. Not during a match.
	void useGame(const std::string& id, const json& wanted)
	{
		GameChoice choice;
		choice.id = wanted.is_object() ? wanted.value("id", std::string()) : "";
		choice.kind = wanted.is_object() ? wanted.value("kind", std::string()) : "";
		choice.index = wanted.is_object() ? wanted.value("index", std::string()) : "";
		choice.name = wanted.is_object() ? wanted.value("name", choice.id) : choice.id;
		const bool web = choice.index.rfind("https://", 0) == 0 || choice.index.rfind("http://", 0) == 0;
		if (choice.id.empty() || (choice.kind != "patch" && choice.kind != "mod" && choice.kind != "none") || (choice.kind == "mod" && !web)
			|| (!choice.index.empty() && !web))
		{
			fail(id, "useGame takes { id, kind: 'patch' | 'mod' | 'none', index: the address of its index }");
			return;
		}
		const std::string state = m_host->view()["state"].get<std::string>();
		if (state == "match")
		{
			fail(id, "The game cannot change during a match.");
			return;
		}
		{
			std::lock_guard<std::mutex> lock(m_lock);
			const bool same = m_choice.id == choice.id && m_choice.kind == choice.kind && m_choice.index == choice.index;
			if (same && m_preparing)
			{
				m_waiting.push_back(id);
				return;
			}
			if (same && (state == "ready" || state == "loading"))
			{
				reply(id, json{ { "build", m_host->launch().build }, { "kept", true }, { "game", gameOfView() } });
				return;
			}
			shell::logLine("the engine goes to the game %s (%s%s%s)", choice.id.c_str(), choice.kind.c_str(), choice.index.empty() ? "" : ", ",
				choice.index.c_str());
			// The view says loading from now: the engine that runs is of the game before.
			m_choice = choice;
			m_preparing = true;
			m_gameError = nullptr;
		}
		prepare(id, true);
	}

	/// Finds the game, brings the archives of the game chosen and the engine of the site's build, and starts the engine; a
	/// call of the page that resolves once the engine starts (ready follows as an event), or with untilReady once it is up
	/// with the game (useGame). A preparation that runs ends for this one: its call fails.
	void prepare(const std::string& id, bool untilReady = false)
	{
		const uint64_t mine = ++m_choices;
		const shell::Cancelled cancelled = [this, mine] { return m_choices != mine; };
		emit("state", json::object());
		std::thread([this, id, mine, cancelled, untilReady] {
			// However it ends: once the last preparation asked for has ended, the view says the engine's own state again.
			struct Ended
			{
				LobbyShell* shell;
				uint64_t mine;
				~Ended()
				{
					if (shell->m_choices == mine)
					{
						shell->m_choicesDone = mine;
						shell->emit("state", json::object());
					}
				}
			} ended{ this, mine };
			std::unique_lock<std::mutex> turn(m_prepareTurn);
			std::vector<std::string> calls = { id };
			// The answer to its call, and to those that asked for the same game meanwhile.
			auto answer = [&](const json* result, const std::string& error) {
				{
					std::lock_guard<std::mutex> lock(m_lock);
					if (!cancelled())
					{
						calls.insert(calls.end(), m_waiting.begin(), m_waiting.end());
						m_waiting.clear();
					}
				}
				// The last preparation asked for has its end: the page has the engine's state before the answer.
				if (!cancelled())
				{
					m_choicesDone = mine;
					emit("state", json::object());
				}
				for (const std::string& call : calls)
				{
					if (result != nullptr)
						reply(call, *result);
					else
						fail(call, error);
				}
			};
			if (cancelled())
			{
				answer(nullptr, "replaced by another game");
				return;
			}
			m_preparing = true;
			std::string engineUrl, patchUrl;
			GameChoice choice;
			{
				std::lock_guard<std::mutex> lock(m_lock);
				engineUrl = m_engineUrl;
				patchUrl = m_patchUrl;
				choice = m_choice;
				m_folderError.clear();
				m_engineError.clear();
			}
			// The game and the engine that ran before, when a game that cannot be had leaves them running.
			const bool running = m_host->view()["state"] == "ready";
			// A game of useGame that cannot be had: the view says why until another is asked for, and an event tells it.
			auto gameFailed = [&](const std::string& message) {
				if (!untilReady)
					return;
				{
					std::lock_guard<std::mutex> lock(m_lock);
					m_gameError = json{ { "id", choice.id }, { "name", choice.name }, { "message", message } };
				}
				emit("gamefailed", json{ { "id", choice.id }, { "message", message } });
			};
			shell::GameFolder game = shell::findGame(gameOverride.empty() ? m_settings.gameFolder : gameOverride);
			// The macOS app's engine has no registry that names the folder of Generals: the shell must have found it, in
			// ZH_Generals of the game folder (as Steam has it) or beside it (as the EA app has it).
			const bool noGenerals = std::string(PLATFORM) == "macos" && !game.zeroHour.empty() && game.generals.empty();
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_game = game;
				if (game.zeroHour.empty())
					m_folderError = std::string(PLATFORM) == "android"
						? "Command & Conquer Generals Zero Hour is not in the app yet. Choose your zip of its folder (with ZH_Generals), "
						  "or open the zip with the app."
						: std::string(PLATFORM) == "macos"
						? "Command & Conquer Generals Zero Hour was not found. Choose its folder (with ZH_Generals), or a zip of that "
						  "folder made without compression, as for a phone: zip -0 -r ZeroHour.zip <the folder>."
						: "Command & Conquer Generals Zero Hour was not found. Choose its folder.";
				else if (noGenerals)
					m_folderError = NO_GENERALS;
			}
			if (game.zeroHour.empty() || noGenerals)
			{
				if (noGenerals)
					shell::logLine("Zero Hour in %s, and no Generals found", shell::narrow(game.zeroHour).c_str());
				else
					shell::logLine("no Zero Hour found");
				m_preparing = false;
				emit("state", json::object());
				answer(nullptr, "no game folder");
				return;
			}
			shell::logLine("Zero Hour (%s) of %s in %s, Generals in %s", game.language.c_str(), game.source.c_str(), shell::narrow(game.zeroHour).c_str(),
				game.generals.empty() ? "(the registry)" : shell::narrow(game.generals).c_str());
			m_view.dispatch([this] { mapGameFiles(); });
			// The user data first: the mods are kept there, beside the settings.
			shell::EngineLaunch launch;
			bool inGame = false;
			if (userDataOverride.empty())
				launch.userData = shell::chooseUserDataFolder(game, inGame);
			else
				shell::useUserDataFolder(launch.userData = userDataOverride);
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_userData = launch.userData;
				m_userDataInGame = inGame;
			}
			shell::logLine("the settings of the game are kept in %s", shell::narrow(launch.userData).c_str());
			shell::migrateModArchives();
			std::string file;
			std::string stage = "download";
			int64_t last = 0;
			auto loadProgress = [&](uint64_t bytes, uint64_t total) {
				const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
				if (now - last < 250 && bytes != total)
					return;
				last = now;
				emit("loadprogress", json{ { "stage", stage }, { "bytes", bytes }, { "totalBytes", total }, { "file", file } });
			};
			auto progress = [&](uint64_t bytes, uint64_t) { loadProgress(bytes, 0); };
			std::string error;
			std::wstring gameFiles;
			std::string version;
			if (choice.kind == "patch")
			{
				file = "Community Patch";
				const std::string index = choice.index.empty() ? patchUrl : choice.index;
				gameFiles = index.empty() ? std::wstring() : shell::preparePatch(index, game.language, progress, error, cancelled);
			}
			else if (choice.kind == "mod")
			{
				shell::ModFolder mod;
				if (shell::prepareMod(choice.index, choice.id, [&](const std::string& what, uint64_t bytes, uint64_t total, const std::string& name) {
						stage = what;
						file = name;
						loadProgress(bytes, total);
					}, cancelled, mod, error))
				{
					gameFiles = mod.folder;
					version = mod.version;
				}
				stage = "download";
			}
			std::wstring exe;
			std::string commit = "local";
			if (error.empty() && !cancelled())
			{
				file = "engine";
				if (!localEngine.empty())
					exe = shell::widen(localEngine);
				else
					exe = shell::prepareEngine(engineUrl, progress, commit, error, cancelled);
			}
			if (cancelled())
			{
				shell::logLine("the game %s is not prepared further: another was asked for", choice.id.c_str());
				m_preparing = false;
				answer(nullptr, "replaced by another game");
				return;
			}
			if (error.empty() && exe.empty())
				error = "no engine";
			if (error.empty() && !shell::findEngineRunner(game, launch.runner, launch.environment, error))
				shell::logLine("nothing runs the engine: %s", error.c_str());
			if (!error.empty())
			{
				shell::logLine("the engine cannot start with %s: %s", choice.id.c_str(), error.c_str());
				// An engine that runs another game goes on with it, and the game of the call is not taken.
				if (running && choice.kind == "mod")
				{
					{
						std::lock_guard<std::mutex> lock(m_lock);
						m_choice = previousChoice();
					}
					m_preparing = false;
					gameFailed(error);
					emit("state", json::object());
					answer(nullptr, error);
					return;
				}
				{
					std::lock_guard<std::mutex> lock(m_lock);
					m_engineError = error;
				}
				m_preparing = false;
				gameFailed(error);
				emit("crashed", json{ { "message", error } });
				answer(nullptr, error);
				return;
			}
			emit("loadprogress", json{ { "stage", "starting" }, { "bytes", 0 }, { "totalBytes", 0 }, { "file", "" } });
			launch.exe = exe;
			launch.zeroHour = game.zeroHour;
			launch.patch = gameFiles;
			int screenWidth = 0, screenHeight = 0;
			m_window.screenSize(screenWidth, screenHeight);
			launch.width = width > 0 ? width : screenWidth;
			launch.height = height > 0 ? height : screenHeight;
			launch.logicHz = m_host->launch().logicHz;
			launch.build = commit;
			launch.extraArgs = engineArgs;
			// The macOS app's engine takes Generals from ZH_Generals of the game folder by itself, and from another folder
			// by its name.
			if (std::string(PLATFORM) == "macos" && !game.generals.empty() && game.generals != shell::join(game.zeroHour, L"ZH_Generals"))
			{
				launch.extraArgs.push_back(L"--generals");
				launch.extraArgs.push_back(game.generals);
			}
			launch.parentWindow = separateWindow ? std::string() : m_window.engineParent();
			json result;
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_choice.version = version;
				m_started = m_choice;
				result = json{ { "build", commit }, { "kept", false }, { "game", gameOfView() } };
			}
			m_preparing = false;
			m_host->start(launch);
			if (untilReady)
			{
				// The engine loads the game's data: ready with its checksum, or it fails, or another game is asked for.
				std::string state = "loading";
				for (int waited = 0; waited < 3000 && !cancelled(); ++waited)
				{
					state = m_host->view()["state"].get<std::string>();
					if (state != "loading")
						break;
					shell::sleepMs(100);
				}
				if (cancelled())
				{
					answer(nullptr, "replaced by another game");
					return;
				}
				if (state != "ready")
				{
					const std::string message = m_host->view().value("error", std::string());
					const std::string failed = "The engine did not come up with " + choice.name + (message.empty() ? "" : ": " + message);
					gameFailed(failed);
					answer(nullptr, failed);
					return;
				}
				std::lock_guard<std::mutex> lock(m_lock);
				m_gameError = nullptr;
				result["dataChecksum"] = m_host->view()["dataChecksum"];
			}
			answer(&result, "");
		}).detach();
	}

	/// The game the engine was last started with: the one to go back to when another cannot be had.
	GameChoice m_started;
	GameChoice previousChoice() const { return m_started; }

	void chooseGameFolder(const std::string& id)
	{
		const std::wstring chosen = m_window.chooseFolder(L"The folder of Command & Conquer Generals Zero Hour");
		if (chosen.empty())
		{
			// No choice, or one that the window itself found to be no game (the macOS app: a zip that is none).
			const std::string problem = m_window.chooseProblem();
			if (!problem.empty())
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_folderError = problem;
			}
			reply(id, gameFolder());
			return;
		}
		if (!shell::isZeroHourFolder(chosen))
		{
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_folderError = "This folder holds no Zero Hour: INIZH.big and WindowZH.big are not there.";
			}
			reply(id, gameFolder());
			return;
		}
		// The macOS app: a folder of Zero Hour whose Generals the shell does not find is no game yet (prepare).
		if (std::string(PLATFORM) == "macos" && shell::findGame(chosen).generals.empty())
		{
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_folderError = NO_GENERALS;
			}
			reply(id, gameFolder());
			return;
		}
		m_settings.gameFolder = chosen;
		m_settings.save();
		gameOverride.clear();
		shell::logLine("the player chose the game folder %s", shell::narrow(chosen).c_str());
		prepare(id);
	}

	/// The files of the game for the page, read only (the previews of the maps).
	void mapGameFiles()
	{
		shell::GameFolder game;
		{
			std::lock_guard<std::mutex> lock(m_lock);
			game = m_game;
		}
		m_window.mapGameFiles(game);
	}

	/// readGameFile of the engine page: MapsZH.big of Zero Hour, generals/INI.big of Generals.
	json gameFileUrl(std::string path)
	{
		std::replace(path.begin(), path.end(), '\\', '/');
		if (path.empty() || path.find("..") != std::string::npos || path[0] == '/' || path.find(':') != std::string::npos)
			return nullptr;
		std::lock_guard<std::mutex> lock(m_lock);
		if (path.rfind("generals/", 0) == 0)
		{
			if (m_game.generals.empty())
				return nullptr;
			return m_window.gameFilesBase("generals") + path.substr(9);
		}
		if (path.rfind("zh/", 0) == 0)
			path = path.substr(3);
		if (m_game.zeroHour.empty() || !shell::fileExists(shell::join(m_game.zeroHour, shell::widen(path))))
			return nullptr;
		return m_window.gameFilesBase("zh") + path;
	}

	void raise(shell::EngineHost::Window what) { m_window.place(what); }

#ifdef __ANDROID__
public:
	/// TheSuperHackers @feature tedovichka 15/11/2026 The Android app: the player's zip of the game is the game folder now,
	/// read in place (android/common/GameZip.h; chooseGameFolder starts the system's picker of one file for it): the engine
	/// starts again on it, as on a folder chosen on the desktop.
	void gameImported()
	{
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_folderError.clear();
		}
		shell::logLine("the player's zip of the game is the game folder %s now, read in place", shell::narrow(gameOverride).c_str());
		prepare(std::string());
	}
#endif
};

} // namespace

#ifdef __ANDROID__
namespace
{
std::unique_ptr<LobbyShell> theAndroidApp;
} // namespace

/// The player's zip of the game is in the app's storage (android/shell/AndroidShell.cpp), on the shell's thread.
void androidGameImported()
{
	if (theAndroidApp)
		theAndroidApp->gameImported();
}

// TheSuperHackers @feature tedovichka 15/11/2026 The app for Android (android/shell/AndroidShell.cpp): the shell set up once
// for the app's Activity, as runShell sets it up, whose looper then runs it; it lives as long as the app's process. Its
// engine is the one in the APK, its game the copy in the app's storage, its user data beside it. The app updates by its
// APK, through the system's installer, never by itself.
void startAndroidShell(webview::webview& view, const std::string& url, const std::wstring& game, const std::wstring& userData,
	int width, int height, bool debug)
{
	static std::unique_ptr<NativeWindow> window;
	static std::unique_ptr<SelfUpdate> update;
	std::unique_ptr<LobbyShell>& app = theAndroidApp;
	if (app)
	{
		// The Activity made again in the same process: its new WebView gets the lobby, the engine goes on.
		app->setUpWebView();
		view.navigate(url);
		return;
	}
	shell::logOpen(shell::join(shell::dataFolder(), L"shell.log"));
	shell::logLine("Commanders Online, the app for Android %s; the lobby at %s", *shell::shellVersion() != 0 ? shell::shellVersion() : "of no commit",
		url.c_str());
	window = makeNativeWindow(view);
	app.reset(new LobbyShell(view, *window, url, debug));
	app->localEngine = "libcommanders.so";
	app->gameOverride = game;
	app->userDataOverride = userData;
	app->width = width;
	app->height = height;
	app->bind();
	view.init(bridgeScript(app->allowedOrigins()));
	app->setUpWebView();
	update.reset(new SelfUpdate(view, originOf(url), url, {}, [](const json& state) { app->setUpdate(state); }));
	app->checkUpdate = update->laterCheck();
	update->start(true, std::string());
}
#endif

int runShell(const std::vector<std::wstring>& args)
{
	// For the shell this one may replace (SelfUpdate.cpp): the version of this program into the file, and nothing more of it
	// runs, no log and no window, so that a program that does not start on the player's system never replaces one that does.
	if (args.size() == 2 && args[0] == L"--write-version")
		return shell::writeFile(args[1], shell::shellVersion()) ? 0 : 2;
	std::string url = DEFAULT_URL;
	std::string engine;
	std::wstring game;
	std::vector<std::wstring> engineArgs;
#ifdef SHELL_TEST_HOOKS
	std::wstring screenshotPath;
	int screenshotSeconds = 0;
	std::wstring testScript;
#endif
	std::wstring userData;
	std::string tunnelOrigin;
	std::wstring tunnelKeyFile;
	int width = 0;
	int height = 0;
	bool debug = false;
	bool separateWindow = false;
	bool noUpdate = false;
	std::string updatedFrom;
	for (size_t i = 0; i < args.size(); ++i)
	{
		const std::wstring& a = args[i];
		const bool more = i + 1 < args.size();
		if (a == L"--url" && more)
			url = shell::narrow(args[++i]);
		else if (a == L"--no-update")
			noUpdate = true;
		else if (a == L"--updated-from" && more)
			updatedFrom = shell::narrow(args[++i]);
		else if (a == L"--engine" && more)
			engine = shell::narrow(args[++i]);
		else if (a == L"--game" && more)
			game = args[++i];
		else if (a == L"--engine-args" && more)
		{
			// More arguments of the engine, separated by spaces.
			const std::wstring more = args[++i];
			size_t start = 0;
			while (start < more.size())
			{
				const size_t end = more.find(L' ', start);
				const std::wstring part = more.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
				if (!part.empty())
					engineArgs.push_back(part);
				if (end == std::wstring::npos)
					break;
				start = end + 1;
			}
		}
		else if (a == L"--resolution" && more)
			std::swscanf(args[++i].c_str(), L"%dx%d", &width, &height);
		else if (a == L"--debug")
			debug = true;
		else if (a == L"--separate-window")
			separateWindow = true;
		else if (a == L"--user-data" && more)
			userData = args[++i];
		else if (a == L"--tunnel-origin" && more)
			tunnelOrigin = shell::narrow(args[++i]);
		else if (a == L"--tunnel-key-file" && more)
			tunnelKeyFile = args[++i];
#ifdef SHELL_TEST_HOOKS
		// Only the suite's build (CommandersOnline-test.exe, native/buildhost/test) has these: a script from a file in the
		// page and pictures of the window are what antivirus heuristics look for in spyware, so the exe of the site has no
		// code for them.
		else if (a == L"--test-script" && more)
			testScript = args[++i];
		else if (a == L"--screenshot" && i + 2 < args.size())
		{
			screenshotPath = args[++i];
			screenshotSeconds = std::stoi(shell::narrow(args[++i]));
		}
#endif
	}
	// A shell that an update started goes on with the log of the one it replaced, which tells the update.
	shell::logOpen(shell::join(shell::dataFolder(), L"shell.log"), !updatedFrom.empty());
	shell::logLine("Commanders Online, the shell of the native client %s; the lobby at %s", *shell::shellVersion() != 0 ? shell::shellVersion() : "of no commit",
		url.c_str());
	bool restart = false;
	try
	{
		webview::webview view(debug, nullptr);
		view.set_size(1280, 800, WEBVIEW_HINT_NONE);
		view.set_title("Commanders Online");
		std::unique_ptr<NativeWindow> window = makeNativeWindow(view);
		LobbyShell app(view, *window, url, debug);
		app.localEngine = engine;
		app.gameOverride = game;
		app.engineArgs = engineArgs;
		app.userDataOverride = userData;
		// The key of a stand's gate for the requests of the update too, when the tunnel goes to the lobby's site.
		std::vector<std::pair<std::string, std::string>> siteHeaders;
		if (!tunnelOrigin.empty())
		{
			// The key of the gate, read from its file: never on the command line, where ps shows it, nor in the log.
			std::vector<std::pair<std::string, std::string>> headers;
			std::string key;
			if (!tunnelKeyFile.empty() && shell::readFile(tunnelKeyFile, key))
			{
				while (!key.empty() && (key.back() == '\n' || key.back() == '\r' || key.back() == ' '))
					key.pop_back();
				headers.emplace_back("X-Staging-Key", key);
			}
			app.setTunnel(tunnelOrigin, headers);
			shell::logLine("the tunnel of the matches goes to %s%s", tunnelOrigin.c_str(), headers.empty() ? "" : ", with the key of its gate");
			if (originOf(tunnelOrigin) == originOf(url))
				siteHeaders = headers;
		}
		app.width = width;
		app.height = height;
		app.separateWindow = separateWindow;
		app.bind();
		view.init(bridgeScript(app.allowedOrigins()));
#ifdef SHELL_TEST_HOOKS
		// Tests: a script of the run in the lobby page after the bridge, which drives the page (native/buildhost/test).
		std::string script;
		if (!testScript.empty() && shell::readFile(testScript, script))
			view.init(script);
#endif
		app.setUpWebView();
		// The lobby once the site said its version of the app, or the new version in this one's place (SelfUpdate.h).
		SelfUpdate update(view, originOf(url), url, siteHeaders, [&app](const json& state) { app.setUpdate(state); });
		app.checkUpdate = update.laterCheck();
		update.start(noUpdate, updatedFrom);
#ifdef SHELL_TEST_HOOKS
		if (!screenshotPath.empty())
		{
			std::thread([&view, &app, screenshotPath, screenshotSeconds] {
				for (int n = 0;; ++n)
				{
					shell::sleepMs(screenshotSeconds * 1000);
					const std::wstring path = screenshotPath + L"." + std::to_wstring(n) + L".png";
					view.dispatch([&app, path] { app.screenshot(path); });
				}
			}).detach();
		}
#endif
		view.run();
		restart = update.restartWanted();
		if (restart)
			window->closeBrowser();
	}
	catch (const std::exception& error)
	{
		shell::logLine("the window of the lobby failed: %s", error.what());
		showFatal(std::string("The window of the lobby could not open: ") + error.what());
		return 1;
	}
	if (restart)
	{
		// The new version, with the arguments of this one; it goes on with this log.
		std::vector<std::wstring> again;
		for (size_t i = 0; i < args.size(); ++i)
		{
			if (args[i] == L"--updated-from")
				++i;
			else
				again.push_back(args[i]);
		}
		again.push_back(L"--updated-from");
		again.push_back(shell::widen(shell::shellVersion()));
		std::string error;
		if (shell::restartShell(again, error))
			return 0;
		// The version of before back in its place: the next start of the app is the one that ran, which tries again.
		std::string undone;
		if (shell::undoUpdate(undone))
			shell::logLine("the update: %s; the app ends with the version of before in its place", error.c_str());
		else
			shell::logLine("the update: %s; the app ends, and the version of before cannot go back (%s)", error.c_str(), undone.c_str());
		return 1;
	}
	shell::logLine("the shell ends");
	return 0;
}
