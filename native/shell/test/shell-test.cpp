// Unit tests of the shell's platform, without a window. On Linux: which Proton runs the engine (findEngineRunner,
// against a Steam folder made under a HOME of the test), and the environment the engine gets back from the launcher of
// the bundle (ChildProcess). On both systems, with an address of a site, the mods of prepareMod (linux-unit.sh serves
// one it makes: mods/testmod/ with index-1.json, index-2.json and index-bad.json, and files/ with the expected piece
// hashes); on Windows under Wine.
// With the address of the same site over HTTP/2, on Linux: downloads in a thread beside a main loop (the crash of v139).
// On both systems with the site: the relay of a spectator's engine (WatchRelay), as the engine asks it.
//   shell-test <empty folder> [<address of the site> <its folder> [<its address over HTTP/2>]]
#include "GameFiles.h"
#include "Net.h"
#include "Platform.h"
#include "WatchRelay.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#ifndef _WIN32
#include <glib.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace
{
int failures = 0;

void check(bool ok, const std::string& name, const std::string& detail = "")
{
	failures += ok ? 0 : 1;
	std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : ": ", detail.c_str());
}

void write(const fs::path& path, const std::string& text)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path) << text;
}

#ifndef _WIN32
void tool(const fs::path& folder)
{
	write(folder / "proton", "#!/bin/sh\n");
}

std::string configWith(const std::string& mapping)
{
	return "\"InstallConfigStore\"\n{\n\t\"Software\"\n\t{\n\t\t\"Valve\"\n\t\t{\n\t\t\t\"Steam\"\n\t\t\t{\n\t\t\t\t\"CompatToolMapping\"\n"
		"\t\t\t\t{\n" + mapping + "\t\t\t\t}\n\t\t\t}\n\t\t}\n\t}\n}\n";
}

std::string entry(const std::string& app, const std::string& name)
{
	return "\t\t\t\t\t\"" + app + "\"\n\t\t\t\t\t{\n\t\t\t\t\t\t\"name\"\t\t\"" + name + "\"\n\t\t\t\t\t\t\"config\"\t\t\"\"\n"
		"\t\t\t\t\t\t\"priority\"\t\t\"250\"\n\t\t\t\t\t}\n";
}

/// The runner for the Zero Hour of the Steam under home: its Proton's folder name, or the error.
std::string runnerOf(const fs::path& zeroHour, std::string& error)
{
	shell::GameFolder game;
	game.zeroHour = shell::widen(zeroHour.string());
	std::vector<std::wstring> runner;
	std::vector<std::pair<std::string, std::string>> environment;
	error.clear();
	if (!shell::findEngineRunner(game, runner, environment, error))
		return std::string();
	return runner.size() == 2 ? fs::path(shell::narrow(runner[0])).parent_path().filename().string() : "?";
}
#endif
}

