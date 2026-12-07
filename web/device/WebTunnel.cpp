// The way of the authoritative client to its game server over a WebSocket of the lobby, see WebTunnel.h.
// As GameTunnel.cs of the lobby app: a connection that does not open in 8 seconds is given up, a broken
// one connects again after 1 second, then 2, up to 5; one on which nothing came for 3 seconds while the
// game kept sending is dead though neither side said so, and a new one takes its place at once. A game
// that sends nothing, as one that loads, gets nothing either, and its connection stays.
#include "WebTunnel.h"

#include <emscripten.h>
#include <emscripten/websocket.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace
{
const double CONNECT_TIMEOUT_MS = 8000.0;
const double SILENCE_MS = 3000.0;
const double FIRST_WAIT_MS = 1000.0;
const double LONGEST_WAIT_MS = 5000.0;
// A gap between two updates longer than this is a stall of the engine (a hidden page held back by the browser).
const double STALL_MS = 500.0;
// For tests (commanders.freezeNetwork()): until then the datagrams go neither way, as on a network that froze.
double theFrozenUntil = 0.0;

void tunnelLog(const char* text)
{
	printf("[authority] the tunnel: %s\n", text);
}

bool onOpenCallback(int, const EmscriptenWebSocketOpenEvent*, void* user)
{
	static_cast<WebTunnelSocket*>(user)->onOpen();
	return true;
}

bool onMessageCallback(int, const EmscriptenWebSocketMessageEvent* event, void* user)
{
	if (!event->isText)
		static_cast<WebTunnelSocket*>(user)->onMessage(event->data, event->numBytes);
	return true;
}

bool onErrorCallback(int, const EmscriptenWebSocketErrorEvent*, void* user)
{
	static_cast<WebTunnelSocket*>(user)->onClose("an error");
	return true;
}

bool onCloseCallback(int, const EmscriptenWebSocketCloseEvent* event, void* user)
{
	char why[96];
	snprintf(why, sizeof(why), "closed with code %u", static_cast<unsigned>(event->code));
	static_cast<WebTunnelSocket*>(user)->onClose(why);
	return true;
}
} // namespace

WebTunnelSocket::WebTunnelSocket()
	: m_socket(0), m_state(CLOSED), m_attempt(0), m_connectStarted(0.0), m_retryAt(0.0), m_wait(FIRST_WAIT_MS),
	m_lastReceived(0.0), m_lastSent(0.0), m_lastUpdate(0.0), m_heard(false)
{
}

WebTunnelSocket::~WebTunnelSocket()
{
	close();
}

bool WebTunnelSocket::open(const std::string& url, const NetAuthority::NetAddress& server)
{
	if (!emscripten_websocket_is_supported())
	{
		tunnelLog("this browser has no WebSocket");
		return false;
	}
	m_url = url;
	m_server = server;
	m_attempt = 0;
	m_wait = FIRST_WAIT_MS;
	connect();
	return true;
}

void WebTunnelSocket::close()
{
	if (m_socket > 0)
	{
		emscripten_websocket_close(m_socket, 1000, "");
		emscripten_websocket_delete(m_socket);
	}
	m_socket = 0;
	m_state = CLOSED;
	m_received.clear();
}

void WebTunnelSocket::connect()
{
	++m_attempt;
	EmscriptenWebSocketCreateAttributes attributes;
	emscripten_websocket_init_create_attributes(&attributes);
	attributes.url = m_url.c_str();
	attributes.protocols = nullptr;
	attributes.createOnMainThread = false;
	m_socket = emscripten_websocket_new(&attributes);
	m_connectStarted = emscripten_get_now();
	m_heard = false;
	if (m_socket <= 0)
	{
		m_socket = 0;
		m_state = CLOSED;
		m_retryAt = m_connectStarted + m_wait;
		tunnelLog("no WebSocket could be made");
		return;
	}
	m_state = CONNECTING;
	emscripten_websocket_set_onopen_callback(m_socket, this, onOpenCallback);
	emscripten_websocket_set_onmessage_callback(m_socket, this, onMessageCallback);
	emscripten_websocket_set_onerror_callback(m_socket, this, onErrorCallback);
	emscripten_websocket_set_onclose_callback(m_socket, this, onCloseCallback);
}

