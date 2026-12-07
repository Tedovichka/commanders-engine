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

#include "ClientConnection.h"

namespace NetAuthority
{

namespace
{

const size_t MAX_PENDING_COMMANDS = 1024;
const uint32_t HELLO_RESEND_UPDATES = 10;

} // namespace

ClientConnection::ClientConnection(const NetAddress& server, uint64_t joinToken, DatagramSink& sink)
	: m_server(server)
	, m_joinToken(joinToken)
	, m_sink(sink)
	, m_state(STATE_CONNECTING)
	, m_closeReason(0)
	, m_sessionToken(0)
	, m_slot(-1)
	, m_updatesSinceHello(HELLO_RESEND_UPDATES)
	, m_nextCommandSequence(1)
	, m_snapshotApplied(false)
	, m_nextEventSequence(1)
	, m_skippedEvents(0)
	, m_transfer(0)
	, m_partsMissing(0)
	, m_transfersStarted(0)
	, m_transfersCompleted(0)
{
}

bool ClientConnection::queueCommand(const CommandMessage& command)
{
	if (m_state == STATE_REJECTED || m_state == STATE_DISCONNECTED)
		return false;
	if (m_pendingCommands.size() >= MAX_PENDING_COMMANDS)
		return false;
	m_pendingCommands.push_back(std::make_pair(m_nextCommandSequence++, command));
	return true;
}

void ClientConnection::onDatagram(const NetAddress& from, const uint8_t* data, size_t size)
{
	if (from != m_server)
		return;

	ByteReader reader(data, size);
	PacketHeader header;
	if (!readPacketHeader(reader, header))
		return;

	if (m_state == STATE_CONNECTING)
	{
		if (header.type == PACKET_SERVER_WELCOME && header.sessionToken != 0)
		{
			uint32_t slot;
			uint32_t frame;
			uint32_t framesPerSecond;
			if (!reader.readVarU32(slot) || !reader.readVarU32(frame) || !reader.readVarU32(framesPerSecond))
				return;
			m_serverFramesPerSecond = framesPerSecond;
			m_sessionToken = header.sessionToken;
			m_slot = static_cast<int>(slot);
			m_state = STATE_CONNECTED;
		}
		else if (header.type == PACKET_SERVER_REJECT && header.sessionToken == 0)
		{
			uint8_t reason = 0;
			reader.readU8(reason);
			m_closeReason = reason;
			if (reason == REJECT_GAME_DATA)
				reader.readVarU32(m_serverDataChecksum);
			else if (reason == REJECT_FRAME_RATE)
				reader.readVarU32(m_serverFramesPerSecond);
			else if (reason == REJECT_PROTOCOL_VERSION)
				reader.readVarU32(m_serverProtocolVersion);
			m_state = STATE_REJECTED;
		}
		return;
	}

	if (m_state != STATE_CONNECTED || header.sessionToken != m_sessionToken)
		return;

	switch (header.type)
	{
		case PACKET_SERVER_SNAPSHOT:
		{
			uint32_t ackCommand;
			if (!reader.readVarU32(ackCommand))
				return;
			acknowledgeCommands(ackCommand);

			const uint8_t* snapshot;
			const size_t snapshotSize = reader.getRemaining();
			if (!reader.readBytes(snapshotSize, snapshot))
				return;
			receiveSnapshot(snapshot, snapshotSize);
			break;
		}
		case PACKET_SERVER_SNAPSHOT_PART:
			handleSnapshotPart(reader);
			break;
		case PACKET_SERVER_EVENTS:
			handleEvents(reader);
			break;
		case PACKET_SERVER_DISCONNECT:
		{
			uint8_t reason = 0;
			reader.readU8(reason);
			m_closeReason = reason;
			m_state = STATE_DISCONNECTED;
			break;
		}
		default:
			break;
	}
}

void ClientConnection::acknowledgeCommands(uint32_t ackCommand)
{
	if (ackCommand > m_acknowledgedCommand && ackCommand < m_nextCommandSequence)
		m_acknowledgedCommand = ackCommand;
	while (!m_pendingCommands.empty() && m_pendingCommands.front().first <= ackCommand)
		m_pendingCommands.pop_front();
}

void ClientConnection::receiveSnapshot(const uint8_t* snapshot, size_t size)
{
	if (m_snapshots.receive(snapshot, size) == ViewReceiver::RESULT_APPLIED)
		m_snapshotApplied = true;
}

void ClientConnection::handleSnapshotPart(ByteReader& reader)
{
	uint32_t ackCommand;
	uint32_t transfer;
	uint32_t part;
	uint32_t parts;
	if (!reader.readVarU32(ackCommand) || !reader.readVarU32(transfer) || !reader.readVarU32(part) || !reader.readVarU32(parts))
		return;
	if (parts < 2 || parts > MAX_SNAPSHOT_PARTS || part >= parts || reader.getRemaining() > MAX_DATAGRAM_PAYLOAD)
		return;
	acknowledgeCommands(ackCommand);

	// A part of an older snapshot comes too late: a newer one supersedes it.
	if (transfer < m_transfer)
		return;
	if (transfer > m_transfer)
	{
		m_transfer = transfer;
		m_parts.assign(parts, std::vector<uint8_t>());
		m_partReceived.assign(parts, false);
		m_partsMissing = parts;
		++m_transfersStarted;
	}
	if (parts != m_parts.size() || m_partReceived[part] || m_partsMissing == 0)
		return;

	const uint8_t* bytes;
	const size_t size = reader.getRemaining();
	if (!reader.readBytes(size, bytes))
		return;
	m_parts[part].assign(bytes, bytes + size);
	m_partReceived[part] = true;
	if (--m_partsMissing > 0)
		return;

	std::vector<uint8_t> snapshot;
	for (size_t i = 0; i < m_parts.size(); ++i)
		snapshot.insert(snapshot.end(), m_parts[i].begin(), m_parts[i].end());
	m_parts.clear();
	++m_transfersCompleted;
	receiveSnapshot(snapshot.data(), snapshot.size());
}

void ClientConnection::handleEvents(ByteReader& reader)
{
	uint32_t oldestSequence;
	uint32_t firstSequence;
	uint64_t count;
	if (!reader.readVarU32(oldestSequence) || !reader.readVarU32(firstSequence) || !reader.readVarU64(count)
		|| count > MAX_EVENTS_PER_PACKET || firstSequence < oldestSequence)
		return;

	// The server drops its oldest events on purpose only when its queue overflows, and then
	// names a newer oldest event, so we continue after it.
	if (oldestSequence > m_nextEventSequence)
	{
		m_skippedEvents += oldestSequence - m_nextEventSequence;
		m_nextEventSequence = oldestSequence;
		m_eventsAhead.erase(m_eventsAhead.begin(), m_eventsAhead.lower_bound(m_nextEventSequence));
		takeEventsAhead();
	}

	// A packet before this one is missing: its events wait until the server sent that one again. The game
	// drops datagrams when it reads them late, as in a big battle under Wine, and before, every event after
	// the missing one came again too, seconds of them.
	for (uint64_t i = 0; i < count; ++i)
	{
		uint64_t size;
		const uint8_t* bytes;
		if (!reader.readVarU64(size) || size > MAX_EVENT_SIZE || !reader.readBytes(static_cast<size_t>(size), bytes))
			return;

		const uint64_t sequence = static_cast<uint64_t>(firstSequence) + i;
		if (sequence < m_nextEventSequence)
			continue;
		if (sequence == m_nextEventSequence)
		{
			m_events.push_back(std::vector<uint8_t>(bytes, bytes + size));
			++m_nextEventSequence;
			takeEventsAhead();
		}
		else if (sequence - m_nextEventSequence < MAX_EVENTS_AHEAD && m_eventsAhead.count(static_cast<uint32_t>(sequence)) == 0)
		{
			m_eventsAhead.emplace(static_cast<uint32_t>(sequence), std::vector<uint8_t>(bytes, bytes + size));
		}
	}
}

void ClientConnection::takeEventsAhead()
{
	for (std::map<uint32_t, std::vector<uint8_t> >::iterator it = m_eventsAhead.begin(); it != m_eventsAhead.end() && it->first <= m_nextEventSequence;)
	{
		if (it->first == m_nextEventSequence)
		{
			m_events.push_back(std::move(it->second));
			++m_nextEventSequence;
		}
		it = m_eventsAhead.erase(it);
	}
}

void ClientConnection::update()
{
	if (m_state == STATE_CONNECTING)
	{
		if (++m_updatesSinceHello >= HELLO_RESEND_UPDATES)
		{
			m_updatesSinceHello = 0;
			sendHello();
		}
		return;
	}

	if (m_state == STATE_CONNECTED)
		sendCommands();
}

void ClientConnection::sendHello()
{
	ByteWriter writer;
	writePacketHeader(writer, PACKET_CLIENT_HELLO, 0);
	writer.writeVarU64(m_joinToken);
	writer.writeVarU64(m_dataChecksum);
	writer.writeVarU64(m_framesPerSecond);
	m_sink.sendDatagram(m_server, writer.getBytes().data(), writer.getSize());
}

void ClientConnection::sendCommands()
{
	ByteWriter writer;
	writePacketHeader(writer, PACKET_CLIENT_COMMANDS, m_sessionToken);
	// The newest snapshot, which of the 32 before it came, and whether the client lost a base.
	writer.writeVarU64(m_snapshots.getAcknowledgedSequence());
	writer.writeVarU64(m_snapshots.getReceivedBefore());
	writer.writeVarU64(m_snapshots.getPartial());
	writer.writeVarU64(m_snapshots.wantsReset() ? 1 : 0);
	writer.writeVarU64(m_nextEventSequence - 1);

	// TheSuperHackers @tweak tedovichka 05/11/2026 The commands that fit into MAX_COMMANDS_DATAGRAM, the first always: a
	// command of many arguments takes kilobytes, and 64 of them would make a datagram that no system sends.
	const size_t most = m_pendingCommands.size() < MAX_COMMANDS_PER_PACKET ? m_pendingCommands.size() : MAX_COMMANDS_PER_PACKET;
	ByteWriter commands;
	size_t count = 0;
	for (; count < most; ++count)
	{
		ByteWriter one;
		writeCommand(one, m_pendingCommands[count].second);
		// The first sequence number and the count take 20 bytes at most.
		if (count > 0 && writer.getSize() + 20 + commands.getSize() + one.getSize() > MAX_COMMANDS_DATAGRAM)
			break;
		commands.writeBytes(one.getBytes().data(), one.getSize());
	}
	writer.writeVarU64(count > 0 ? m_pendingCommands.front().first : m_nextCommandSequence);
	writer.writeVarU64(count);
	writer.writeBytes(commands.getBytes().data(), commands.getSize());

	m_sink.sendDatagram(m_server, writer.getBytes().data(), writer.getSize());
}

void ClientConnection::sendSyncReport(const SyncReport& report)
{
	if (m_state != STATE_CONNECTED)
		return;
	ByteWriter writer;
	writePacketHeader(writer, PACKET_CLIENT_SYNC_REPORT, m_sessionToken);
	writeSyncReport(writer, report);
	m_sink.sendDatagram(m_server, writer.getBytes().data(), writer.getSize());
}

void ClientConnection::disconnect()
{
	if (m_state == STATE_CONNECTED)
	{
		ByteWriter writer;
		writePacketHeader(writer, PACKET_CLIENT_DISCONNECT, m_sessionToken);
		// Nothing confirms it, and a lost one would make the server wait for a player who left on purpose.
		for (int i = 0; i < 3; ++i)
			m_sink.sendDatagram(m_server, writer.getBytes().data(), writer.getSize());
	}
	m_state = STATE_DISCONNECTED;
	m_closeReason = DISCONNECT_REQUESTED;
}

bool ClientConnection::takeSnapshotApplied()
{
	const bool applied = m_snapshotApplied;
	m_snapshotApplied = false;
	return applied;
}

std::vector<std::vector<uint8_t> > ClientConnection::takeEvents()
{
	std::vector<std::vector<uint8_t> > events;
	events.swap(m_events);
	return events;
}

} // namespace NetAuthority
