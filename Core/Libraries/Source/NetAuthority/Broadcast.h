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

// The broadcast of a game for spectators: one stream of the whole map without fog, which the
// relay of the lobby gives to any number of spectators.
//
// The game server sends the stream as it plays, as the body of one HTTP request to the relay that
// lasts the whole game. The relay holds the stream back by the delay of the spectators, so that
// nobody can scout for a player, and answers the request of each spectator with it. Nothing on the
// way is lost, so a snapshot is the difference to the one before it and nothing is acknowledged.
// Every few seconds the game server adds a keyframe: the whole view with the state that a spectator
// needs at once, like the player table and the superweapon timers. A spectator starts with the
// newest keyframe that the delay lets out, the relay skips the keyframes after it.
//
// The stream is a sequence of records:
//   size of the rest (4 bytes, little endian), kind (1 byte), body
// The relay reads only the size and the kind. The bodies, integers as variable length integers:
//   HELLO     version, logic frames per second, delay in seconds (0 from the game server); since version 2
//             the checksum of the data of the game, which a spectator must have. A spectator takes the rate of a
//             hello of version 1 for nothing: the relay wrote 60 into it whatever the game stepped.
//   KEYFRAME  logic frame, a full snapshot of SnapshotCodec as its size and bytes, events
//   FRAME     logic frame, a snapshot against the one of the frame before, events. A frame that
//             the game did not move, in a pause, has no snapshot: size 0.
//   WAIT      seconds until the broadcast starts. The relay sends it while the delay fills, and as
//             a sign of life when nothing else went out for a second.
//   END       why the broadcast ended (BroadcastEndReason)
// Events are a count, then each event as its size and its bytes.
//
// The first record after the HELLO of the game server is a keyframe. When the connection to the
// relay broke and came back, that keyframe starts a new chain of snapshots, and the relay gives it
// to every spectator.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "EntityState.h"
#include "FrameClock.h"
#include "NetAddress.h"
#include "SnapshotCodec.h"
#include "TcpSocket.h"

namespace NetAuthority
{

const uint32_t BROADCAST_VERSION = 2;
const size_t BROADCAST_RECORD_HEADER = 5;
/// A keyframe of a whole 32 player game is far below this.
const uint32_t MAX_BROADCAST_RECORD = 16 * 1024 * 1024;

enum BroadcastRecordKind
{
	BROADCAST_HELLO = 1,
	BROADCAST_KEYFRAME = 2,
	BROADCAST_FRAME = 3,
	BROADCAST_WAIT = 4,
	BROADCAST_END = 5
};

enum BroadcastEndReason
{
	BROADCAST_END_GAME_OVER = 1,     ///< The game server ended the game
	BROADCAST_END_SERVER_LOST = 2    ///< The relay stopped hearing from the game server
};

typedef std::vector<std::vector<uint8_t> > EventList;

void writeBroadcastHello(uint32_t framesPerSecond, uint32_t delaySeconds, uint32_t dataChecksum, std::vector<uint8_t>& out);
void writeBroadcastEnd(uint32_t reason, std::vector<uint8_t>& out);
void writeBroadcastWait(uint32_t secondsUntilStart, std::vector<uint8_t>& out);

/// The game server's side: turns the views of the frames into records.
class BroadcastEncoder
{
public:
	BroadcastEncoder();

	/// Appends the record of a logic frame: what changed in the view since the last frame, and the
	/// events of the frame. Takes the view: the map holds the view of the last frame afterwards,
	/// for the caller to fill again.
	void writeFrame(uint32_t frame, EntityMap& view, const EventList& events, std::vector<uint8_t>& out);
	/// Appends a record of events in a frame that the game did not move.
	void writeEvents(uint32_t frame, const EventList& events, std::vector<uint8_t>& out);
	/// Appends a keyframe of the view of the last frame record, with events that make up the state
	/// at that frame. Returns false before the first frame record.
	bool writeKeyframe(const EventList& stateEvents, std::vector<uint8_t>& out);

