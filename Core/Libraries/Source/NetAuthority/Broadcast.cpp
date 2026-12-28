/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "Broadcast.h"
#include "PlaybackControl.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "ByteStream.h"
#include "UdpSocket.h"

namespace NetAuthority
{

namespace
{

/// A connection that takes longer than this to open counts as failed.
const uint64_t CONNECT_TIMEOUT_MS = 5000;

void appendRecord(uint8_t kind, const ByteWriter& body, std::vector<uint8_t>& out)
{
	const uint32_t size = static_cast<uint32_t>(body.getSize() + 1);
	for (int i = 0; i < 4; ++i)
		out.push_back(static_cast<uint8_t>(size >> (8 * i)));
	out.push_back(kind);
	out.insert(out.end(), body.getBytes().begin(), body.getBytes().end());
}

void writeEventList(ByteWriter& writer, const EventList& events)
{
	writer.writeVarU64(events.size());
	for (size_t i = 0; i < events.size(); ++i)
	{
		writer.writeVarU64(events[i].size());
		writer.writeBytes(events[i].data(), events[i].size());
	}
}

void writeFrameBody(ByteWriter& body, uint32_t frame, const ByteWriter& snapshot, const EventList& events)
{
	body.writeVarU64(frame);
	body.writeVarU64(snapshot.getSize());
	body.writeBytes(snapshot.getBytes().data(), snapshot.getSize());
	writeEventList(body, events);
}

std::string hostOf(const NetAddress& address)
{
	char text[32];
	std::snprintf(text, sizeof(text), "%u.%u.%u.%u:%u", static_cast<unsigned>(address.ip >> 24), static_cast<unsigned>((address.ip >> 16) & 0xFF),
		static_cast<unsigned>((address.ip >> 8) & 0xFF), static_cast<unsigned>(address.ip & 0xFF), static_cast<unsigned>(address.port));
	return text;
}

std::string firstLine(const uint8_t* data, size_t size)
{
	size_t end = 0;
	while (end < size && data[end] != '\r' && data[end] != '\n')
		++end;
	return std::string(reinterpret_cast<const char*>(data), end);
}

} // namespace

void writeBroadcastHello(uint32_t framesPerSecond, uint32_t delaySeconds, uint32_t dataChecksum, std::vector<uint8_t>& out)
{
	ByteWriter body;
	body.writeVarU64(BROADCAST_VERSION);
	body.writeVarU64(framesPerSecond);
	body.writeVarU64(delaySeconds);
	body.writeVarU64(dataChecksum);
	appendRecord(BROADCAST_HELLO, body, out);
}

void writeBroadcastEnd(uint32_t reason, std::vector<uint8_t>& out)
{
	ByteWriter body;
	body.writeVarU64(reason);
	appendRecord(BROADCAST_END, body, out);
}

void writeBroadcastWait(uint32_t secondsUntilStart, std::vector<uint8_t>& out)
{
	ByteWriter body;
	body.writeVarU64(secondsUntilStart);
	appendRecord(BROADCAST_WAIT, body, out);
}

// ------------------------------------------------------------------------------------------------
BroadcastEncoder::BroadcastEncoder()
	: m_sequence(0)
	, m_frame(0)
{
}

void BroadcastEncoder::writeFrame(uint32_t frame, EntityMap& view, const EventList& events, std::vector<uint8_t>& out)
{
	// The first frame has no snapshot before it: baseline 0 and an empty view make it full.
	const uint32_t sequence = m_sequence + 1;
	ByteWriter snapshot;
	writeCompleteSnapshot(snapshot, sequence, m_sequence, frame, m_view, view);
	ByteWriter body;
	writeFrameBody(body, frame, snapshot, events);
	appendRecord(BROADCAST_FRAME, body, out);
	m_view.swap(view);
	m_sequence = sequence;
	m_frame = frame;
}

void BroadcastEncoder::writeEvents(uint32_t frame, const EventList& events, std::vector<uint8_t>& out)
{
	ByteWriter body;
	writeFrameBody(body, frame, ByteWriter(), events);
	appendRecord(BROADCAST_FRAME, body, out);
}

bool BroadcastEncoder::writeKeyframe(const EventList& stateEvents, std::vector<uint8_t>& out)
{
	if (m_sequence == 0)
		return false;
	// The same sequence as the frame record: both leave the spectator with the same view, so the
	// frames after it follow either.
	static const EntityMap nothing;
	ByteWriter snapshot;
	writeCompleteSnapshot(snapshot, m_sequence, 0, m_frame, nothing, m_view);
	ByteWriter body;
	writeFrameBody(body, m_frame, snapshot, stateEvents);
	appendRecord(BROADCAST_KEYFRAME, body, out);
	return true;
}

// ------------------------------------------------------------------------------------------------
BroadcastReceiver::BroadcastReceiver()
	: m_snapshots(4) // Each snapshot builds on the one before.
	, m_snapshotApplied(false)
	, m_hello(false)
	, m_delaySeconds(0)
	, m_started(false)
	, m_buffering(true)
	, m_restFrames(0)
	, m_restSinceMs(0)
	, m_secondsUntilStart(0)
	, m_ended(false)
	, m_endArrived(false)
	, m_endReason(0)
	, m_broken(false)
	, m_problem(nullptr)
	, m_framesSkipped(0)
	, m_underruns(0)
	, m_framesPerSecond(DEFAULT_GAME_FRAMES_PER_SECOND)
	, m_clock(DEFAULT_GAME_FRAMES_PER_SECOND)
	, m_dataChecksum(0)
	, m_refusedDataChecksum(0)
{
}

void BroadcastReceiver::breakStream(const char* problem)
{
	m_broken = true;
	m_problem = problem;
	m_pending.clear();
}

void BroadcastReceiver::restart()
{
	m_pending.clear();
	m_broken = false;
	m_problem = nullptr;
	m_hello = false;
	m_buffering = true;
}

bool BroadcastReceiver::receive(const uint8_t* data, size_t size)
{
	if (m_broken)
		return false;
	m_pending.insert(m_pending.end(), data, data + size);
	size_t position = 0;
	while (m_pending.size() - position >= BROADCAST_RECORD_HEADER)
	{
		uint32_t recordSize = 0;
		for (int i = 0; i < 4; ++i)
			recordSize |= static_cast<uint32_t>(m_pending[position + static_cast<size_t>(i)]) << (8 * i);
		if (recordSize == 0 || recordSize > MAX_BROADCAST_RECORD)
		{
			breakStream("a record of an impossible size");
			return false;
		}
		if (m_pending.size() - position - 4 < recordSize)
			break;
		if (!parse(m_pending[position + 4], m_pending.data() + position + BROADCAST_RECORD_HEADER, recordSize - 1))
			return false;
		position += 4 + recordSize;
	}
	m_pending.erase(m_pending.begin(), m_pending.begin() + static_cast<std::ptrdiff_t>(position));
	return true;
}

void BroadcastReceiver::setFramesPerSecond(uint32_t framesPerSecond)
{
	if (framesPerSecond == 0)
		return;
	m_framesPerSecond = framesPerSecond;
	m_clock.setFramesPerSecond(framesPerSecond);
}

bool BroadcastReceiver::parse(uint8_t kind, const uint8_t* body, size_t size)
{
	ByteReader reader(body, size);
	switch (kind)
	{
		case BROADCAST_HELLO:
		{
			uint32_t version;
			uint32_t framesPerSecond;
			uint32_t delay;
			uint32_t dataChecksum = 0;
			if (!reader.readVarU32(version) || !reader.readVarU32(framesPerSecond) || !reader.readVarU32(delay)
				|| (version >= 2 && !reader.readVarU32(dataChecksum)))
			{
				breakStream("a malformed hello");
				return false;
			}
			// Version 1 still comes from a relay of before version 2, which records the same.
			if (version != 1 && version != BROADCAST_VERSION)
			{
				breakStream("a broadcast of another version");
				return false;
			}
			// Other data make other objects of the same records: a world unlike the game's.
			if (m_dataChecksum != 0 && dataChecksum != 0 && dataChecksum != m_dataChecksum)
			{
				m_refusedDataChecksum = dataChecksum;
				breakStream("a broadcast of other data of the game");
				return false;
			}
			m_hello = true;
			m_delaySeconds = delay;
			if (version >= 2)
				setFramesPerSecond(framesPerSecond);
			return true;
		}
		case BROADCAST_WAIT:
		{
			uint32_t seconds;
			if (!reader.readVarU32(seconds))
			{
				breakStream("a malformed wait");
				return false;
			}
			m_secondsUntilStart = seconds;
			return true;
		}
		case BROADCAST_END:
		{
			// It ends the broadcast once the frames before it played.
			Record record;
			record.kind = BROADCAST_END;
			reader.readVarU32(record.frame);
			m_queue.push_back(record);
			m_endArrived = true;
			return true;
		}
		case BROADCAST_KEYFRAME:
		case BROADCAST_FRAME:
		{
			if (!m_hello)
			{
				breakStream("frames before the hello");
				return false;
			}
			Record record;
			record.kind = kind;
			uint32_t snapshotSize;
			const uint8_t* snapshot;
			uint32_t count;
			if (!reader.readVarU32(record.frame) || !reader.readVarU32(snapshotSize) || !reader.readBytes(snapshotSize, snapshot)
				|| (snapshotSize == 0 && kind == BROADCAST_KEYFRAME) || !reader.readVarU32(count) || count > reader.getRemaining())
			{
				breakStream("a malformed frame");
				return false;
			}
			if (snapshotSize > 0)
			{
				ByteReader header(snapshot, snapshotSize);
				if (!header.readVarU32(record.sequence) || record.sequence == 0)
				{
					breakStream("a malformed snapshot");
					return false;
				}
				record.snapshot.assign(snapshot, snapshot + snapshotSize);
			}
			record.events.resize(count);
			for (uint32_t i = 0; i < count; ++i)
			{
				uint32_t eventSize;
				const uint8_t* event;
				if (!reader.readVarU32(eventSize) || !reader.readBytes(eventSize, event))
				{
					breakStream("a malformed event");
					return false;
				}
				record.events[i].assign(event, event + eventSize);
			}
			if (!reader.isAtEnd())
			{
				breakStream("a frame longer than its parts");
				return false;
			}
			m_queue.push_back(record);
			return true;
		}
		default:
			return true; // A record of a later version, which this one does not need.
	}
}

bool BroadcastReceiver::isDue(const Record& record) const
{
	// Frames that an earlier connection already brought are behind the view.
	return record.sequence > m_snapshots.getLatestSequence();
}

size_t BroadcastReceiver::getQueuedFrames() const
{
	size_t count = 0;
	for (std::deque<Record>::const_iterator it = m_queue.begin(); it != m_queue.end(); ++it)
	{
		if (it->sequence != 0 && isDue(*it))
			++count;
	}
	return count;
}

void BroadcastReceiver::play()
{
	playFrames(1);
}

void BroadcastReceiver::play(uint64_t nowMs)
{
	const size_t waiting = getQueuedFrames();
	if (waiting != m_restFrames)
	{
		m_restFrames = waiting;
		m_restSinceMs = nowMs;
	}
	else if (waiting > 0 && nowMs - m_restSinceMs >= REST_MS)
	{
		m_buffering = false;
	}
	playFrames(m_clock.take(nowMs));
}

void BroadcastReceiver::playFrames(size_t frames)
{
	const size_t waiting = getQueuedFrames();
	bool endQueued = false;
	for (std::deque<Record>::const_iterator it = m_queue.begin(); it != m_queue.end() && !endQueued; ++it)
		endQueued = it->kind == BROADCAST_END;

	size_t steps = 0;
	const size_t cushion = playCushion(m_framesPerSecond);
	if (!m_buffering || waiting >= cushion || endQueued)
	{
		m_buffering = false;
		steps = waiting > skipAbove(m_framesPerSecond) ? waiting - cushion : waiting > catchUpAbove(m_framesPerSecond) ? frames + 1 : frames;
	}
	const bool skipping = waiting > skipAbove(m_framesPerSecond);
	if (skipping)
		m_framesSkipped += static_cast<uint32_t>(steps - 1);

	while (!m_queue.empty())
	{
		Record& record = m_queue.front();
		if (record.kind == BROADCAST_END)
		{
			m_ended = true;
			m_endReason = record.frame;
			m_queue.clear();
			break;
		}
		if (record.sequence != 0)
		{
			if (!isDue(record))
			{
				m_queue.pop_front();
				continue;
			}
			if (steps == 0)
				break;
			--steps;
			// Frames that play at once to catch up are past: only the last one is now. A keyframe
			// brings the state, which is never past.
			apply(record, skipping && steps > 0 && record.kind != BROADCAST_KEYFRAME);
		}
		else
		{
			apply(record, skipping && steps > 0);
		}
		m_queue.pop_front();
	}

	if (!m_buffering && m_started && !m_ended && waiting == 0)
	{
		// The queue ran dry: the network was late, or the game waits. Hold a cushion again.
		m_buffering = true;
		++m_underruns;
	}
}

void BroadcastReceiver::apply(Record& record, bool late)
{
	if (!record.snapshot.empty())
	{
		const SnapshotReceiver::Result result = m_snapshots.receive(record.snapshot.data(), record.snapshot.size());
		if (result == SnapshotReceiver::RESULT_APPLIED)
		{
			m_snapshotApplied = true;
			if (record.kind == BROADCAST_KEYFRAME)
				m_started = true;
		}
		else if (result == SnapshotReceiver::RESULT_MALFORMED)
		{
			breakStream("a snapshot that does not fit the view");
			return;
		}
		// A frame whose baseline is missing waits for the next keyframe, which mends the chain.
	}
	if (!m_started)
		return; // Without a view there is nothing to play events on.
	for (size_t i = 0; i < record.events.size(); ++i)
	{
		m_events.push_back(std::vector<uint8_t>());
		m_events.back().swap(record.events[i]);
		m_late.push_back(late);
	}
}

bool BroadcastReceiver::takeSnapshotApplied()
{
	const bool applied = m_snapshotApplied;
	m_snapshotApplied = false;
	return applied;
}

EventList BroadcastReceiver::takeEvents(std::vector<bool>* late)
{
	EventList events;
	events.swap(m_events);
	if (late != nullptr)
		late->swap(m_late);
	m_late.clear();
	return events;
}

// ------------------------------------------------------------------------------------------------
HttpResponseReader::HttpResponseReader()
{
	reset();
}

void HttpResponseReader::reset()
{
	m_state = STATE_HEADERS;
	m_status = 0;
	m_chunked = false;
	m_text.clear();
	m_part = CHUNK_SIZE;
	m_chunkLeft = 0;
}

void HttpResponseReader::readHeaders()
{
	if (m_text.compare(0, 5, "HTTP/") != 0 || m_text.find(' ') == std::string::npos)
	{
		m_state = STATE_MALFORMED;
		return;
	}
	m_status = std::atoi(m_text.c_str() + m_text.find(' ') + 1);
	std::string lower = m_text;
	std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; });
	const size_t header = lower.find("\r\ntransfer-encoding:");
	m_chunked = header != std::string::npos && lower.find("chunked", header) < lower.find("\r\n", header + 2);
	m_state = STATE_BODY;
	m_text.clear();
}

