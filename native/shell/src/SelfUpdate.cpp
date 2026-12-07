// The shell updates itself: SelfUpdate.h. Every step goes into shell.log, as "the update: ...".
#include "SelfUpdate.h"

#include "Platform.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>

using nlohmann::json;

#ifndef SHELL_COMMIT
#define SHELL_COMMIT ""
#endif

const char* shell::shellVersion()
{
	return SHELL_COMMIT;
}

/// What the threads of the update share with the window, which they reach only while it is open.
struct UpdateState
{
	std::mutex lock;
	bool closing = false; ///< The window closed (under lock)
	webview::webview* view = nullptr;
	std::string site;
	std::string lobbyUrl;
	std::vector<std::pair<std::string, std::string>> headers;
	std::function<void(const json&)> tell;
	std::atomic<bool> off{ false }; ///< No update in this run: --no-update, a build of no commit, another start has the lock
	std::string updatedFrom;
	std::atomic<bool> decided{ false };    ///< The lobby came, or an update took the window
	std::atomic<bool> restart{ false };    ///< A new version is in place, which runShell starts
	std::atomic<bool> installing{ false }; ///< The files of the app change: the end of the window waits for it
	std::atomic<bool> checking{ false };   ///< A check while the shell runs
	std::atomic<int> running{ 0 };         ///< Threads of the update
	bool lobbyShown = false;               ///< Of the window's thread
	std::string toldVersion;               ///< What the page was told last (under lock)
	std::string toldStatus;
};