	bool hasFrame() const { return m_sequence != 0; }
	uint32_t getFrame() const { return m_frame; }
	/// The sequence of the last frame record.
	uint32_t getSequence() const { return m_sequence; }
	/// The records go on after another encoder's, whose spectators saw its records up to that sequence: the next keyframe
	/// has a later one, and replaces their view. A fork of the game server that goes on from an older world does this.
	void continueAfter(uint32_t sequence)
	{
		if (sequence > m_sequence)
			m_sequence = sequence;
	}
	/// The view of the last frame record.
	const EntityMap& getView() const { return m_view; }

private:
	EntityMap m_view;
	uint32_t m_sequence;
	uint32_t m_frame;
};

/// The spectator's side: takes the stream as it comes and plays it at the pace of the game, with
/// a few frames held back against the jitter of the network.
class BroadcastReceiver
{
public:
	// The times of the receiver in frames of the game, which steps framesPerSecond frames a second: the hello
	// of the stream says how many.
	/// Frames held back before playing starts, and again after the queue ran dry: 100 ms.
	static constexpr size_t playCushion(uint32_t framesPerSecond) { return framesPerSecond >= 20 ? framesPerSecond / 10 : 2; }
	/// TheSuperHackers @bugfix tedovichka 28/12/2026 Fewer frames than the cushion play too once none came for so long: a
	/// playback that seeks while it is paused, or to its end, sends the one frame it stands at.
	static const uint64_t REST_MS = 250;
	/// With more frames waiting, half a second, two play per call until the queue is short again.
	static constexpr size_t catchUpAbove(uint32_t framesPerSecond) { return framesPerSecond / 2; }
	/// With more frames waiting, three seconds, as after the start of a broadcast, all but the cushion play at once.
	static constexpr size_t skipAbove(uint32_t framesPerSecond) { return 3 * framesPerSecond; }
	uint32_t getFramesPerSecond() const { return m_framesPerSecond; }
	/// The rate of the game until a hello of version 2 says it: that of the engine of the spectator.
	void setFramesPerSecond(uint32_t framesPerSecond);
	/// The checksum of the data of the game of the spectator; a broadcast of other data ends with refused().
	void setDataChecksum(uint32_t checksum) { m_dataChecksum = checksum; }
	/// The checksum of the data of a broadcast that the receiver refused for it, 0 while it plays.
	uint32_t getRefusedDataChecksum() const { return m_refusedDataChecksum; }

	BroadcastReceiver();

	/// Takes the next bytes of the stream. Returns false once the stream is broken: the receiver
	/// ignores everything after it until restart().
	bool receive(const uint8_t* data, size_t size);
	/// Plays what is due: one frame per call, the logic frame of the client, two to catch up, and
	/// everything but the cushion at once when far behind.
	void play();
	/// The same by the clock, in milliseconds of a steady clock, for a client whose frames do not keep the
	/// pace of the game: the frames that are due since the last call instead of one.
	void play(uint64_t nowMs);
	/// A new connection: the relay starts the stream again with a HELLO and a keyframe. The view stays.
	void restart();

	const SnapshotReceiver& getSnapshots() const { return m_snapshots; }
	/// True once after frames played that changed the view.
	bool takeSnapshotApplied();
	/// The events of the frames played since the last call. late marks those of frames that played
	/// at once to catch up, whose sounds and effects are long over.
	EventList takeEvents(std::vector<bool>* late = nullptr);

	bool hasHello() const { return m_hello; }
	uint32_t getDelaySeconds() const { return m_delaySeconds; }
	/// A keyframe played: the view is the game's.
	bool hasStarted() const { return m_started; }
	uint32_t getSecondsUntilStart() const { return m_secondsUntilStart; }
	bool isEnded() const { return m_ended; }
	/// The end came, and plays once the frames before it did.
	bool hasEndArrived() const { return m_endArrived; }
	uint32_t getEndReason() const { return m_endReason; }
	bool isBroken() const { return m_broken; }
	const char* getProblem() const { return m_problem; }

	/// Frames that wait to be played.
	size_t getQueuedFrames() const;
	uint32_t getFramesSkipped() const { return m_framesSkipped; }
	uint32_t getUnderruns() const { return m_underruns; }

private:
	struct Record
	{
		uint8_t kind = 0;
		uint32_t frame = 0;
		uint32_t sequence = 0;           ///< Of the snapshot, 0 without one
		std::vector<uint8_t> snapshot;
		EventList events;
	};

