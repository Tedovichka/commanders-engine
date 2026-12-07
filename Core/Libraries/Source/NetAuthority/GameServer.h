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

// The connection side of the authoritative server, independent of the game and of sockets.
//
// The game host feeds it datagrams and calls update() once per logic frame. It hands out the
// validated commands of each slot, sends each slot the view the game decided it may see, and
// delivers events reliably. A slot is claimed with a secret join token that the lobby gives to
// one player only, and every later packet must carry the session token and come from the same
// address, so players cannot act for each other.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <vector>

#include "FrameClock.h"
#include "NetAddress.h"
#include "Protocol.h"
#include "SnapshotCodec.h"
#include "ViewStream.h"
#include "WorkerPool.h"

namespace NetAuthority
{

class CommandPolicy
{
public:
	virtual ~CommandPolicy() {}
	virtual bool isCommandAllowed(int slot, const CommandMessage& command) const = 0;
};

class SlotViewProvider
{
public:
	virtual ~SlotViewProvider() {}
	virtual const EntityMap& getViewForSlot(int slot) const = 0;
};

struct ServerConfig
{
	std::vector<uint64_t> joinTokens;   ///< One per slot. 0 marks a slot that nobody may take.
	std::vector<uint64_t> spectatorTokens;  ///< Spectator slots follow the player slots. They watch and never command.
	uint32_t framesPerSecond = DEFAULT_GAME_FRAMES_PER_SECOND;
	/// The frames of the server a second of the real time, which its welcome tells the clients to play them at: more
	/// than framesPerSecond when the game runs faster than the real time (a test stand), 0 for framesPerSecond.
	uint32_t playFramesPerSecond = 0;
	uint32_t timeoutFrames = DEFAULT_GAME_FRAMES_PER_SECOND * 15;
	uint32_t lostAfterFrames = DEFAULT_GAME_FRAMES_PER_SECOND * 10;  ///< Silence after which a slot counts as lost, before it times out
	uint32_t commandsPerSecond = 120;   ///< Far above human play, which stays below 30 including selections
	uint32_t commandBurst = 240;
	uint32_t dataChecksum = 0;          ///< The checksum of the data of the game that a client must have, 0 for any
	bool allowRejoin = false;           ///< Whether a slot that disconnected may connect again
	size_t maxPendingEvents = 4096;
	/// A snapshot leaves the rest of the differences for later ones beyond this size, 0 for none. None by
	/// default: a cut snapshot showed the units it left out where they had been, and their shots went
	/// elsewhere. What a client gets stays within what its acknowledgements allow (GameServer.cpp).
	size_t maxSnapshotBytes = 0;
	/// Snapshots a second, at most one a frame, 0 for one every frame: spread evenly over the frames, also
	/// when they do not divide them. The client draws the frames between two snapshots between them
	/// (SnapshotPlayout.h).
	uint32_t snapshotsPerSecond = 0;
};

struct ServerCommand
{
	int slot = -1;
	uint32_t frame = 0;                 ///< Server frame on which the command arrived
	CommandMessage command;
};

struct Disconnection
{
	int slot = -1;
	DisconnectReason reason = DISCONNECT_TIMEOUT;
};

/// A sync report of a client, checked against what the server sent.
struct ReceivedSyncReport
{
	int slot = -1;
	SyncReport report;
	bool viewKnown = false;     ///< The server still had the snapshot, so it compared the hashes
	bool viewMatches = false;   ///< The client rebuilt the view exactly as the server sent it
};

struct SlotStatistics
{
	uint32_t acceptedCommands = 0;
	uint32_t rejectedByPolicy = 0;
	uint32_t rejectedByRateLimit = 0;
	uint32_t rejectedTooLarge = 0;     ///< Commands of more arguments than MAX_ARGUMENTS_PER_COMMAND
	uint32_t malformedPackets = 0;
	uint32_t droppedEvents = 0;
	uint64_t snapshotBytes = 0;
	uint32_t snapshots = 0;
	uint32_t largestSnapshot = 0;
	uint32_t snapshotsBehind = 0;      ///< Snapshots that left differences for later ones
	uint32_t snapshotsTooLarge = 0;    ///< Snapshots that did not fit into MAX_SNAPSHOT_PARTS, not sent
	uint32_t snapshotsHeldBack = 0;    ///< Frames without a snapshot because too much was still on the way to the client
	uint32_t snapshotsLost = 0;        ///< Snapshots the client's acknowledgements showed lost
	uint32_t objectsSentAgain = 0;     ///< Objects whose last news a lost snapshot carried, which went again
	uint32_t addressMoves = 0;         ///< Times the client went on from another address, as through a new tunnel
	uint32_t eventsAcknowledged = 0;
	uint64_t eventWaitFrames = 0;      ///< Frames from the queueing of each acknowledged event to its acknowledgement
	uint32_t longestEventWait = 0;     ///< In frames
	uint32_t eventResends = 0;         ///< Times the events from the oldest one went again
	uint32_t mostPendingEvents = 0;
};

/// How the connection of a client did in the last seconds, in real time, for the players to see: the round trips
/// from snapshots to their acknowledgements, and the snapshots that the acknowledgements showed lost.
struct ConnectionQuality
{
	bool measured = false;          ///< A round trip came in the window
	uint32_t roundTripMs = 0;       ///< The average of the round trips in the window, less what the frames of both ends add
	uint32_t framesMs = 0;          ///< What the frames of both ends add to a round trip on average, taken off roundTripMs
	uint32_t packetIntervalMs = 0;  ///< Between two packets of the client on average: its frame, as it sends one a frame
	uint32_t jitterMs = 0;          ///< The average change of the round trip from one to the next
	uint32_t snapshotsKnown = 0;    ///< Snapshots whose fate the acknowledgements told in the window
	uint32_t snapshotsLost = 0;     ///< Of them, the lost ones
	uint32_t silentMs = 0;          ///< Since the last packet of the client, also after it timed out; 0 before the first
};

class GameServer
{
public:
	/// randomSeed must come from a secure source, it makes the session tokens unpredictable.
	GameServer(const ServerConfig& config, DatagramSink& sink, const CommandPolicy* policy, uint64_t randomSeed);