/// The mods of a site: downloaded and checked, kept, moved to a new version, refused when damaged, cancelled, played
/// without the site, listed and removed.
void testMods(const fs::path& home, const std::string& site, const fs::path& folder)
{
	std::string expected;
	shell::readFile(shell::widen((folder / "files" / "hashes.txt").string()), expected);
	// "<name> <hash>" a line, of files/: the piece hashes of tools/mods/make-mod-index.py.
	auto expectedOf = [&](const std::string& name) {
		const size_t at = expected.find(name + " ");
		return at == std::string::npos ? std::string() : expected.substr(at + name.size() + 1, 64);
	};
	for (const char* name : { "empty.big", "two-pieces.big" })
	{
		const std::string hash = shell::pieceHashFile(shell::widen((folder / "files" / name).string()));
		check(!hash.empty() && hash == expectedOf(name), std::string("the piece hash of ") + name, hash);
	}
	shell::useUserDataFolder(shell::widen((home / "userdata").string()));
	const std::string mods = site + "mods/testmod/";
	std::vector<std::string> stages;
	auto progress = [&](const std::string& stage, uint64_t, uint64_t, const std::string& file) {
		if (std::find(stages.begin(), stages.end(), stage + " " + file) == stages.end())
			stages.push_back(stage + " " + file);
	};
	auto downloaded = [&](const std::string& file) {
		return std::find(stages.begin(), stages.end(), "download " + file) != stages.end();
	};
	shell::ModFolder mod;
	std::string error;
	bool ok = shell::prepareMod(mods + "index-1.json", "testmod", progress, {}, mod, error);
	const fs::path one = home / "userdata/Mods/testmod/1";
	check(ok && mod.version == "1" && fs::path(shell::narrow(mod.folder)) == one && fs::exists(one / "a.big.mod") && fs::exists(one / "b.big.mod")
			&& !fs::exists(one / "a.big") && downloaded("a.big") && downloaded("b.big"),
		"a new mod: its archives downloaded into Mods/<id>/<version> as <name>.big.mod", error);
	std::string config;
	shell::readFile(shell::widen((one / "mod.ini").string()), config);
	check(config.find("Hide = Data/Scripts") != std::string::npos, "its files beside the archives: mod.ini, for the engine");

	stages.clear();
	ok = shell::prepareMod(mods + "index-1.json", "testmod", progress, {}, mod, error);
	check(ok && !downloaded("a.big") && !downloaded("b.big"), "the same version again: nothing downloaded", error);

	stages.clear();
	ok = shell::prepareMod(mods + "index-2.json", "testmod", progress, {}, mod, error);
	const fs::path two = home / "userdata/Mods/testmod/2";
	check(ok && mod.version == "2" && !downloaded("a.big") && downloaded("b.big") && fs::exists(two / "a.big.mod") && !fs::exists(one),
		"a new version: the unchanged archive moved, the changed one downloaded, the old version removed", error);

	ok = shell::prepareMod(site + "mods/nothing/index.json", "testmod", progress, {}, mod, error);
	check(ok && mod.version == "2", "without the site's index: the version kept last", error);

	// A version left halfway (a download of before, or one put together by hand), newer than the whole one: not kept, so the
	// lobby asks before its download, and it never plays (v157: the Linux app's Contra of one archive).
	write(home / "userdata/Mods/testmod/3/a.big.mod", "a part of a");
	const std::vector<shell::ModFolder> whole = shell::keptMods();
	check(std::none_of(whole.begin(), whole.end(), [](const shell::ModFolder& m) { return m.id == "testmod" && m.version == "3"; })
			&& std::any_of(whole.begin(), whole.end(), [](const shell::ModFolder& m) { return m.id == "testmod" && m.version == "2"; }),
		"a version left halfway is not kept, the whole one is");
	ok = shell::prepareMod(site + "mods/nothing/index.json", "testmod", progress, {}, mod, error);
	check(ok && mod.version == "2", "without the site's index: the version kept whole, not the one left halfway", error);
	fs::remove_all(home / "userdata/Mods/testmod/3");

	ok = shell::prepareMod(mods + "index-bad.json", "testmod", progress, {}, mod, error);
	check(!ok && error.find("damaged") != std::string::npos, "an archive of another hash than its index: refused", error);

	fs::remove_all(home / "userdata/Mods/testmod/bad");
	ok = shell::prepareMod(mods + "index-1.json", "testmod", progress, [] { return true; }, mod, error);
	check(!ok && error == "cancelled", "cancelled: it ends", error);

	// Archives of before as <name>.big, of the page on v135 or of the shell: renamed, and a .big beside its .big.mod
	// replaces it.
	const fs::path old = home / "userdata/Mods/oldmod/7";
	write(old / "x.big", "x of before");
	write(old / "y.big", "y, newer");
	write(old / "y.big.mod", "y, older");
	shell::migrateModArchives();
	std::string x, y;
	shell::readFile(shell::widen((old / "x.big.mod").string()), x);
	shell::readFile(shell::widen((old / "y.big.mod").string()), y);
	check(!fs::exists(old / "x.big") && !fs::exists(old / "y.big") && x == "x of before" && y == "y, newer",
		"archives of before renamed <name>.big.mod, a .big replacing its .big.mod", x + " | " + y);
	shell::removeMod("oldmod", error);

	const std::vector<shell::ModFolder> kept = shell::keptMods();
	check(kept.size() >= 1 && kept[0].id == "testmod" && kept[0].bytes > 0, "the mods kept are listed");
	error.clear();
	check(shell::removeMod("testmod", error) && !fs::exists(home / "userdata/Mods/testmod"), "a mod removed", error);
}

