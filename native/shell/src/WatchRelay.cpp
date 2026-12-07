#include "WatchRelay.h"

#include "Platform.h"

#include "Net.h"

#include <algorithm>
#include <cctype>
#include <chrono>

namespace shell
{

namespace
{

uint64_t now()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

/// All the bytes to the engine; false when it went.
bool sendAll(SOCKET socket, const char* data, size_t size)
{
	while (size > 0)
	{
		const int sent = send(socket, data, static_cast<int>(std::min<size_t>(size, 1 << 20)), MSG_NOSIGNAL);
		if (sent <= 0)
			return false;
		data += sent;
		size -= static_cast<size_t>(sent);
	}
	return true;
}

/// The value of a header of the request, its name in any case; empty when it has none.
std::string headerOf(const std::string& request, const std::string& name)
{
	size_t line = request.find("\r\n");
	while (line != std::string::npos && line + 2 < request.size())
	{
		const size_t start = line + 2;
		const size_t end = request.find("\r\n", start);
		const std::string header = request.substr(start, end == std::string::npos ? std::string::npos : end - start);
		const size_t colon = header.find(':');
		if (colon == name.size() && compareNoCase(header, name, name.size()) == 0)
		{
			const size_t value = header.find_first_not_of(" \t", colon + 1);
			return value == std::string::npos ? std::string() : header.substr(value);
		}
		line = end;
	}
	return std::string();
}

const char* reasonOf(int status)
{
	switch (status)
	{
		case 200: return "OK";
		case 400: return "Bad Request";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 410: return "Gone";
		case 502: return "Bad Gateway";
		default: return "Status";
	}
}

} // namespace

WatchRelay::WatchRelay(const std::string& origin, const std::vector<std::pair<std::string, std::string>>& headers)
	: m_origin(origin), m_headers(headers), m_listen(INVALID_SOCKET), m_port(0), m_stop(false), m_active(0)
{
	startSockets();
	SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	sockaddr_in address = {};
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	SocketLength length = sizeof(address);
	if (listener == INVALID_SOCKET || bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(listener, 4) != 0
		|| getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
	{
		logLine("the relay for the engine cannot open a port on the loopback: %d", lastSocketError());
		if (listener != INVALID_SOCKET)
			closesocket(listener);
		return;
	}
	m_listen = listener;
	m_port = ntohs(address.sin_port);
	logLine("the engine watches through 127.0.0.1:%u, from the relay of %s", m_port, m_origin.c_str());
	m_accept = std::thread([this] { acceptLoop(); });
}

WatchRelay::~WatchRelay()
{
	m_stop = true;
	if (m_accept.joinable())
		m_accept.join();
	if (m_listen != INVALID_SOCKET)
		closesocket(static_cast<SOCKET>(m_listen));
	// A request ends at the next piece of the relay, which a match sends every frame.
	while (m_active > 0)
		sleepMs(50);
	logLine("the relay for the engine is closed");
}

void WatchRelay::acceptLoop()
{
	const SOCKET listener = static_cast<SOCKET>(m_listen);
	while (!m_stop)
	{
		// The wait comes back every 250 ms to see whether the relay ends: under Wine closing a socket does not end a wait
		// in another thread.
		fd_set ready;
		FD_ZERO(&ready);
		FD_SET(listener, &ready);
		timeval wait = { 0, 250000 };
		if (select(static_cast<int>(listener) + 1, &ready, nullptr, nullptr, &wait) <= 0)
			continue;
		const SOCKET connection = accept(listener, nullptr, nullptr);
		if (connection == INVALID_SOCKET)
			continue;
		++m_active;
		std::thread([this, connection] { serve(static_cast<uintptr_t>(connection)); }).detach();
	}
}

void WatchRelay::serve(uintptr_t handle)
{
	const SOCKET connection = static_cast<SOCKET>(handle);
	setReceiveTimeout(connection, 250);
	// The engine's request: its line and headers, within 10 s.
	std::string request;
	char buffer[4096];
	const uint64_t until = now() + 10000;
	while (request.find("\r\n\r\n") == std::string::npos && request.size() < 16384 && !m_stop && now() < until)
	{
		const int got = recv(connection, buffer, sizeof(buffer), 0);
		if (got == 0)
			break;
		if (got > 0)
			request.append(buffer, static_cast<size_t>(got));
	}
	std::string path;
	if (request.compare(0, 4, "GET ") == 0)
	{
		const size_t end = request.find(' ', 4);
		path = request.substr(4, end == std::string::npos ? std::string::npos : end - 4);
	}
	const std::string ticket = headerOf(request, "X-Watch-Ticket");
	bool answered = false;
	auto answer = [&](int status) {
		answered = true;
		const std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reasonOf(status)
			+ "\r\nContent-Type: application/x-commanders-broadcast\r\nConnection: close\r\n\r\n";
		return sendAll(connection, head.data(), head.size());
	};
	// The broadcasts of the relay only: the port is for the engine, not a way to the rest of the site.
	if (path.rfind("/relay/", 0) != 0 || ticket.empty())
	{
		logLine("the engine asked the relay for \"%s\"%s: refused", path.substr(0, 80).c_str(), ticket.empty() ? " without a ticket" : "");
		answer(400);
	}
	else
	{
		std::vector<std::pair<std::string, std::string>> headers = m_headers;
		headers.emplace_back("X-Watch-Ticket", ticket);
		bool engineGone = false;
		uint64_t bytes = 0;
		const HttpResult result = httpGet(m_origin + path, {}, L"", headers, [this] { return m_stop.load(); },
			[&](int status, const char* data, size_t size) {
				if ((!answered && !answer(status)) || !sendAll(connection, data, size))
				{
					engineGone = true;
					return false;
				}
				bytes += size;
				return !m_stop.load();
			});
		if (!answered)
			answer(result.status != 0 ? result.status : 502);
		logLine("the relay gave the engine %llu bytes of %s: status %d%s%s", static_cast<unsigned long long>(bytes), path.c_str(), result.status,
			engineGone ? ", until the engine closed" : result.error.empty() ? "" : ", ", engineGone ? "" : result.error.c_str());
	}
	closesocket(connection);
	--m_active;
}

} // namespace shell
