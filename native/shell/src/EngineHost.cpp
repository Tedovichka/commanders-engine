#include "EngineHost.h"

#include "GameTunnel.h"
#include "Platform.h"
#include "WatchRelay.h"

#include "Net.h"

#include <cstdio>
#include <cstdlib>

using nlohmann::json;

namespace shell
{

namespace
{

// The messages of LobbyFrontend.h.
enum ToGame : uint8_t { TO_GAME_START_MATCH = 2, TO_GAME_QUIT = 3, TO_GAME_LEAVE_MATCH = 4, TO_GAME_OVERLAY = 5, TO_GAME_SURRENDER = 7, TO_GAME_MAPS_CHANGED = 10,
	TO_GAME_PLACE = 11, TO_GAME_FOCUS = 12 };
enum ToLobby : uint8_t { TO_LOBBY_HELLO = 1, TO_LOBBY_MATCH_ENDED = 7, TO_LOBBY_RESIZE = 8, TO_LOBBY_SHOW_PAGE = 9, TO_LOBBY_SETTINGS = 10, TO_LOBBY_LOADING = 11,
	TO_LOBBY_WAITING = 12, TO_LOBBY_BENCHMARK = 14, TO_LOBBY_WINDOW = 15 };
const uint8_t LOADING_MATCH_SHOWS = 101;
/// The engine connects once it is up: about 3 s under Proton on the test machine, much longer on a cold disk.
const int CONNECT_WAIT_MS = 180000;

uint32_t readU32(const std::vector<uint8_t>& bytes, size_t at)
{
	return at + 4 <= bytes.size() ? (bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (static_cast<uint32_t>(bytes[at + 3]) << 24)) : 0;
}

uint16_t readU16(const std::vector<uint8_t>& bytes, size_t at)
{
	return at + 2 <= bytes.size() ? static_cast<uint16_t>(bytes[at] | (bytes[at + 1] << 8)) : 0;
}

std::string hex8(uint32_t value)
{
	char text[16];
	snprintf(text, sizeof(text), "%08X", value);
	return text;
}

/// A field of the ticket, camelCase or PascalCase.
const json& field(const json& ticket, const char* name)
{
	static const json none;
	if (!ticket.is_object())
		return none;
	auto found = ticket.find(name);
	if (found != ticket.end())
		return *found;
	std::string capital = name;
	capital[0] = static_cast<char>(toupper(capital[0]));
	found = ticket.find(capital);
	return found != ticket.end() ? *found : none;
}

std::string text(const json& value)
{
	return value.is_string() ? value.get<std::string>() : value.is_number() ? value.dump() : std::string();
}

bool truth(const json& value)
{
	return value.is_boolean() ? value.get<bool>() : value.is_number() ? value.get<double>() != 0 : false;
}

bool isHomeNetwork(uint32_t ip)
{
	const uint32_t a = ip >> 24, b = (ip >> 16) & 0xFF;
	return a == 10 || a == 127 || (a == 172 && b >= 16 && b < 32) || (a == 192 && b == 168) || (a == 169 && b == 254);
}

/// The IPv4 address of a name or of a literal, 0 when none.
uint32_t ipv4Of(const std::string& host)
{
	addrinfo hints = {};
	hints.ai_family = AF_INET;
	addrinfo* found = nullptr;
	if (getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0 || found == nullptr)
		return 0;
	const uint32_t ip = ntohl(reinterpret_cast<sockaddr_in*>(found->ai_addr)->sin_addr.s_addr);
	freeaddrinfo(found);
	return ip;
}

std::string dotted(uint32_t ip)
{
	return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFF) + "." + std::to_string((ip >> 8) & 0xFF) + "." + std::to_string(ip & 0xFF);
}

/// GameClientConfig.HostFor: a server of the home network of a lobby that the player reached from outside is at the
/// address of the lobby; a name becomes its IPv4 address, as the game takes addresses only.
std::string hostFor(const std::string& host, const std::string& lobbyHost)
{
	const uint32_t server = ipv4Of(host);
	if (server == 0)
		return host;
	if (!isHomeNetwork(server))
		return dotted(server);
	const uint32_t lobby = ipv4Of(lobbyHost);
	return lobby == 0 || isHomeNetwork(lobby) ? dotted(server) : dotted(lobby);
}

/// The host of an origin, http://host:port.
std::string hostOf(const std::string& origin)
{
	size_t start = origin.find("://");
	start = start == std::string::npos ? 0 : start + 3;
	const size_t end = origin.find_first_of(":/", start);
	return origin.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

} // namespace

/// The tunnel or the relay of the match that ended goes on a thread of its own: its threads end within a moment, and the
/// engine host waits for none of them.
template <typename Way>
static void dropTunnel(std::unique_ptr<Way>& way)
{
	if (way)
		std::thread([gone = way.release()] { delete gone; }).detach();
}

void EngineHost::dropWays()
{
	dropTunnel(m_tunnel);
	dropTunnel(m_watch);
}

std::string buildClientConfig(const json& ticket, const json& options, uint16_t localPort, const std::string& lobbyHost)
{
	std::string out;
	const std::string relayPath = text(field(ticket, "relayPath"));
	if (truth(field(ticket, "spectator")) && !relayPath.empty() && localPort != 0)
		out += "watch=http://127.0.0.1:" + std::to_string(localPort) + relayPath + "\n";
	else if (localPort != 0)
		out += "server=127.0.0.1:" + std::to_string(localPort) + "\n";
	else
		out += "server=" + hostFor(text(field(ticket, "host")), lobbyHost) + ":" + text(field(ticket, "port")) + "\n";
	out += "token=" + text(field(ticket, "token")) + "\n";
	out += "slot=" + text(field(ticket, "slot")) + "\n";
	out += "gameOptions=" + text(field(ticket, "gameOptions")) + "\n";
	if (truth(field(ticket, "spectator")))
		out += "spectator=1\n";
	if (options.is_object())
	{
		const int camera = options.value("cameraHeight", 100);
		if (camera != 100)
			out += "cameraHeight=" + std::to_string(camera) + "\n";
		if (options.contains("smoothMotion") && options["smoothMotion"].is_boolean() && !options["smoothMotion"].get<bool>())
			out += "smoothMotion=0\n";
		const int maxFps = options.value("maxFps", 0);
		if (maxFps > 0)
			out += "maxFps=" + std::to_string(maxFps) + "\n";
	}
	return out;
}

EngineHost::EngineHost(Emit emit, Raise raise)
	: m_emit(std::move(emit)), m_raise(std::move(raise)), m_generation(0), m_stopping(false), m_socket(static_cast<uintptr_t>(INVALID_SOCKET)), m_pid(0),
	  m_state("idle"), m_protocol(0), m_logicHz(0), m_leaving(false), m_surrendering(false)
{
	startSockets();
}

EngineHost::~EngineHost()
{
	stop();
}

json EngineHost::view()
{
	std::lock_guard<std::mutex> lock(m_lock);
	return json{ { "state", m_state }, { "dataChecksum", m_dataChecksum }, { "protocolVersion", m_protocol }, { "logicHz", m_logicHz },
		{ "match", m_match }, { "build", m_launch.build }, { "oneWindow", m_embedded } };
}

void EngineHost::setState(const std::string& state)
{
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_state = state;
	}
	m_emit("state", json::object());
}

