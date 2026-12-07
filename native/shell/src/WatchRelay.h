// The way of a spectator's engine to the relay of the lobby, as GameClientConfig of the desktop app had it: the engine
// asks for the broadcast of the match over plain HTTP at a port of the shell on the loopback address
// (watch=http://127.0.0.1:<port>/relay/<match>/watch/<user>, with its ticket in X-Watch-Ticket), which is all its
// BroadcastDownlink speaks. The shell asks the lobby's site for the same path (https, behind Cloudflare) and gives the
// engine the answer's status and its bytes as they come. Each request of the engine is one of the relay: the engine asks
// again after a broken one.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace shell
{

class WatchRelay
{
public:
	/// origin: the lobby's site, http(s)://host[:port], whose /relay/ the engine reads. headers go with each request, as
	/// the key of a gate in front of the lobby.
	WatchRelay(const std::string& origin, const std::vector<std::pair<std::string, std::string>>& headers = {});
	/// Ends the requests that run: the engine's connections close.
	~WatchRelay();

	/// The port of the loopback address that the engine asks; 0 when none could be opened.
	uint16_t port() const { return m_port; }

private:
	void acceptLoop();
	/// One request of the engine, to its end.
	void serve(uintptr_t connection);

	std::string m_origin;
	std::vector<std::pair<std::string, std::string>> m_headers;
	uintptr_t m_listen;
	uint16_t m_port;
	std::atomic<bool> m_stop;
	std::atomic<int> m_active; ///< The requests that run, each on a thread of its own
	std::thread m_accept;
};

} // namespace shell
