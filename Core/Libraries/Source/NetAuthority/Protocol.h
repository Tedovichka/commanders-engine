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

// Datagram protocol between the authoritative server and its clients.
//
// Every datagram starts with:
//   magic 'G' 'S', protocol version, packet type, session token (variable length integer)
// The session token is 0 in CLIENT_HELLO and in SERVER_REJECT. In every other packet it is
// the token the server issued in SERVER_WELCOME, so a third party cannot inject packets
// for a connection without knowing it.
//
// Commands from the client and events from the server are delivered reliably and in order:
// every packet repeats all entries that the other side has not acknowledged yet.
// Snapshots are not repeated: each carries the changes of the view since the one before, and the
// changes a lost one carried go with the next (ViewStream.h).
//
// No datagram is larger than MAX_DATAGRAM_PAYLOAD plus its header, below the smallest MTU on the
// internet: routers never fragment them, and systems with small UDP limits (macOS: 9216 bytes)
// send them. A larger snapshot goes out in SNAPSHOT_PART packets, events in several packets.
// Commands are the exception: a selection of many units is one command of up to 8 KB, and a datagram
// of commands carries what fits into MAX_COMMANDS_DATAGRAM, the first always. Between the internet and
// the game server such datagrams go in the tunnels of the lobby, which carry up to 65507 bytes.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ByteStream.h"

namespace NetAuthority
{

const uint8_t PROTOCOL_MAGIC_0 = 'G';
const uint8_t PROTOCOL_MAGIC_1 = 'S';
const uint8_t PROTOCOL_VERSION = 17; // 8: the game logic steps 60 times a second; 9: the charges placed and the target of a bomb; 10: paused special power timers; 11: events after a hole kept by the client, the server sends only the hole again; 12: snapshots every few frames, the client draws the frames between; 13: tracks of motion, each change of the view sent once; 14: the game logic steps 30 times a second again; 15: the frames of the logic a second are a setting of the server, which the hello and the welcome carry; 16: how the game logic made a drawable look (hidden, shadows, tint, decal), and the masked and unselectable statuses; 17: the tasks of a dozer or a worker in the private state of its owner

/// TheSuperHackers @tweak tedovichka 05/11/2026 A selection or a group of Ctrl and a number of up to 2000 units in one
/// command, about 8 KB: an object id takes 4 bytes at most up to 2^21 objects. It was 32, and a group of more units
/// jammed the orders of its player; a longer command still goes in parts (AuthoritativeClient) and the server refuses
/// one that does not (GameServer::handleCommands).
const size_t MAX_ARGUMENTS_PER_COMMAND = 2000;
const size_t MAX_COMMANDS_PER_PACKET = 64;
/// The bytes of a datagram of commands, which carries the commands that fit, the first always.
const size_t MAX_COMMANDS_DATAGRAM = 9000;
const size_t MAX_EVENTS_PER_PACKET = 256;
/// The events after a missing one that a client keeps until the missing one comes again.
const uint32_t MAX_EVENTS_AHEAD = 8192;
/// The events from the oldest one without an acknowledgement that the server sends again at a time: the
/// client keeps those after it (MAX_EVENTS_AHEAD), so the hole is what goes again, not all after it.
const size_t EVENTS_SENT_AGAIN = 64;
const size_t MAX_EVENT_SIZE = 4096;

/// The bytes after the header of every datagram that the server sends, except a single large event.
const size_t MAX_DATAGRAM_PAYLOAD = 1100;
/// A snapshot of this many parts is 1.1 MB, far more than a whole 32 player game.
const size_t MAX_SNAPSHOT_PARTS = 1024;
/// Events packets per client and frame. Further events wait for the next frame.
const size_t MAX_EVENT_PACKETS_PER_FRAME = 32;

enum PacketType
{
	PACKET_CLIENT_HELLO = 1,
	PACKET_SERVER_WELCOME = 2,
	PACKET_SERVER_REJECT = 3,
	PACKET_CLIENT_COMMANDS = 4,
	PACKET_SERVER_SNAPSHOT = 5,
	PACKET_SERVER_EVENTS = 6,
	PACKET_CLIENT_DISCONNECT = 7,
	PACKET_SERVER_DISCONNECT = 8,
	PACKET_SERVER_SNAPSHOT_PART = 9,
	PACKET_CLIENT_SYNC_REPORT = 10
};

enum RejectReason
{
	REJECT_UNKNOWN_TOKEN = 1,
	REJECT_PROTOCOL_VERSION = 2,
	REJECT_SERVER_FULL = 3,
	REJECT_GAME_DATA = 4,   ///< The data of the game differ from the server's, as without the patch it loads
	REJECT_FRAME_RATE = 5   ///< The engine of the client steps other frames of the logic a second than the server
};

enum DisconnectReason
{
	DISCONNECT_REQUESTED = 1,
	DISCONNECT_TIMEOUT = 2,
	DISCONNECT_GAME_OVER = 3,
	DISCONNECT_REPLACED = 4,
	DISCONNECT_UNKNOWN_SESSION = 5   ///< The server never had the session of the packet, as a server that started again
};

/// Mirrors GameMessageArgumentDataType, so the engine adapter can convert one to one.
enum CommandArgumentType
{
	COMMAND_ARG_INTEGER = 0,
	COMMAND_ARG_REAL,
	COMMAND_ARG_BOOLEAN,
	COMMAND_ARG_OBJECTID,
	COMMAND_ARG_DRAWABLEID,
	COMMAND_ARG_TEAMID,
	COMMAND_ARG_LOCATION,
	COMMAND_ARG_PIXEL,
	COMMAND_ARG_PIXELREGION,
	COMMAND_ARG_TIMESTAMP,
	COMMAND_ARG_WIDECHAR,