void HttpResponseReader::receive(const uint8_t* data, size_t size, std::vector<uint8_t>& body)
{
	size_t i = 0;
	while (i < size && (m_state == STATE_HEADERS || m_state == STATE_BODY))
	{
		if (m_state == STATE_HEADERS)
		{
			m_text.push_back(static_cast<char>(data[i++]));
			if (m_text.size() > 16384)
				m_state = STATE_MALFORMED;
			else if (m_text.size() >= 4 && m_text.compare(m_text.size() - 4, 4, "\r\n\r\n") == 0)
				readHeaders();
			continue;
		}
		if (!m_chunked)
		{
			body.insert(body.end(), data + i, data + size);
			return;
		}
		switch (m_part)
		{
			case CHUNK_SIZE:
			case CHUNK_TRAILER:
			{
				const char c = static_cast<char>(data[i++]);
				if (c != '\n')
				{
					m_text.push_back(c);
					if (m_text.size() > 1024)
						m_state = STATE_MALFORMED;
					break;
				}
				if (!m_text.empty() && m_text[m_text.size() - 1] == '\r')
					m_text.erase(m_text.size() - 1);
				if (m_part == CHUNK_TRAILER)
				{
					if (m_text.empty())
						m_state = STATE_DONE;
					m_text.clear();
					break;
				}
				char* end = nullptr;
				const unsigned long long chunk = std::strtoull(m_text.c_str(), &end, 16);
				if (end == m_text.c_str() || (*end != '\0' && *end != ';'))
				{
					m_state = STATE_MALFORMED;
					break;
				}
				m_text.clear();
				m_chunkLeft = chunk;
				m_part = chunk == 0 ? CHUNK_TRAILER : CHUNK_DATA;
				break;
			}
			case CHUNK_DATA:
			{
				const size_t take = static_cast<size_t>(std::min<uint64_t>(size - i, m_chunkLeft));
				body.insert(body.end(), data + i, data + i + take);
				i += take;
				m_chunkLeft -= take;
				if (m_chunkLeft == 0)
					m_part = CHUNK_DATA_END;
				break;
			}
			case CHUNK_DATA_END:
			{
				const char c = static_cast<char>(data[i++]);
				if (c == '\n')
					m_part = CHUNK_SIZE;
				else if (c != '\r')
					m_state = STATE_MALFORMED;
				break;
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------
BroadcastUplink::BroadcastUplink(const NetAddress& relay, const std::string& path, uint64_t token, uint32_t framesPerSecond, uint32_t dataChecksum)
	: m_relay(relay)
	, m_path(path)
	, m_token(token)
	, m_framesPerSecond(framesPerSecond)
	, m_dataChecksum(dataChecksum)
	, m_outStart(0)
	, m_requestSent(false)
	, m_keyframeSent(false)
	, m_wasConnected(false)
	, m_retryAtMs(0)
	, m_connectStartedMs(0)
	, m_bytesSent(0)
	, m_connections(0)
{
}

bool BroadcastUplink::isStreaming() const
{
	return m_requestSent && m_socket.getStatus() == TcpSocket::STATUS_CONNECTED;
}

void BroadcastUplink::disconnect(const std::string& why, uint64_t nowMs)
{
	m_socket.close();
	m_out.clear();
	m_outStart = 0;
	m_requestSent = false;
	m_keyframeSent = false;
	m_wasConnected = false;
	m_retryAtMs = nowMs + RETRY_MS;
	// A relay that stays away would fill the log with the same line every few seconds.
	if (why != m_lastProblem)
		m_messages.push_back(why);
	m_lastProblem = why;
}

void BroadcastUplink::dropConnection()
{
	m_socket.close();
	m_out.clear();
	m_outStart = 0;
	m_requestSent = false;
	m_keyframeSent = false;
	m_wasConnected = false;
	m_retryAtMs = 0;
}

void BroadcastUplink::update(uint64_t nowMs)
{
	TcpSocket::Status status = m_socket.poll();
	if (status == TcpSocket::STATUS_FAILED)
	{
		disconnect(m_wasConnected ? "the connection to the relay broke" : "cannot connect to the relay", nowMs);
		return;
	}
	if (status == TcpSocket::STATUS_CLOSED)
	{
		if (nowMs < m_retryAtMs)
			return;
		m_connectStartedMs = nowMs;
		if (!m_socket.connect(m_relay))
		{
			disconnect("cannot connect to the relay", nowMs);
			return;
		}
		status = m_socket.poll();
	}
	if (status == TcpSocket::STATUS_CONNECTING)
	{
		if (nowMs - m_connectStartedMs > CONNECT_TIMEOUT_MS)
			disconnect("cannot connect to the relay", nowMs);
		return;
	}

	if (!m_requestSent)
	{
		const std::string request = "POST " + m_path + " HTTP/1.1\r\nHost: " + hostOf(m_relay)
			+ "\r\nContent-Type: application/x-commanders-broadcast\r\nTransfer-Encoding: chunked\r\nX-Relay-Token: "
			+ formatToken(m_token) + "\r\n\r\n";
		m_out.insert(m_out.end(), request.begin(), request.end());
		std::vector<uint8_t> hello;
		writeBroadcastHello(m_framesPerSecond, 0, m_dataChecksum, hello);
		queueChunk(hello.data(), hello.size());
		m_requestSent = true;
		m_wasConnected = true;
		++m_connections;
		m_messages.push_back("connected to the relay");
		m_lastProblem.clear();
	}

	// The relay answers a broadcast only when it ends. An answer before means that it refused it.
	uint8_t answer[512];
	const int received = m_socket.receive(answer, sizeof(answer));
	if (received > 0)
	{
		disconnect("the relay refused the broadcast: " + firstLine(answer, static_cast<size_t>(received)), nowMs);
		return;
	}
	if (received < 0)
	{
		disconnect("the relay closed the connection", nowMs);
		return;
	}
	flush();
	if (m_socket.getStatus() == TcpSocket::STATUS_FAILED)
		disconnect("the connection to the relay broke", nowMs);
	else if (getQueuedBytes() > MAX_QUEUED_BYTES)
		disconnect("the relay does not keep up with the broadcast", nowMs);
}

void BroadcastUplink::send(const std::vector<uint8_t>& records, bool keyframe)
{
	if (!isStreaming() || records.empty())
		return;
	if (!m_keyframeSent)
	{
		// The relay can do nothing with frames before the keyframe of the connection.
		if (!keyframe)
			return;
		m_keyframeSent = true;
	}
	queueChunk(records.data(), records.size());
	flush();
}

void BroadcastUplink::sendEvents(const std::vector<uint8_t>& records)
{
	if (!isStreaming() || records.empty())
		return;
	queueChunk(records.data(), records.size());
	flush();
}

void BroadcastUplink::queueChunk(const uint8_t* data, size_t size)
{
	char header[24];
	const int length = std::snprintf(header, sizeof(header), "%llx\r\n", static_cast<unsigned long long>(size));
	m_out.insert(m_out.end(), header, header + length);
	m_out.insert(m_out.end(), data, data + size);
	m_out.push_back('\r');
	m_out.push_back('\n');
}

void BroadcastUplink::flush()
{
	while (m_outStart < m_out.size())
	{
		const int sent = m_socket.send(m_out.data() + m_outStart, m_out.size() - m_outStart);
		if (sent <= 0)
			break;
		m_outStart += static_cast<size_t>(sent);
		m_bytesSent += static_cast<uint64_t>(sent);
	}
	if (m_outStart == m_out.size())
	{
		m_out.clear();
		m_outStart = 0;
	}
	else if (m_outStart > 1024 * 1024)
	{
		m_out.erase(m_out.begin(), m_out.begin() + static_cast<std::ptrdiff_t>(m_outStart));
		m_outStart = 0;
	}
}

void BroadcastUplink::finish(uint32_t reason, uint32_t timeoutMs)
{
	if (!isStreaming())
		return;
	if (m_keyframeSent)
	{
		std::vector<uint8_t> end;
		writeBroadcastEnd(reason, end);
		queueChunk(end.data(), end.size());
	}
	static const char lastChunk[] = "0\r\n\r\n";
	m_out.insert(m_out.end(), lastChunk, lastChunk + sizeof(lastChunk) - 1);

	// The relay answers once it has the whole request: then everything arrived.
	const std::chrono::steady_clock::time_point until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
	while (std::chrono::steady_clock::now() < until && m_socket.getStatus() == TcpSocket::STATUS_CONNECTED)
	{
		flush();
		uint8_t answer[512];
		if (getQueuedBytes() == 0 && m_socket.receive(answer, sizeof(answer)) != 0)
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	m_socket.close();
	m_requestSent = false;
}

std::vector<std::string> BroadcastUplink::takeMessages()
{
	std::vector<std::string> messages;
	messages.swap(m_messages);
	return messages;
}

// ------------------------------------------------------------------------------------------------
BroadcastDownlink::BroadcastDownlink(const NetAddress& relay, const std::string& path, uint64_t ticket)
	: m_relay(relay)
	, m_path(path)
	, m_ticket(ticket)
	, m_state(STATE_CONNECTING)
	, m_requestSent(false)
	, m_finished(false)
	, m_retryAtMs(0)
	, m_connectStartedMs(0)
	, m_lastDataMs(0)
	, m_connections(0)
	, m_bytesReceived(0)
	, m_buffer(64 * 1024)
{
}

void BroadcastDownlink::close()
{
	m_socket.close();
	if (m_state != STATE_REFUSED)
		m_state = STATE_ENDED;
}

void BroadcastDownlink::retryLater(uint64_t nowMs)
{
	m_socket.close();
	m_requestSent = false;
	m_retryAtMs = nowMs + RETRY_MS;
}

void BroadcastDownlink::update(uint64_t nowMs)
{
	if (m_state == STATE_REFUSED || m_state == STATE_ENDED)
		return;
	if (m_finished)
	{
		// The last frames still play from the queue.
		if (m_receiver.isEnded())
			m_state = STATE_ENDED;
		return;
	}

	TcpSocket::Status status = m_socket.poll();
	if (status == TcpSocket::STATUS_FAILED)
	{
		retryLater(nowMs);
		return;
	}
	if (status == TcpSocket::STATUS_CLOSED)
	{
		if (nowMs < m_retryAtMs)
			return;
		// The relay starts every answer with a HELLO and its newest keyframe.
		m_response.reset();
		m_receiver.restart();
		m_requestSent = false;
		m_connectStartedMs = nowMs;
		if (!m_socket.connect(m_relay))
		{
			retryLater(nowMs);
			return;
		}
		status = m_socket.poll();
	}
	if (status == TcpSocket::STATUS_CONNECTING)
	{
		if (nowMs - m_connectStartedMs > CONNECT_TIMEOUT_MS)
			retryLater(nowMs);
		return;
	}

	if (!m_requestSent)
	{
		const std::string request = "GET " + m_path + " HTTP/1.1\r\nHost: " + hostOf(m_relay) + "\r\nX-Watch-Ticket: " + formatToken(m_ticket)
			+ "\r\nConnection: close\r\n\r\n";
		if (m_socket.send(reinterpret_cast<const uint8_t*>(request.data()), request.size()) != static_cast<int>(request.size()))
		{
			retryLater(nowMs);
			return;
		}
		m_requestSent = true;
		++m_connections;
	}

	for (;;)
	{
		const int received = m_socket.receive(m_buffer.data(), m_buffer.size());
		if (received == 0)
			break;
		if (received < 0)
		{
			// The relay closes the answer after the end; only a connection that broke before needs another.
			if (m_receiver.hasEndArrived() || m_response.getState() == HttpResponseReader::STATE_DONE)
			{
				m_socket.close();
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
		m_body.clear();
		m_response.receive(m_buffer.data(), static_cast<size_t>(received), m_body);
		if (m_response.getState() == HttpResponseReader::STATE_MALFORMED)
		{
			retryLater(nowMs);
			break;
		}
		if (m_response.getState() != HttpResponseReader::STATE_HEADERS && m_response.getStatus() != 200)
		{
			m_state = STATE_REFUSED;
			m_socket.close();
			return;
		}
		if (!m_body.empty())
		{
			m_state = STATE_WATCHING;
			if (!m_receiver.receive(m_body.data(), m_body.size()))
			{
				retryLater(nowMs);
				break;
			}
		}
	}
	if (m_receiver.isEnded())
	{
		m_state = STATE_ENDED;
		m_socket.close();
	}
}

// ------------------------------------------------------------------------------------------------
bool parseHttpAddress(const std::string& url, NetAddress& address, std::string& path)
{
	static const char scheme[] = "http://";
	if (url.compare(0, sizeof(scheme) - 1, scheme) != 0)
		return false;
	const size_t hostStart = sizeof(scheme) - 1;
	const size_t colon = url.find(':', hostStart);
	if (colon == std::string::npos)
		return false;
	const size_t slash = url.find('/', colon);
	uint32_t ip;
	if (!UdpSocket::parseIPv4(url.substr(hostStart, colon - hostStart).c_str(), ip))
		return false;
	const std::string portText = url.substr(colon + 1, slash == std::string::npos ? std::string::npos : slash - colon - 1);
	char* end = nullptr;
	const long port = std::strtol(portText.c_str(), &end, 10);
	if (portText.empty() || *end != '\0' || port <= 0 || port > 65535)
		return false;
	address = NetAddress(ip, static_cast<uint16_t>(port));
	path = slash == std::string::npos ? "/" : url.substr(slash);
	return true;
}

// ------------------------------------------------------------------------------------------------
BroadcastControl::BroadcastControl(const NetAddress& relay, const std::string& watchPath, uint64_t ticket)
	: m_relay(relay)
	, m_watchPath(watchPath)
	, m_ticket(ticket)
	, m_busy(false)
	, m_sent(false)
	, m_startedMs(0)
	, m_lastStatus(0)
{
}

bool BroadcastControl::send(const std::string& query, uint64_t nowMs)
{
	if (m_busy)
		return false;
	const std::string path = playbackControlPath(m_watchPath, query);
	if (path.empty())
	{
		m_lastStatus = -1;
		return true;
	}
	m_request = "GET " + path + " HTTP/1.1\r\nHost: " + hostOf(m_relay) + "\r\nX-Watch-Ticket: " + formatToken(m_ticket)
		+ "\r\nConnection: close\r\n\r\n";
	m_answer.clear();
	m_sent = false;
	m_startedMs = nowMs;
	if (!m_socket.connect(m_relay))
	{
		end(-1);
		return true;
	}
	m_busy = true;
	return true;
}

void BroadcastControl::end(int status)
{
	m_socket.close();
	m_busy = false;
	m_lastStatus = status;
}

void BroadcastControl::update(uint64_t nowMs)
{
	if (!m_busy)
		return;
	if (nowMs - m_startedMs > CONNECT_TIMEOUT_MS)
	{
		end(-1);
		return;
	}
	const TcpSocket::Status status = m_socket.poll();
	if (status == TcpSocket::STATUS_FAILED || status == TcpSocket::STATUS_CLOSED)
	{
		end(-1);
		return;
	}
	if (status != TcpSocket::STATUS_CONNECTED)
		return;
	if (!m_sent)
	{
		if (m_socket.send(reinterpret_cast<const uint8_t*>(m_request.data()), m_request.size()) != static_cast<int>(m_request.size()))
		{
			end(-1);
			return;
		}
		m_sent = true;
	}
	uint8_t buffer[512];
	for (;;)
	{
		const int read = m_socket.receive(buffer, sizeof(buffer));
		if (read > 0)
		{
			if (m_answer.size() < 4096)
				m_answer.append(reinterpret_cast<const char*>(buffer), static_cast<size_t>(read));
			continue;
		}
		// The status line is all it needs: "HTTP/1.1 204 ...".
		const size_t space = m_answer.find(' ');
		const bool complete = space != std::string::npos && m_answer.find("\r\n") != std::string::npos;
		if (read < 0 || complete)
			end(complete ? std::atoi(m_answer.c_str() + space + 1) : -1);
		return;
	}
}

std::string formatToken(uint64_t token)
{
	char text[20];
	std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(token));
	return text;
}

} // namespace NetAuthority