#ifndef _WIN32
/// The crash of v139: the shell downloads in a thread of its own while GTK's main loop runs the default main context. A
/// session of libsoup made in a thread without a context of its own took the default context, and over HTTP/2 (the site
/// behind Cloudflare) that loop read the session's connection beside the download: the download hung until its timeout
/// (60 s), and the loop then ran events of the session after it was gone, which crashed the shell with SIGFPE. The main
/// loop of the default context here stands for GTK's; the files are large enough (two pieces, 16 MiB) for the race.
void testDownloadsBesideMainLoop(const std::string& h2Site, const std::string& site, const fs::path& folder)
{
	const std::string name = "files/two-pieces.big";
	const int64_t size = static_cast<int64_t>(fs::file_size(folder / name));
	GMainLoop* loop = g_main_loop_new(nullptr, FALSE);
	std::atomic<bool> done{ false };
	std::string results;
	std::thread worker([&] {
		for (const std::string& address : { h2Site + name, h2Site + name, site + name })
		{
			const shell::HttpResult got = shell::httpGet(address);
			results += got.ok() && static_cast<int64_t>(got.body.size()) == size ? "." : "x(" + got.error + " " + std::to_string(got.status) + ")";
		}
		done = true;
		g_main_loop_quit(loop);
	});
	g_timeout_add_seconds(30, [](gpointer quit) -> gboolean {
		g_main_loop_quit(static_cast<GMainLoop*>(quit));
		return G_SOURCE_REMOVE;
	}, loop);
	g_main_loop_run(loop);
	if (!done)
	{
		// A download that hangs would hold the test for its timeouts: it ends here.
		check(false, "downloads over HTTP/2 in a thread beside the main loop", "no answer within 30 s: " + results);
		std::fflush(stdout);
		std::_Exit(1);
	}
	worker.join();
	// What a download may have left on the default context runs now, as GTK's loop would run it.
	g_timeout_add_seconds(2, [](gpointer quit) -> gboolean {
		g_main_loop_quit(static_cast<GMainLoop*>(quit));
		return G_SOURCE_REMOVE;
	}, loop);
	g_main_loop_run(loop);
	g_main_loop_unref(loop);
	check(results == "...", "downloads over HTTP/2 in a thread beside the main loop", results);
}

