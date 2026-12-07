// The way of the authoritative client of the browser port to its game server: a browser has no UDP, so
// each datagram goes as one binary message over a WebSocket to the lobby, which hands it to the game
// server, and its answers come back the same way. That is the tunnel of the lobby app on the desktop
// (GameTunnel.cs of the lobby, at /play/{match}?token={token}), here inside the engine. In place of the
// UdpSocket of UdpLink (AuthoritativeClient.cpp). A broken or silent connection is made again; the game
// takes the datagrams lost meanwhile as any other lost ones.
#pragma once

#include <deque>
#include <string>
#include <vector>

#include "NetAddress.h"

class WebTunnelSocket : public NetAuthority::DatagramSink
{
public:
	WebTunnelSocket();
	virtual ~WebTunnelSocket() override;

	/// Starts to connect to the ws:// or wss:// address. The datagrams come from the given address of the
	/// game server, which the client checks.
	bool open(const std::string& url, const NetAuthority::NetAddress& server);
	void close();

	/// No port: the lobby knows the client by its connection.
	uint16_t getLocalPort() const { return 0; }

	/// Dropped while no connection is open: the game sends again.
	virtual void sendDatagram(const NetAuthority::NetAddress& to, const uint8_t* data, size_t size) override;

	/// The size of the next datagram that came, 0 when none waits. Connects again as needed.
	int receiveFrom(NetAuthority::NetAddress& from, uint8_t* buffer, size_t capacity);

	// The callbacks of the WebSocket of Emscripten.
	void onOpen();
	void onMessage(const uint8_t* data, size_t size);
	void onClose(const char* why);

private:
	void connect();
	void drop(const char* why, double wait);
	void update();

	enum State { CLOSED, CONNECTING, OPEN };

	std::string m_url;
	NetAuthority::NetAddress m_server;
	int m_socket;
	State m_state;
	int m_attempt;
	double m_connectStarted;
	double m_retryAt;
	double m_wait;
	double m_lastReceived;
	double m_lastSent;
	double m_lastUpdate;	///< when update() last ran: a longer gap is a stall of the engine, no silence of the way
	bool m_heard;
	std::deque<std::vector<uint8_t>> m_received;
};
