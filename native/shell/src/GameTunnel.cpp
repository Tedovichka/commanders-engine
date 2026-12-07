#include "GameTunnel.h"

#include "Platform.h"

#include "Net.h"

#include <chrono>
#include <vector>

#if defined(_WIN32) && !defined(SIO_UDP_CONNRESET)
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

namespace shell
{

namespace
{
/// A connection that has not opened by then is given up and made again: one may hang on the way.
const int CONNECT_TIMEOUT_MS = 8000;
/// A connection on which nothing comes for so long while the game keeps sending is dead, though neither side said so
/// (a stall on the way, as to Cloudflare). The game server answers every frame, so a new one takes its place at once.
const uint64_t SILENCE_MS = 3000;
/// How long the direct way may take to open before the usual one is taken (DirectWay.ConnectTimeout).
const int DIRECT_CONNECT_TIMEOUT_MS = 4000;
/// The buffers of the UDP socket: a battle of thousands of units sends more than a megabyte a second, and the 64 KB of
/// Windows let the datagrams of a slow frame go (DirectWay.UdpBufferBytes).
const int UDP_BUFFER_BYTES = 4 * 1024 * 1024;
/// A line of the traffic in the log this often.
const uint64_t TRAFFIC_LOG_MS = 10000;

/// The address of the tunnel on the direct way: the direct address with the path and query of the usual one (DirectWay.Url).
std::string directAddress(const std::string& direct, const std::string& usual)
{
	std::string base = direct;
	while (!base.empty() && base.back() == '/')
		base.pop_back();
	const size_t scheme = usual.find("://");
	const size_t path = scheme == std::string::npos ? std::string::npos : usual.find('/', scheme + 3);
	return base + (path == std::string::npos ? "/" : usual.substr(path));
}
}

uint64_t GameTunnel::now()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

GameTunnel::GameTunnel(const std::string& url, const std::string& directUrl, const std::string& directPin,
	const std::vector<std::pair<std::string, std::string>>& headers)
	: m_url(url), m_direct(directUrl.empty() || directPin.empty() ? std::string() : directAddress(directUrl, url)), m_pin(directPin), m_headers(headers),
	  m_udp(INVALID_SOCKET), m_port(0), m_stop(false), m_socket(nullptr), m_gameAddress(0), m_gamePort(0), m_lastFromGame(0), m_lastToGame(0),
	  m_countSince(now()), m_bytesIn(0), m_bytesOut(0), m_datagramsIn(0), m_datagramsOut(0), m_largestIn(0), m_largestOut(0),
	  m_totalIn(0), m_totalOut(0), m_peakInPerSecond(0), m_started(now())
{
	startSockets();
	SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	SocketLength length = sizeof(address);
	if (udp == INVALID_SOCKET || bind(udp, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0
		|| getsockname(udp, reinterpret_cast<sockaddr*>(&address), &length) != 0)
	{
		logLine("the tunnel cannot open a UDP port on the loopback: %d", lastSocketError());
		if (udp != INVALID_SOCKET)
			closesocket(udp);
		return;
	}
#ifdef _WIN32
	// Windows ends a receive with WSAECONNRESET when an answer went to a port that the game closed: not here.
	BOOL reset = FALSE;
	DWORD returned = 0;
	WSAIoctl(udp, SIO_UDP_CONNRESET, &reset, sizeof(reset), nullptr, 0, &returned, nullptr, nullptr);
#endif
	// The receive comes back now and then to see whether the tunnel ends: under Wine closing the socket does not end a
	// receive that waits in another thread.
	setReceiveTimeout(udp, 250);
	int buffer = UDP_BUFFER_BYTES;
	setsockopt(udp, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
	setsockopt(udp, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
	m_udp = udp;
	m_port = ntohs(address.sin_port);
	logLine("the tunnel takes the game's UDP on 127.0.0.1:%u to %s%s%s", m_port, m_url.substr(0, m_url.find('?')).c_str(),
		m_direct.empty() ? "" : ", the direct way first: ", m_direct.substr(0, m_direct.find('?')).c_str());
	m_fromGame = std::thread([this] { fromGame(); });
	m_connect = std::thread([this] { connectLoop(); });
}

GameTunnel::~GameTunnel()
{
	m_stop = true;
	{
		std::lock_guard<std::mutex> lock(m_lock);
		if (m_socket != nullptr)
			m_socket->close();
	}
	if (m_udp != INVALID_SOCKET)
		closesocket(static_cast<SOCKET>(m_udp));
	if (m_fromGame.joinable())
		m_fromGame.join();
	if (m_connect.joinable())
		m_connect.join();
	logTraffic(true);
	logLine("the tunnel is closed");
}

void GameTunnel::setWay(const char* way)
{
	std::lock_guard<std::mutex> lock(m_countLock);
	m_way = way;
}

void GameTunnel::count(bool toGameSide, size_t bytes)
{
	std::lock_guard<std::mutex> lock(m_countLock);
	if (toGameSide)
	{
		m_bytesIn += bytes;
		++m_datagramsIn;
		m_largestIn = bytes > m_largestIn ? bytes : m_largestIn;
		m_totalIn += bytes;
	}
	else
	{
		m_bytesOut += bytes;
		++m_datagramsOut;
		m_largestOut = bytes > m_largestOut ? bytes : m_largestOut;
		m_totalOut += bytes;
	}
}

void GameTunnel::logTraffic(bool final)
{
	std::lock_guard<std::mutex> lock(m_countLock);
	const uint64_t at = now();
	const uint64_t ms = at - m_countSince;
	if (!final && ms < TRAFFIC_LOG_MS)
		return;
	if (ms > 0 && m_datagramsIn + m_datagramsOut > 0)
	{
		const uint64_t inPerSecond = m_bytesIn * 1000 / ms;
		m_peakInPerSecond = inPerSecond > m_peakInPerSecond ? inPerSecond : m_peakInPerSecond;
		logLine("the tunnel (%s): to the game %llu KB/s in %llu datagrams/s (largest %llu B), from it %llu KB/s in %llu datagrams/s (largest %llu B)",
			m_way.empty() ? "closed" : m_way.c_str(), static_cast<unsigned long long>(inPerSecond / 1024),
			static_cast<unsigned long long>(m_datagramsIn * 1000 / ms), static_cast<unsigned long long>(m_largestIn),
			static_cast<unsigned long long>(m_bytesOut * 1000 / ms / 1024), static_cast<unsigned long long>(m_datagramsOut * 1000 / ms),
			static_cast<unsigned long long>(m_largestOut));
	}
	if (final)
	{
		const uint64_t seconds = (at - m_started) / 1000;
		logLine("the tunnel in all: %llu s, to the game %llu KB (peak %llu KB/s over 10 s), from it %llu KB", static_cast<unsigned long long>(seconds),
			static_cast<unsigned long long>(m_totalIn / 1024), static_cast<unsigned long long>(m_peakInPerSecond / 1024),
			static_cast<unsigned long long>(m_totalOut / 1024));
	}
	m_countSince = at;
	m_bytesIn = m_bytesOut = m_datagramsIn = m_datagramsOut = m_largestIn = m_largestOut = 0;
}

void GameTunnel::fromGame()
{
	std::vector<uint8_t> datagram(65536);
	while (!m_stop)
	{
		sockaddr_in from = {};
		SocketLength length = sizeof(from);
		const int received = recvfrom(static_cast<SOCKET>(m_udp), reinterpret_cast<char*>(datagram.data()), static_cast<int>(datagram.size()), 0,
			reinterpret_cast<sockaddr*>(&from), &length);
		if (received < 0)
		{
			if (m_stop)
				return;
			continue;
		}
		// Only the game on this machine sends here.
		if ((ntohl(from.sin_addr.s_addr) >> 24) != 127)
			continue;
		m_gameAddress = from.sin_addr.s_addr;
		m_gamePort = from.sin_port;
		m_lastFromGame = now();
		count(false, static_cast<size_t>(received));
		logTraffic(false);
		std::lock_guard<std::mutex> lock(m_lock);
		if (m_socket != nullptr)
			m_socket->sendBinary(datagram.data(), static_cast<size_t>(received));
	}
}

void GameTunnel::connectLoop()
{
	int waitMs = 1000;
	int attempt = 0;
	while (!m_stop)
	{
		++attempt;
		WebSocket* socket = new WebSocket();
		std::string error;
		bool open = false;
		if (!m_direct.empty())
		{
			std::string directError;
			open = socket->connect(m_direct, DIRECT_CONNECT_TIMEOUT_MS, directError, m_pin);
			if (open)
			{
				setWay("direct");
				logLine(attempt == 1 ? "the game reaches its server the direct way" : "the game reaches its server the direct way, at attempt %d", attempt);
			}
			else if (!m_stop)
			{
				logLine("the direct way of the lobby did not open, the game goes through the lobby: %s", directError.c_str());
				delete socket;
				socket = new WebSocket();
			}
		}
		const uint64_t started = now();
		if (!open && !m_stop && socket->connect(m_url, CONNECT_TIMEOUT_MS, error, std::string(), m_headers))
		{
			open = true;
			setWay("lobby");
			logLine(attempt == 1 ? "the game reaches its server through the lobby" : "the game reaches its server through the lobby, at attempt %d", attempt);
		}
		if (open)
		{
			waitMs = 1000;
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_socket = socket;
			}
			if (toGame(*socket))
			{
				logLine("nothing came through the lobby for %u seconds, the game connects again", static_cast<unsigned>(SILENCE_MS / 1000));
				waitMs = 0;
			}
			else if (!m_stop)
				logLine("the way of the game broke, attempt %d", attempt);
			{
				std::lock_guard<std::mutex> lock(m_lock);
				m_socket = nullptr;
			}
			setWay("");
		}
		else if (!m_stop)
		{
			logLine("the way of the game through the lobby did not open, attempt %d: %s", attempt, error.c_str());
			// One that timed out connects again at once.
			if (now() - started >= static_cast<uint64_t>(CONNECT_TIMEOUT_MS) - 100)
				waitMs = 0;
		}
		delete socket;
		for (int waited = 0; waited < waitMs && !m_stop; waited += 50)
			sleepMs(50);
		waitMs = waitMs * 2 < 1000 ? 1000 : waitMs * 2 > 5000 ? 5000 : waitMs * 2;
	}
}

bool GameTunnel::toGame(WebSocket& socket)
{
	// The receive blocks: a watcher closes the connection when it falls silent while the game sends.
	std::atomic<bool> done(false);
	std::atomic<bool> silent(false);
	m_lastToGame = 0;
	std::thread watcher([&] {
		while (!done && !m_stop)
		{
			sleepMs(100);
			const uint64_t heard = m_lastToGame;
			const uint64_t at = now();
			if (heard != 0 && at - heard >= SILENCE_MS && at - m_lastFromGame < SILENCE_MS)
			{
				silent = true;
				socket.close();
				return;
			}
		}
	});
	std::vector<uint8_t> message;
	while (!m_stop && socket.receive(message))
	{
		m_lastToGame = now();
		count(true, message.size());
		const uint32_t address = m_gameAddress;
		if (address == 0 || message.empty())
			continue;
		sockaddr_in to = {};
		to.sin_family = AF_INET;
		to.sin_addr.s_addr = address;
		to.sin_port = m_gamePort;
		sendto(static_cast<SOCKET>(m_udp), reinterpret_cast<const char*>(message.data()), static_cast<int>(message.size()), 0,
			reinterpret_cast<const sockaddr*>(&to), sizeof(to));
	}
	done = true;
	watcher.join();
	return silent;
}

} // namespace shell