/// Which Proton runs the engine, and the environment it gets back from the bundle's launcher.
void testLinux(const fs::path& home)
{
	setenv("HOME", home.c_str(), 1);
	unsetenv("WINE");
	unsetenv("XDG_DATA_HOME");
	const fs::path steam = home / ".local/share/Steam";
	const fs::path common = steam / "steamapps/common";
	const fs::path zeroHour = common / "Command & Conquer Generals - Zero Hour";
	write(zeroHour / "INIZH.big", "");
	write(steam / "steamapps/libraryfolders.vdf", "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"" + steam.string() + "\"\n\t}\n}\n");
	std::string error;

	std::string proton = runnerOf(zeroHour, error);
	check(proton.empty() && error.find("Proton is not installed") != std::string::npos, "no Proton: says so", error);

	tool(common / "Proton - Experimental");
	tool(common / "Proton 8.0");
	tool(common / "Proton 9.0");
	proton = runnerOf(zeroHour, error);
	check(proton.empty() && error.find("has not run under Proton") != std::string::npos, "no prefix: says so", error);

	fs::create_directories(steam / "steamapps/compatdata/2732960/pfx");
	proton = runnerOf(zeroHour, error);
	check(proton == "Proton 9.0", "no tool set in Steam: the newest numbered Proton", proton + error);

	write(steam / "config/config.vdf", configWith(entry("0", "proton_8")));
	proton = runnerOf(zeroHour, error);
	check(proton == "Proton 8.0", "the tool of every game (0): proton_8", proton + error);

	write(steam / "config/config.vdf", configWith(entry("0", "proton_8") + entry("2732960", "proton_experimental")));
	proton = runnerOf(zeroHour, error);
	check(proton == "Proton - Experimental", "the tool of Zero Hour before the one of every game", proton + error);

	write(steam / "compatibilitytools.d/GE-Proton9-20/compatibilitytool.vdf",
		"\"compatibilitytools\"\n{\n\t\"compat_tools\"\n\t{\n\t\t\"GE-Proton9-20\"\n\t\t{\n\t\t\t\"display_name\" \"GE-Proton9-20\"\n\t\t}\n\t}\n}\n");
	tool(steam / "compatibilitytools.d/GE-Proton9-20");
	write(steam / "config/config.vdf", configWith(entry("2732960", "GE-Proton9-20")));
	proton = runnerOf(zeroHour, error);
	check(proton == "GE-Proton9-20", "a tool of compatibilitytools.d", proton + error);

	write(steam / "config/config.vdf", configWith(entry("2732960", "proton_10")));
	proton = runnerOf(zeroHour, error);
	check(proton.empty() && error.find("proton_10, which is not installed") != std::string::npos, "a tool set but not installed: says so", error);

	// Proton of another library than Zero Hour's (an SD card), found through libraryfolders.vdf.
	const fs::path card = home / "card";
	write(steam / "steamapps/libraryfolders.vdf", "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"" + steam.string()
		+ "\"\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"" + card.string() + "\"\n\t}\n}\n");
	tool(card / "steamapps/common/Proton 10.0");
	proton = runnerOf(zeroHour, error);
	check(proton == "Proton 10.0", "proton_10 in another library", proton + error);

	// gamescope's layer for Vulkan is off for the engine (DISABLE_GAMESCOPE_WSI=1), under Steam's Proton and under a
	// Wine of the environment alike; a DISABLE_GAMESCOPE_WSI of the environment is left to it.
	shell::GameFolder game;
	game.zeroHour = shell::widen(zeroHour.string());
	std::vector<std::wstring> runner;
	std::vector<std::pair<std::string, std::string>> environment;
	auto valueOf = [&](const std::string& name) {
		for (const auto& v : environment)
			if (v.first == name)
				return v.second;
		return std::string("(not set)");
	};
	unsetenv("DISABLE_GAMESCOPE_WSI");
	error.clear();
	bool found = shell::findEngineRunner(game, runner, environment, error);
	check(found && runner.size() == 2 && valueOf("SteamAppId") == "2732960" && valueOf("DISABLE_GAMESCOPE_WSI") == "1",
		"Steam's Proton: gamescope's layer for Vulkan off for the engine", "DISABLE_GAMESCOPE_WSI " + valueOf("DISABLE_GAMESCOPE_WSI") + error);

	setenv("WINE", "/opt/wine/bin/wine", 1);
	found = shell::findEngineRunner(game, runner, environment, error);
	check(found && runner.size() == 1 && shell::narrow(runner[0]) == "/opt/wine/bin/wine", "WINE of the environment first");
	check(valueOf("DISABLE_GAMESCOPE_WSI") == "1", "a Wine of the environment: gamescope's layer for Vulkan off for the engine",
		"DISABLE_GAMESCOPE_WSI " + valueOf("DISABLE_GAMESCOPE_WSI"));
	setenv("DISABLE_GAMESCOPE_WSI", "0", 1);
	found = shell::findEngineRunner(game, runner, environment, error);
	check(found && valueOf("DISABLE_GAMESCOPE_WSI") == "(not set)", "a DISABLE_GAMESCOPE_WSI of the environment is left to it",
		"the shell's own: " + valueOf("DISABLE_GAMESCOPE_WSI"));
	unsetenv("DISABLE_GAMESCOPE_WSI");
	unsetenv("WINE");

	// The launcher of the bundle: GIO_MODULE_DIR was set before it, GTK_USE_PORTAL was not; the engine gets the first
	// back and not the second, and none of the launcher's own.
	setenv("COMMANDERS_BUNDLE_ENV", "GIO_MODULE_DIR GTK_USE_PORTAL", 1);
	setenv("COMMANDERS_HOST_GIO_MODULE_DIR", "/usr/lib/gio/modules", 1);
	setenv("GIO_MODULE_DIR", "/bundle/usr/lib/gio/modules", 1);
	setenv("GTK_USE_PORTAL", "1", 1);
	const fs::path out = home / "env.txt";
	shell::ChildProcess child;
	std::string startError;
	const bool started = child.start({ L"/usr/bin/env" }, shell::widen(home.string()), { { "SteamAppId", "2732960" } },
		shell::widen(out.string()), startError);
	const bool ended = started && child.waitFor(10000);
	std::string text;
	shell::readFile(shell::widen(out.string()), text);
	check(ended && text.find("GIO_MODULE_DIR=/usr/lib/gio/modules\n") != std::string::npos && text.find("GTK_USE_PORTAL") == std::string::npos
			&& text.find("COMMANDERS_") == std::string::npos && text.find("SteamAppId=2732960\n") != std::string::npos,
		"the engine gets the environment of before the bundle", ended ? "" : startError);
	// GLib reads them when it first needs them (its TLS module): the tests after this one have the session's.
	for (const char* name : { "COMMANDERS_BUNDLE_ENV", "COMMANDERS_HOST_GIO_MODULE_DIR", "GIO_MODULE_DIR", "GTK_USE_PORTAL" })
		unsetenv(name);
}
#endif