void WebTunnelSocket::drop(const char* why, double wait)
{
	if (m_socket > 0)
	{
		emscripten_websocket_close(m_socket, 1000, "");
		emscripten_websocket_delete(m_socket);
	}
	m_socket = 0;
	m_state = CLOSED;
	char text[160];
	snprintf(text, sizeof(text), "%s, attempt %d; again in %.0f s", why, m_attempt, wait / 1000.0);
	tunnelLog(text);
	m_retryAt = emscripten_get_now() + wait;
	m_wait = wait <= 0.0 ? FIRST_WAIT_MS : (wait * 2.0 > LONGEST_WAIT_MS ? LONGEST_WAIT_MS : wait * 2.0);
}

void WebTunnelSocket::onOpen()
{
	m_state = OPEN;
	m_wait = FIRST_WAIT_MS;
	m_lastReceived = emscripten_get_now();
	tunnelLog(m_attempt == 1 ? "the game reaches its server through the lobby" : "the game reaches its server through the lobby again");
}

void WebTunnelSocket::onMessage(const uint8_t* data, size_t size)
{
	if (size == 0 || emscripten_get_now() < theFrozenUntil)
		return;
	m_received.emplace_back(data, data + size);
	m_lastReceived = emscripten_get_now();
	m_heard = true;
}

void WebTunnelSocket::onClose(const char* why)
{
	if (m_state == CLOSED)
		return;
	char text[128];
	snprintf(text, sizeof(text), "the way through the lobby broke (%s)", why);
	drop(text, m_wait);
}

void WebTunnelSocket::update()
{
	const double now = emscripten_get_now();
	// TheSuperHackers @bugfix tedovichka 14/11/2026 A stall of the engine itself is no silence of the way: the browser holds
	// a hidden page back for seconds at a time (Chrome on macOS), and what came meanwhile waits in the queue of the worker
	// behind the frame that runs first. That frame took the way for dead and connected again; the new way did not open
	// while the page stayed held back, and the server dropped the player of the match (14 Nov 2026). The time of the stall
	// counts neither for the silence nor for the wait of a connection.
	if (m_lastUpdate > 0.0 && now - m_lastUpdate > STALL_MS)
	{
		const double stalled = now - m_lastUpdate;
		m_lastReceived = std::min(now, m_lastReceived + stalled);
		m_connectStarted = std::min(now, m_connectStarted + stalled);
	}
	m_lastUpdate = now;
	switch (m_state)
	{
	case CLOSED:
		if (!m_url.empty() && now >= m_retryAt)
			connect();
		break;
	case CONNECTING:
		if (now - m_connectStarted > CONNECT_TIMEOUT_MS)
			drop("the way through the lobby did not open in 8 seconds", 0.0);
		break;
	case OPEN:
		if (m_heard && now - m_lastReceived > SILENCE_MS && now - m_lastSent < SILENCE_MS)
			drop("nothing came through the lobby for 3 seconds, the game connects again", 0.0);
		break;
	}
}

void WebTunnelSocket::sendDatagram(const NetAuthority::NetAddress&, const uint8_t* data, size_t size)
{
	m_lastSent = emscripten_get_now();
	if (m_state != OPEN || m_lastSent < theFrozenUntil)
		return;
	if (emscripten_websocket_send_binary(m_socket, const_cast<uint8_t*>(data), static_cast<uint32_t>(size)) != EMSCRIPTEN_RESULT_SUCCESS)
		drop("a datagram could not go through the lobby", m_wait);
}

int WebTunnelSocket::receiveFrom(NetAuthority::NetAddress& from, uint8_t* buffer, size_t capacity)
{
	update();
	while (!m_received.empty())
	{
		std::vector<uint8_t> datagram = std::move(m_received.front());
		m_received.pop_front();
		if (datagram.size() > capacity)
			continue;
		memcpy(buffer, datagram.data(), datagram.size());
		from = m_server;
		return static_cast<int>(datagram.size());
	}
	return 0;
}

// For tests: the datagrams of the tunnel go neither way for so many milliseconds (commanders.freezeNetwork()).
extern "C" EMSCRIPTEN_KEEPALIVE void web_tunnel_freeze(double milliseconds)
{
	theFrozenUntil = emscripten_get_now() + milliseconds;
	printf("[authority] the tunnel: frozen for %.0f ms, for a test\n", milliseconds);
}