void EngineHost::start(const EngineLaunch& launch)
{
	stop();
	m_stopping = false;
	m_launch = launch;
	const uint64_t generation = ++m_generation;
	setState("loading");
	m_thread = std::thread([this, launch, generation] { run(launch, generation); });
}

void EngineHost::stop()
{
	m_stopping = true;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (m_socket != INVALID_SOCKET)
		{
			// Quit: the engine ends by itself; the job ends it otherwise, below.
			const uint8_t quit[5] = { 1, 0, 0, 0, TO_GAME_QUIT };
			::send(static_cast<SOCKET>(m_socket), reinterpret_cast<const char*>(quit), sizeof(quit), MSG_NOSIGNAL);
		}
	}
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (m_process != nullptr && !m_process->waitFor(5000))
			m_process->terminate();
	}
	if (m_thread.joinable())
		m_thread.join();
	dropWays();
}

void EngineHost::run(EngineLaunch launch, uint64_t generation)
{
	SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	SocketLength length = sizeof(address);
	if (listener == INVALID_SOCKET || bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(listener, 1) != 0
		|| getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
	{
		logLine("the shell cannot listen for the engine: %d", lastSocketError());
		setState("crashed");
		m_emit("crashed", json{ { "message", "the shell cannot listen for the engine" } });
		return;
	}
	const unsigned port = ntohs(address.sin_port);

	// Under Wine (Linux) the runner comes first, and the engine takes its paths as Z:\\...
	std::vector<std::wstring> argv = launch.runner;
	argv.push_back(launch.exe);
	auto arg = [&](const std::wstring& value) { argv.push_back(value); };
	auto path = [&](const std::wstring& value) { argv.push_back(enginePath(value)); };
	arg(L"-setCwd"); path(launch.zeroHour);
	if (!launch.patch.empty()) { arg(L"-mod"); path(launch.patch); }
	arg(L"-userDataDir"); path(launch.userData);
	arg(L"-lobbyFrontend"); arg(std::to_wstring(port));
	arg(L"-lobbyShell");
	arg(L"-win"); arg(L"-xres"); arg(std::to_wstring(launch.width)); arg(L"-yres"); arg(std::to_wstring(launch.height));
	if (launch.logicHz > 0) { arg(L"-logicFramesPerSecond"); arg(std::to_wstring(launch.logicHz)); }
	// Under Wine the engine's window must be one that Wine places itself, which no window manager takes: the shell then has
	// its window of X11 in its own.
	std::string parent = launch.parentWindow;
	if (parent == "x11" && !leaveWindowsToWine(launch))
		parent.clear();
	if (!parent.empty()) { arg(L"-parentWindow"); arg(widen(parent)); }
	for (const std::wstring& extra : launch.extraArgs)
		arg(extra);
	std::string described;
	for (const std::wstring& a : argv)
		described += (described.empty() ? "" : " ") + narrow(a);
	logLine("the engine %s starts: %s", launch.build.c_str(), described.c_str());

	// What the engine prints goes into a log of the shell's data, the one before kept.
	const std::wstring outLog = join(dataFolder(), L"engine-out.log");
	renameFile(outLog, outLog + L".prev");
	std::unique_ptr<ChildProcess> process(new ChildProcess());
	const std::wstring folder = launch.exe.substr(0, launch.exe.find_last_of(L"\\/"));
	std::string startError;
	if (!process->start(argv, folder, launch.environment, outLog, startError))
	{
		closesocket(listener);
		logLine("%s", startError.c_str());
		setState("crashed");
		m_emit("crashed", json{ { "message", startError } });
		return;
	}
	ChildProcess* running = process.get();
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_process = std::move(process);
		m_pid = running->pid();
	}

	// The engine connects once it is up.
	SOCKET connection = INVALID_SOCKET;
	int waited = 0;
	for (; waited < CONNECT_WAIT_MS && !m_stopping; waited += 200)
	{
		fd_set readable;
		FD_ZERO(&readable);
		FD_SET(listener, &readable);
		timeval wait = { 0, 200000 };
		if (select(static_cast<int>(listener) + 1, &readable, nullptr, nullptr, &wait) > 0)
		{
			connection = accept(listener, nullptr, nullptr);
			break;
		}
		if (running->waitFor(0))
			break;
	}
	closesocket(listener);
	// An engine that runs on without coming up (a box of the system it waits on) is ended, and says so below.
	const bool neverUp = connection == INVALID_SOCKET && !m_stopping && waited >= CONNECT_WAIT_MS && !running->waitFor(0);
	if (connection != INVALID_SOCKET)
	{
		int noDelay = 1;
		setsockopt(connection, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));
		std::lock_guard<std::mutex> lock(m_lock);
		m_socket = connection;
	}

	// The messages of the engine, until it closes the connection.
	std::vector<uint8_t> in;
	char chunk[65536];
	while (connection != INVALID_SOCKET)
	{
		const int count = recv(connection, chunk, sizeof(chunk), 0);
		if (count <= 0)
			break;
		in.insert(in.end(), chunk, chunk + count);
		size_t offset = 0;
		while (in.size() - offset >= 5)
		{
			const uint32_t size = readU32(in, offset);
			if (size == 0 || size > 64u * 1024u * 1024u)
			{
				offset = in.size();
				break;
			}
			if (in.size() - offset - 4 < size)
				break;
			const uint8_t kind = in[offset + 4];
			std::vector<uint8_t> payload(in.begin() + static_cast<std::ptrdiff_t>(offset + 5), in.begin() + static_cast<std::ptrdiff_t>(offset + 4 + size));
			offset += 4 + size;
			handle(kind, payload);
		}
		in.erase(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(offset));
	}
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (m_socket != INVALID_SOCKET)
			closesocket(static_cast<SOCKET>(m_socket));
		m_socket = INVALID_SOCKET;
	}
	if (!running->waitFor(m_stopping ? 10000 : 3000))
		running->terminate();
	running->waitFor(5000);
	const int code = running->exitCode();
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_process.reset();
		m_pid = 0;
	}
	dropWays();
	if (m_embedded)
	{
		m_embedded = false;
		if (m_embed)
			m_embed(0, 0);
	}
	// A benchmark ends with its engine.
	benchmarkEnded(1, m_stopping ? "the engine was stopped" : "the engine stopped, code " + std::to_string(code), true);
	if (m_stopping || generation != m_generation)
	{
		logLine("the engine ended, code %d", code);
		return;
	}
	// An engine that ended by itself crashed: the page hears it as from the engine page, and the shell starts it again.
	// Its reason, when it gave one (a release crash under the shell, LobbyFrontend.cpp), is the last of its output.
	std::string reason;
	std::string output;
	if (readFile(outLog, output))
	{
		const size_t at = output.rfind("Release crash: ");
		if (at != std::string::npos)
			reason = output.substr(at + 15, output.find_first_of("\r\n", at) - at - 15);
	}
	const std::string stopped = neverUp ? "the engine did not come up in " + std::to_string(CONNECT_WAIT_MS / 1000) + " s and was ended"
		: "the engine stopped, code " + std::to_string(code);
	const std::string message = stopped + (reason.empty() ? "" : ": " + reason);
	logLine("%s", neverUp ? message.c_str() : ("the engine stopped by itself, code " + std::to_string(code) + (reason.empty() ? "" : ": " + reason)).c_str());
	json match;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		match = m_match;
		m_match = nullptr;
		m_state = "crashed";
		m_leaveWaiters.clear();
	}
	m_emit("crashed", json{ { "message", message }, { "match", match } });
	if (!match.is_null())
		m_raise(WINDOW_LOBBY);
}