/// What a spectator's engine gets from the relay of the shell for a path: the whole answer, as it reads it until the end.
std::string askRelay(uint16_t port, const std::string& path, bool ticket)
{
	const SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	address.sin_port = htons(port);
	std::string answer;
	if (socket == INVALID_SOCKET || connect(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
		return answer;
	const std::string request = "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\n" + (ticket ? "X-Watch-Ticket: 00000000000000AB\r\n" : "") + "\r\n";
	send(socket, request.data(), static_cast<int>(request.size()), 0);
	char buffer[65536];
	for (;;)
	{
		const int got = recv(socket, buffer, sizeof(buffer), 0);
		if (got <= 0)
			break;
		answer.append(buffer, static_cast<size_t>(got));
	}
	closesocket(socket);
	return answer;
}

/// The relay for a spectator's engine: the broadcast of the site's relay with its status, as the engine's
/// BroadcastDownlink reads it (an answer without length, to its end); other paths of the site, and no ticket, refused.
void testWatchRelay(const std::string& site, const fs::path& folder)
{
	std::string broadcast(300000, '\0');
	for (size_t i = 0; i < broadcast.size(); ++i)
		broadcast[i] = static_cast<char>((i * 7919) >> 3);
	fs::create_directories(folder / "relay" / "m1" / "watch");
	std::ofstream(folder / "relay" / "m1" / "watch" / "u1", std::ios::binary) << broadcast;
	shell::WatchRelay relay(site.substr(0, site.find_last_not_of('/') + 1));
	check(relay.port() != 0, "the relay for the engine opens a port on the loopback");
	const std::string answer = askRelay(relay.port(), "/relay/m1/watch/u1", true);
	const size_t body = answer.find("\r\n\r\n");
	check(answer.rfind("HTTP/1.1 200", 0) == 0 && body != std::string::npos && answer.substr(body + 4) == broadcast,
		"the relay gives the engine the broadcast, byte for byte", answer.substr(0, answer.find("\r\n")) + ", "
			+ std::to_string(body == std::string::npos ? 0 : answer.size() - body - 4) + " bytes of " + std::to_string(broadcast.size()));
	check(askRelay(relay.port(), "/relay/m1/watch/none", true).rfind("HTTP/1.1 404", 0) == 0, "a broadcast the site has not: its 404");
	check(askRelay(relay.port(), "/files/hashes.txt", true).rfind("HTTP/1.1 400", 0) == 0, "a path that is not of the relay: refused");
	check(askRelay(relay.port(), "/relay/m1/watch/u1", false).rfind("HTTP/1.1 400", 0) == 0, "a request without a ticket: refused");
}

int main(int argc, char** argv)
{
	if (argc < 2)
		return 2;
	const fs::path home = fs::absolute(argv[1]);
	fs::remove_all(home);
#ifndef _WIN32
	testLinux(home);
#endif
	if (argc >= 4)
	{
		testMods(home, argv[2], argv[3]);
		testWatchRelay(argv[2], argv[3]);
	}
#ifndef _WIN32
	if (argc >= 5)
		testDownloadsBesideMainLoop(argv[4], argv[2], argv[3]);
#endif
	std::fflush(stdout);
	return failures;
}
