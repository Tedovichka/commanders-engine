// The engine of the native client as the shell runs it: one process, kept up between matches as the engine page is in
// the browser, which talks to the shell over the LobbyFrontend connection (LobbyFrontend.h of the engine) on the
// loopback. The shell says to the page what the engine page would say: its state, its events, the frontend messages.
#pragma once

#include "json.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace shell
{

class GameTunnel;
class WatchRelay;
class ChildProcess;

struct EngineLaunch
{
	std::wstring exe;
	std::wstring zeroHour;
	std::wstring patch;     ///< The folder of the game's archives (-mod): the Community Patch, a mod; empty for Zero Hour 1.04
	std::wstring userData;
	int width = 0;
	int height = 0;
	int logicHz = 0;        ///< 0: the engine's own rate
	std::string build;      ///< The commit of the engine, for the log and the page
	std::vector<std::wstring> extraArgs; ///< More arguments, for tests
	/// -parentWindow of the engine: the shell's window (its HWND on Windows, "x11" for the shell's window of X11 under
	/// Wine), which the engine's window lives in; empty for a window of its own.
	std::string parentWindow;
	/// Linux: what runs the Windows engine (Proton's `proton run`, or a Wine), before the exe, with its environment.
	std::vector<std::wstring> runner;
	std::vector<std::pair<std::string, std::string>> environment;
};

class EngineHost
{
public:
	/// An event for the page, with its detail; the state the page sees changes with each.
	using Emit = std::function<void(const std::string& name, const nlohmann::json& detail)>;
	/// What the shell's window does: back to the lobby after a match, over the whole screen for a match that starts
	/// (its load shows there), or to the front with a page of the lobby over the running match.
	/// What the shell's window does: the lobby; the whole screen for a match (its load and its pages cover the game); a
	/// page over the match, the shell's window in front; the game's window in front (its match shows, or the player goes
	/// back to it), which the shell hands it where the window manager may refuse the game asking for itself (KWin).
	enum Window { WINDOW_LOBBY, WINDOW_MATCH, WINDOW_PAGE, WINDOW_GAME };
	using Raise = std::function<void(Window what)>;

	EngineHost(Emit emit, Raise raise);
	/// The engine's window, which lives in the shell's: its HWND and its window of X11 (Wine), as its hello says, or when
	/// Wine made another; 0 and 0 once the engine went. From the engine's thread.
	using Embed = std::function<void(uint32_t hwnd, uint32_t x11Window)>;
	void setEmbed(Embed embed) { m_embed = std::move(embed); }
	/// Where the engine's window goes, in the engine's coordinates (the client area of the shell's window for a child
	/// window, the screen under Wine), and the keyboard to it while its match shows. From any thread.
	void placeEngine(int x, int y, int width, int height);
	void focusEngine();
	~EngineHost();

	/// Starts the engine, or starts it again with another launch: an engine that runs stops first.
	void start(const EngineLaunch& launch);
	void stop();
	const EngineLaunch& launch() const { return m_launch; }

	/// The state as the page sees it: state, dataChecksum, protocolVersion, logicHz, match.
	nlohmann::json view();

	/// Starts the match of a ticket of the lobby, whose address the tunnel takes (the origin of the page). Calls done
	/// with the match, or with an error, once the engine took it. more: config lines after those of the ticket (a benchmark
	/// of a game server's: benchmark=, recordedSeconds=, detail=, cameraOrbit=).
	void startMatch(const nlohmann::json& ticket, const nlohmann::json& options, const std::string& lobbyOrigin,
		std::function<void(const nlohmann::json& match, const std::string& error)> done, const std::string& more = std::string());
	/// Leaves the match; done with the detail of matchended.
	void leaveMatch(bool surrender, std::function<void(const nlohmann::json& detail)> done);
	void frontendSend(int kind, const std::vector<uint8_t>& payload);
	void mapsChanged();
	/// The settings of the engine again, for a page loaded again: the engine sent them once, with its hello.
	void replaySettings();
	/// Lets the engine take the front of the screen, as when the lobby hands the match back.
	void allowEngineFront();

	/// The benchmark, as the engine page runs it in the browser: the engine plays the recording (the bytes of a file of the
	/// site, its config lines and the broadcast after them) as a match of its own, at the detail level asked for (0 low to 3 very high,
	/// -1 the player's), silent, and goes on in the lobby after it. An engine at another rate of the logic than the
	/// recording's (logicHz, 0 for any) starts again at that rate first, as for a ticket. progress gets the progress of each
	/// second, { seconds, of, fps }; done the engine's result (AuthoritativeClient's JSON, with gpu), or why there is none:
	/// "stopped" after stopBenchmark, or when stopped() says so before the engine took it. The state is "match" meanwhile,
	/// with no match: the page hears nothing of a match.
	/// A benchmark in a match (the config of a game server's benchmark): each message of the engine's, its progress (done
	/// false) or its result (done true), as the engine sends it. From the engine's thread.
	using MatchBenchmark = std::function<void(const nlohmann::json& message, bool done)>;
	void setMatchBenchmark(MatchBenchmark matchBenchmark) { m_matchBenchmark = std::move(matchBenchmark); }
	using BenchmarkProgress = std::function<void(const nlohmann::json& progress)>;
	using BenchmarkDone = std::function<void(const nlohmann::json& result, const std::string& error)>;
	void runBenchmark(const std::string& recording, int detail, int logicHz, std::function<bool()> stopped, BenchmarkProgress progress,
		BenchmarkDone done, bool restarted = false);
	/// Ends the benchmark that runs, with no result: done gets "stopped". False when none runs.
	bool stopBenchmark();
	/// The tunnel of the matches at another origin than the page's, with headers (tests: the staging site behind
	/// Cloudflare and its key, while the page comes from a local proxy).
	void setTunnel(const std::string& origin, const std::vector<std::pair<std::string, std::string>>& headers)
	{
		m_tunnelOrigin = origin;
		m_tunnelHeaders = headers;
	}
	uint32_t enginePid() const { return m_pid; }

private:
	/// The tunnel and the relay of the match go, on threads of their own.
	void dropWays();
	void run(EngineLaunch launch, uint64_t generation);
	bool sendMessage(uint8_t kind, const std::vector<uint8_t>& payload);
	void handle(uint8_t kind, const std::vector<uint8_t>& payload);
	void matchEnded(const std::vector<uint8_t>& payload);
	/// The engine says how the benchmark goes (14), or that its match ended (7): its end.
	void benchmarkMessage(const std::vector<uint8_t>& payload);
	/// failure: why it ended without a result, when the shell knows; engineGone: with its engine, whose end the shell handles.
	void benchmarkEnded(uint8_t reason, const std::string& failure = std::string(), bool engineGone = false);
	/// The engine's window lives in the shell's: the shell's window takes it.
	void embedWindow(uint32_t hwnd, uint32_t x11Window);
	/// Under Wine: the engine's windows unmanaged (Wine's option Managed=N for its program), once for each prefix. False
	/// when it could not be set: the engine keeps a window of its own then.
	bool leaveWindowsToWine(const EngineLaunch& launch);
	void setState(const std::string& state);

	Emit m_emit;
	Raise m_raise;
	Embed m_embed;
	MatchBenchmark m_matchBenchmark;
	bool m_embedded = false; ///< The engine's window lives in the shell's
	EngineLaunch m_launch;
	std::mutex m_lock;
	std::thread m_thread;
	std::atomic<uint64_t> m_generation;
	std::atomic<bool> m_stopping;
	uintptr_t m_socket;
	std::unique_ptr<ChildProcess> m_process;
	uint32_t m_pid;
	std::string m_state;
	std::string m_dataChecksum;
	uint32_t m_protocol;
	uint32_t m_logicHz;
	nlohmann::json m_match;
	std::unique_ptr<GameTunnel> m_tunnel;
	std::unique_ptr<WatchRelay> m_watch;  ///< A spectator's way to the relay of the lobby
	std::string m_configPath;
	std::vector<std::function<void(const nlohmann::json&)>> m_leaveWaiters;
	std::vector<uint8_t> m_settings; ///< The last settings message of the engine (10)
	std::string m_tunnelOrigin;
	std::vector<std::pair<std::string, std::string>> m_tunnelHeaders;
	bool m_leaving;
	bool m_surrendering;
	/// A match that waits for the engine to start again at the rate of the logic of its ticket.
	std::function<void()> m_afterReady;
	/// The benchmark that runs in the engine, from its start to the end of its match.
	struct Benchmark
	{
		bool running = false;
		bool stopped = false;
		bool escaped = false; ///< The player stopped it in the game (Esc, or STOP on the game's strip), not the page
		nlohmann::json result;
		BenchmarkProgress progress;
		BenchmarkDone done;
	};
	Benchmark m_benchmark;
};

/// The client config of a ticket, as GameClientConfig.Build of the lobby makes it: the server (the tunnel's port when it
/// has one), or for a spectator with a relay path the broadcast of the relay at that port (the shell's WatchRelay); the
/// token, the slot, the options of the game, the options of the player.
std::string buildClientConfig(const nlohmann::json& ticket, const nlohmann::json& options, uint16_t localPort, const std::string& lobbyHost);

} // namespace shell