	bool parse(uint8_t kind, const uint8_t* body, size_t size);
	bool isDue(const Record& record) const;
	void apply(Record& record, bool late);
	void breakStream(const char* problem);
	void playFrames(size_t frames);

	std::vector<uint8_t> m_pending;      ///< The start of a record that is not complete yet
	std::deque<Record> m_queue;
	SnapshotReceiver m_snapshots;
	bool m_snapshotApplied;
	EventList m_events;
	std::vector<bool> m_late;
	bool m_hello;
	uint32_t m_delaySeconds;
	bool m_started;
	bool m_buffering;
	size_t m_restFrames;          ///< The frames that waited at the last call of play() by the clock
	uint64_t m_restSinceMs;       ///< Since when that many wait
	uint32_t m_secondsUntilStart;
	bool m_ended;
	bool m_endArrived;
	uint32_t m_endReason;
	bool m_broken;
	const char* m_problem;
	uint32_t m_framesSkipped;
	uint32_t m_underruns;
	uint32_t m_framesPerSecond;   ///< Of the game, from the hello
	PlayClock m_clock;
	uint32_t m_dataChecksum;      ///< Of the spectator, 0 for any
	uint32_t m_refusedDataChecksum;
};

/// Reads an HTTP/1.1 answer: the status line and the headers, then the body, plain or in chunks.
class HttpResponseReader
{
public:
	enum State
	{
		STATE_HEADERS,
		STATE_BODY,
		STATE_DONE,        ///< The last chunk came
		STATE_MALFORMED
	};

	HttpResponseReader();
	void reset();

	/// Takes the next bytes of the connection and appends those of the body.
	void receive(const uint8_t* data, size_t size, std::vector<uint8_t>& body);

	State getState() const { return m_state; }
	int getStatus() const { return m_status; }

private:
	void readHeaders();

	enum ChunkPart
	{
		CHUNK_SIZE,
		CHUNK_DATA,
		CHUNK_DATA_END,
		CHUNK_TRAILER
	};

	State m_state;
	int m_status;
	bool m_chunked;
	std::string m_text;      ///< The headers, or the line of a chunk size or trailer
	ChunkPart m_part;
	uint64_t m_chunkLeft;
};

/// The game server's side of the connection: one HTTP request to the relay whose body is the
/// stream, in chunks. When the connection breaks it connects again a little later, and the stream
/// starts again with a HELLO and a keyframe. It never waits, except in finish().
class BroadcastUplink
{
public:
	/// More bytes than this waiting for the relay mean that it does not keep up.
	static constexpr size_t MAX_QUEUED_BYTES = 16 * 1024 * 1024;
	static constexpr uint32_t RETRY_MS = 2000;

	BroadcastUplink(const NetAddress& relay, const std::string& path, uint64_t token, uint32_t framesPerSecond, uint32_t dataChecksum);

	/// Call once per frame: connects, sends what waits, notices an answer or a broken connection.
	void update(uint64_t nowMs);
	/// Connected, with the request under way: records may go.
	bool isStreaming() const;
	/// The stream of this connection has no keyframe yet. Records before it are dropped.
	bool needsKeyframe() const { return isStreaming() && !m_keyframeSent; }
	/// Queues records for the relay, as one chunk.
	void send(const std::vector<uint8_t>& records, bool keyframe);
	/// TheSuperHackers @feature tedovichka 28/12/2026 The same for records of events alone, which build on no view: they go
	/// before the keyframe of the connection too. A server that seeks says how far it is.
	void sendEvents(const std::vector<uint8_t>& records);
	/// Sends an END record and the end of the request, and waits up to the timeout for them to leave.
	void finish(uint32_t reason, uint32_t timeoutMs);
	/// Lets the connection go without a word, and connects again at the next update. A fork of the game server whose
	/// process goes on with the connection does this: it closes its own handle of the socket only.
	void dropConnection();