	void onDatagram(const NetAddress& from, const uint8_t* data, size_t size);

	/// Call once per logic frame: detects timeouts, refills rate limits and sends pending events.
	void update(uint32_t frame);

	/// The time of a steady clock in milliseconds, for the round trips and the silence of the clients in real time.
	/// The host sets it before it feeds the datagrams it read, and before the snapshots go out. Without it the
	/// quality of the connections stays unmeasured; the timeouts count frames either way.
	void setTime(uint64_t nowMs) { m_nowMs = nowMs; }

	/// The accepted commands since the last call, in the order they arrived.
	std::vector<ServerCommand> takeCommands();

	/// Slots that disconnected since the last call. The game decides what happens to their player.
	std::vector<int> takeDisconnectedSlots();
	/// The same, with the reason: a player who leaves on purpose is not waited for.
	std::vector<Disconnection> takeDisconnections();

	/// A client of a valid token that the server rejected for other data of the game, with its checksum.
	struct DataReject
	{
		NetAddress from;
		int slot = -1;
		uint32_t checksum = 0;
		uint32_t framesPerSecond = 0;   ///< Of the client when its rate of the logic differs, else 0
		uint32_t protocolVersion = 0;   ///< Of the client when it speaks another version of the protocol, else 0
		bool unknownSession = false;    ///< A packet of a session the server dropped or never had, which heard that it is disconnected
	};
	/// The clients rejected for other data since the last call, and the ones told that their session is gone, for the log.
	std::vector<DataReject> takeDataRejects();

