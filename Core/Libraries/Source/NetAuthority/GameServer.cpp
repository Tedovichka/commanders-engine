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

#include "GameServer.h"
#include "FrameClock.h"

#include <algorithm>

namespace NetAuthority
{

namespace
{

// The snapshots that a client may still acknowledge. Its acknowledgement names those of the 32 before its
// newest that came: one older than that counts as lost, and what it carried goes again.
const size_t SNAPSHOT_HISTORY = 64;

// What may be on the way to a client before the server waits for its acknowledgements: the bytes stay within
// what a slow link carries at once. The players reach the servers through tunnels of TCP, where nothing is
// lost but everything queues, and a client that got more than its link carries fell further behind with
// every snapshot. What a held back snapshot would have carried waits for the next one.
const size_t MAX_SNAPSHOTS_IN_FLIGHT = 48;
const size_t MAX_SNAPSHOT_BYTES_IN_FLIGHT = 512 * 1024;

// SplitMix64, a fast mixer. The seed carries the actual randomness.
uint64_t splitMix64(uint64_t& state)
{
	uint64_t z = (state += 0x9E3779B97F4A7C15ull);
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	return z ^ (z >> 31);
}

} // namespace

GameServer::GameServer(const ServerConfig& config, DatagramSink& sink, const CommandPolicy* policy, uint64_t randomSeed)
	: m_config(config)
	, m_sink(sink)
	, m_policy(policy)
	, m_randomState(randomSeed)
	, m_frame(0)
{
	if (m_config.framesPerSecond == 0)
		m_config.framesPerSecond = 1;
	m_clients.resize(m_config.joinTokens.size() + m_config.spectatorTokens.size());
	for (size_t i = m_config.joinTokens.size(); i < m_clients.size(); ++i)
		m_clients[i].spectator = true;
}

uint64_t GameServer::makeSessionToken()
{
	for (;;)
	{
		// From the randomness of the system each: one session must not tell the next ones.
		const uint64_t token = makeSecureRandom64() ^ splitMix64(m_randomState);
		if (token != 0 && m_slotBySession.find(token) == m_slotBySession.end())
			return token;
	}
}

int GameServer::getConnectedCount() const
{
	int count = 0;
	for (size_t i = 0; i < m_clients.size(); ++i)
	{
		if (m_clients[i].connected)
			++count;
	}
	return count;
}

bool GameServer::isConnected(int slot) const
{
	return slot >= 0 && slot < getSlotCount() && m_clients[static_cast<size_t>(slot)].connected;
}

bool GameServer::isLost(int slot) const
{
	if (!isConnected(slot))
		return false;
	return m_frame - m_clients[static_cast<size_t>(slot)].lastHeardFrame > m_config.lostAfterFrames;
}

bool GameServer::isSpectator(int slot) const
{
	return slot >= 0 && slot < getSlotCount() && m_clients[static_cast<size_t>(slot)].spectator;
}

uint32_t GameServer::getConnectionGeneration(int slot) const
{
	if (slot < 0 || slot >= getSlotCount())
		return 0;
	return m_clients[static_cast<size_t>(slot)].connectionGeneration;
}

const SlotStatistics& GameServer::getStatistics(int slot) const
{
	static const SlotStatistics empty;
	if (slot < 0 || slot >= getSlotCount())
		return empty;
	return m_clients[static_cast<size_t>(slot)].statistics;
}

GameServer::Client::QualitySecond& GameServer::qualityNow(Client& client)
{
	const uint64_t second = m_nowMs / 1000;
	Client::QualitySecond& slot = client.quality[second % (QUALITY_SECONDS + 1)];
	if (slot.second != second)
	{
		slot = Client::QualitySecond();
		slot.second = second;
	}
	return slot;
}

ConnectionQuality GameServer::getConnectionQuality(int slot) const
{
	ConnectionQuality quality;
	if (slot < 0 || slot >= getSlotCount() || m_nowMs == 0)
		return quality;
	const Client& client = m_clients[static_cast<size_t>(slot)];
	// The silence goes on counting after a timeout, while the player may come back.
	if (client.lastHeardMs != 0)
		quality.silentMs = m_nowMs > client.lastHeardMs ? static_cast<uint32_t>(m_nowMs - client.lastHeardMs) : 0;
	if (!client.connected)
		return quality;
	// The current second and the ones before it, QUALITY_SECONDS in all.
	const uint64_t now = m_nowMs / 1000;
	uint32_t roundTrips = 0;
	uint64_t roundTripMs = 0;
	uint32_t changes = 0;
	uint64_t changeMs = 0;
	uint32_t packetGaps = 0;
	uint64_t packetGapMs = 0;
	for (size_t i = 0; i <= QUALITY_SECONDS; ++i)
	{
		const Client::QualitySecond& second = client.quality[i];
		if (second.second + QUALITY_SECONDS <= now || second.second > now)
			continue;
		roundTrips += second.roundTrips;
		roundTripMs += second.roundTripMs;
		changes += second.changes;
		changeMs += second.changeMs;
		packetGaps += second.packetGaps;
		packetGapMs += second.packetGapMs;
		quality.snapshotsKnown += second.snapshotsKnown;
		quality.snapshotsLost += second.snapshotsLost;
	}
	quality.measured = roundTrips > 0;
	quality.jitterMs = changes > 0 ? static_cast<uint32_t>(changeMs / changes) : 0;
	// What the frames add to the way there and back, on average: the server reads its socket once a frame, so an
	// acknowledgement waits there half a frame; the client reads its socket once a frame too, half of one of its frames,
	// and acknowledges with its packet of the next frame, a whole one.
	const uint32_t framesPerSecond = realFramesPerSecond();
	quality.packetIntervalMs = packetGaps > 0 ? static_cast<uint32_t>(packetGapMs / packetGaps) : 1000 / framesPerSecond;
	quality.framesMs = 500 / framesPerSecond + quality.packetIntervalMs * 3 / 2;
	const uint32_t average = roundTrips > 0 ? static_cast<uint32_t>(roundTripMs / roundTrips) : 0;
	quality.roundTripMs = average > quality.framesMs ? average - quality.framesMs : 0;
	return quality;
}

void GameServer::resetSnapshotStatistics()
{
	for (size_t i = 0; i < m_clients.size(); ++i)
	{
		SlotStatistics& statistics = m_clients[i].statistics;
		statistics.snapshotBytes = 0;
		statistics.snapshots = 0;
		statistics.largestSnapshot = 0;
		statistics.snapshotsBehind = 0;
		statistics.snapshotsTooLarge = 0;
		statistics.snapshotsHeldBack = 0;
		statistics.snapshotsLost = 0;
		statistics.objectsSentAgain = 0;
		statistics.eventsAcknowledged = 0;
		statistics.eventWaitFrames = 0;
		statistics.longestEventWait = 0;
		statistics.eventResends = 0;
		statistics.mostPendingEvents = 0;
	}
}

void GameServer::send(const NetAddress& to, const ByteWriter& writer)
{
	m_sink.sendDatagram(to, writer.getBytes().data(), writer.getSize());
}

int GameServer::findSlotBySession(uint64_t sessionToken, const NetAddress& from) const
{
	if (sessionToken == 0)
		return -1;
	const std::map<uint64_t, int>::const_iterator it = m_slotBySession.find(sessionToken);
	if (it == m_slotBySession.end())
		return -1;
	const Client& client = m_clients[static_cast<size_t>(it->second)];
	if (!client.connected || client.address != from)
		return -1;
	return it->second;
}

// A client whose old address fell silent goes on from a new one with its session: a player who reaches the
// server through a tunnel gets a new address with each new tunnel, and the tunnel of the client connects again
// when the old one stalls. While the old address talks, a packet from another one is a replay and is ignored.
int GameServer::moveSlotBySession(uint64_t sessionToken, const NetAddress& from)
{
	if (sessionToken == 0)
		return -1;
	const std::map<uint64_t, int>::const_iterator it = m_slotBySession.find(sessionToken);
	if (it == m_slotBySession.end())
		return -1;
	Client& client = m_clients[static_cast<size_t>(it->second)];
	if (!client.connected || m_frame - client.lastHeardFrame < m_config.framesPerSecond)
		return -1;
	client.address = from;
	++client.statistics.addressMoves;
	return it->second;
}

void GameServer::onDatagram(const NetAddress& from, const uint8_t* data, size_t size)
{
	ByteReader reader(data, size);
	PacketHeader header;
	if (!readPacketHeader(reader, header))
	{
		// A client of another version, as a tab of the browser that still has the engine of before an update:
		// it hears why, or it would wait for an answer that never comes.
		uint8_t version;
		uint8_t type;
		if (peekPacketVersion(data, size, version, type) && version != PROTOCOL_VERSION && type == PACKET_CLIENT_HELLO)
			rejectOtherVersion(from, data, size, version);
		return;
	}

	if (header.type == PACKET_CLIENT_HELLO)
	{
		handleHello(from, reader);
		return;
	}

	int slot = findSlotBySession(header.sessionToken, from);
	if (slot < 0)
		slot = moveSlotBySession(header.sessionToken, from);
	if (slot < 0)
	{
		// A session that the server dropped, as of a client it could not reach for a while, or never had hears that
		// it is gone, or its client would wait for the server until it gives up. A session that the server knows, from another
		// address while the old one still talks, is a replay and hears nothing.
		if (m_slotBySession.find(header.sessionToken) == m_slotBySession.end())
			answerUnknownSession(from, header, size);
		return;
	}

	Client& client = m_clients[static_cast<size_t>(slot)];
	// The first packet after a silence may acknowledge a snapshot that came before it: its round trip would be the silence.
	const bool afterSilence = m_frame - client.lastHeardFrame > realFramesPerSecond();
	client.lastHeardFrame = m_frame;
	client.lastHeardMs = m_nowMs;

	switch (header.type)
	{
		case PACKET_CLIENT_COMMANDS:
			handleCommands(slot, reader, afterSilence);
			break;
		case PACKET_CLIENT_DISCONNECT:
			disconnectSlot(slot, DISCONNECT_REQUESTED, false);
			break;
		case PACKET_CLIENT_SYNC_REPORT:
			handleSyncReport(slot, reader);
			break;
		default:
			// Server packets coming back to the server are ignored.
			break;
	}
}

void GameServer::handleHello(const NetAddress& from, ByteReader& reader)
{
	uint64_t joinToken;
	uint32_t dataChecksum = 0;
	uint32_t framesPerSecond = 0;
	if (!reader.readVarU64(joinToken) || joinToken == 0 || (!reader.isAtEnd() && !reader.readVarU32(dataChecksum))
		|| (!reader.isAtEnd() && !reader.readVarU32(framesPerSecond)) || !reader.isAtEnd())
	{
		sendReject(from, REJECT_UNKNOWN_TOKEN);
		return;
	}

	int slot = -1;
	for (size_t i = 0; i < m_config.joinTokens.size() && slot < 0; ++i)
	{
		if (m_config.joinTokens[i] == joinToken)
			slot = static_cast<int>(i);
	}
	for (size_t i = 0; i < m_config.spectatorTokens.size() && slot < 0; ++i)
	{
		if (m_config.spectatorTokens[i] == joinToken)
			slot = static_cast<int>(m_config.joinTokens.size() + i);
	}
	if (slot < 0)
	{
		sendReject(from, REJECT_UNKNOWN_TOKEN);
		return;
	}
	// A client of other data would number the things of the game otherwise, and one of another rate of the
	// logic would have converted the times of the data to other frames. A client that simulates nothing, as
	// the test clients, says 0.
	const bool otherData = m_config.dataChecksum != 0 && dataChecksum != m_config.dataChecksum;
	const bool otherRate = framesPerSecond != 0 && framesPerSecond != m_config.framesPerSecond;
	if (otherData || otherRate)
	{
		// One note for the log per slot and second, whatever the number of hellos.
		Client& rejected = m_clients[static_cast<size_t>(slot)];
		if ((!rejected.dataRejectNoted || m_frame - rejected.lastDataRejectFrame >= m_config.framesPerSecond) && m_dataRejects.size() < 64)
		{
			DataReject reject;
			reject.from = from;
			reject.slot = slot;
			reject.checksum = dataChecksum;
			reject.framesPerSecond = otherRate ? framesPerSecond : 0;
			m_dataRejects.push_back(reject);
			rejected.dataRejectNoted = true;
			rejected.lastDataRejectFrame = m_frame;
		}
		if (otherData)
			sendDataReject(from);
		else
			sendFrameRateReject(from);
		return;
	}

	Client& client = m_clients[static_cast<size_t>(slot)];
	if (client.connected && client.address == from)
	{
		// The client did not get our welcome yet.
		client.lastHeardFrame = m_frame;
		client.lastHeardMs = m_nowMs;
		sendWelcome(slot);
		return;
	}

	if (client.closed && !m_config.allowRejoin)
	{
		sendReject(from, REJECT_SERVER_FULL);
		return;
	}

	if (client.connected)
	{
		// The same player connects from a new address, for example after a NAT rebinding.
		disconnectSlot(slot, DISCONNECT_REPLACED, true);
		m_disconnected.pop_back();
		client.closed = false;
	}

	connectSlot(slot, from);
}

void GameServer::connectSlot(int slot, const NetAddress& from)
{
	Client& client = m_clients[static_cast<size_t>(slot)];
	client.connected = true;
	client.closed = false;
	client.address = from;
	client.sessionToken = makeSessionToken();
	client.lastHeardFrame = m_frame;
	client.lastHeardMs = m_nowMs;
	for (size_t i = 0; i <= QUALITY_SECONDS; ++i)
		client.quality[i] = Client::QualitySecond();
	client.hasRoundTrip = false;
	client.lastCommandsMs = 0;
	client.nextCommandSequence = 1;
	client.rateTokens = static_cast<uint64_t>(m_config.commandBurst) * m_config.framesPerSecond;
	client.snapshots = ViewSender(m_config.maxSnapshotBytes);
	client.snapshotsInFlight.clear();
	client.bytesInFlight = 0;
	client.roundTripFrames = 0;
	client.eventResendsInARow = 0;
	client.nextSnapshotTransfer = 1;
	client.lastAcknowledgedFrame = m_frame;
	client.pendingEvents.clear();
	client.nextEventSequence = 1;
	++client.connectionGeneration;
	m_slotBySession[client.sessionToken] = slot;
	sendWelcome(slot);
}

void GameServer::disconnectSlot(int slot, DisconnectReason reason, bool notifyClient)
{
	Client& client = m_clients[static_cast<size_t>(slot)];
	if (!client.connected)
		return;

	if (notifyClient)
	{
		ByteWriter writer;
		writePacketHeader(writer, PACKET_SERVER_DISCONNECT, client.sessionToken);
		writer.writeU8(static_cast<uint8_t>(reason));
		send(client.address, writer);
	}

	m_slotBySession.erase(client.sessionToken);
	if (m_droppedSessions.size() >= 256)
		m_droppedSessions.clear();
	const DroppedSession dropped = { slot, reason };
	m_droppedSessions[client.sessionToken] = dropped;
	client.connected = false;
	client.closed = true;
	client.sessionToken = 0;
	client.pendingEvents.clear();
	Disconnection disconnection;
	disconnection.slot = slot;
	disconnection.reason = reason;
	m_disconnected.push_back(disconnection);
}

void GameServer::sendWelcome(int slot)
{
	const Client& client = m_clients[static_cast<size_t>(slot)];
	ByteWriter writer;
	writePacketHeader(writer, PACKET_SERVER_WELCOME, client.sessionToken);
	writer.writeVarU64(static_cast<uint64_t>(slot));
	writer.writeVarU64(m_frame);
	writer.writeVarU64(realFramesPerSecond());
	send(client.address, writer);
}

void GameServer::sendReject(const NetAddress& to, RejectReason reason)
{
	// The reject is smaller than the hello, so it cannot amplify a spoofed request.
	ByteWriter writer;
	writePacketHeader(writer, PACKET_SERVER_REJECT, 0);
	writer.writeU8(static_cast<uint8_t>(reason));
	send(to, writer);
}

void GameServer::sendDataReject(const NetAddress& to)
{
	// Only for a client of a valid token, which a spoofed request does not have.
	ByteWriter writer;
	writePacketHeader(writer, PACKET_SERVER_REJECT, 0);
	writer.writeU8(static_cast<uint8_t>(REJECT_GAME_DATA));
	writer.writeVarU64(m_config.dataChecksum);
	send(to, writer);
}

void GameServer::rejectOtherVersion(const NetAddress& from, const uint8_t* data, size_t size, uint8_t version)
{
	// The hello of every version since the first starts with the join token, which tells the slot for the log.
	ByteReader reader(data, size);
	uint8_t skipped;
	uint64_t token = 0;
	int slot = -1;
	if (reader.readU8(skipped) && reader.readU8(skipped) && reader.readU8(skipped) && reader.readU8(skipped)
		&& reader.readVarU64(token) && reader.readVarU64(token))
	{
		for (size_t i = 0; i < m_config.joinTokens.size() && slot < 0; ++i)
			if (token != 0 && m_config.joinTokens[i] == token)
				slot = static_cast<int>(i);
		for (size_t i = 0; i < m_config.spectatorTokens.size() && slot < 0; ++i)
			if (token != 0 && m_config.spectatorTokens[i] == token)
				slot = static_cast<int>(m_config.joinTokens.size() + i);
	}
	// One note for the log per address and second, whatever the number of hellos.
	std::map<NetAddress, uint32_t>::iterator noted = m_otherVersionNoted.find(from);
	if ((noted == m_otherVersionNoted.end() || m_frame - noted->second >= m_config.framesPerSecond) && m_dataRejects.size() < 64)
	{
		if (m_otherVersionNoted.size() >= 256)
			m_otherVersionNoted.clear();
		m_otherVersionNoted[from] = m_frame;
		DataReject reject;
		reject.from = from;
		reject.slot = slot;
		reject.protocolVersion = version;
		m_dataRejects.push_back(reject);
	}
	// In the header of the version of the client, which its reader wants: the reason, then ours. No bigger
	// than the hello, so that it cannot amplify a spoofed one.
	ByteWriter writer;
	writePacketHeaderOfVersion(writer, version, PACKET_SERVER_REJECT, 0);
	writer.writeU8(static_cast<uint8_t>(REJECT_PROTOCOL_VERSION));
	writer.writeVarU64(PROTOCOL_VERSION);
	if (writer.getSize() <= size)
		send(from, writer);
}

void GameServer::answerUnknownSession(const NetAddress& from, const PacketHeader& header, size_t size)
{
	// A client that leaves needs no answer, and packets of the server that come back are not from a client.
	if (header.sessionToken == 0 || (header.type != PACKET_CLIENT_COMMANDS && header.type != PACKET_CLIENT_SYNC_REPORT))
		return;
	// A few times a second for each address, so that the client hears it though one answer was lost.
	const uint32_t answerEvery = std::max<uint32_t>(1, m_config.framesPerSecond / 4);
	std::map<NetAddress, UnknownSession>::iterator it = m_unknownSessions.find(from);
	if (it != m_unknownSessions.end() && m_frame - it->second.answeredFrame < answerEvery)
		return;
	// The disconnect in the session of the packet, which its client takes, for the reason the server dropped it:
	// the disconnect then was lost. No bigger than the packet, so that it cannot amplify a spoofed one.
	const std::map<uint64_t, DroppedSession>::const_iterator dropped = m_droppedSessions.find(header.sessionToken);
	ByteWriter writer;
	writePacketHeader(writer, PACKET_SERVER_DISCONNECT, header.sessionToken);
	writer.writeU8(static_cast<uint8_t>(dropped != m_droppedSessions.end() ? dropped->second.reason : DISCONNECT_UNKNOWN_SESSION));
	if (writer.getSize() > size)
		return;
	if (it == m_unknownSessions.end())
	{
		if (m_unknownSessions.size() >= 256)
			m_unknownSessions.clear();
		it = m_unknownSessions.insert(std::make_pair(from, UnknownSession())).first;
	}
	send(from, writer);
	it->second.answeredFrame = m_frame;
	// One note for the log per address and second.
	if ((!it->second.noted || m_frame - it->second.notedFrame >= m_config.framesPerSecond) && m_dataRejects.size() < 64)
	{
		DataReject reject;
		reject.from = from;
		reject.slot = dropped != m_droppedSessions.end() ? dropped->second.slot : -1;
		reject.unknownSession = true;
		m_dataRejects.push_back(reject);
		it->second.noted = true;
		it->second.notedFrame = m_frame;
	}
}

void GameServer::sendFrameRateReject(const NetAddress& to)
{
	// Only for a client of a valid token, as the reject for other data.
	ByteWriter writer;
	writePacketHeader(writer, PACKET_SERVER_REJECT, 0);
	writer.writeU8(static_cast<uint8_t>(REJECT_FRAME_RATE));
	writer.writeVarU64(m_config.framesPerSecond);
	send(to, writer);
}

std::vector<GameServer::DataReject> GameServer::takeDataRejects()
{
	std::vector<DataReject> out;
	out.swap(m_dataRejects);
	return out;
}

void GameServer::handleSyncReport(int slot, ByteReader& reader)
{
	Client& client = m_clients[static_cast<size_t>(slot)];
	ReceivedSyncReport received;
	received.slot = slot;
	if (!readSyncReport(reader, received.report) || m_syncReports.size() >= 4 * m_clients.size())
	{
		++client.statistics.malformedPackets;
		return;
	}
	// A client reports a few times a second at most; more would only fill the log.
	if (m_frame - client.syncReportWindow >= m_config.framesPerSecond)
	{
		client.syncReportWindow = m_frame;
		client.syncReportsInWindow = 0;
	}
	if (++client.syncReportsInWindow > 2)
		return;
	const EntityMap* sent = client.snapshots.getSentView(received.report.snapshotSequence);
	received.viewKnown = sent != nullptr;
	received.viewMatches = sent != nullptr && hashView(*sent) == received.report.viewHash && sent->size() == received.report.viewSize;
	m_syncReports.push_back(received);
}

std::vector<ReceivedSyncReport> GameServer::takeSyncReports()
{
	std::vector<ReceivedSyncReport> reports;
	reports.swap(m_syncReports);
	return reports;
}

const EntityMap* GameServer::getSentView(int slot, uint32_t snapshotSequence) const
{
	if (slot < 0 || slot >= getSlotCount())
		return nullptr;
	return m_clients[static_cast<size_t>(slot)].snapshots.getSentView(snapshotSequence);
}

void GameServer::handleCommands(int slot, ByteReader& reader, bool afterSilence)
{
	Client& client = m_clients[static_cast<size_t>(slot)];

	uint32_t ackSnapshot;
	uint32_t receivedBefore;
	uint32_t partial;
	uint32_t snapshotFlags;
	uint32_t ackEvent;
	uint32_t firstSequence;
	uint64_t count;
	if (!reader.readVarU32(ackSnapshot) || !reader.readVarU32(receivedBefore) || !reader.readVarU32(partial) || !reader.readVarU32(snapshotFlags)
		|| !reader.readVarU32(ackEvent) || !reader.readVarU32(firstSequence)
		|| !reader.readVarU64(count) || count > MAX_COMMANDS_PER_PACKET)
	{
		++client.statistics.malformedPackets;
		return;
	}

	const uint32_t acknowledgedBefore = client.snapshots.getLastAcknowledged();
	const uint64_t lostBefore = client.snapshots.getLostSnapshots();
	const uint64_t sentAgainBefore = client.snapshots.getObjectsSentAgain();
	client.snapshots.acknowledge(ackSnapshot, receivedBefore, partial);
	client.statistics.snapshotsLost += static_cast<uint32_t>(client.snapshots.getLostSnapshots() - lostBefore);
	client.statistics.objectsSentAgain += static_cast<uint32_t>(client.snapshots.getObjectsSentAgain() - sentAgainBefore);
	if ((snapshotFlags & 1) != 0)
		client.snapshots.requestReset(ackSnapshot);
	if (client.snapshots.getLastAcknowledged() != acknowledgedBefore)
		client.lastAcknowledgedFrame = m_frame;
	// The acknowledged snapshot arrived, and those before it arrived or were lost. Its way there and back
	// is the round trip, which tells when an event that was not acknowledged goes out again.
	uint32_t known = 0;
	while (!client.snapshotsInFlight.empty() && client.snapshotsInFlight.front().sequence <= client.snapshots.getLastAcknowledged())
	{
		const Client::SnapshotInFlight& sent = client.snapshotsInFlight.front();
		if (sent.sequence == client.snapshots.getLastAcknowledged() && !afterSilence)
		{
			const uint32_t sample = m_frame - sent.frame;
			client.roundTripFrames = client.roundTripFrames == 0 ? sample + 1 : (client.roundTripFrames * 3 + sample + 1) / 4;
			// The same in real time for the players; getConnectionQuality() takes off what the frames add.
			if (m_nowMs != 0 && sent.sentMs != 0)
			{
				const uint32_t roundTripMs = m_nowMs > sent.sentMs ? static_cast<uint32_t>(m_nowMs - sent.sentMs) : 0;
				Client::QualitySecond& second = qualityNow(client);
				++second.roundTrips;
				second.roundTripMs += roundTripMs;
				if (client.hasRoundTrip)
				{
					++second.changes;
					second.changeMs += roundTripMs > client.lastRoundTripMs ? roundTripMs - client.lastRoundTripMs : client.lastRoundTripMs - roundTripMs;
				}
				client.lastRoundTripMs = roundTripMs;
				client.hasRoundTrip = true;
			}
		}
		client.bytesInFlight -= sent.bytes;
		client.snapshotsInFlight.pop_front();
		++known;
	}
	if (m_nowMs != 0 && known > 0)
	{
		Client::QualitySecond& second = qualityNow(client);
		const uint32_t lost = static_cast<uint32_t>(client.snapshots.getLostSnapshots() - lostBefore);
		second.snapshotsKnown += known > lost ? known : lost;
		second.snapshotsLost += lost;
	}
	// The client sends these once a frame: the time between them is its frame.
	if (m_nowMs != 0)
	{
		if (client.lastCommandsMs != 0 && !afterSilence)
		{
			Client::QualitySecond& second = qualityNow(client);
			++second.packetGaps;
			second.packetGapMs += m_nowMs - client.lastCommandsMs;
		}
		client.lastCommandsMs = m_nowMs;
	}
	if (!client.pendingEvents.empty() && client.pendingEvents.front().sequence <= ackEvent)
		client.eventResendsInARow = 0;
	while (!client.pendingEvents.empty() && client.pendingEvents.front().sequence <= ackEvent)
	{
		const uint32_t wait = m_frame - client.pendingEvents.front().queuedFrame;
		++client.statistics.eventsAcknowledged;
		client.statistics.eventWaitFrames += wait;
		if (wait > client.statistics.longestEventWait)
			client.statistics.longestEventWait = wait;
		client.pendingEvents.pop_front();
	}

	const uint64_t costPerCommand = m_config.framesPerSecond;
	for (uint64_t i = 0; i < count; ++i)
	{
		CommandMessage command;
		if (!readCommand(reader, command))
		{
			++client.statistics.malformedPackets;
			return;
		}

		const uint64_t sequence = static_cast<uint64_t>(firstSequence) + i;
		if (sequence < client.nextCommandSequence)
			continue;   // Already received, the client repeats it until we acknowledge it.
		if (sequence > client.nextCommandSequence)
			return;     // A gap cannot happen with a regular client. Wait for the missing command.

		// Every sequence number is consumed, also for rejected commands, so the client stops repeating them.
		++client.nextCommandSequence;

		// TheSuperHackers @bugfix tedovichka 05/11/2026 A command of more arguments than the server takes is refused. It
		// made the whole packet malformed, and the client repeated it at the head of every packet, never acknowledged: no
		// later command arrived. So went the orders of a player who put a big army under Ctrl and a number.
		if (command.arguments.size() > MAX_ARGUMENTS_PER_COMMAND)
		{
			++client.statistics.rejectedTooLarge;
			continue;
		}

		if (client.rateTokens < costPerCommand)
		{
			++client.statistics.rejectedByRateLimit;
			continue;
		}
		client.rateTokens -= costPerCommand;

		if (client.spectator || (m_policy != nullptr && !m_policy->isCommandAllowed(slot, command)))
		{
			++client.statistics.rejectedByPolicy;
			continue;
		}

		ServerCommand accepted;
		accepted.slot = slot;
		accepted.frame = m_frame;
		accepted.command.type = command.type;
		accepted.command.arguments.swap(command.arguments);
		m_commands.push_back(accepted);
		++client.statistics.acceptedCommands;
	}
}

void GameServer::update(uint32_t frame)
{
	const uint32_t elapsed = frame - m_frame;
	m_frame = frame;

	const uint64_t capacity = static_cast<uint64_t>(m_config.commandBurst) * m_config.framesPerSecond;
	for (size_t i = 0; i < m_clients.size(); ++i)
	{
		Client& client = m_clients[i];
		if (!client.connected)
			continue;

		if (m_frame - client.lastHeardFrame > m_config.timeoutFrames)
		{
			disconnectSlot(static_cast<int>(i), DISCONNECT_TIMEOUT, true);
			continue;
		}

		client.rateTokens += static_cast<uint64_t>(m_config.commandsPerSecond) * elapsed;
		if (client.rateTokens > capacity)
			client.rateTokens = capacity;

		sendEvents(static_cast<int>(i));
	}
}

std::vector<ServerCommand> GameServer::takeCommands()
{
	std::vector<ServerCommand> commands;
	commands.swap(m_commands);
	return commands;
}

std::vector<int> GameServer::takeDisconnectedSlots()
{
	std::vector<int> slots;
	for (size_t i = 0; i < m_disconnected.size(); ++i)
		slots.push_back(m_disconnected[i].slot);
	m_disconnected.clear();
	return slots;
}

std::vector<Disconnection> GameServer::takeDisconnections()
{
	std::vector<Disconnection> disconnections;
	disconnections.swap(m_disconnected);
	return disconnections;
}

void GameServer::sendSnapshots(uint32_t frame, const SlotViewProvider& views, WorkerPool* pool)
{
	if (!isSnapshotFrame(frame))
		return;
	// Every client has its own encoder, so the snapshots are built at once on the threads of the
	// pool, if there is one, and sent from here.
	const uint32_t snapshotsPerSecond = getSnapshotsPerSecond() > 0 ? getSnapshotsPerSecond() : 1;
	const uint64_t snapshot = snapshotsUpTo(m_frame);
	m_builtSnapshots.resize(m_clients.size());
	m_snapshotClients.clear();
	for (size_t i = 0; i < m_clients.size(); ++i)
	{
		Client& client = m_clients[i];
		if (!client.connected)
			continue;
		// A client with too much on the way waits for its acknowledgements. One that acknowledged nothing for
		// two seconds would get the whole view every frame, all of it repeated. Both get one snapshot a second,
		// which also gets through to a client whose snapshots were all lost, as long as the history holds.
		const bool waiting = client.snapshotsInFlight.size() >= MAX_SNAPSHOTS_IN_FLIGHT || client.bytesInFlight >= MAX_SNAPSHOT_BYTES_IN_FLIGHT
			|| m_frame - client.lastAcknowledgedFrame > 2 * m_config.framesPerSecond;
		if (waiting && ((snapshot + i) % snapshotsPerSecond != 0
			|| client.snapshotsInFlight.size() + 1 >= SNAPSHOT_HISTORY))
		{
			++client.statistics.snapshotsHeldBack;
			continue;
		}
		m_snapshotClients.push_back(i);
	}
	// TheSuperHackers @performance tedovichka 08/11/2026 A sink that takes datagrams from several threads (the socket)
	// gets each snapshot from the thread that built it: the sends of 32 clients, three or four datagrams each, went one
	// after another on the main thread, which waited for them every frame.
	const bool sendWhereBuilt = m_sink.canSendFromThreads();
	const auto build = [this, frame, &views, sendWhereBuilt](int n)
	{
		const size_t i = m_snapshotClients[static_cast<size_t>(n)];
		m_builtSnapshots[i] = m_clients[i].snapshots.buildSnapshot(frame, views.getViewForSlot(static_cast<int>(i)));
		if (sendWhereBuilt)
			sendBuiltSnapshot(i);
	};
	// Waking the threads costs more than the snapshots of a small game.
	size_t work = 0;
	for (size_t n = 0; n < m_snapshotClients.size(); ++n)
		work += views.getViewForSlot(static_cast<int>(m_snapshotClients[n])).size();
	if (pool != nullptr && m_snapshotClients.size() > 1 && work >= PARALLEL_ENTITIES)
		pool->parallelFor(static_cast<int>(m_snapshotClients.size()), build);
	else
	{
		for (size_t n = 0; n < m_snapshotClients.size(); ++n)
			build(static_cast<int>(n));
	}

	if (!sendWhereBuilt)
	{
		for (size_t n = 0; n < m_snapshotClients.size(); ++n)
			sendBuiltSnapshot(m_snapshotClients[n]);
	}
}

void GameServer::sendBuiltSnapshot(size_t clientIndex)
{
	Client& client = m_clients[clientIndex];
	const std::vector<uint8_t>& snapshot = m_builtSnapshots[clientIndex];
	SlotStatistics& statistics = client.statistics;
	statistics.snapshotBytes += snapshot.size();
	++statistics.snapshots;
	if (snapshot.size() > statistics.largestSnapshot)
		statistics.largestSnapshot = static_cast<uint32_t>(snapshot.size());
	if (client.snapshots.isBehind())
		++statistics.snapshotsBehind;
	const uint32_t sequence = client.snapshots.getNewestSequence();

	if (snapshot.size() <= MAX_DATAGRAM_PAYLOAD)
	{
		ByteWriter writer;
		writePacketHeader(writer, PACKET_SERVER_SNAPSHOT, client.sessionToken);
		writer.writeVarU64(client.nextCommandSequence - 1);
		writer.writeBytes(snapshot.data(), snapshot.size());
		send(client.address, writer);
		client.snapshotsInFlight.push_back({ sequence, static_cast<uint32_t>(snapshot.size()), m_frame, m_nowMs });
		client.bytesInFlight += snapshot.size();
		return;
	}

	// The client puts the parts together again. A lost part loses the snapshot, like a lost
	// datagram: the next snapshot is built against what the client acknowledged anyway.
	const size_t parts = (snapshot.size() + MAX_DATAGRAM_PAYLOAD - 1) / MAX_DATAGRAM_PAYLOAD;
	if (parts > MAX_SNAPSHOT_PARTS)
	{
		++statistics.snapshotsTooLarge;
		return;
	}
	const uint32_t transfer = client.nextSnapshotTransfer++;
	for (size_t part = 0; part < parts; ++part)
	{
		const size_t offset = part * MAX_DATAGRAM_PAYLOAD;
		const size_t size = snapshot.size() - offset < MAX_DATAGRAM_PAYLOAD ? snapshot.size() - offset : MAX_DATAGRAM_PAYLOAD;
		ByteWriter writer;
		writePacketHeader(writer, PACKET_SERVER_SNAPSHOT_PART, client.sessionToken);
		writer.writeVarU64(client.nextCommandSequence - 1);
		writer.writeVarU64(transfer);
		writer.writeVarU64(part);
		writer.writeVarU64(parts);
		writer.writeBytes(snapshot.data() + offset, size);
		send(client.address, writer);
	}
	client.snapshotsInFlight.push_back({ sequence, static_cast<uint32_t>(snapshot.size()), m_frame, m_nowMs });
	client.bytesInFlight += snapshot.size();
}

bool GameServer::queueEvent(int slot, const std::vector<uint8_t>& event)
{
	if (!isConnected(slot) || event.size() > MAX_EVENT_SIZE)
		return false;

	Client& client = m_clients[static_cast<size_t>(slot)];
	if (client.pendingEvents.size() >= m_config.maxPendingEvents)
	{
		// The client stopped acknowledging. Keep the newest events, a reconnect resets the client anyway.
		client.pendingEvents.pop_front();
		++client.statistics.droppedEvents;
	}
	client.pendingEvents.push_back({ client.nextEventSequence++, event, 0, false, m_frame });
	if (client.pendingEvents.size() > client.statistics.mostPendingEvents)
		client.statistics.mostPendingEvents = static_cast<uint32_t>(client.pendingEvents.size());
	return true;
}

void GameServer::sendEvents(int slot)
{
	Client& client = m_clients[static_cast<size_t>(slot)];
	if (client.pendingEvents.empty())
		return;

	// Each event goes out once, and again only when its acknowledgement is later than the round trip allows:
	// sent again every frame until acknowledged, the oldest ones took the room of the new ones, and events came
	// no faster than eight packets a round trip, which through the tunnels of the players is over a quarter of a
	// second. A busy game queued them for seconds, the orders of the player among them.
	// The client takes events only in order and lets those after a missing one go, so when the oldest is
	// overdue, all from it go again.
	// The tunnels of the players carry the datagrams over TCP: what comes late was mostly not lost but held
	// up on the way, and everything sent again held it up more. What is lost is lost at the end, where the
	// game reads its socket late. The client keeps the events after a missing one, so only the oldest ones
	// go again, after two round trips and half a second at least; from the second time again with no
	// acknowledgement in between, each waits twice as long, up to two seconds.
	const uint32_t roundTrip = client.roundTripFrames != 0 ? client.roundTripFrames : m_config.framesPerSecond / 2;
	uint32_t resendAfter = roundTrip * 2 + 2;
	if (resendAfter < m_config.framesPerSecond / 2)
		resendAfter = m_config.framesPerSecond / 2;
	for (uint32_t i = 1; i < client.eventResendsInARow && resendAfter < m_config.framesPerSecond * 2; ++i)
		resendAfter *= 2;
	const Client::PendingEvent& head = client.pendingEvents.front();
	const bool again = head.sent && m_frame - head.lastSentFrame >= resendAfter;
	const uint32_t againBefore = head.sequence + static_cast<uint32_t>(EVENTS_SENT_AGAIN);
	const auto due = [again, againBefore](const Client::PendingEvent& event) { return !event.sent || (again && event.sequence < againBefore); };
	if (again)
	{
		++client.statistics.eventResends;
		++client.eventResendsInARow;
	}

	// Every packet names the oldest pending event: events before it were dropped on purpose,
	// while a gap before the first event of a packet only means that an earlier packet is missing.
	const uint32_t oldest = client.pendingEvents.front().sequence;
	size_t next = 0;
	for (size_t packet = 0; packet < MAX_EVENT_PACKETS_PER_FRAME; ++packet)
	{
		while (next < client.pendingEvents.size() && !due(client.pendingEvents[next]))
			++next;
		if (next >= client.pendingEvents.size())
			break;
		size_t count = 0;
		size_t bytes = 0;
		while (next + count < client.pendingEvents.size() && count < MAX_EVENTS_PER_PACKET && due(client.pendingEvents[next + count]))
		{
			const size_t size = client.pendingEvents[next + count].data.size() + 3;
			if (count > 0 && bytes + size > MAX_DATAGRAM_PAYLOAD)
				break;
			bytes += size;
			++count;
		}
		ByteWriter writer;
		writePacketHeader(writer, PACKET_SERVER_EVENTS, client.sessionToken);
		writer.writeVarU64(oldest);
		writer.writeVarU64(client.pendingEvents[next].sequence);
		writer.writeVarU64(count);
		for (size_t i = next; i < next + count; ++i)
		{
			Client::PendingEvent& event = client.pendingEvents[i];
			writer.writeVarU64(event.data.size());
			writer.writeBytes(event.data.data(), event.data.size());
			event.sent = true;
			event.lastSentFrame = m_frame;
		}
		send(client.address, writer);
		next += count;
	}
}

void GameServer::disconnectAll(DisconnectReason reason)
{
	for (size_t i = 0; i < m_clients.size(); ++i)
		disconnectSlot(static_cast<int>(i), reason, true);
}

} // namespace NetAuthority
