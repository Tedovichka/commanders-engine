// The broadcast of the relay of the lobby for a spectator of the browser port, see WebWatch.h. As
// BroadcastDownlink::update() of NetAuthority, with the fetch of web_library.js for its socket.
#include "WebWatch.h"

#include <emscripten.h>

#include "PlaybackControl.h"

extern "C" {
// web_library.js: a fetch of the url with the ticket, whose body the engine reads as it comes; what came into
// the buffer, 0 when nothing waits, -1 when the answer ended and all of it was read, -2 when it broke, with the
// HTTP status of the answer (0 before it came); and its end.
int web_watch_open(const char* url, const char* ticket);
int web_watch_read(int stream, uint8_t* buffer, int capacity, int* status);
void web_watch_close(int stream);
// A request of the orders of a playback: its HTTP status once it came, 0 before, -1 when it failed; then it is gone.
int web_watch_control(const char* url, const char* ticket);
int web_watch_control_status(int request);
}

namespace
{
// An answer whose status did not come in this time is asked again, as BroadcastDownlink gives up a connection.
const uint64_t ANSWER_TIMEOUT_MS = 8000;
}

WebBroadcastControl::WebBroadcastControl(const std::string& watchUrl, uint64_t ticket)
	: m_watchUrl(watchUrl)
	, m_ticket(NetAuthority::formatToken(ticket))
	, m_request(0)
	, m_startedMs(0)
	, m_lastStatus(0)
{
}

WebBroadcastControl::~WebBroadcastControl()
{
	if (m_request != 0)
		web_watch_control_status(m_request);
}

bool WebBroadcastControl::send(const std::string& query, uint64_t nowMs)
{
	if (m_request != 0)
		return false;
	const std::string url = NetAuthority::playbackControlPath(m_watchUrl, query);
	if (url.empty())
	{
		m_lastStatus = -1;
		return true;
	}
	m_request = web_watch_control(url.c_str(), m_ticket.c_str());
	m_startedMs = nowMs;
	return true;
}

void WebBroadcastControl::update(uint64_t nowMs)
{
	if (m_request == 0)
		return;
	const int status = web_watch_control_status(m_request);
	if (status == 0 && nowMs - m_startedMs < ANSWER_TIMEOUT_MS)
		return;
	m_lastStatus = status == 0 ? -1 : status;
	m_request = 0;
}

WebBroadcastDownlink::WebBroadcastDownlink(const std::string& url, uint64_t ticket)
	: m_url(url)
	, m_ticket(NetAuthority::formatToken(ticket))
	, m_stream(0)
	, m_status(0)
	, m_state(NetAuthority::BroadcastDownlink::STATE_CONNECTING)
	, m_finished(false)
	, m_retryAtMs(0)
	, m_askedMs(0)
	, m_lastDataMs(0)
	, m_connections(0)
	, m_bytesReceived(0)
	, m_buffer(64 * 1024)
{
}

WebBroadcastDownlink::~WebBroadcastDownlink()
{
	stop();
}

void WebBroadcastDownlink::stop()
{
	if (m_stream != 0)
		web_watch_close(m_stream);
	m_stream = 0;
}

void WebBroadcastDownlink::close()
{
	stop();
	if (m_state != NetAuthority::BroadcastDownlink::STATE_REFUSED)
		m_state = NetAuthority::BroadcastDownlink::STATE_ENDED;
}

void WebBroadcastDownlink::retryLater(uint64_t nowMs)
{
	stop();
	m_retryAtMs = nowMs + NetAuthority::BroadcastDownlink::RETRY_MS;
}

void WebBroadcastDownlink::update(uint64_t nowMs)
{
	if (m_state == NetAuthority::BroadcastDownlink::STATE_REFUSED || m_state == NetAuthority::BroadcastDownlink::STATE_ENDED)
		return;
	if (m_finished)
	{
		// The last frames still play from the queue.
		if (m_receiver.isEnded())
			m_state = NetAuthority::BroadcastDownlink::STATE_ENDED;
		return;
	}

	if (m_stream == 0)
	{
		if (nowMs < m_retryAtMs)
			return;
		// The relay starts every answer with a HELLO and its newest keyframe.
		m_receiver.restart();
		m_status = 0;
		m_askedMs = nowMs;
		m_stream = web_watch_open(m_url.c_str(), m_ticket.c_str());
		++m_connections;
	}

	for (;;)
	{
		int status = 0;
		const int received = web_watch_read(m_stream, m_buffer.data(), static_cast<int>(m_buffer.size()), &status);
		m_status = status;
		if (status != 0 && status != 200)
		{
			m_state = NetAuthority::BroadcastDownlink::STATE_REFUSED;
			stop();
			return;
		}
		if (received == 0)
		{
			if (status == 0 && nowMs - m_askedMs > ANSWER_TIMEOUT_MS)
				retryLater(nowMs);
			break;
		}
		if (received < 0)
		{
			// The relay ends the answer after the end; only an answer that broke before needs another.
			if (received == -1 && m_receiver.hasEndArrived())
			{
				stop();
				m_finished = true;
			}
			else
			{
				retryLater(nowMs);
			}
			break;
		}
		m_lastDataMs = nowMs;
		m_bytesReceived += static_cast<uint64_t>(received);
		m_state = NetAuthority::BroadcastDownlink::STATE_WATCHING;
		if (!m_receiver.receive(m_buffer.data(), static_cast<size_t>(received)))
		{
			retryLater(nowMs);
			break;
		}
	}
	if (m_receiver.isEnded())
	{
		m_state = NetAuthority::BroadcastDownlink::STATE_ENDED;
		stop();
	}
}