	/// Whether the frame sends snapshots, snapshotsPerSecond a second: the frames in which their count grows.
	/// The views are needed only then.
	bool isSnapshotFrame(uint32_t frame) const { return snapshotsUpTo(frame) != snapshotsUpTo(frame - 1); }
	/// The snapshots of the frames up to this one.
	uint64_t snapshotsUpTo(uint32_t frame) const
	{
		const uint32_t perSecond = getSnapshotsPerSecond();
		return static_cast<uint64_t>(frame) * perSecond / (m_config.framesPerSecond > 0 ? m_config.framesPerSecond : 1);
	}
	uint32_t getSnapshotsPerSecond() const
	{
		return m_config.snapshotsPerSecond == 0 || m_config.snapshotsPerSecond > m_config.framesPerSecond ? m_config.framesPerSecond : m_config.snapshotsPerSecond;
	}
	/// Does nothing on the frames between snapshots.
	void sendSnapshots(uint32_t frame, const SlotViewProvider& views, WorkerPool* pool = nullptr);

	/// The sync reports of the clients since the last call.
	std::vector<ReceivedSyncReport> takeSyncReports();
	/// What the slot's client has after applying that snapshot, while the server still knows it.
	const EntityMap* getSentView(int slot, uint32_t snapshotSequence) const;

	/// Queues an event for reliable delivery. Returns false if the slot is not connected.
	bool queueEvent(int slot, const std::vector<uint8_t>& event);

	void disconnectAll(DisconnectReason reason);

	int getSlotCount() const { return static_cast<int>(m_clients.size()); }
	int getConnectedCount() const;
	bool isConnected(int slot) const;
	/// Connected, but silent for longer than lostAfterFrames. The slot recovers when packets arrive again.
	bool isLost(int slot) const;
	bool isSpectator(int slot) const;
	int getPlayerSlotCount() const { return static_cast<int>(m_config.joinTokens.size()); }

	/// Grows every time the slot gets a new connection, so the game can resend what a new connection needs.
	uint32_t getConnectionGeneration(int slot) const;
	const SlotStatistics& getStatistics(int slot) const;
	/// The connection of the slot in the last QUALITY_SECONDS seconds.
	ConnectionQuality getConnectionQuality(int slot) const;
	static const uint32_t QUALITY_SECONDS = 5;
	/// Clears the snapshot numbers of every slot, for statistics over a period.
	void resetSnapshotStatistics();

private:
	struct Client
	{
		bool connected = false;
		bool closed = false;
		bool spectator = false;
		NetAddress address;
		uint64_t sessionToken = 0;
		uint32_t lastHeardFrame = 0;
		uint32_t nextCommandSequence = 1;
		uint64_t rateTokens = 0;
		ViewSender snapshots;
		struct PendingEvent
		{
			uint32_t sequence;
			std::vector<uint8_t> data;
			uint32_t lastSentFrame;   ///< When it went out last, valid once sent
			bool sent;
			uint32_t queuedFrame;
		};
		std::deque<PendingEvent> pendingEvents;   ///< The events not acknowledged yet, the oldest first
		uint32_t nextEventSequence = 1;
		uint32_t nextSnapshotTransfer = 1;
		uint32_t lastAcknowledgedFrame = 0;  ///< When the client last acknowledged a newer snapshot
		struct SnapshotInFlight
		{
			uint32_t sequence;
			uint32_t bytes;
			uint32_t frame;
			uint64_t sentMs;
		};
		std::deque<SnapshotInFlight> snapshotsInFlight;  ///< The sent snapshots not acknowledged yet
		size_t bytesInFlight = 0;
		uint32_t roundTripFrames = 0;     ///< From a snapshot to its acknowledgement, smoothed; 0 before the first
		uint32_t eventResendsInARow = 0;  ///< Times the oldest event went again with no acknowledgement in between
		uint32_t syncReportWindow = 0;       ///< The frame the second of the counted sync reports began
		uint32_t syncReportsInWindow = 0;
		uint32_t lastDataRejectFrame = 0;    ///< When a hello of other data was last noted for the log
		bool dataRejectNoted = false;
		uint32_t connectionGeneration = 0;
		SlotStatistics statistics;
		uint64_t lastHeardMs = 0;
		/// The numbers of the connection for each of the last seconds of the clock, the slot of a second by its number.
		struct QualitySecond
		{
			uint64_t second = 0;
			uint32_t roundTrips = 0;
			uint64_t roundTripMs = 0;
			uint32_t changes = 0;
			uint64_t changeMs = 0;
			uint32_t snapshotsKnown = 0;
			uint32_t snapshotsLost = 0;
			uint32_t packetGaps = 0;
			uint64_t packetGapMs = 0;
		};
		QualitySecond quality[QUALITY_SECONDS + 1];
		uint32_t lastRoundTripMs = 0;
		bool hasRoundTrip = false;
		uint64_t lastCommandsMs = 0;      ///< When the last packet of commands came, which the client sends every frame
	};

