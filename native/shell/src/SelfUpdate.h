// The shell updates itself (docs/native-client/DESIGN.md, Updates). At its start, before the lobby and so before any
// engine or match, it asks its site which version of the app the site offers (/download/index.json). A shell of another
// version downloads its system's file, checks its size and SHA-256, has the new program say its version where it will run
// (--write-version), puts it in its own place and starts it instead of itself (Platform.h: holdUpdateLock,
// updateDownloadPath, unpackUpdate, programVersion, installUpdate, restartShell, undoUpdate). What it cannot do, it says
// in shell.log and to the page (the view's update), and the app goes on with the version it has.
#pragma once

#include "json.hpp"
#include "webview/webview.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace shell
{
/// The commit the shell is built from (SHELL_COMMIT of native/kit/build-shell.sh and build-shell-linux.sh), 8 hex digits
/// as the site's /download/index.json names its version, since a kit builds all of it from one commit. Empty for a build
/// of no commit and <commit>-dirty for one of uncommitted changes: neither updates itself.
const char* shellVersion();
}

struct UpdateState;

class SelfUpdate
{
public:
	/// view: the window's webview; site: the origin of the lobby, whose /download/ has the app; lobbyUrl: the lobby, which
	/// the window shows when no update takes it; headers: for the requests to the site (the key of a stand's gate); tell:
	/// what the page shows of an update, { status: "failed" | "later", version, current, url, message }, from any thread.
	SelfUpdate(webview::webview& view, const std::string& site, const std::string& lobbyUrl,
		const std::vector<std::pair<std::string, std::string>>& headers, std::function<void(const nlohmann::json&)> tell);
	/// The window closed: the threads touch nothing of it any more. An install that runs ends first, so that the app is
	/// never left half replaced; a check or a download ends at its next piece, 2 s at most.
	~SelfUpdate();

	/// At the start, in the window's thread before its loop: the lobby at once when the shell does not update itself (off:
	/// --no-update), else after the site's answer (10 s at most), or the new version in place of this one. updatedFrom: the
	/// version this shell replaced, when an update started it.
	void start(bool off, const std::string& updatedFrom);
	/// A check while the shell runs, for when the page asks for an engine of another build: the site's version asked again,
	/// and the page told that an update waits for the next start. Never an update while the shell runs, so never during a
	/// match. The function may outlive this object. From any thread.
	std::function<void()> laterCheck();
	/// After the window's loop: a new version is in place, which runShell starts now.
	bool restartWanted() const;

private:
	std::shared_ptr<UpdateState> m_state;
};
