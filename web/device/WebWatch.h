// The way of a spectator of the browser port to the broadcast of the game: the relay of the lobby at
// /relay/{match}/watch/{user} of the site, with the token of the ticket in X-Watch-Ticket. A browser has no
// TCP, so what BroadcastDownlink of NetAuthority reads over its socket comes here as the body of a fetch,
// streaming in. In place of the BroadcastDownlink of BroadcastLink (AuthoritativeClient.cpp). An answer that
// broke before the end of the broadcast is asked again, and the relay starts it again with its newest keyframe.
#pragma once

#include <string>
#include <vector>

#include "Broadcast.h"

/// TheSuperHackers @feature tedovichka 22/12/2026 The orders of the spectator for the playback of a replay, in place of the
/// BroadcastControl of NetAuthority: a fetch of the path of the orders beside the broadcast (NetAuthority/PlaybackControl.h)
/// with the ticket, one at a time.
class WebBroadcastControl
{
public:
	WebBroadcastControl(const std::string& watchUrl, uint64_t ticket);
	~WebBroadcastControl();

	/// Starts the request of the query; false while one is under way.
	bool send(const std::string& query, uint64_t nowMs);
	void update(uint64_t nowMs);
	bool isBusy() const { return m_request != 0; }
	int getLastStatus() const { return m_lastStatus; }

private:
	std::string m_watchUrl;
	std::string m_ticket;
	int m_request;             ///< The fetch of web_library.js, 0 when none runs
	uint64_t m_startedMs;
	int m_lastStatus;
};

class WebBroadcastDownlink
{
public:
	typedef NetAuthority::BroadcastDownlink::State State;

	WebBroadcastDownlink(const std::string& url, uint64_t ticket);
	~WebBroadcastDownlink();

	/// Call once per frame: asks the relay, reads what came and hands it to the receiver.
	void update(uint64_t nowMs);
	void close();

	State getState() const { return m_state; }
	const std::string& getUrl() const { return m_url; }
	int getHttpStatus() const { return m_status; }
	NetAuthority::BroadcastReceiver& getReceiver() { return m_receiver; }
	const NetAuthority::BroadcastReceiver& getReceiver() const { return m_receiver; }
	/// When the relay last sent anything.
	uint64_t getLastDataMs() const { return m_lastDataMs; }
	uint32_t getConnections() const { return m_connections; }
	uint64_t getBytesReceived() const { return m_bytesReceived; }

private:
	void stop();
	void retryLater(uint64_t nowMs);

	std::string m_url;
	std::string m_ticket;
	int m_stream;              ///< The fetch of web_library.js, 0 when none runs
	int m_status;              ///< The HTTP status of the last answer, 0 before it came
	NetAuthority::BroadcastReceiver m_receiver;
	State m_state;
	bool m_finished;           ///< The relay sent everything: nothing to ask again
	uint64_t m_retryAtMs;
	uint64_t m_askedMs;
	uint64_t m_lastDataMs;
	uint32_t m_connections;
	uint64_t m_bytesReceived;
	std::vector<uint8_t> m_buffer;
};