	COMMAND_ARG_TYPE_COUNT
};

struct CommandArgument
{
	CommandArgumentType type = COMMAND_ARG_INTEGER;
	int32_t integer[4] = { 0, 0, 0, 0 };  ///< Integer, boolean, ids, timestamp, wide char, pixel (2), pixel region (4)
	float real[3] = { 0.0f, 0.0f, 0.0f };  ///< Real (1) and location (3)

	bool operator==(const CommandArgument& other) const;
	bool operator!=(const CommandArgument& other) const { return !(*this == other); }
};

/// A player command, the network form of a GameMessage. The player is never part of it:
/// the server takes the player from the connection the command arrived on.
struct CommandMessage
{
	uint32_t type = 0;
	std::vector<CommandArgument> arguments;

	bool operator==(const CommandMessage& other) const;
	bool operator!=(const CommandMessage& other) const { return !(*this == other); }
};

void writeCommand(ByteWriter& writer, const CommandMessage& command);
bool readCommand(ByteReader& reader, CommandMessage& out);

enum SyncDifferenceKind
{
	SYNC_MISSING = 0,   ///< In the view, but not in the client's world
	SYNC_EXTRA,         ///< An object of the server in the client's world, but not in the view
	SYNC_TEMPLATE,
	SYNC_OWNER,
	SYNC_POSITION,
	SYNC_HEALTH,

	SYNC_KIND_COUNT
};

/// One object that differs, with what the client's world has.
struct SyncDifference
{
	uint32_t id = 0;
	SyncDifferenceKind kind = SYNC_MISSING;
	uint32_t templateId = 0;
	uint8_t owner = 0;
	int32_t x = 0;            ///< Quantized like EntityState
	int32_t y = 0;
	uint8_t health = 0;
};

const size_t MAX_SYNC_EXAMPLES = 8;

/// What a client found when it compared its world with the newest view of the server.
struct SyncReport
{
	uint32_t snapshotSequence = 0;
	uint64_t viewHash = 0;    ///< hashView() of the view as the client rebuilt it
	uint32_t viewSize = 0;
	bool viewComplete = false;
	uint32_t counts[SYNC_KIND_COUNT] = {};
	std::vector<SyncDifference> examples;

	uint32_t getDifferenceCount() const;
};

void writeSyncReport(ByteWriter& writer, const SyncReport& report);
bool readSyncReport(ByteReader& reader, SyncReport& out);

struct PacketHeader
{
	PacketType type = PACKET_CLIENT_HELLO;
	uint64_t sessionToken = 0;
};

void writePacketHeader(ByteWriter& writer, PacketType type, uint64_t sessionToken);
bool readPacketHeader(ByteReader& reader, PacketHeader& out);
/// The version and the type of a packet of the protocol of any version: the magic, the version and the
/// type have stood at the start of every packet since the first version. False for anything else.
bool peekPacketVersion(const uint8_t* data, size_t size, uint8_t& version, uint8_t& type);
/// A header that a client of another version reads: its version, which its readPacketHeader() wants. The
/// reject of another version is written so: a header, the reason, the version of the server, the same since
/// version 11, so that an old client learns why.
void writePacketHeaderOfVersion(ByteWriter& writer, uint8_t version, PacketType type, uint64_t sessionToken);

} // namespace NetAuthority