namespace
{

using State = std::shared_ptr<UpdateState>;

#ifdef _WIN32
const char* const PLATFORM = "windows";
const char* const APP_KEY = "windows";
#else
const char* const PLATFORM = "linux";
// The bundle for Linux is under a key that the apps of before 13 Nov 2026 do not read (index.json of make-kit.sh): their
// download of it hung (downloadInPieces), so they now find no file for them, open the lobby at once, and the lobby tells
// their player to download the new version (UpdateBanner.tsx).
const char* const APP_KEY = "linux-app";
#endif

/// A piece of the download of a new version: a request of its own, on a connection of its own (downloadInPieces).
const uint64_t PIECE_BYTES = 16ull * 1024 * 1024;

/// How long the lobby waits at the start for the site's answer: then it comes, and the update waits for the next start.
const int INDEX_WAIT_MS = 10000;

const char* const RETRY = "It tries again at its next start.";
const char* const BY_HAND = "Download the new version from the site.";
const char* const LATER = "A new version of the app is ready: restart the app to install it.";

/// The window while the shell updates itself: the progress of the download.
const char* const UPDATE_PAGE = R"HTML(<!doctype html><html><head><meta charset="utf-8"><title>Commanders Online</title><style>
html, body { height: 100%; margin: 0; }
body { display: flex; align-items: center; justify-content: center; background: #14171c; color: #e6e8eb; font: 15px/1.5 "Segoe UI", system-ui, sans-serif; }
.box { width: 420px; }
h1 { font-size: 20px; font-weight: 600; margin: 0 0 14px; }
.bar { height: 8px; border-radius: 4px; background: #262b33; overflow: hidden; }
.bar div { height: 100%; width: 0; background: #2f6fd6; }
p { margin: 10px 0 0; color: #9aa3ad; }
</style></head><body><div class="box"><h1>Updating Commanders Online</h1><div class="bar"><div id="bar"></div></div><p id="text"></p></div>
<script>
window.updateProgress = (done, total, text) => {
  document.getElementById('bar').style.width = (total > 0 ? Math.min(100, (done * 100) / total) : 0) + '%';
  document.getElementById('text').textContent = text;
};
</script></body></html>)HTML";

/// A commit as git names it: 7 to 40 hex digits, and nothing more (not <commit>-dirty).
bool isCommit(const std::string& text)
{
	return text.size() >= 7 && text.size() <= 40 && text.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

/// The same commit: the shorter is the start of the other (the index has 8 digits).
bool sameCommit(const std::string& a, const std::string& b)
{
	return isCommit(a) && isCommit(b) && shell::compareNoCase(a, b, std::min(a.size(), b.size())) == 0;
}

int64_t nowMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/// What the site offers for this system: { version, <system>: { file, size, sha256 } } of its /download/index.json.
struct Offer
{
	std::string version;
	std::string file;
	uint64_t size = 0;
	std::string sha256;
	std::string url;
};

bool readOffer(const std::string& site, const shell::HttpResult& index, Offer& offer, std::string& why)
{
	if (!index.ok())
	{
		why = !index.error.empty() ? index.error : "status " + std::to_string(index.status);
		return false;
	}
	const json parsed = json::parse(index.body, nullptr, false);
	if (!parsed.is_object() || !parsed.contains("version") || !parsed["version"].is_string())
	{
		why = "an index without a version";
		return false;
	}
	offer.version = parsed["version"].get<std::string>();
	const char* const key = parsed.contains(APP_KEY) ? APP_KEY : PLATFORM;
	const json entry = parsed.contains(key) ? parsed[key] : json();
	if (!entry.is_object() || !entry.contains("file") || !entry["file"].is_string() || !entry.contains("sha256") || !entry["sha256"].is_string()
		|| !entry.contains("size") || !entry["size"].is_number_integer())
	{
		why = std::string("no file for ") + PLATFORM + " in the index of " + offer.version;
		return false;
	}
	offer.file = entry["file"].get<std::string>();
	offer.sha256 = entry["sha256"].get<std::string>();
	const int64_t size = entry["size"].get<int64_t>();
	offer.size = size > 0 ? static_cast<uint64_t>(size) : 0;
	const char* const plain = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
	if (offer.file.empty() || offer.file[0] == '.' || offer.file.find_first_not_of(plain) != std::string::npos || offer.size == 0
		|| offer.sha256.size() != 64 || offer.sha256.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
	{
		why = "a broken entry for " + std::string(PLATFORM) + ": " + entry.dump();
		return false;
	}
	offer.url = site + "/download/" + offer.file;
	return true;
}

/// A file of the site that cannot be the app's next version: its program does not start on this system, or it is of
/// another version than the index says (a kit that put the wrong file there). It is not downloaded again until the site
/// offers another.
std::wstring refusedPath() { return shell::join(shell::dataFolder(), L"update-refused.json"); }

bool refusedBefore(const Offer& offer)
{
	std::string text;
	if (!shell::readFile(refusedPath(), text))
		return false;
	const json refused = json::parse(text, nullptr, false);
	return refused.is_object() && refused.value("version", std::string()) == offer.version && refused.value("sha256", std::string()) == offer.sha256;
}

void refuse(const Offer& offer, const std::string& why)
{
	shell::replaceFile(refusedPath(), json{ { "version", offer.version }, { "sha256", offer.sha256 }, { "why", why } }.dump(1));
}

/// A site the app takes its program from: https, or a stand on this machine (as the bridge's origins).
bool trustedSite(const std::string& site)
{
	return site.rfind("https://", 0) == 0 || site.rfind("http://127.0.0.1:", 0) == 0 || site.rfind("http://localhost:", 0) == 0;
}

bool closingOf(const State& state)
{
	std::lock_guard<std::mutex> lock(state->lock);
	return state->closing;
}

/// Something for the window's thread, while the window is open.
void onWindow(const State& state, std::function<void()> action)
{
	std::lock_guard<std::mutex> lock(state->lock);
	if (state->closing)
		return;
	state->view->dispatch([state, action] {
		if (!closingOf(state))
			action();
	});
}

/// The lobby in the window, once.
void showLobby(const State& state)
{
	state->decided = true;
	onWindow(state, [state] {
		if (state->lobbyShown)
			return;
		state->lobbyShown = true;
		state->view->navigate(state->lobbyUrl);
	});
}

/// The progress in the window.
void say(const State& state, uint64_t done, uint64_t total, const std::string& text)
{
	const std::string js = "window.updateProgress && window.updateProgress(" + std::to_string(done) + ", " + std::to_string(total) + ", "
		+ json(text).dump() + ")";
	onWindow(state, [state, js] { state->view->eval(js); });
}

/// The page's line of an update: "failed" (the app goes on with its version) or "later" (at the next start). A failure is
/// what the page keeps of a version: a check while the shell runs does not make it "later".
void tellPage(const State& state, const char* status, const Offer& offer, const std::string& message)
{
	std::lock_guard<std::mutex> lock(state->lock);
	if (state->closing || (state->toldVersion == offer.version && (state->toldStatus == status || state->toldStatus == "failed")))
		return;
	state->toldVersion = offer.version;
	state->toldStatus = status;
	state->tell(json{ { "status", status }, { "version", offer.version }, { "current", shell::shellVersion() }, { "url", offer.url }, { "message", message } });
}

/// No update: why into the log, a line for the page (reason, and what the player can do), and the lobby.
void fail(const State& state, const Offer& offer, const std::string& why, const std::string& reason, const char* advice)
{
	shell::logLine("the update: the shell %s cannot update itself to %s: %s; it goes on with its version", shell::shellVersion(), offer.version.c_str(),
		why.c_str());
	tellPage(state, "failed", offer, "The app could not update itself: " + reason + "." + (*advice != 0 ? std::string(" ") + advice : std::string()));
	showLobby(state);
}

/// The new version in pieces of 16 MiB, each a request of its own for its bytes (Range) on a connection of its own. The
/// libsoup of the Linux bundle (3.0.7) stops reading an answer over HTTP/2 once the 32 MiB of the window of its connection
/// are used, a window it never opens again: the site behind Cloudflare answers over HTTP/2, the bundle is 80 MB, and every
/// update hung at 32 MiB until the socket timed out after two minutes, at every start of the app, which went on with its
/// old version (13 Nov 2026). A site that sends the whole file for the first piece (no Range) gives it at once.
shell::HttpResult downloadInPieces(const State& state, const Offer& offer, const std::wstring& file, const shell::Progress& progress,
	const shell::Cancelled& closing)
{
	shell::HttpResult result;
	const std::wstring part = file + L".part";
	FILE* out = std::fopen(shell::narrow(part).c_str(), "wb");
	if (out == nullptr)
	{
		result.error = "cannot write " + shell::narrow(part);
		return result;
	}
	uint64_t done = 0;
	while (done < offer.size && result.error.empty())
	{
		const uint64_t last = std::min(offer.size, done + PIECE_BYTES) - 1;
		std::vector<std::pair<std::string, std::string>> headers = state->headers;
		headers.emplace_back("Range", "bytes=" + std::to_string(done) + "-" + std::to_string(last));
		uint64_t got = 0;
		bool whole = false;
		const uint64_t from = done;
		const shell::HttpResult piece = shell::httpGet(offer.url, [&](uint64_t, uint64_t) {
			if (progress)
				progress(from + got, offer.size);
		}, L"", headers, closing, [&](int status, const char* data, size_t size) {
			// 206: the bytes asked for; 200: the whole file, which only the first piece may take.
			if (status == 200 && from == 0)
				whole = true;
			else if (status != 206)
				return false;
			got += size;
			return std::fwrite(data, 1, size, out) == size;
		});
		if (!piece.ok())
		{
			result = piece;
			if (result.error.empty())
				result.error = "status " + std::to_string(piece.status);
			break;
		}
		done += got;
		if (whole)
			break;
		if (got != last - from + 1)
		{
			result.error = "a piece of " + std::to_string(got) + " bytes, not " + std::to_string(last - from + 1) + ", from byte " + std::to_string(from);
			break;
		}
	}
	std::fclose(out);
	if (result.error.empty())
	{
		result.status = 200;
		if (!shell::renameFile(part, file))
			result.error = "cannot put " + shell::narrow(part) + " in place";
	}
	if (!result.error.empty())
		shell::deleteFile(part);
	return result;
}

/// The download of the new version, its check, its install and the restart, while the window shows its progress.
void update(const State& state, const Offer& offer)
{
	const shell::Cancelled closing = [state] { return closingOf(state); };
	std::wstring download;
	std::string error;
	if (!shell::updateDownloadPath(download, error))
	{
		fail(state, offer, error, error, BY_HAND);
		return;
	}
	shell::logLine("the update: the shell %s updates itself to %s: %s into %s", shell::shellVersion(), offer.version.c_str(), offer.url.c_str(),
		shell::narrow(download).c_str());
	onWindow(state, [state] { state->view->set_html(UPDATE_PAGE); });
	const int64_t started = nowMs();
	int64_t lastSaid = 0;
	uint64_t lastTenth = 0;
	const shell::Progress progress = [&](uint64_t bytes, uint64_t total) {
		total = total != 0 ? total : offer.size;
		if (total > 0 && bytes * 10 / total > lastTenth)
		{
			lastTenth = bytes * 10 / total;
			shell::logLine("the update: %llu of %llu bytes", static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(total));
		}
		const int64_t now = nowMs();
		if (now - lastSaid < 200 && bytes != total)
			return;
		lastSaid = now;
		char text[64];
		std::snprintf(text, sizeof(text), "%.1f of %.1f MB", bytes / 1e6, total / 1e6);
		say(state, bytes, total, text);
	};
	const shell::HttpResult got = downloadInPieces(state, offer, download, progress, closing);
	if (closing())
	{
		shell::logLine("the update: the window closed during the download");
		return;
	}
	if (!got.ok())
	{
		shell::deleteFile(download);
		fail(state, offer, "the download failed: " + (!got.error.empty() ? got.error : "status " + std::to_string(got.status)), "the download failed", RETRY);
		return;
	}
	say(state, offer.size, offer.size, "Checking the new version");
	const int64_t size = shell::fileSize(download);
	const std::string hash = shell::sha256File(download);
	shell::logLine("the update: downloaded %lld bytes in %.1f s, sha256 %s", static_cast<long long>(size), (nowMs() - started) / 1000.0, hash.c_str());
	if (size != static_cast<int64_t>(offer.size) || shell::compareNoCase(hash, offer.sha256) != 0)
	{
		shell::deleteFile(download);
		fail(state, offer, "the download is not the site's file (" + std::to_string(offer.size) + " bytes, sha256 " + offer.sha256 + ")",
			"the download was damaged", RETRY);
		return;
	}
	std::wstring program;
	if (!shell::unpackUpdate(download, program, error))
	{
		fail(state, offer, error, "the download cannot be unpacked", RETRY);
		return;
	}
	// The new program, where it is, says its version before it takes this one's place: one that does not start on this
	// system, or that is of another version than the index says, never replaces this one.
	std::string itsVersion;
	const int answer = shell::programVersion(program, itsVersion, error);
	shell::logLine("the update: the new program %s says %s", shell::narrow(program).c_str(), answer > 0 ? itsVersion.c_str() : error.c_str());
	if (answer <= 0 || !sameCommit(itsVersion, offer.version))
	{
		shell::cleanUpUpdate();
		if (answer < 0)
		{
			fail(state, offer, "the new program did not say its version: " + error, "the new version did not start", RETRY);
			return;
		}
		const std::string why = answer == 0 ? "it does not start on this system: " + error : "the site's file of " + offer.version + " is the shell " + itsVersion;
		refuse(offer, why);
		fail(state, offer, why + "; not again until the site has another file",
			answer == 0 ? "the new version does not start on this system" : "the site's new version is not the one it names", "");
		return;
	}
	// The install, unless the window closed: then the app stays as it is. The end of the window waits for an install that
	// began (~SelfUpdate), as it sets closing under the same lock.
	{
		std::lock_guard<std::mutex> lock(state->lock);
		if (!state->closing)
			state->installing = true;
	}
	if (!state->installing)
	{
		shell::logLine("the update: the window closed before the install: the app stays as it is");
		shell::cleanUpUpdate();
		return;
	}
	say(state, offer.size, offer.size, "Installing the new version");
	if (!shell::installUpdate(program, error))
	{
		state->installing = false;
		fail(state, offer, error, "its files cannot be replaced", RETRY);
		return;
	}
	shell::logLine("the update: %s is in place of %s", offer.version.c_str(), shell::shellVersion());
	say(state, offer.size, offer.size, "Starting the new version");
	{
		std::lock_guard<std::mutex> lock(state->lock);
		if (state->closing)
			shell::logLine("the update: the window closed: the next start of the app is the new version");
		else
		{
			// The window's loop ends, and runShell starts the new version once the window is gone.
			state->restart = true;
			state->view->dispatch([state] {
				if (!closingOf(state))
					state->view->terminate();
			});
		}
	}
	state->installing = false;
}

/// At the start: the site's version, and the update when it is another.
void checkAtStart(const State& state)
{
	const shell::Cancelled closing = [state] { return closingOf(state); };
	// One start of the app at a time updates it; the one an update started waits for the one it replaced to end.
	if (!shell::holdUpdateLock(state->updatedFrom.empty() ? 2000 : 10000))
	{
		state->off = true;
		shell::logLine("the update: another start of the app runs: this one does not update it");
		showLobby(state);
		return;
	}
	shell::cleanUpUpdate();
	const std::string version = shell::shellVersion();
	const std::string address = state->site + "/download/index.json";
	shell::logLine("the update: the shell is %s; asking %s for the site's version", version.c_str(), address.c_str());
	const int64_t asked = nowMs();
	const shell::HttpResult index = shell::httpGet(address, {}, L"", state->headers, closing);
	if (closing())
		return;
	const long long waited = static_cast<long long>(nowMs() - asked);
	Offer offer;
	std::string why;
	if (!readOffer(state->site, index, offer, why))
	{
		shell::logLine("the update: no version of the app from the site in %lld ms (%s): the shell goes on with its version", waited, why.c_str());
		showLobby(state);
		return;
	}
	shell::logLine("the update: the site's version is %s (in %lld ms): %s, %llu bytes, sha256 %s", offer.version.c_str(), waited, offer.file.c_str(),
		static_cast<unsigned long long>(offer.size), offer.sha256.c_str());
	if (sameCommit(offer.version, version))
	{
		shell::logLine("the update: the shell is the site's version");
		showLobby(state);
		return;
	}
	if (!isCommit(offer.version))
	{
		shell::logLine("the update: the site's version %s is no commit: the shell goes on with its version", offer.version.c_str());
		showLobby(state);
		return;
	}
	if (refusedBefore(offer))
	{
		fail(state, offer, "the site's file of " + offer.version + " did not take the last time (" + shell::narrow(refusedPath()) + ")",
			"the site's new version did not take on this system", "");
		return;
	}
	if (state->decided.exchange(true))
	{
		shell::logLine("the update: the lobby came before the site's answer: %s waits for the next start", offer.version.c_str());
		tellPage(state, "later", offer, LATER);
		return;
	}
	update(state, offer);
}

} // namespace

SelfUpdate::SelfUpdate(webview::webview& view, const std::string& site, const std::string& lobbyUrl,
	const std::vector<std::pair<std::string, std::string>>& headers, std::function<void(const json&)> tell)
	: m_state(std::make_shared<UpdateState>())
{
	m_state->view = &view;
	m_state->site = site;
	m_state->lobbyUrl = lobbyUrl;
	m_state->headers = headers;
	m_state->tell = std::move(tell);
}

SelfUpdate::~SelfUpdate()
{
	{
		std::lock_guard<std::mutex> lock(m_state->lock);
		m_state->closing = true;
	}
	for (int waited = 0; m_state->running > 0 && waited < (m_state->installing ? 60000 : 2000); waited += 50)
		shell::sleepMs(50);
}

void SelfUpdate::start(bool off, const std::string& updatedFrom)
{
	const State state = m_state;
	const std::string version = shell::shellVersion();
	state->updatedFrom = updatedFrom;
	if (!updatedFrom.empty())
		shell::logLine("the update: the shell was updated from %s to %s", updatedFrom.c_str(), version.c_str());
	const char* const why = off ? "--no-update"
		: version.empty()             ? "a build of no commit"
		: !isCommit(version)          ? "a build of uncommitted changes"
		: state->site.empty()         ? "a lobby of no site"
		: !trustedSite(state->site)   ? "a site of plain http"
									  : nullptr;
	if (why != nullptr)
	{
		state->off = true;
		shell::logLine("the update: the shell %s does not update itself (%s)", version.empty() ? "of no commit" : version.c_str(), why);
		showLobby(state);
		return;
	}
	state->running += 2;
	std::thread([state] {
		checkAtStart(state);
		--state->running;
	}).detach();
	std::thread([state] {
		for (int waited = 0; waited < INDEX_WAIT_MS && !state->decided && !closingOf(state); waited += 100)
			shell::sleepMs(100);
		if (!closingOf(state) && !state->decided.exchange(true))
		{
			shell::logLine("the update: no answer of the site within %d s: the lobby comes, and an update waits for the next start", INDEX_WAIT_MS / 1000);
			showLobby(state);
		}
		--state->running;
	}).detach();
}

std::function<void()> SelfUpdate::laterCheck()
{
	const State state = m_state;
	return [state] {
		if (state->off || !state->decided || state->restart || closingOf(state))
			return;
		bool idle = false;
		if (!state->checking.compare_exchange_strong(idle, true))
			return;
		++state->running;
		std::thread([state] {
			const shell::Cancelled closing = [state] { return closingOf(state); };
			const shell::HttpResult index = shell::httpGet(state->site + "/download/index.json", {}, L"", state->headers, closing);
			Offer offer;
			std::string why;
			if (closing())
			{
			}
			else if (!readOffer(state->site, index, offer, why))
				shell::logLine("the update: a check while the shell runs: no version of the app from the site (%s)", why.c_str());
			else if (sameCommit(offer.version, shell::shellVersion()) || !isCommit(offer.version) || refusedBefore(offer))
				shell::logLine("the update: a check while the shell runs: the site's version is %s", offer.version.c_str());
			else
			{
				shell::logLine("the update: a check while the shell runs: the site's version is %s now, which installs itself at the next start",
					offer.version.c_str());
				tellPage(state, "later", offer, LATER);
			}
			state->checking = false;
			--state->running;
		}).detach();
	};
}

bool SelfUpdate::restartWanted() const
{
	return m_state->restart;
}