	/// The frames of a second of the real time: framesPerSecond, or more when the game runs faster.
	uint32_t realFramesPerSecond() const
	{
		return m_config.playFramesPerSecond != 0 ? m_config.playFramesPerSecond : (m_config.framesPerSecond > 0 ? m_config.framesPerSecond : 1);
	}

	/// The numbers of the current second of the clock for the client, cleared when the second is new.
	Client::QualitySecond& qualityNow(Client& client);

	void handleHello(const NetAddress& from, ByteReader& reader);
	void handleCommands(int slot, ByteReader& reader, bool afterSilence);
	void handleSyncReport(int slot, ByteReader& reader);
	void connectSlot(int slot, const NetAddress& from);
	void disconnectSlot(int slot, DisconnectReason reason, bool notifyClient);
	void sendWelcome(int slot);
	void sendReject(const NetAddress& to, RejectReason reason);
	/// REJECT_GAME_DATA with the checksum of the server, so that the client can tell both.
	void sendFrameRateReject(const NetAddress& to);
	void rejectOtherVersion(const NetAddress& from, const uint8_t* data, size_t size, uint8_t version);
	void sendDataReject(const NetAddress& to);
	void answerUnknownSession(const NetAddress& from, const PacketHeader& header, size_t size);
	void sendEvents(int slot);
	void send(const NetAddress& to, const ByteWriter& writer);
	/// Sends the snapshot built for a client this frame (m_builtSnapshots), in one datagram or in parts, and counts it.
	/// It touches that client only: the threads of the pool may send the snapshots of different clients at once.
	void sendBuiltSnapshot(size_t clientIndex);
	int findSlotBySession(uint64_t sessionToken, const NetAddress& from) const;
	int moveSlotBySession(uint64_t sessionToken, const NetAddress& from);
	uint64_t makeSessionToken();

	ServerConfig m_config;
	DatagramSink& m_sink;
	const CommandPolicy* m_policy;
	std::vector<Client> m_clients;
	std::vector<std::vector<uint8_t> > m_builtSnapshots;  ///< The snapshot of each client this frame
	std::vector<size_t> m_snapshotClients;
	std::map<uint64_t, int> m_slotBySession;
	std::vector<ServerCommand> m_commands;
	std::vector<Disconnection> m_disconnected;
	std::vector<DataReject> m_dataRejects;
	std::map<NetAddress, uint32_t> m_otherVersionNoted;   ///< The frame each address of another version was last noted for the log
	struct UnknownSession
	{
		uint32_t answeredFrame = 0;
		uint32_t notedFrame = 0;
		bool noted = false;
	};
	std::map<NetAddress, UnknownSession> m_unknownSessions;  ///< When each address of an unknown session was last answered and noted
	struct DroppedSession
	{
		int slot;
		DisconnectReason reason;
	};
	std::map<uint64_t, DroppedSession> m_droppedSessions;    ///< The slot of each session the server dropped, and why
	std::vector<ReceivedSyncReport> m_syncReports;
	uint64_t m_randomState;
	uint32_t m_frame;
	uint64_t m_nowMs = 0;
};

} // namespace NetAuthority