bool EngineHost::sendMessage(uint8_t kind, const std::vector<uint8_t>& payload)
{
	std::vector<uint8_t> frame(5);
	const uint32_t size = static_cast<uint32_t>(payload.size() + 1);
	for (int i = 0; i < 4; ++i)
		frame[static_cast<size_t>(i)] = static_cast<uint8_t>(size >> (8 * i));
	frame[4] = kind;
	frame.insert(frame.end(), payload.begin(), payload.end());
	std::lock_guard<std::mutex> lock(m_lock);
	if (m_socket == INVALID_SOCKET)
		return false;
	size_t sent = 0;
	while (sent < frame.size())
	{
		const int count = ::send(static_cast<SOCKET>(m_socket), reinterpret_cast<const char*>(frame.data() + sent), static_cast<int>(frame.size() - sent), MSG_NOSIGNAL);
		if (count <= 0)
			return false;
		sent += static_cast<size_t>(count);
	}
	return true;
}

void EngineHost::handle(uint8_t kind, const std::vector<uint8_t>& payload)
{
	if (kind == TO_LOBBY_BENCHMARK)
	{
		benchmarkMessage(payload);
		return;
	}
	if (kind == TO_LOBBY_WINDOW)
	{
		if (payload.size() >= 8)
			embedWindow(readU32(payload, 0), readU32(payload, 4));
		return;
	}
	bool benchmark;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		benchmark = m_benchmark.running;
	}
	// The match of a benchmark is the shell's: the page hears nothing of it, as of the engine that the engine page starts for
	// its run in the browser. Its picture comes to the front once it shows; the page's strip is behind it, so the engine draws
	// one with STOP over the run. Esc or that STOP end it, as the page has no menu over it: the engine asks for the menu.
	if (benchmark)
	{
		switch (kind)
		{
			case TO_LOBBY_MATCH_ENDED:
				benchmarkEnded(payload.empty() ? 0 : payload[0]);
				return;
			case TO_LOBBY_LOADING:
				if (!payload.empty() && payload[0] == LOADING_MATCH_SHOWS)
					m_raise(WINDOW_GAME);
				return;
			case TO_LOBBY_SHOW_PAGE:
				logLine("the player stops the benchmark in the game (Esc or its STOP)");
				{
					std::lock_guard<std::mutex> lock(m_lock);
					m_benchmark.escaped = !m_benchmark.stopped;
				}
				stopBenchmark();
				return;
			case TO_LOBBY_WAITING:
				return;
			default:
				break;
		}
	}
	switch (kind)
	{
		case TO_LOBBY_HELLO:
		{
			std::function<void()> after;
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_dataChecksum = hex8(readU32(payload, 8));
				m_protocol = payload.size() >= 20 ? readU32(payload, 12) : 0;
				m_logicHz = payload.size() >= 20 ? readU32(payload, 16) : 0;
				m_state = "ready";
				after.swap(m_afterReady);
			}
			logLine("the engine is up: %ux%u, data %s, protocol %u, logic %u a second", readU16(payload, 4), readU16(payload, 6),
				m_dataChecksum.c_str(), m_protocol, m_logicHz);
			// The engine's window, which lives in the shell's when the engine was started so (an engine of before says
			// nothing of its window).
			if (payload.size() >= 28)
				embedWindow(readU32(payload, 20), readU32(payload, 24));
			m_emit("ready", json{ { "dataChecksum", m_dataChecksum } });
			if (after)
				after();
			return;
		}
		case TO_LOBBY_MATCH_ENDED:
			matchEnded(payload);
			return;
		case TO_LOBBY_RESIZE:
			return;
		default:
			break;
	}
	if (kind == TO_LOBBY_SETTINGS)
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_settings = payload;
	}
	m_emit("frontend", json{ { "kind", kind }, { "payload", payload } });
	if (kind == TO_LOBBY_SHOW_PAGE)
		m_raise(WINDOW_PAGE);
	if (kind == TO_LOBBY_LOADING && !payload.empty() && payload[0] == LOADING_MATCH_SHOWS)
	{
		json match;
		{
			std::lock_guard<std::mutex> lock(m_lock);
			if (m_match.is_object())
				m_match["shown"] = true;
			match = m_match;
		}
		if (match.is_object())
		{
			m_emit("matchshown", match);
			m_raise(WINDOW_GAME);
		}
	}
}