	/// What happened to the connection since the last call, for the log.
	std::vector<std::string> takeMessages();
	uint64_t getBytesSent() const { return m_bytesSent; }
	uint32_t getConnections() const { return m_connections; }
	size_t getQueuedBytes() const { return m_out.size() - m_outStart; }

private:
	void queueChunk(const uint8_t* data, size_t size);
	void flush();
	void disconnect(const std::string& why, uint64_t nowMs);

	NetAddress m_relay;
	std::string m_path;
	uint64_t m_token;
	uint32_t m_framesPerSecond;
	uint32_t m_dataChecksum;
	TcpSocket m_socket;
	std::vector<uint8_t> m_out;
	size_t m_outStart;
	bool m_requestSent;
	bool m_keyframeSent;
	bool m_wasConnected;
	uint64_t m_retryAtMs;
	uint64_t m_connectStartedMs;
	uint64_t m_bytesSent;
	uint32_t m_connections;
	std::vector<std::string> m_messages;
	std::string m_lastProblem;
};

/// The spectator's side of the connection: an HTTP request to the relay, whose answer is the
/// broadcast. When the connection breaks before the end it asks again: the relay starts again with
/// its newest keyframe.
class BroadcastDownlink
{
public:
	enum State
	{
		STATE_CONNECTING,
		STATE_WATCHING,
		STATE_REFUSED,     ///< The relay does not know the game or the ticket
		STATE_ENDED
	};
	static constexpr uint32_t RETRY_MS = 2000;

	BroadcastDownlink(const NetAddress& relay, const std::string& path, uint64_t ticket);

	/// Call once per frame: connects, reads what came and hands it to the receiver.
	void update(uint64_t nowMs);
	void close();

	State getState() const { return m_state; }
	const NetAddress& getRelay() const { return m_relay; }
	int getHttpStatus() const { return m_response.getStatus(); }
	BroadcastReceiver& getReceiver() { return m_receiver; }
	const BroadcastReceiver& getReceiver() const { return m_receiver; }
	/// When the relay last sent anything.
	uint64_t getLastDataMs() const { return m_lastDataMs; }
	uint32_t getConnections() const { return m_connections; }
	uint64_t getBytesReceived() const { return m_bytesReceived; }

private:
	void retryLater(uint64_t nowMs);

	NetAddress m_relay;
	std::string m_path;
	uint64_t m_ticket;
	TcpSocket m_socket;
	HttpResponseReader m_response;
	BroadcastReceiver m_receiver;
	State m_state;
	bool m_requestSent;
	bool m_finished;           ///< The relay sent everything: nothing to ask again
	uint64_t m_retryAtMs;
	uint64_t m_connectStartedMs;
	uint64_t m_lastDataMs;
	uint32_t m_connections;
	uint64_t m_bytesReceived;
	std::vector<uint8_t> m_buffer;
	std::vector<uint8_t> m_body;
};

/// TheSuperHackers @feature tedovichka 22/12/2026 The spectator's orders for the playback of a replay (PlaybackControl.h):
/// a short request to the relay beside the broadcast, GET <path of the orders> with the ticket, one at a time.
class BroadcastControl
{
public:
	BroadcastControl(const NetAddress& relay, const std::string& watchPath, uint64_t ticket);

	/// Starts the request of the query; false while one is under way.
	bool send(const std::string& query, uint64_t nowMs);
	/// Call once per frame: connects, sends, and ends the request once the relay answered, closed, or took too long.
	void update(uint64_t nowMs);
	bool isBusy() const { return m_busy; }
	/// The HTTP status of the last answer, 0 for none, -1 for a request that failed.
	int getLastStatus() const { return m_lastStatus; }

private:
	void end(int status);

	NetAddress m_relay;
	std::string m_watchPath;
	uint64_t m_ticket;
	TcpSocket m_socket;
	std::string m_request;
	std::string m_answer;
	bool m_busy;
	bool m_sent;
	uint64_t m_startedMs;
	int m_lastStatus;
};

/// "http://a.b.c.d:port/path" into its address and path.
bool parseHttpAddress(const std::string& url, NetAddress& address, std::string& path);
/// 16 hexadecimal digits, as the lobby writes tokens.
std::string formatToken(uint64_t token);

} // namespace NetAuthority
