// The way of the game to its game server through the lobby, as GameTunnel.cs of the desktop app: the game sends
// its UDP to a port of the shell on the loopback address, the shell carries each datagram as a binary message
// over a WebSocket to the lobby (/play/{match}?token=), which hands it to the game server, and the answers come
// back the same way. A broken WebSocket connects again; the game takes the datagrams lost meanwhile as any other.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace shell
{

class WebSocket;

class GameTunnel
{
public:
	/// url: ws:// or wss:// of the tunnel of the lobby for the match. directUrl and directPin: the direct way of the lobby
	/// past Cloudflare (DirectWay.cs), tried first at every connection when the ticket has it, with the hash of the
	/// lobby's own certificate.
	/// headers go with the connection through the lobby, as the key of a gate in front of it.
	GameTunnel(const std::string& url, const std::string& directUrl = std::string(), const std::string& directPin = std::string(),
		const std::vector<std::pair<std::string, std::string>>& headers = {});
	~GameTunnel();

	/// The port of the loopback address that the game sends its UDP to; 0 when none could be opened.
	uint16_t port() const { return m_port; }

private:
	void fromGame();
	void connectLoop();
	/// Carries the datagrams of the lobby to the game until the connection ends; true when it fell silent.
	bool toGame(WebSocket& socket);
	static uint64_t now();

	/// The traffic in the log every 10 s and at the end: datagrams and bytes each way, the largest datagram, the way.
	void count(bool toGameSide, size_t bytes);
	void logTraffic(bool final);
	void setWay(const char* way);

	std::string m_url;
	std::string m_direct;
	std::string m_pin;
	std::vector<std::pair<std::string, std::string>> m_headers;
	std::string m_way; ///< "direct" or "lobby", of the connection that is open
	uintptr_t m_udp;
	uint16_t m_port;
	std::atomic<bool> m_stop;
	std::mutex m_lock;
	WebSocket* m_socket;          ///< The open connection, or none
	std::atomic<uint32_t> m_gameAddress; ///< Where the game sends from, network order, 0 until it sent
	std::atomic<uint16_t> m_gamePort;
	std::atomic<uint64_t> m_lastFromGame;
	std::atomic<uint64_t> m_lastToGame;
	std::thread m_fromGame;
	std::thread m_connect;
	std::mutex m_countLock;
	uint64_t m_countSince;
	uint64_t m_bytesIn, m_bytesOut, m_datagramsIn, m_datagramsOut, m_largestIn, m_largestOut;       ///< since the last line
	uint64_t m_totalIn, m_totalOut, m_peakInPerSecond;                                                 ///< of the whole match
	uint64_t m_started;
};

} // namespace shell