void EngineHost::matchEnded(const std::vector<uint8_t>& payload)
{
	// The message first, as the engine page has it, then the event.
	m_emit("frontend", json{ { "kind", TO_LOBBY_MATCH_ENDED }, { "payload", payload } });
	const uint8_t reason = payload.empty() ? 0 : payload[0];
	json detail;
	std::vector<std::function<void(const json&)>> waiters;
	int restartAt = 0;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		detail = m_match.is_object() ? m_match : json::object();
		if (reason == 1)
			detail["reason"] = "failed";
		else if (reason == 2)
		{
			detail["reason"] = "rejected";
			detail["serverChecksum"] = hex8(readU32(payload, 1));
			detail["dataChecksum"] = hex8(readU32(payload, 5));
		}
		else if (reason == 3)
		{
			detail["reason"] = "frameRate";
			detail["serverRate"] = readU32(payload, 1);
			detail["engineRate"] = readU32(payload, 5);
			restartAt = static_cast<int>(readU32(payload, 1));
		}
		else if (reason == 4)
		{
			detail["reason"] = "protocol";
			const uint32_t theirs = readU32(payload, 1);
			detail["serverProtocol"] = theirs == 0xFFFFFFFFu ? json(nullptr) : json(theirs);
			detail["engineProtocol"] = readU32(payload, 5);
		}
		else
		{
			// What the player chose counts before what the link did, as on the engine page.
			const uint8_t how = payload.size() >= 2 ? payload[1] : 0;
			detail["reason"] = m_leaving ? (m_surrendering ? "surrendered" : "left")
				: how == 1 ? "connectionLost" : how == 2 ? "left" : how == 3 ? "surrendered" : "normal";
		}
		m_match = nullptr;
		m_state = "ready";
		m_leaving = false;
		m_surrendering = false;
		waiters.swap(m_leaveWaiters);
	}
	logLine("the match ended: %s", detail["reason"].get<std::string>().c_str());
	dropWays();
	if (reason == 1)
	{
		detail.erase("reason");
		m_emit("matchfailed", detail);
	}
	else
		m_emit("matchended", detail);
	for (auto& waiter : waiters)
		waiter(detail);
	m_raise(WINDOW_LOBBY);
	// Another rate of the logic: the engine starts again at the server's, and the lobby joins the match again.
	if (restartAt > 0)
	{
		EngineLaunch again = m_launch;
		again.logicHz = restartAt;
		std::thread([this, again] { start(again); }).detach();
	}
}

