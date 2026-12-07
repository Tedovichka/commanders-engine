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

// The client side of the connection to the authoritative server, independent of the game
// and of sockets. It joins with the join token from the lobby, sends commands reliably and
// rebuilds what the server lets this player see.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <vector>

#include "NetAddress.h"
#include "Protocol.h"
#include "SnapshotCodec.h"
#include "ViewStream.h"

namespace NetAuthority
{

class ClientConnection
{
public:
	enum State
	{
		STATE_CONNECTING,
		STATE_CONNECTED,
		STATE_REJECTED,
		STATE_DISCONNECTED
	};

	ClientConnection(const NetAddress& server, uint64_t joinToken, DatagramSink& sink);

	/// The checksum of the data of the game, which the hello tells: a server of other data rejects it.
	void setDataChecksum(uint32_t checksum) { m_dataChecksum = checksum; }
	/// The frames of the logic a second of the engine of the client, which the server must step too; 0 for a
	/// client that simulates nothing and plays any rate.
	void setFramesPerSecond(uint32_t framesPerSecond) { m_framesPerSecond = framesPerSecond; }

	void onDatagram(const NetAddress& from, const uint8_t* data, size_t size);

	/// Returns false if too many commands wait for acknowledgement.
	bool queueCommand(const CommandMessage& command);

	/// Call once per frame. Sends the hello while connecting, and commands and acknowledgements once connected.
	void update();

	void disconnect();

	/// Tells the server what the client found when it compared its world with the view.
	void sendSyncReport(const SyncReport& report);

	State getState() const { return m_state; }
	int getSlot() const { return m_slot; }
	uint8_t getCloseReason() const { return m_closeReason; }
	/// The checksum of the data of the server, when it rejected ours, or 0.
	uint32_t getServerDataChecksum() const { return m_serverDataChecksum; }
	/// The frames of the logic a second of the server, from its welcome, or from its reject of another rate; 0
	/// before.
	uint32_t getServerFramesPerSecond() const { return m_serverFramesPerSecond; }
	/// The version of the protocol of a server that rejected ours, or 0.
	uint32_t getServerProtocolVersion() const { return m_serverProtocolVersion; }

	const ViewReceiver& getSnapshots() const { return m_snapshots; }

	/// True once per newly applied snapshot.
	bool takeSnapshotApplied();

	/// The events received since the last call, in order.
	std::vector<std::vector<uint8_t> > takeEvents();

	size_t getPendingCommandCount() const { return m_pendingCommands.size(); }
	/// The sequence of the last command queued, and of the last one the server acknowledged.
	uint32_t getLastQueuedCommand() const { return m_nextCommandSequence - 1; }
	uint32_t getAcknowledgedCommand() const { return m_acknowledgedCommand; }
	uint32_t getSkippedEvents() const { return m_skippedEvents; }
	/// Snapshots that came in parts, and those of them that were put together.
	uint32_t getSnapshotTransfers() const { return m_transfersStarted; }
	uint32_t getCompletedTransfers() const { return m_transfersCompleted; }

private:
	void sendHello();
	void sendCommands();
	void handleEvents(ByteReader& reader);
	void handleSnapshotPart(ByteReader& reader);
	void acknowledgeCommands(uint32_t ackCommand);
	void receiveSnapshot(const uint8_t* snapshot, size_t size);

	NetAddress m_server;
	uint64_t m_joinToken;
	uint32_t m_dataChecksum = 0;
	uint32_t m_serverDataChecksum = 0;
	uint32_t m_framesPerSecond = 0;
	uint32_t m_serverFramesPerSecond = 0;
	uint32_t m_serverProtocolVersion = 0;
	DatagramSink& m_sink;
	State m_state;
	uint8_t m_closeReason;
	uint64_t m_sessionToken;
	int m_slot;
	uint32_t m_updatesSinceHello;

	std::deque<std::pair<uint32_t, CommandMessage> > m_pendingCommands;
	uint32_t m_nextCommandSequence;
	uint32_t m_acknowledgedCommand = 0;

	ViewReceiver m_snapshots;
	bool m_snapshotApplied;

	std::vector<std::vector<uint8_t> > m_events;
	uint32_t m_nextEventSequence;
	uint32_t m_skippedEvents;
	/// Events that came after one that is missing, until it comes: the server sends again only from the
	/// oldest one that it has no acknowledgement for, not all that came after it.
	std::map<uint32_t, std::vector<uint8_t> > m_eventsAhead;
	/// Takes the events that follow without a gap out of m_eventsAhead.
	void takeEventsAhead();

	// The snapshot that arrives in parts. Only the newest one is put together.
	uint32_t m_transfer;
	std::vector<std::vector<uint8_t> > m_parts;
	std::vector<bool> m_partReceived;
	size_t m_partsMissing;
	uint32_t m_transfersStarted;
	uint32_t m_transfersCompleted;
};

} // namespace NetAuthority