void EngineHost::startMatch(const json& ticket, const json& options, const std::string& lobbyOrigin,
	std::function<void(const json& match, const std::string& error)> done, const std::string& more)
{
	std::string state;
	uint32_t logicHz;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		state = m_state;
		logicHz = m_logicHz;
	}
	if (state != "ready")
	{
		done(json(), state == "match" ? "a match runs already" : "the game is not ready yet");
		return;
	}
	// A ticket of another rate of the logic: the engine starts again at that rate first, as the page does.
	const int wanted = field(ticket, "logicFramesPerSecond").is_number() ? field(ticket, "logicFramesPerSecond").get<int>() : 0;
	if (wanted > 0 && static_cast<uint32_t>(wanted) != logicHz)
	{
		logLine("the ticket steps %d frames of the logic a second, the engine %u: it starts again", wanted, logicHz);
		EngineLaunch again = m_launch;
		again.logicHz = wanted;
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_afterReady = [this, ticket, options, lobbyOrigin, done, more] {
				std::thread([this, ticket, options, lobbyOrigin, done, more] { startMatch(ticket, options, lobbyOrigin, done, more); }).detach();
			};
		}
		// Not on the thread of the caller, the page's: the engine that runs takes a moment to quit.
		std::thread([this, again] { start(again); }).detach();
		return;
	}

	const std::string matchId = text(field(ticket, "matchId"));
	std::string compact;
	for (char c : matchId)
	{
		if (c != '-' && c != '{' && c != '}')
			compact += static_cast<char>(tolower(c));
	}
	const bool spectator = truth(field(ticket, "spectator"));
	uint16_t localPort = 0;
	dropWays();
	if (spectator && !text(field(ticket, "relayPath")).empty())
	{
		// A spectator watches the broadcast of the relay of the lobby, which the engine asks the shell for on the loopback.
		m_watch.reset(new WatchRelay(m_tunnelOrigin.empty() ? lobbyOrigin : m_tunnelOrigin, m_tunnelHeaders));
		localPort = m_watch->port();
		if (localPort == 0)
		{
			dropWays();
			done(json(), "the relay of the lobby could not open a port");
			return;
		}
	}
	else if (truth(field(ticket, "tunnel")))
	{
		std::string ws = m_tunnelOrigin.empty() ? lobbyOrigin : m_tunnelOrigin;
		if (ws.rfind("https://", 0) == 0)
			ws = "wss://" + ws.substr(8);
		else if (ws.rfind("http://", 0) == 0)
			ws = "ws://" + ws.substr(7);
		// The direct way past Cloudflare, when the lobby gives one with the hash of its certificate (directUrl, directCertificate).
		m_tunnel.reset(new GameTunnel(ws + "/play/" + compact + "?token=" + text(field(ticket, "token")),
			text(field(ticket, "directUrl")), text(field(ticket, "directCertificate")), m_tunnelHeaders));
		localPort = m_tunnel->port();
		if (localPort == 0)
		{
			dropWays();
			done(json(), "the tunnel to the lobby could not open a port");
			return;
		}
	}
	const std::wstring tickets = join(dataFolder(), L"tickets");
	makeFolders(tickets);
	const std::wstring config = join(tickets, widen("client-" + compact + (spectator ? "-spectator" : "") + ".cfg"));
	if (!writeFile(config, buildClientConfig(ticket, options, localPort, hostOf(lobbyOrigin)) + more))
	{
		dropWays();
		done(json(), "the config of the match could not be written");
		return;
	}
	json match = { { "matchId", matchId }, { "slot", field(ticket, "slot") }, { "spectator", spectator }, { "mapId", field(ticket, "mapId") }, { "shown", false } };
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_match = match;
		m_state = "match";
		m_leaving = false;
		m_surrendering = false;
	}
	m_raise(WINDOW_MATCH);
	allowEngineFront();
	const std::string path = narrow(config);
	logLine("the match %s starts with %s", matchId.c_str(), path.c_str());
	if (!sendMessage(TO_GAME_START_MATCH, std::vector<uint8_t>(path.begin(), path.end())))
	{
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_match = nullptr;
			m_state = "ready";
		}
		dropWays();
		m_raise(WINDOW_LOBBY);
		done(json(), "the engine is not connected");
		return;
	}
	m_emit("matchstarted", match);
	done(match, "");
}

void EngineHost::leaveMatch(bool surrender, std::function<void(const json& detail)> done)
{
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (!m_match.is_object())
		{
			done(json{ { "reason", "none" } });
			return;
		}
		m_leaving = true;
		m_surrendering = surrender;
		m_leaveWaiters.push_back(done);
	}
	sendMessage(surrender ? TO_GAME_SURRENDER : TO_GAME_LEAVE_MATCH, {});
}

void EngineHost::frontendSend(int kind, const std::vector<uint8_t>& payload)
{
	// Back in the match: the game takes the front again. A page over it, as the page of a pause that came without the player
	// asking: the shell's window comes over the game (the engine let it, LobbyFrontend::showWaiting).
	if (kind == TO_GAME_OVERLAY && !payload.empty() && payload[0] == 0)
	{
		allowEngineFront();
		m_raise(WINDOW_GAME);
	}
	else if (kind == TO_GAME_OVERLAY && !payload.empty())
		m_raise(WINDOW_PAGE);
	sendMessage(static_cast<uint8_t>(kind), payload);
}

void EngineHost::mapsChanged()
{
	sendMessage(TO_GAME_MAPS_CHANGED, {});
}

void EngineHost::replaySettings()
{
	std::vector<uint8_t> settings;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		settings = m_settings;
	}
	if (!settings.empty())
		m_emit("frontend", json{ { "kind", TO_LOBBY_SETTINGS }, { "payload", settings } });
}

void EngineHost::allowEngineFront()
{
	allowForeground(m_pid);
}

void EngineHost::embedWindow(uint32_t hwnd, uint32_t x11Window)
{
	m_embedded = hwnd != 0 || x11Window != 0;
	logLine("the engine's window (0x%x, of X11 0x%x) lives in the shell's", hwnd, x11Window);
	if (m_embed)
		m_embed(hwnd, x11Window);
}

void EngineHost::placeEngine(int x, int y, int width, int height)
{
	std::vector<uint8_t> payload(8);
	const uint16_t values[4] = { static_cast<uint16_t>(static_cast<int16_t>(x)), static_cast<uint16_t>(static_cast<int16_t>(y)),
		static_cast<uint16_t>(width), static_cast<uint16_t>(height) };
	for (int i = 0; i < 4; ++i)
	{
		payload[static_cast<size_t>(2 * i)] = static_cast<uint8_t>(values[i]);
		payload[static_cast<size_t>(2 * i + 1)] = static_cast<uint8_t>(values[i] >> 8);
	}
	sendMessage(TO_GAME_PLACE, payload);
}

void EngineHost::focusEngine()
{
	sendMessage(TO_GAME_FOCUS, {});
}

bool EngineHost::leaveWindowsToWine(const EngineLaunch& launch)
{
	// Wine's own option, Managed=N for the engine's program only: its windows are unmanaged, so that no window manager takes
	// them and Wine places them itself, at the places of the screen the shell gives it. A window of Wine that a window
	// manager places is one Wine waits on: in the shell's window, where no window manager is, its state and its place went
	// wrong from Wine 9.22 on (WineHQ bugs 57603, 57754). Once for each prefix, which keeps it.
	std::string prefix;
	for (const auto& variable : launch.environment)
	{
		if (variable.first == "STEAM_COMPAT_DATA_PATH" || variable.first == "WINEPREFIX")
			prefix = variable.second;
	}
	if (prefix.empty())
	{
		const char* wineprefix = std::getenv("WINEPREFIX");
		prefix = wineprefix != nullptr && *wineprefix != 0 ? wineprefix : "(the default prefix)";
	}
	const std::wstring done = join(dataFolder(), L"wine-unmanaged.txt");
	std::string prefixes;
	readFile(done, prefixes);
	if (("\n" + prefixes).find("\n" + prefix + "\n") != std::string::npos)
		return true;
	const std::wstring exe = launch.exe.substr(launch.exe.find_last_of(L"\\/") + 1);
	std::vector<std::wstring> argv = launch.runner;
	for (const std::wstring& part : { std::wstring(L"reg"), std::wstring(L"add"), L"HKCU\\Software\\Wine\\AppDefaults\\" + exe + L"\\X11 Driver",
			 std::wstring(L"/v"), std::wstring(L"Managed"), std::wstring(L"/t"), std::wstring(L"REG_SZ"), std::wstring(L"/d"), std::wstring(L"N"),
			 std::wstring(L"/f") })
		argv.push_back(part);
	ChildProcess reg;
	std::string error;
	const std::wstring folder = launch.exe.substr(0, launch.exe.find_last_of(L"\\/"));
	const bool started = reg.start(argv, folder, launch.environment, join(dataFolder(), L"wine-unmanaged.log"), error);
	const bool ended = started && reg.waitFor(120000);
	if (!ended || reg.exitCode() != 0)
	{
		if (started && !ended)
			reg.terminate();
		logLine("Wine's option Managed=N for %s could not be set in %s (%s): the engine's window stays a window of its own",
			narrow(exe).c_str(), prefix.c_str(), !error.empty() ? error.c_str() : ended ? "reg failed" : "reg did not end in 120 s");
		return false;
	}
	writeFile(done, prefixes + prefix + "\n");
	logLine("Wine's option Managed=N for %s is set in %s", narrow(exe).c_str(), prefix.c_str());
	return true;
}

void EngineHost::runBenchmark(const std::string& recording, int detail, int logicHz, std::function<bool()> stopped, BenchmarkProgress progress,
	BenchmarkDone done, bool restarted)
{
	std::string state;
	bool running;
	uint32_t engineHz;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		state = m_state;
		running = m_benchmark.running;
		engineHz = m_logicHz;
	}
	if (running)
	{
		done(json(), "a benchmark runs already");
		return;
	}
	if (stopped && stopped())
	{
		done(json(), "stopped");
		return;
	}
	if (state != "ready")
	{
		done(json(), state == "match" ? "not during a match" : "the game is not ready yet");
		return;
	}
	// A recording of another rate of the logic: the engine starts again at its rate first, as for a ticket.
	if (logicHz > 0 && static_cast<uint32_t>(logicHz) != engineHz)
	{
		if (restarted)
		{
			done(json(), "the engine did not start at the " + std::to_string(logicHz) + " frames of the logic a second of the recording");
			return;
		}
		logLine("the recording of the benchmark steps %d frames of the logic a second, the engine %u: it starts again", logicHz, engineHz);
		EngineLaunch again = m_launch;
		again.logicHz = logicHz;
		{
			std::lock_guard<std::mutex> lock(m_lock);
			m_afterReady = [this, recording, detail, logicHz, stopped, progress, done] {
				std::thread([this, recording, detail, logicHz, stopped, progress, done] {
					runBenchmark(recording, detail, logicHz, stopped, progress, done, true);
				}).detach();
			};
		}
		std::thread([this, again] { start(again); }).detach();
		return;
	}
	// The config of the run: the detail level, then the recording as the site has it, its own config lines and its broadcast.
	const std::wstring tickets = join(dataFolder(), L"tickets");
	makeFolders(tickets);
	const std::wstring config = join(tickets, L"benchmark.cfg");
	if (!writeFile(config, (detail >= 0 ? "detail=" + std::to_string(detail) + "\n" : std::string()) + recording))
	{
		done(json(), "the config of the benchmark could not be written");
		return;
	}
	{
		std::lock_guard<std::mutex> lock(m_lock);
		m_benchmark = Benchmark();
		m_benchmark.running = true;
		m_benchmark.progress = std::move(progress);
		m_benchmark.done = std::move(done);
		m_match = nullptr;
		m_state = "match";
		m_leaving = false;
		m_surrendering = false;
	}
	dropWays();
	m_raise(WINDOW_MATCH);
	allowEngineFront();
	m_emit("state", json::object());
	const std::string path = narrow(config);
	logLine("the benchmark starts with %s, %.1f MB, detail %d", path.c_str(), recording.size() / 1048576.0, detail);
	if (!sendMessage(TO_GAME_START_MATCH, std::vector<uint8_t>(path.begin(), path.end())))
		benchmarkEnded(1, "the engine is not connected");
}

bool EngineHost::stopBenchmark()
{
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (!m_benchmark.running)
			return false;
		if (m_benchmark.stopped)
			return true;
		m_benchmark.stopped = true;
	}
	logLine("the benchmark stops");
	sendMessage(TO_GAME_LEAVE_MATCH, {});
	return true;
}

void EngineHost::benchmarkMessage(const std::vector<uint8_t>& payload)
{
	if (payload.empty())
		return;
	const bool done = payload[0] != 0;
	const std::string text(payload.begin() + 1, payload.end());
	const json message = json::parse(text, nullptr, false);
	if (!message.is_object())
	{
		logLine("a message of the benchmark that the shell does not read: %s", text.substr(0, 200).c_str());
		return;
	}
	BenchmarkProgress progress;
	bool inMatch = false;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (!m_benchmark.running)
			inMatch = m_match.is_object();
		else if (done)
			m_benchmark.result = message;
		else
			progress = m_benchmark.progress;
	}
	// A benchmark in a match, a game server's: the page has it as the engine page gives it.
	if (inMatch)
	{
		if (done)
			logLine("the result of the benchmark of the match: %s", text.substr(0, text.find(",\"histogramMs\"")).c_str());
		if (m_matchBenchmark)
			m_matchBenchmark(message, done);
		return;
	}
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (!m_benchmark.running)
			return;
	}
	if (done)
		logLine("the result of the benchmark: %s", text.substr(0, text.find(",\"histogramMs\"")).c_str());
	else if (progress && message.contains("progress") && message["progress"].is_object())
		progress(message["progress"]);
}

void EngineHost::benchmarkEnded(uint8_t reason, const std::string& failure, bool engineGone)
{
	Benchmark run;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (!m_benchmark.running)
			return;
		run = std::move(m_benchmark);
		m_benchmark = Benchmark();
		// An engine that stopped is not ready: the shell's way of a crash goes on.
		if (!engineGone)
			m_state = "ready";
	}
	std::string error;
	// The page's STOP knows that it stopped the run; a stop in the game is news to it. Both start with "stopped", which the
	// lobby takes for the player's stop; a lobby of before showed the second as the run's error.
	if (run.stopped)
		error = run.escaped ? "stopped in the game before its end" : "stopped";
	else if (!failure.empty())
		error = failure;
	else if (run.result.is_object() && run.result.contains("error"))
		error = "the recording is of other data of the game (" + run.result.value("dataChecksum", std::string("?")) + "), these are "
			+ run.result.value("ours", std::string("?")) + ": it needs the same patch";
	else if (!run.result.is_object())
		error = reason == 1 ? "the engine could not play the recording" : "the benchmark ended without a result";
	logLine("the benchmark is over: %s", error.empty() ? "its result came" : error.c_str());
	m_raise(WINDOW_LOBBY);
	if (!engineGone)
		m_emit("state", json::object());
	if (run.done)
		run.done(error.empty() ? run.result : json(), error);
}

} // namespace shell
