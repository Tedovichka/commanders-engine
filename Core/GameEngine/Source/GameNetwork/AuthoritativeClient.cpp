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

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include "Common/GameUtility.h"
#include "GameNetwork/AuthoritativeClient.h"

#include <climits>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <set>
#include <unordered_map>
#include <string>
#include <vector>

#include "Common/AudioAffect.h"
#include "Common/AudioEventRTS.h"
#include "Common/ClientTrace.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/BuildAssistant.h"
#include "Common/GameAudio.h"
#include "Common/FileSystem.h"
#include "Common/FramePacer.h"
#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/MiscAudio.h"
#include "Common/Radar.h"
#include "Common/RandomValue.h"
#include "Common/SpecialPower.h"
#include "Common/Team.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "GameClient/Display.h"
#include "GameClient/View.h"
#include "GameNetwork/LobbyFrontend.h"
#include "gitinfo.h"
#include "GameClient/CommandersText.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Eva.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/GameText.h"
#include "GameClient/InGameUI.h"
#include "GameClient/MapUtil.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/RadiusDecal.h"
#include "GameClient/Shadow.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/ExperienceTracker.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/ScriptActions.h"
#include "GameLogic/Scripts.h"
#include "GameLogic/Squad.h"
#include "GameLogic/Object.h"
#include "GameLogic/Module/ProductionUpdate.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/BoneFXUpdate.h"
#include "GameLogic/Module/TransitionDamageFX.h"
#include "GameLogic/Module/FirestormDynamicGeometryInfoUpdate.h"
#include "GameLogic/Module/ProjectileStreamUpdate.h"
#include "GameLogic/Module/StructureCollapseUpdate.h"
#include "GameLogic/Module/JetAIUpdate.h"
#include "GameLogic/Module/FloatUpdate.h"
#include "GameLogic/Module/ChinookAIUpdate.h"
#include "GameLogic/Module/EMPUpdate.h"
#include "GameLogic/Module/NeutronMissileUpdate.h"
#include "GameLogic/Module/ParachuteContain.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameLogic/Module/SpecialPowerModule.h"
#include "GameLogic/Module/LaserUpdate.h"
#if RTS_ZEROHOUR
#include "GameLogic/Module/SpawnBehavior.h"
#include "GameLogic/Module/RiderChangeContain.h"
#endif
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/NetAuthorityEngine.h"
#include "GameNetwork/NetworkDefs.h"

#include "Broadcast.h"
#include "PlaybackControl.h"
#include "ClientConnection.h"
#include "ContainerSync.h"
#include "LatencySimulator.h"
#include "ProgressSmoother.h"
#include "SnapshotPlayout.h"
#include "UdpSocket.h"
#if RTS_WEB
// TheSuperHackers @feature tedovichka 03/11/2026 A browser has no UDP: the datagrams go over the WebSocket
// of the lobby (web/device/WebTunnel.h of the browser port), and a spectator reads the broadcast of the relay with
// a fetch (web/device/WebWatch.h).
#include "WebTunnel.h"
#include "WebWatch.h"
#endif

using namespace NetAuthority;

namespace
{
// The checksum of the data of the server that rejected ours in the last match, for the lobby.
UnsignedInt s_dataRejectedBy = 0;
UnsignedInt s_frameRateRejectedBy = 0;   ///< The rate of the logic of a server that rejected ours
UnsignedInt s_protocolRejectedBy = 0;    ///< The version of the protocol of a server that rejected ours
Bool s_connectionLost = FALSE;           ///< The match ended because the server went silent or dropped the client, before the game was over
Int s_ownLeave = 0;                      ///< The player ended the match: 1 left, 2 surrendered
AuthoritativeClient::BenchmarkHook s_benchmarkHook = nullptr;
}

namespace
{

/// Objects that the client creates on its own, for example through creation modules, get ids
/// far above the ids of the server, so the two never meet.
const UnsignedInt LOCAL_OBJECT_ID_BASE = 0x40000000u;

/// Faster than any unit moves in one frame: a larger step is a teleport.
const Real MAX_REPLICATED_SPEED = 60.0f;
/// Slower than this, in world units per frame, a unit does not drive itself, it drifts.
const Real MOTIVE_SPEED = 0.05f;
/// A unit that turns faster than this, in radians per frame, turns as its locomotor does.
const Real TURN_ANGLE_PER_FRAME = 0.02f;

/// Every human slot gets a made up address, so that GameInfo can find the local slot by address.
const UnsignedInt FAKE_SLOT_IP_BASE = 0x0A0A0A00u;

struct ClientSettings
{
	NetAddress server;
	uint64_t joinToken = 0;
	Int slot = -1;
	std::string gameOptions;
	Int maxFps = 0;               ///< Render frame limit, 0 for none. The logic always runs at the server's rate.
	Int cameraHeight = 100;       ///< How high the camera may go, in percent of the game's own limit; a benchmark's stays there
	bool smoothMotion = true;     ///< Snapshots play evenly and units move between the frames of the logic, a frame or two later
	bool spectator = false;       ///< Watches the game as an observer, the slot holds the observer in gameOptions
	NetAddress watchRelay;        ///< A spectator of the lobby watches through its relay, with the token as the ticket
	std::string watchPath;        ///< In the browser, the whole URL of the relay on the site
	std::string tunnelUrl;        ///< The browser port: the ws:// or wss:// address of the tunnel of the lobby, which carries the datagrams
	// TheSuperHackers @feature tedovichka 03/11/2026 A benchmark: a recorded broadcast after the config, which
	// the client plays as a spectator with the camera of the script, and measures how it draws.
	std::string recordingPath;    ///< The file of the config, when a recording follows it
	long recordingOffset = -1;    ///< Where the recording starts in it, after the line "#broadcast"
	std::string benchmark;        ///< The name of the benchmark, for its result
	uint32_t recordedSeconds = 0; ///< How long the recording plays
	uint32_t benchmarkSeconds = 0; ///< A benchmark's result after so many seconds of its recording, 0 at its end (shorter runs of tests)
	std::string benchmarkResult;  ///< A file for the result, beside the log and the hook of the page
	std::string testReconnect;    ///< Tests: once a config appears at this path, the client connects again with it, as the page does
	Int detail = -1;              ///< The detail level of a benchmark's run (0 low to 3 very high), -1 the player's: the shell's (the browser's --detail)
	struct CameraKey
	{
		Real seconds;             ///< Since the start of the recording
		Real x, y;                ///< What the camera looks at
		Real zoom;                ///< 1 at the camera height of the recording, less closer
		Real yaw, pitch;          ///< Degrees; a negative pitch keeps the one of the game
	};
	std::vector<CameraKey> camera;
	// TheSuperHackers @feature tedovichka 05/11/2026 A benchmark of the lobby in a match that a game server plays: no
	// script, the camera turns this many degrees around the middle of the starts of the players over the run, at the
	// default zoom; -1 for none.
	Real cameraOrbit = -1.0f;
};

std::string trim(const std::string& text)
{
	size_t begin = 0;
	size_t end = text.size();
	while (begin < end && (text[begin] == ' ' || text[begin] == '\t'))
		++begin;
	while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n'))
		--end;
	return text.substr(begin, end - begin);
}

bool parseHex64(const std::string& text, uint64_t& out)
{
	if (text.empty() || text.size() > 16)
		return false;
	uint64_t value = 0;
	for (size_t i = 0; i < text.size(); ++i)
	{
		const char c = text[i];
		uint64_t digit;
		if (c >= '0' && c <= '9')
			digit = static_cast<uint64_t>(c - '0');
		else if (c >= 'a' && c <= 'f')
			digit = static_cast<uint64_t>(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			digit = static_cast<uint64_t>(c - 'A' + 10);
		else
			return false;
		value = (value << 4) | digit;
	}
	out = value;
	return true;
}

bool parseServerAddress(const std::string& text, NetAddress& out)
{
	const size_t colon = text.rfind(':');
	if (colon == std::string::npos)
		return false;
	uint32_t ip;
	if (!UdpSocket::parseIPv4(text.substr(0, colon).c_str(), ip))
		return false;
	const long port = std::strtol(text.c_str() + colon + 1, nullptr, 10);
	if (port <= 0 || port > 65535)
		return false;
	out = NetAddress(ip, static_cast<uint16_t>(port));
	return true;
}

bool loadSettings(const std::string& path, ClientSettings& out)
{
	// Binary: a recording may follow the lines, and its place must be exact.
	FILE* file = std::fopen(path.c_str(), "rb");
	if (file == nullptr)
	{
		AuthorityLog("cannot open the config file \"%s\"", path.c_str());
		return false;
	}

	bool ok = true;
	char line[8192];
	while (std::fgets(line, sizeof(line), file) != nullptr)
	{
		const std::string text = trim(line);
		// A recorded broadcast follows: the config ends here.
		if (text == "#broadcast")
		{
			out.recordingPath = path;
			out.recordingOffset = std::ftell(file);
			break;
		}
		if (text.empty() || text[0] == '#')
			continue;
		const size_t equals = text.find('=');
		if (equals == std::string::npos)
		{
			ok = false;
			continue;
		}
		const std::string key = trim(text.substr(0, equals));
		const std::string value = trim(text.substr(equals + 1));
		if (key == "server")
			ok = parseServerAddress(value, out.server) && ok;
		else if (key == "token")
			ok = parseHex64(value, out.joinToken) && out.joinToken != 0 && ok;
		else if (key == "slot")
			out.slot = static_cast<Int>(std::strtol(value.c_str(), nullptr, 10));
		else if (key == "gameOptions")
			out.gameOptions = value;
		else if (key == "spectator")
			out.spectator = value == "1" || value == "true";
		else if (key == "watch")
		{
#if RTS_WEB
			// The browser asks the relay at its URL on the site, as the page wrote it: https, a name, any port.
			out.watchPath = value;
			ok = !value.empty() && ok;
#else
			ok = parseHttpAddress(value, out.watchRelay, out.watchPath) && ok;
#endif
		}
		else if (key == "maxFps")
			out.maxFps = static_cast<Int>(std::strtol(value.c_str(), nullptr, 10));
		else if (key == "cameraHeight")
			out.cameraHeight = static_cast<Int>(std::strtol(value.c_str(), nullptr, 10));
		else if (key == "smoothMotion")
			out.smoothMotion = value != "0" && value != "false";
		else if (key == "tunnel")
			out.tunnelUrl = value;
		else if (key == "benchmark")
			out.benchmark = value;
		else if (key == "testReconnect")
			out.testReconnect = value;
		else if (key == "benchmarkResult")
			out.benchmarkResult = value;
		else if (key == "detail")
			out.detail = static_cast<Int>(std::strtol(value.c_str(), nullptr, 10));
		else if (key == "recordedSeconds")
			out.recordedSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		else if (key == "benchmarkSeconds")
			out.benchmarkSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		else if (key == "camera")
		{
			ClientSettings::CameraKey camera;
			if (std::sscanf(value.c_str(), "%f %f %f %f %f %f", &camera.seconds, &camera.x, &camera.y, &camera.zoom, &camera.yaw, &camera.pitch) == 6)
				out.camera.push_back(camera);
			else
				ok = false;
		}
		else if (key == "cameraOrbit")
			out.cameraOrbit = static_cast<Real>(std::strtod(value.c_str(), nullptr));
		else if (key == "dataChecksum")
		{
			// A recording of other data of the game, as without the patch the server had, makes another world.
			const unsigned long checksum = std::strtoul(value.c_str(), nullptr, 16);
			if (TheGlobalData != nullptr && checksum != TheGlobalData->m_iniCRC)
			{
				AuthorityLog("the recording was made with the data of the game %08lX, these are %08X: it needs the same patch",
					checksum, static_cast<unsigned>(TheGlobalData->m_iniCRC));
				ok = false;
			}
		}
		else if (key == "protocol")
		{
			// A recording of another version of the protocol reads wrong.
			if (std::strtoul(value.c_str(), nullptr, 10) != PROTOCOL_VERSION)
			{
				AuthorityLog("the recording is of protocol %s, this engine speaks %u", value.c_str(), static_cast<unsigned>(PROTOCOL_VERSION));
				ok = false;
			}
		}
		else if (key == "logicFramesPerSecond")
		{
			// Set before the engine loaded (CommandLine.cpp); a rate that did not come is an error.
			if (std::strtol(value.c_str(), nullptr, 10) != LOGICFRAMES_PER_SECOND)
			{
				AuthorityLog("the config wants %s frames of the logic a second, this engine steps %d", value.c_str(), LOGICFRAMES_PER_SECOND);
				ok = false;
			}
		}
		else
			ok = false;
	}
	std::fclose(file);

	// Through the tunnel the client reaches its server at no address of its own: the datagrams come as
	// from this one.
	if (!out.tunnelUrl.empty() && out.server.port == 0)
		out.server = makeAddress(127, 0, 0, 1, 1);

	// A recording plays without a server and without a ticket, as a spectator.
	if (out.recordingOffset >= 0)
	{
		out.spectator = true;
		if (out.joinToken == 0)
			out.joinToken = 1;
	}
	if ((out.server.port == 0 && out.watchPath.empty() && out.recordingOffset < 0) || out.joinToken == 0 || out.slot < 0 || out.slot >= MAX_SLOTS || out.gameOptions.empty())
		ok = false;
	// The broadcast is for spectators only.
	if (!out.watchPath.empty())
		out.spectator = true;
	if (!ok)
		AuthorityLog("the config file \"%s\" is not valid", path.c_str());
	return ok;
}

Bool isCommandForServer(GameMessage::Type type)
{
	return type > GameMessage::MSG_BEGIN_NETWORK_MESSAGES && type < GameMessage::MSG_BEGIN_DEBUG_NETWORK_MESSAGES
		&& type != GameMessage::MSG_LOGIC_CRC && type != GameMessage::MSG_SET_REPLAY_CAMERA;
}

/// The server sends every frame. Without a packet for this long the client tells the player.
const uint64_t SERVER_SILENCE_WARNING_MS = 5000;
/// A server this long silent crashed or hangs, and the client leaves the game.
const uint64_t SERVER_SILENCE_GIVE_UP_MS = 20000;
/// How often the client compares its world with the view of the server.
#define SYNC_CHECK_INTERVAL (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND * 5))
/// A position this far from the server's, in world units, counts as a difference.
const Real SYNC_POSITION_TOLERANCE = 2.0f;
/// A step of an object between two frames longer than this, in world units, is a jump, like out of a
/// tunnel, that the drawable does not slide along. Two frames of the fastest units, for a lost snapshot.
const Real MAX_SMOOTHED_STEP = 2.0f * 60.0f;
/// The change of the stealth pulse per frame, m_pulsePhaseRate of StealthUpdate.
const Real STEALTH_PULSE_PHASE_RATE = 0.2f;
/// How often detected units light up, the DetectionRate of most detectors: half a second.
#define STEALTH_DETECTION_SCAN_FRAMES (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND / 2))
/// Health is set through a percentage of the initial health, which rounds a little.
const Int SYNC_HEALTH_TOLERANCE = 6;


// ------------------------------------------------------------------------------------------------
// Where the client gets the game from: the UDP connection of a player or a spectator to the game
// server, or the broadcast that a spectator of the lobby watches through the relay of the lobby.
class ServerLink
{
public:
	enum State
	{
		LINK_CONNECTING,
		LINK_CONNECTED,
		LINK_REJECTED,
		LINK_DISCONNECTED
	};

	virtual ~ServerLink() {}
	virtual bool open() = 0;
	/// Sends what waits and takes what came. Call once per frame.
	virtual void update() = 0;
	virtual State getState() const = 0;
	/// The checksum of the data of the server when it rejected ours, 0 for any other end.
	virtual uint32_t getDataRejection() const { return 0; }
	/// The frames of the logic a second of a server that rejected the rate of this engine, or 0.
	virtual uint32_t getFrameRateRejection() const { return 0; }
	/// The version of the protocol of a server that rejected ours, or 0.
	virtual uint32_t getProtocolRejection() const { return 0; }
	/// TheSuperHackers @feature tedovichka 21/12/2026 Whether the server ended the connection as one that never had its session:
	/// a game server that crashed and started again from its autosave, on the same port.
	virtual bool isUnknownSession() const { return false; }
	/// Whether the server ended the connection because it ended the game, as when every player agreed to save and exit.
	virtual bool isGameEndedByServer() const { return false; }
	/// The ids whose state in getView() changed or came, and those that went, since the last call, sorted: false
	/// when the link does not know them, and the client compares all it shows (SnapshotPlayout::takeShownChanges).
	virtual bool takeShownChanges(std::vector<EntityId>& changed, std::vector<EntityId>& removed)
	{
		changed.clear();
		removed.clear();
		return false;
	}
	/// The state for the log: the slot, or why the server ended the connection.
	virtual std::string describe() const = 0;
	/// More for the log every few seconds, or nothing.
	virtual std::string getStatistics() const = 0;
	/// The view that the client shows now, every object where its track has it, and the snapshot it came with.
	virtual const EntityMap& getView() const = 0;
	/// The states of that snapshot with their tracks, which the server hashes for the sync check.
	virtual const EntityMap& getSnapshotView() const { return getView(); }
	virtual uint32_t getViewSequence() const = 0;
	virtual uint32_t getViewFrame() const = 0;
	virtual bool isViewComplete() const = 0;
	/// Whether the view was drawn between two snapshots: the server knows no such view.
	virtual bool isViewBetweenSnapshots() const { return false; }
	/// True once after the view changed.
	virtual bool takeSnapshotApplied() = 0;
	virtual EventList takeEvents() = 0;
	/// Whether the snapshots play evenly, a little after they came, or each at once.
	virtual void setSmoothMotion(bool smooth) { (void)smooth; }
	virtual void queueCommand(const CommandMessage& command) = 0;
	virtual size_t getPendingCommandCount() const = 0;
	virtual uint32_t getLastQueuedCommand() const { return 0; }
	virtual uint32_t getAcknowledgedCommand() const { return 0; }
	virtual void sendSyncReport(const SyncReport& report) = 0;
	virtual void disconnect() = 0;
	/// When the server last sent anything, to notice a server that crashed or hangs.
	virtual uint64_t getLastHeardMs() const = 0;
	/// TheSuperHackers @feature tedovichka 22/12/2026 An order of the spectator of the playback of a replay, a seek to that
	/// logic frame or none (-1): only the link of a broadcast sends it, to the relay.
	virtual void orderPlayback(bool paused, uint32_t speed, int64_t seekFrame) { (void)paused; (void)speed; (void)seekFrame; }
};

class UdpLink : public ServerLink
{
public:
	explicit UdpLink(const ClientSettings& settings)
		: m_server(settings.server)
		, m_tunnelUrl(settings.tunnelUrl)
		, m_joinToken(settings.joinToken)
		, m_connection(nullptr)
		, m_buffer(UdpSocket::MAX_DATAGRAM_SIZE)
		, m_lastHeardMs(0)
	{
	}

	virtual ~UdpLink() override
	{
		delete m_connection;
	}

	virtual bool open() override
	{
#if RTS_WEB
		if (m_tunnelUrl.empty() || !m_socket.open(m_tunnelUrl, m_server))
		{
			AuthorityLog("the browser reaches a game server only through the tunnel of the lobby, and there is none");
			return false;
		}
#else
		if (!m_socket.open(0))
		{
			AuthorityLog("cannot open a UDP socket");
			return false;
		}
#endif
		m_connection = new ClientConnection(m_server, m_joinToken, m_socket);
		m_connection->setDataChecksum(TheGlobalData->m_iniCRC);
		m_connection->setFramesPerSecond(static_cast<uint32_t>(LOGICFRAMES_PER_SECOND));
		m_lastHeardMs = steadyMilliseconds();
		AuthorityLog("connecting to the server from UDP port %u, the data of the game have the checksum %08X",
			static_cast<unsigned>(m_socket.getLocalPort()), static_cast<unsigned>(TheGlobalData->m_iniCRC));
		return true;
	}

	virtual void update() override
	{
		m_connection->update();
		NetAddress from;
		int size;
		while ((size = m_socket.receiveFrom(from, m_buffer.data(), m_buffer.size())) > 0)
		{
			if (from == m_server)
				m_lastHeardMs = steadyMilliseconds();
			m_connection->onDatagram(from, m_buffer.data(), static_cast<size_t>(size));
			// Each snapshot as it came: two can come in one frame, and the playout plays both.
			if (m_connection->takeSnapshotApplied())
			{
				const ViewReceiver& snapshots = m_connection->getSnapshots();
				m_playout.pushSnapshot(snapshots.getLatestSequence(), snapshots.getLatestFrame(), snapshots.isLatestComplete(), snapshots.getView());
			}
			EventList events = m_connection->takeEvents();
			m_playout.pushEvents(events);
		}
		// The frames of the server go by its rate, which its welcome says.
		if (m_connection->getState() == ClientConnection::STATE_CONNECTED)
			m_playout.setFramesPerSecond(m_connection->getServerFramesPerSecond());
		// What came before the end plays at once, like the result of the game.
		if (getState() == LINK_REJECTED || getState() == LINK_DISCONNECTED)
			m_playout.flush();
		else
			m_playout.play(steadyMilliseconds());
	}

	virtual State getState() const override
	{
		switch (m_connection->getState())
		{
			case ClientConnection::STATE_CONNECTED: return LINK_CONNECTED;
			case ClientConnection::STATE_REJECTED: return LINK_REJECTED;
			case ClientConnection::STATE_DISCONNECTED: return LINK_DISCONNECTED;
			default: return LINK_CONNECTING;
		}
	}

	virtual bool isUnknownSession() const override
	{
		return m_connection != nullptr && m_connection->getState() == ClientConnection::STATE_DISCONNECTED
			&& m_connection->getCloseReason() == DISCONNECT_UNKNOWN_SESSION;
	}

	virtual bool isGameEndedByServer() const override
	{
		return m_connection != nullptr && m_connection->getState() == ClientConnection::STATE_DISCONNECTED
			&& m_connection->getCloseReason() == DISCONNECT_GAME_OVER;
	}

	virtual uint32_t getProtocolRejection() const override
	{
		if (m_connection == nullptr || m_connection->getState() != ClientConnection::STATE_REJECTED
			|| m_connection->getCloseReason() != REJECT_PROTOCOL_VERSION)
			return 0;
		// A server of before the version of the protocol in the reject still says why, without its own.
		return m_connection->getServerProtocolVersion() != 0 ? m_connection->getServerProtocolVersion() : 0xFFFFFFFFu;
	}

	virtual uint32_t getFrameRateRejection() const override
	{
		if (m_connection == nullptr || m_connection->getState() != ClientConnection::STATE_REJECTED
			|| m_connection->getCloseReason() != REJECT_FRAME_RATE)
			return 0;
		return m_connection->getServerFramesPerSecond();
	}

	virtual uint32_t getDataRejection() const override
	{
		if (m_connection == nullptr || m_connection->getState() != ClientConnection::STATE_REJECTED
			|| m_connection->getCloseReason() != REJECT_GAME_DATA)
			return 0;
		// A server that did not tell its checksum still rejected the data.
		return m_connection->getServerDataChecksum() != 0 ? m_connection->getServerDataChecksum() : 0xFFFFFFFFu;
	}

	virtual std::string describe() const override
	{
		char text[96];
		switch (getState())
		{
			case LINK_CONNECTED:
				std::snprintf(text, sizeof(text), "connected to the server as slot %d", m_connection->getSlot());
				break;
			case LINK_REJECTED:
				if (m_connection->getCloseReason() == REJECT_GAME_DATA)
					std::snprintf(text, sizeof(text), "the server rejected the connection: its data of the game, %08X, differ from ours, %08X",
						static_cast<unsigned>(m_connection->getServerDataChecksum()), static_cast<unsigned>(TheGlobalData->m_iniCRC));
				else if (m_connection->getCloseReason() == REJECT_PROTOCOL_VERSION)
					std::snprintf(text, sizeof(text), "the server rejected the connection: it speaks protocol %u, this engine %u",
						static_cast<unsigned>(m_connection->getServerProtocolVersion()), static_cast<unsigned>(PROTOCOL_VERSION));
				else if (m_connection->getCloseReason() == REJECT_FRAME_RATE)
					std::snprintf(text, sizeof(text), "the server rejected the connection: it steps %u frames of the logic a second, this engine %d",
						static_cast<unsigned>(m_connection->getServerFramesPerSecond()), LOGICFRAMES_PER_SECOND);
				else
					std::snprintf(text, sizeof(text), "the server rejected the connection, reason %u", static_cast<unsigned>(m_connection->getCloseReason()));
				break;
			case LINK_DISCONNECTED:
				if (m_connection->getCloseReason() == DISCONNECT_TIMEOUT)
					std::snprintf(text, sizeof(text), "disconnected from the server: it heard nothing of this client for too long");
				else if (m_connection->getCloseReason() == DISCONNECT_UNKNOWN_SESSION)
					std::snprintf(text, sizeof(text), "disconnected from the server: it never had the session of this client");
				else
					std::snprintf(text, sizeof(text), "disconnected from the server, reason %u", static_cast<unsigned>(m_connection->getCloseReason()));
				break;
			default:
				std::snprintf(text, sizeof(text), "connecting to the server");
				break;
		}
		return text;
	}

	virtual std::string getStatistics() const override
	{
		if (!m_playout.isEnabled())
			return "snapshots play as they come";
		char text[224];
		std::snprintf(text, sizeof(text), "snapshots play %u frames after the newest: %u times one came late, %u spare frames given back, %u played at once to catch up, a spare frame goes back after %u frames",
			m_playout.getWaitingFrames(), m_playout.getStalls(), m_playout.getFramesGivenBack(), m_playout.getFramesSkipped(), m_playout.getSpareCalls());
		return text;
	}
	virtual const EntityMap& getView() const override { return m_playout.getView(); }
	virtual const EntityMap& getSnapshotView() const override { return m_playout.getSnapshotView(); }
	virtual bool isViewBetweenSnapshots() const override { return m_playout.isBetweenSnapshots(); }
	virtual uint32_t getViewSequence() const override { return m_playout.getSequence(); }
	virtual uint32_t getViewFrame() const override { return m_playout.getFrame(); }
	virtual bool isViewComplete() const override { return m_playout.isComplete(); }
	virtual bool takeSnapshotApplied() override { return m_playout.takeViewChanged(); }
	virtual bool takeShownChanges(std::vector<EntityId>& changed, std::vector<EntityId>& removed) override
	{
		return m_playout.takeShownChanges(changed, removed);
	}
	virtual EventList takeEvents() override { return m_playout.takeEvents(); }
	virtual void setSmoothMotion(bool smooth) override { m_playout.setEnabled(smooth); }
	virtual void queueCommand(const CommandMessage& command) override { m_connection->queueCommand(command); }
	virtual size_t getPendingCommandCount() const override { return m_connection->getPendingCommandCount(); }
	virtual uint32_t getLastQueuedCommand() const override { return m_connection->getLastQueuedCommand(); }
	virtual uint32_t getAcknowledgedCommand() const override { return m_connection->getAcknowledgedCommand(); }
	virtual void sendSyncReport(const SyncReport& report) override { m_connection->sendSyncReport(report); }
	virtual void disconnect() override { m_connection->disconnect(); }
	virtual uint64_t getLastHeardMs() const override { return m_lastHeardMs; }

private:
	NetAddress m_server;
	std::string m_tunnelUrl;
	uint64_t m_joinToken;
#if RTS_WEB
	WebTunnelSocket m_socket;
#else
	UdpSocket m_socket;
#endif
	ClientConnection* m_connection;
	std::vector<uint8_t> m_buffer;
	uint64_t m_lastHeardMs;
	SnapshotPlayout m_playout;
};

/// Events that make up the state of the game. Those of frames that played at once to catch up
/// still count; their sounds and effects are long over.
Bool isStateEvent(const std::vector<uint8_t>& event)
{
	return IsStateEvent(event);
}

// A spectator of the lobby watches the broadcast of the game, which the relay of the lobby holds
// back by the delay of the spectators. Nothing goes from here to the game.
// A link that plays a broadcast through a BroadcastReceiver: from the relay of the lobby, or from a recording.
class ReceiverLink : public ServerLink
{
public:
	// The receiver plays the broadcast at the pace of the client itself. The view shows its tracks in its frame.
	virtual const EntityMap& getView() const override { return m_shown; }
	virtual const EntityMap& getSnapshotView() const override { return receiver().getSnapshots().getView(); }
	virtual uint32_t getViewSequence() const override { return receiver().getSnapshots().getLatestSequence(); }
	virtual uint32_t getViewFrame() const override { return receiver().getSnapshots().getLatestFrame(); }
	virtual bool isViewComplete() const override { return receiver().getSnapshots().isLatestComplete(); }
	virtual bool takeSnapshotApplied() override
	{
		if (!receiver().takeSnapshotApplied())
			return false;
		const SnapshotReceiver& snapshots = receiver().getSnapshots();
		m_shown.clear();
		m_shown.reserve(snapshots.getView().size());
		for (EntityMap::const_iterator it = snapshots.getView().begin(); it != snapshots.getView().end(); ++it)
			m_shown.pushBack(it->first, stateAt(it->second, snapshots.getLatestFrame()));
		return true;
	}

	virtual EventList takeEvents() override
	{
		std::vector<bool> late;
		EventList events = receiver().takeEvents(&late);
		EventList kept;
		kept.reserve(events.size());
		for (size_t i = 0; i < events.size(); ++i)
		{
			if (!late[i] || isStateEvent(events[i]))
			{
				kept.push_back(std::vector<uint8_t>());
				kept.back().swap(events[i]);
			}
		}
		return kept;
	}

	virtual void queueCommand(const CommandMessage&) override {}
	virtual size_t getPendingCommandCount() const override { return 0; }
	virtual void sendSyncReport(const SyncReport&) override {}

protected:
	virtual BroadcastReceiver& receiver() = 0;
	virtual const BroadcastReceiver& receiver() const = 0;

	EntityMap m_shown;           ///< The view of the newest frame, every object where its track has it
};

class BroadcastLink : public ReceiverLink
{
public:
	explicit BroadcastLink(const ClientSettings& settings)
#if RTS_WEB
		: m_downlink(settings.watchPath, settings.joinToken)
		, m_control(settings.watchPath, settings.joinToken)
#else
		: m_downlink(settings.watchRelay, settings.watchPath, settings.joinToken)
		, m_control(settings.watchRelay, settings.watchPath, settings.joinToken)
#endif
		, m_openedMs(0)
		, m_shownWait(0)
		, m_disconnected(false)
		, m_refusedData(false)
		, m_brokenLogged(false)
		, m_lastConnections(0)
		, m_lastDownlinkState(BroadcastDownlink::STATE_CONNECTING)
	{
	}

	virtual bool open() override
	{
		m_openedMs = steadyMilliseconds();
		// The receiver refuses a broadcast of other data, and takes the rate of the game from a hello of version 2:
		// until then, and from a relay of before, the rate of this engine, which the page started at the game's.
		m_downlink.getReceiver().setDataChecksum(TheGlobalData->m_iniCRC);
		m_downlink.getReceiver().setFramesPerSecond(static_cast<uint32_t>(LOGICFRAMES_PER_SECOND));
#if RTS_WEB
		AuthorityLog("watching the broadcast of the relay at %s", m_downlink.getUrl().c_str());
#else
		AuthorityLog("watching the broadcast of the relay at %u.%u.%u.%u:%u", static_cast<unsigned>(m_downlink.getRelay().ip >> 24),
			static_cast<unsigned>((m_downlink.getRelay().ip >> 16) & 0xFF), static_cast<unsigned>((m_downlink.getRelay().ip >> 8) & 0xFF),
			static_cast<unsigned>(m_downlink.getRelay().ip & 0xFF), static_cast<unsigned>(m_downlink.getRelay().port));
#endif
		return true;
	}

	virtual void update() override
	{
		m_downlink.update(steadyMilliseconds());
		BroadcastReceiver& receiver = m_downlink.getReceiver();
		receiver.play(steadyMilliseconds());
		// The orders of the spectator of a playback, one request at a time.
		m_control.update(steadyMilliseconds());
		if (!m_control.isBusy() && m_orders.isWaiting())
		{
			m_control.send(m_orders.take(), steadyMilliseconds());
			m_control.update(steadyMilliseconds());
		}
		if (m_control.getLastStatus() != m_lastControlStatus)
		{
			m_lastControlStatus = m_control.getLastStatus();
			if (m_lastControlStatus != 0 && m_lastControlStatus != 200 && m_lastControlStatus != 204)
				AuthorityLog("the relay did not take the order for the playback: %d", m_lastControlStatus);
		}

		if (m_downlink.getConnections() != m_lastConnections)
		{
			if (m_lastConnections > 0)
				AuthorityLog("the connection to the relay broke, connected again");
			m_lastConnections = m_downlink.getConnections();
		}
		// A broadcast of other data of the game would show another world: the spectator stops and hears why.
		if (receiver.getRefusedDataChecksum() != 0 && !m_disconnected)
		{
			AuthorityLog("the broadcast has the data of the game %08X, ours are %08X: refused", static_cast<unsigned>(receiver.getRefusedDataChecksum()),
				static_cast<unsigned>(TheGlobalData->m_iniCRC));
			m_downlink.close();
			m_disconnected = true;
			m_refusedData = true;
		}
		if (receiver.isBroken() != m_brokenLogged)
		{
			if (receiver.isBroken() && !m_refusedData)
				AuthorityLog("the broadcast is broken: %s, asking the relay again", receiver.getProblem());
			m_brokenLogged = receiver.isBroken();
		}
		if (m_downlink.getState() != m_lastDownlinkState)
		{
			m_lastDownlinkState = m_downlink.getState();
			if (m_lastDownlinkState == BroadcastDownlink::STATE_REFUSED)
			{
				AuthorityLog("the relay refused to show the game, HTTP status %d", m_downlink.getHttpStatus());
				TheInGameUI->message(UnicodeString(commandersText(CT_WATCH_REFUSED)));
			}
		}
		// Until the delay of the spectators passed, the relay counts down. Every ten seconds is enough.
		const uint32_t seconds = receiver.getSecondsUntilStart();
		if (!receiver.hasStarted() && seconds > 0 && (m_shownWait == 0 || seconds / 10 < m_shownWait / 10))
		{
			UnicodeString text;
			text.format(commandersText(CT_BROADCAST_STARTS), static_cast<unsigned>(seconds));
			TheInGameUI->message(text);
			m_shownWait = seconds;
		}
	}

	virtual State getState() const override
	{
		if (m_refusedData)
			return LINK_REJECTED;
		if (m_disconnected)
			return LINK_DISCONNECTED;
		switch (m_downlink.getState())
		{
			case BroadcastDownlink::STATE_REFUSED: return LINK_REJECTED;
			case BroadcastDownlink::STATE_ENDED: return LINK_DISCONNECTED;
			default: return m_downlink.getReceiver().hasStarted() ? LINK_CONNECTED : LINK_CONNECTING;
		}
	}

	virtual std::string describe() const override
	{
		char text[96];
		switch (getState())
		{
			case LINK_CONNECTED:
				std::snprintf(text, sizeof(text), "watching the broadcast, %u seconds behind the game", static_cast<unsigned>(m_downlink.getReceiver().getDelaySeconds()));
				break;
			case LINK_REJECTED:
				if (m_refusedData)
					std::snprintf(text, sizeof(text), "the broadcast has other data of the game, %08X, ours %08X",
						static_cast<unsigned>(m_downlink.getReceiver().getRefusedDataChecksum()), static_cast<unsigned>(TheGlobalData->m_iniCRC));
				else
					std::snprintf(text, sizeof(text), "the relay refused to show the game");
				break;
			case LINK_DISCONNECTED:
				std::snprintf(text, sizeof(text), "the broadcast ended, reason %u", static_cast<unsigned>(m_downlink.getReceiver().getEndReason()));
				break;
			default:
				std::snprintf(text, sizeof(text), "waiting for the broadcast");
				break;
		}
		return text;
	}

	virtual std::string getStatistics() const override
	{
		const BroadcastReceiver& receiver = m_downlink.getReceiver();
		char text[192];
		std::snprintf(text, sizeof(text), "broadcast: %u frames waiting, %u played at once to catch up, %u times the queue ran dry, %llu bytes in %u connections",
			static_cast<unsigned>(receiver.getQueuedFrames()), receiver.getFramesSkipped(), receiver.getUnderruns(),
			static_cast<unsigned long long>(m_downlink.getBytesReceived()), m_downlink.getConnections());
		return text;
	}

	virtual void disconnect() override
	{
		m_downlink.close();
		m_disconnected = true;
	}

	virtual void orderPlayback(bool paused, uint32_t speed, int64_t seekFrame) override
	{
		if (seekFrame >= 0)
			m_orders.seek(static_cast<uint32_t>(seekFrame), paused, speed);
		else
			m_orders.play(paused, speed);
	}

	/// The checksum of the data of a broadcast refused for them, as the server's of a player who has other data.
	virtual uint32_t getDataRejection() const override
	{
		return m_refusedData ? m_downlink.getReceiver().getRefusedDataChecksum() : 0;
	}

	virtual uint64_t getLastHeardMs() const override
	{
		return std::max(m_openedMs, m_downlink.getLastDataMs());
	}

protected:
	virtual BroadcastReceiver& receiver() override { return m_downlink.getReceiver(); }
	virtual const BroadcastReceiver& receiver() const override { return m_downlink.getReceiver(); }

private:
#if RTS_WEB
	WebBroadcastDownlink m_downlink;
	WebBroadcastControl m_control;
#else
	BroadcastDownlink m_downlink;
	BroadcastControl m_control;
#endif
	PlaybackOrders m_orders;
	int m_lastControlStatus = 0;
	uint64_t m_openedMs;
	uint32_t m_shownWait;
	bool m_disconnected;
	bool m_refusedData;          ///< The broadcast had other data of the game
	bool m_brokenLogged;
	uint32_t m_lastConnections;
	BroadcastDownlink::State m_lastDownlinkState;
};

// TheSuperHackers @feature tedovichka 03/11/2026 A recorded broadcast plays as the relay would give it, without a
// game server and without the network once the file is there: the benchmark. The records go to the receiver a
// few frames ahead of what it plays, and it plays them at the pace of the game.
class RecordingLink : public ReceiverLink
{
public:
	explicit RecordingLink(const ClientSettings& settings)
		: m_path(settings.recordingPath)
		, m_offset(settings.recordingOffset)
		, m_position(0)
		, m_lastUpdateMs(0)
		, m_disconnected(false)
	{
	}

	virtual bool open() override
	{
		m_lastUpdateMs = steadyMilliseconds();
		m_receiver.setDataChecksum(TheGlobalData->m_iniCRC);
		m_receiver.setFramesPerSecond(static_cast<uint32_t>(LOGICFRAMES_PER_SECOND));
		FILE* file = std::fopen(m_path.c_str(), "rb");
		if (file == nullptr || std::fseek(file, m_offset, SEEK_SET) != 0)
		{
			if (file != nullptr)
				std::fclose(file);
			AuthorityLog("cannot read the recording in \"%s\"", m_path.c_str());
			return false;
		}
		uint8_t buffer[65536];
		size_t read;
		while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
			m_bytes.insert(m_bytes.end(), buffer, buffer + read);
		std::fclose(file);
		AuthorityLog("playing the recording in \"%s\": %u bytes", m_path.c_str(), static_cast<unsigned>(m_bytes.size()));
		return !m_bytes.empty();
	}

	virtual void update() override
	{
		const size_t ahead = BroadcastReceiver::playCushion(m_receiver.getFramesPerSecond()) + 2;
		while (m_position + BROADCAST_RECORD_HEADER <= m_bytes.size() && m_receiver.getQueuedFrames() < ahead && !m_receiver.isEnded())
		{
			const uint32_t size = static_cast<uint32_t>(m_bytes[m_position]) | static_cast<uint32_t>(m_bytes[m_position + 1]) << 8
				| static_cast<uint32_t>(m_bytes[m_position + 2]) << 16 | static_cast<uint32_t>(m_bytes[m_position + 3]) << 24;
			const size_t record = 4 + static_cast<size_t>(size);
			if (m_position + record > m_bytes.size() || !m_receiver.receive(&m_bytes[m_position], record))
			{
				if (m_receiver.getRefusedDataChecksum() != 0)
					AuthorityLog("the recording has the data of the game %08X, ours are %08X: refused",
						static_cast<unsigned>(m_receiver.getRefusedDataChecksum()), static_cast<unsigned>(TheGlobalData->m_iniCRC));
				else
					AuthorityLog("the recording is broken after %u bytes", static_cast<unsigned>(m_position));
				m_position = m_bytes.size();
				m_disconnected = true;
				break;
			}
			m_position += record;
		}
		m_lastUpdateMs = steadyMilliseconds();
		m_receiver.play(m_lastUpdateMs);
	}

	virtual State getState() const override
	{
		if (m_disconnected || m_receiver.isEnded() || (m_position >= m_bytes.size() && m_receiver.getQueuedFrames() == 0 && m_receiver.hasStarted()))
			return LINK_DISCONNECTED;
		return m_receiver.hasStarted() ? LINK_CONNECTED : LINK_CONNECTING;
	}

	virtual std::string describe() const override
	{
		char text[128];
		if (getState() == LINK_DISCONNECTED)
			std::snprintf(text, sizeof(text), "the recording ended at logic frame %u", static_cast<unsigned>(getViewFrame()));
		else
			std::snprintf(text, sizeof(text), "playing the recording, logic frame %u", static_cast<unsigned>(getViewFrame()));
		return text;
	}

	virtual std::string getStatistics() const override
	{
		char text[160];
		std::snprintf(text, sizeof(text), "recording: %u frames waiting, %u played at once to catch up, %u of %u bytes read",
			static_cast<unsigned>(m_receiver.getQueuedFrames()), m_receiver.getFramesSkipped(), static_cast<unsigned>(m_position),
			static_cast<unsigned>(m_bytes.size()));
		return text;
	}

	virtual void disconnect() override { m_disconnected = true; }
	virtual uint32_t getDataRejection() const override { return m_receiver.getRefusedDataChecksum(); }
	/// Never silent while it plays: the file is there.
	virtual uint64_t getLastHeardMs() const override { return m_lastUpdateMs; }

protected:
	virtual BroadcastReceiver& receiver() override { return m_receiver; }
	virtual const BroadcastReceiver& receiver() const override { return m_receiver; }

private:
	std::string m_path;
	long m_offset;
	std::vector<uint8_t> m_bytes;
	size_t m_position;
	uint64_t m_lastUpdateMs;
	BroadcastReceiver m_receiver;
	bool m_disconnected;
};

// ------------------------------------------------------------------------------------------------
// The state of the client while it shows a game of the server.
/// The parts of a frame that the benchmark tells (AuthoritativeClient::BenchmarkPart).
static const int BENCH_PART_COUNT_LOCAL = AuthoritativeClient::BENCH_PART_COUNT;

class PuppetWorld
{
	typedef std::unordered_map<EntityId, EntityState> AppliedStates;	///< m_applied

public:
	explicit PuppetWorld(const ClientSettings& settings)
		: m_settings(settings)
		, m_link(nullptr)
		, m_started(false)
		, m_ended(false)
		, m_radarKnown(false)
		, m_serverRadar(false)
		, m_radarDisabledByServer(false)
		, m_radarAdded(0)
		, m_hasProgress(false)
		, m_playerStatsMapped(-1)
		, m_privateUpdates(0)
		, m_defeatedPlayers(0)
		, m_resultShown(false)
		, m_localDefeatShown(false)
		, m_revealedAfterDefeat(false)
		, m_paused(false)
		, m_pauseShownAt(0)
		, m_serverSilenceShown(false)
		, m_soundsPlayed(0)
		, m_soundsNotForLocal(0)
		, m_soundsFailed(0)
		, m_soundsCulled(0)
		, m_soundsMuted(0)
		, m_effectsPlayed(0)
		, m_lastState(ServerLink::LINK_CONNECTING)
		, m_updates(0)
		, m_syncCheckDue(false)
		, m_snapshots(0)
		, m_unitOrdersLogged(0)
		, m_lastViewFrame(0)
		, m_framesPerUpdate(1.0f)
		, m_smoothMotion(settings.smoothMotion)
		, m_shown(false)
		, m_gameStartViewFrame(0)
	{
	}

	~PuppetWorld()
	{
		// Before the shadow manager is reset for the next map: the decals are its shadows.
		clearRadiusDecals();
		delete m_link;
#if RTS_ZEROHOUR
		Object::setAIBookkeeping(TRUE);
#endif
	}

	void update()
	{
		if (!m_started)
			start();
		// The test of connecting again with a new ticket, without a page to give it.
		if (!m_settings.testReconnect.empty() && m_updates % LOGICFRAMES_PER_SECOND == 0)
		{
			const std::string used = m_settings.testReconnect + ".used";
			if (std::rename(m_settings.testReconnect.c_str(), used.c_str()) == 0)
			{
				ClientSettings settings;
				if (loadSettings(used, settings))
					reconnect(settings);
			}
		}
		if (m_link == nullptr || m_ended)
		{
			settleDrawables();
			return;
		}

		restoreTurrets();
		enforceFramePacing();
		sendLocalCommands();
		sendRetaliation();
		m_link->update();
		checkServerSilence();
		handleEvents();

		const ServerLink::State state = m_link->getState();
		if (state != m_lastState)
		{
			AuthorityLog("%s", m_link->describe().c_str());
			m_lastState = state;
		}

		if (m_link->takeSnapshotApplied())
		{
			if (m_snapshots++ == 0)
				AuthorityLog("first snapshot from the server with %u objects", static_cast<unsigned>(m_link->getView().size()));
			// After a new connection the world stands as it was until the view is whole again. A view that does not
			// get whole in time, as in a battle bigger than the snapshots, plays as it is.
			if (m_awaitingWholeView && (m_link->isViewComplete() || steadyMilliseconds() - m_awaitingSinceMs >= WHOLE_VIEW_WAIT_MS))
			{
				m_awaitingWholeView = false;
				AuthorityLog("connected again: the view has %u objects%s, the world catches up", static_cast<unsigned>(m_link->getView().size()),
					m_link->isViewComplete() ? "" : " and is not whole yet");
				if (m_link->getState() == ServerLink::LINK_CONNECTED)
					TheInGameUI->message(UnicodeString(commandersText(CT_RECONNECTED)));
			}
			if (!m_serverPlayerNames.empty() && !m_awaitingWholeView)
				matchWorldToView(m_link->getView(), m_link->isViewComplete());
			// While the server waits for the players its view is empty, until it starts the match.
			if (!m_shown && !m_link->getView().empty())
			{
				m_shown = true;
				// The objects of the map that stayed, like towers of a town that smoke when damaged.
				for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
					trackLogicEffects(*object);
				// A client that waited with the server saw its empty views: this is the first frame of the game.
				if (m_snapshots > 1)
					m_gameStartViewFrame = static_cast<UnsignedInt>(m_link->getViewFrame());
				lookAtLocalBase();
				AuthorityLog("the match shows, the first view has %u objects", static_cast<unsigned>(m_link->getView().size()));
			}
		}
		applyPrivateState();
		updateEndOfGame();
		stopResting();
		pulseStealth();
		transitionDisguises();
		keepSlavesTogether();
		playLogicEffects();
		shakeCollapses();
		moveLockons();
		dropGarrisonGuns();
		throbRadiusDecals();
		timeAnimations();
		recordMotion();
		// An object that went out of sight takes its timer with it; the timer stays, as in the game.
		if (m_updates % (LOGICFRAMES_PER_SECOND / 2) == 0)
		{
			for (std::map<ObjectID, KnownSuperweapon>::const_iterator it = m_superweapons.begin(); it != m_superweapons.end(); ++it)
				showSuperweapon(it->first, it->second);
		}
		// On the next frame of a snapshot of the sync checks: the server keeps the views of those.
		if (m_snapshots > 0 && !m_serverPlayerNames.empty() && m_updates % SYNC_CHECK_INTERVAL == 0)
			m_syncCheckDue = true;
		if (m_syncCheckDue && !m_awaitingWholeView && !m_link->isViewBetweenSnapshots() && m_link->getViewSequence() % SYNC_SNAPSHOTS == 0)
		{
			m_syncCheckDue = false;
			checkSync();
		}

		if (++m_updates % (LOGICFRAMES_PER_SECOND * 10) == 0)
		{
			UnsignedInt localObjects = 0;
			for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
				++localObjects;
			AuthorityLog("frame %u, server frame %u, %u snapshots, view %u objects, %u local objects (%u shrubbery), %u commands waiting, player table %s",
				static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(m_link->getViewFrame()),
				static_cast<unsigned>(m_snapshots), static_cast<unsigned>(m_link->getView().size()),
				static_cast<unsigned>(localObjects), static_cast<unsigned>(countShrubbery()), static_cast<unsigned>(m_link->getPendingCommandCount()),
				m_serverPlayerNames.empty() ? "missing" : "received");
			const std::string statistics = m_link->getStatistics();
			if (!statistics.empty())
				AuthorityLog("  %s", statistics.c_str());
			AuthorityLog("  sounds: %u played, %u not for this player, %u culled, %u muted, %u unknown; %u effects played; %u private updates; sound %s, 3D sound %s",
				m_soundsPlayed, m_soundsNotForLocal, m_soundsCulled, m_soundsMuted, m_soundsFailed, m_effectsPlayed, m_privateUpdates,
				TheAudio->isOn(AudioAffect_Sound) ? "on" : "off", TheAudio->isOn(AudioAffect_Sound3D) ? "on" : "off");
			AuthorityLog("  render %.0f fps, limit %s, logic %d fps, motion %s, %u objects moving", static_cast<double>(TheFramePacer->getUpdateFps()),
				m_settings.maxFps > 0 ? "on" : "off", TheFramePacer->getActualLogicTimeScaleFps(), m_smoothMotion ? "smooth" : "in steps",
				static_cast<unsigned>(m_moving.size()));
			logParticleSystems();
		}

		// TheSuperHackers @feature tedovichka 21/12/2026 A game server that crashed starts again from its autosave on the same
		// port, with the same tickets, and knows no session of before: the client joins it again with its ticket, a few times.
		if (m_link->isUnknownSession() && m_restartRejoins < MAX_RESTART_REJOINS)
		{
			++m_restartRejoins;
			AuthorityLog("the server does not know this session, as one that started again: joining it again (%u)", m_restartRejoins);
			const ClientSettings settings = m_settings;
			if (reconnect(settings))
				return;
		}
		if (m_link->getState() == ServerLink::LINK_REJECTED || m_link->getState() == ServerLink::LINK_DISCONNECTED)
		{
			if (!m_settings.benchmark.empty())
				finishBenchmark();
			endGame();
		}
	}

	// TheSuperHackers @info tedovichka 13/11/2026 The particle systems of the client, and those of them that follow no object
	// and never end: such a system stays where it was made until the match is over (fires left in the air after the units
	// they burned on died, 13 Nov 2026), with the templates most of them are of.
	void logParticleSystems()
	{
		if (TheParticleSystemManager == nullptr)
			return;
		std::map<std::string, unsigned> endlessByName;
		unsigned total = 0;
		unsigned endless = 0;
		for (ParticleSystem* system : TheParticleSystemManager->getAllParticleSystems())
		{
			if (system == nullptr || system->isDestroyed())
				continue;
			++total;
			if (system->isSystemForever() && system->getAttachedObject() == INVALID_ID && system->getAttachedDrawable() == INVALID_DRAWABLE_ID)
			{
				++endless;
				const ParticleSystemTemplate* tmpl = system->getTemplate();
				++endlessByName[tmpl != nullptr ? tmpl->getName().str() : "?"];
			}
		}
		std::vector<std::pair<unsigned, std::string>> top;
		for (const auto& entry : endlessByName)
			top.push_back(std::make_pair(entry.second, entry.first));
		std::sort(top.rbegin(), top.rend());
		std::string names;
		for (size_t i = 0; i < top.size() && i < 8; ++i)
			names += (i == 0 ? ": " : ", ") + top[i].second + " " + std::to_string(top[i].first);
		AuthorityLog("  particle systems: %u, %u of them follow nothing and never end%s", total, endless, names.c_str());
	}

	// The benchmark: the camera on its script by the time of the recording that plays, the frames measured from the
	// first one that shows the match, the first seconds apart, while the engine warms up.
	static constexpr Real BENCHMARK_WARMUP_SECONDS = 3.0f;

	struct BenchmarkRun
	{
		bool playing = false;
		bool reported = false;
		uint32_t startFrame = 0;          ///< The logic frame of the recording where it started to play
		uint64_t startUs = 0;
		uint64_t frameStartUs = 0;
		uint64_t lastProgressUs = 0;
		size_t warmupFrames = 0;          ///< Frames of the warm up, not in the result
		std::vector<float> frameMs;
		std::vector<float> cpuMs;
		/// The parts of each frame (benchmarkMark), as the frame's time is cut by the marks.
		uint64_t markUs = 0;
		float partMs[BENCH_PART_COUNT_LOCAL] = {};
		std::vector<float> parts[BENCH_PART_COUNT_LOCAL];
		/// The device's counts of each frame (benchmarkDrawStats), summed over the frames after the warm up.
		double drawStats[AuthoritativeClient::BENCH_DRAW_STAT_COUNT] = {};
		size_t drawStatFrames = 0;
	};

	/// Seconds of the recording that play now, between its frames by how far the drawing is into the frame.
	Real benchmarkSeconds() const
	{
		const Real phase = std::max(0.0f, std::min(1.0f, TheFramePacer->getLogicFramePhase()));
		return (static_cast<Real>(m_link->getViewFrame() - m_benchmark.startFrame) + phase) / LOGICFRAMES_PER_SECONDS_REAL;
	}

	void driveBenchmark()
	{
		if (m_link == nullptr || m_ended || !m_shown || m_link->getState() != ServerLink::LINK_CONNECTED)
			return;
		const uint64_t now = steadyMicroseconds();
		if (!m_benchmark.playing)
		{
			m_benchmark.playing = true;
			m_benchmark.startFrame = m_link->getViewFrame();
			m_benchmark.startUs = now;
			m_benchmark.lastProgressUs = now;
			AuthorityLog("benchmark %s: plays from logic frame %u", m_settings.benchmark.c_str(), static_cast<unsigned>(m_benchmark.startFrame));
		}
		const Real seconds = benchmarkSeconds();
		if (m_benchmark.warmupFrames == 0 && seconds >= BENCHMARK_WARMUP_SECONDS)
			m_benchmark.warmupFrames = std::max<size_t>(1, m_benchmark.frameMs.size());
		moveBenchmarkCamera(seconds);
		// A benchmark in a match that a game server plays ends with its seconds; a recording ends where it does, or
		// with benchmarkSeconds of it (TheSuperHackers @feature tedovichka 10/11/2026 the short runs of the tests).
		if ((m_settings.recordingOffset < 0 && m_settings.recordedSeconds > 0 && seconds >= static_cast<Real>(m_settings.recordedSeconds))
			|| (m_settings.benchmarkSeconds > 0 && seconds >= static_cast<Real>(m_settings.benchmarkSeconds)))
		{
			finishBenchmark();
			endGame();
			return;
		}
		if (now - m_benchmark.lastProgressUs >= 1000000)
		{
			m_benchmark.lastProgressUs = now;
			const size_t frames = m_benchmark.frameMs.size();
			const size_t last = std::min<size_t>(frames, 60);
			Real recent = 0.0f;
			for (size_t i = frames - last; i < frames; ++i)
				recent += m_benchmark.frameMs[i];
			char json[256];
			std::snprintf(json, sizeof(json), "{\"benchmark\":\"%s\",\"progress\":{\"seconds\":%.1f,\"of\":%u,\"fps\":%.1f}}",
				m_settings.benchmark.c_str(), static_cast<double>(seconds), static_cast<unsigned>(m_settings.recordedSeconds),
				last > 0 && recent > 0.0f ? 1000.0 * last / recent : 0.0);
			if (s_benchmarkHook != nullptr)
				s_benchmarkHook(json, FALSE);
		}
	}

	/// The middle of the start positions of the players of the game, where the armies of a melee meet; false without any.
	static Bool middleOfStarts(Coord3D& out)
	{
		out.zero();
		Int count = 0;
		for (Int slot = 0; TheGameInfo != nullptr && slot < MAX_SLOTS; ++slot)
		{
			const GameSlot* gameSlot = TheGameInfo->getConstSlot(slot);
			if (gameSlot == nullptr || !gameSlot->isOccupied() || gameSlot->getStartPos() < 0)
				continue;
			AsciiString name;
			name.format("Player_%d_Start", gameSlot->getStartPos() + 1); // start pos waypoints are 1-based
			const Waypoint* waypoint = TheTerrainLogic->getWaypointByName(name);
			if (waypoint == nullptr)
				continue;
			out.x += waypoint->getLocation()->x;
			out.y += waypoint->getLocation()->y;
			++count;
		}
		if (count == 0)
			return FALSE;
		out.x /= count;
		out.y /= count;
		return TRUE;
	}

	/// The camera between the keys of its script, the last one after its time; or around the middle of the starts.
	void moveBenchmarkCamera(Real seconds)
	{
		if (m_settings.cameraOrbit >= 0.0f && TheTacticalView != nullptr)
		{
			Coord3D middle;
			if (!middleOfStarts(middle))
				return;
			const Real span = m_settings.recordedSeconds > 0 ? static_cast<Real>(m_settings.recordedSeconds) : 1.0f;
			TheTacticalView->setAngle(DEG_TO_RADF(m_settings.cameraOrbit * std::min(1.0f, seconds / span)));
			TheTacticalView->setZoom(1.0f);
			middle.z = 0.0f;
			TheTacticalView->lookAt(&middle);
			return;
		}
		const std::vector<ClientSettings::CameraKey>& keys = m_settings.camera;
		if (keys.empty() || TheTacticalView == nullptr)
			return;
		size_t next = 0;
		while (next < keys.size() && keys[next].seconds <= seconds)
			++next;
		ClientSettings::CameraKey at = next == 0 ? keys.front() : keys[next - 1];
		if (next > 0 && next < keys.size())
		{
			const ClientSettings::CameraKey& a = keys[next - 1];
			const ClientSettings::CameraKey& b = keys[next];
			const Real t = b.seconds > a.seconds ? (seconds - a.seconds) / (b.seconds - a.seconds) : 1.0f;
			at.x = a.x + (b.x - a.x) * t;
			at.y = a.y + (b.y - a.y) * t;
			at.zoom = a.zoom + (b.zoom - a.zoom) * t;
			at.yaw = a.yaw + (b.yaw - a.yaw) * t;
			at.pitch = a.pitch + (b.pitch - a.pitch) * t;
		}
		Coord3D target;
		target.x = at.x;
		target.y = at.y;
		target.z = 0.0f;
		TheTacticalView->setAngle(DEG_TO_RADF(at.yaw));
		// A negative pitch keeps the one of the game.
		if (at.pitch >= 0.0f)
			TheTacticalView->setPitch(DEG_TO_RADF(at.pitch));
		TheTacticalView->setZoom(at.zoom);
		TheTacticalView->lookAt(&target);
	}

	static float percentile(std::vector<float> values, double fraction)
	{
		if (values.empty())
			return 0.0f;
		std::sort(values.begin(), values.end());
		const size_t index = std::min(values.size() - 1, static_cast<size_t>(fraction * static_cast<double>(values.size())));
		return values[index];
	}

	/// The result, once the recording ended: the frames after the warm up.
	void finishBenchmark()
	{
		if (m_benchmark.reported)
			return;
		m_benchmark.reported = true;
		// A recording of other data does not play: no result, but why.
		if (m_link->getDataRejection() != 0)
		{
			char json[256];
			std::snprintf(json, sizeof(json), "{\"benchmark\":\"%s\",\"error\":\"other data of the game\",\"dataChecksum\":\"%08X\",\"ours\":\"%08X\"}",
				m_settings.benchmark.c_str(), static_cast<unsigned>(m_link->getDataRejection()), static_cast<unsigned>(TheGlobalData->m_iniCRC));
			AuthorityLog("benchmark result: %s", json);
			if (s_benchmarkHook != nullptr)
				s_benchmarkHook(json, TRUE);
			return;
		}
		const size_t from = std::min(m_benchmark.warmupFrames, m_benchmark.frameMs.size());
		std::vector<float> frames(m_benchmark.frameMs.begin() + static_cast<std::ptrdiff_t>(from), m_benchmark.frameMs.end());
		std::vector<float> cpu(m_benchmark.cpuMs.begin() + static_cast<std::ptrdiff_t>(std::min(from, m_benchmark.cpuMs.size())), m_benchmark.cpuMs.end());
		double total = 0.0;
		uint32_t histogram[101] = {};
		for (size_t i = 0; i < frames.size(); ++i)
		{
			total += frames[i];
			++histogram[std::min<size_t>(100, static_cast<size_t>(frames[i]))];
		}
		double cpuTotal = 0.0;
		for (size_t i = 0; i < cpu.size(); ++i)
			cpuTotal += cpu[i];
		// The lows: the frame rate that the slowest 1% and 0.1% of the frames reach.
		const float p99 = percentile(frames, 0.99);
		const float p999 = percentile(frames, 0.999);
		const double seconds = total / 1000.0;
		std::string json;
		char part[1024];
		std::snprintf(part, sizeof(part),
			"{\"benchmark\":\"%s\",\"engine\":\"%s\",\"protocol\":%u,\"logicFramesPerSecond\":%d,\"width\":%u,\"height\":%u,"
			"\"frames\":%u,\"seconds\":%.2f,\"warmupFrames\":%u,\"fps\":%.2f,\"low1\":%.2f,\"low01\":%.2f,"
			"\"frameMs\":{\"avg\":%.3f,\"p99\":%.3f,\"p999\":%.3f,\"max\":%.3f},\"cpuMs\":{\"avg\":%.3f,\"p99\":%.3f},\"histogramMs\":[",
			m_settings.benchmark.c_str(), GitShortSHA1, static_cast<unsigned>(PROTOCOL_VERSION), LOGICFRAMES_PER_SECOND,
			TheDisplay != nullptr ? TheDisplay->getWidth() : 0u, TheDisplay != nullptr ? TheDisplay->getHeight() : 0u,
			static_cast<unsigned>(frames.size()), seconds, static_cast<unsigned>(from),
			seconds > 0.0 ? frames.size() / seconds : 0.0, p99 > 0.0f ? 1000.0 / p99 : 0.0, p999 > 0.0f ? 1000.0 / p999 : 0.0,
			frames.empty() ? 0.0 : total / frames.size(), static_cast<double>(p99), static_cast<double>(p999),
			static_cast<double>(percentile(frames, 1.0)), cpu.empty() ? 0.0 : cpuTotal / cpu.size(), static_cast<double>(percentile(cpu, 0.99)));
		json = part;
		for (int i = 0; i <= 100; ++i)
		{
			std::snprintf(part, sizeof(part), "%s%u", i == 0 ? "" : ",", histogram[i]);
			json += part;
		}
		json += "]";
		// The parts of the frames after the warm up: the average and the slowest 1% of each.
		static const char* const PART_NAMES[BENCH_PART_COUNT_LOCAL] = { "other", "drawables", "display", "particles", "draw", "ui", "logic", "step",
			"drawPrepare", "drawWorld", "drawInterface", "drawSorted", "present" };
		json += ",\"partsMs\":{";
		for (int i = 0; i < BENCH_PART_COUNT_LOCAL; ++i)
		{
			const std::vector<float>& all = m_benchmark.parts[i];
			std::vector<float> partFrames(all.begin() + static_cast<std::ptrdiff_t>(std::min(from, all.size())), all.end());
			double partTotal = 0.0;
			for (float ms : partFrames)
				partTotal += ms;
			std::snprintf(part, sizeof(part), "%s\"%s\":{\"avg\":%.3f,\"p99\":%.3f}", i == 0 ? "" : ",", PART_NAMES[i],
				partFrames.empty() ? 0.0 : partTotal / partFrames.size(), static_cast<double>(percentile(partFrames, 0.99)));
			json += part;
		}
		json += "}";
		// What the device did each frame, on average after the warm up.
		static const char* const STAT_NAMES[AuthoritativeClient::BENCH_DRAW_STAT_COUNT] = { "drawCalls", "dx8Calls", "textureChanges",
			"renderStateChanges", "textureStageChanges", "vertexBufferChanges", "indexBufferChanges", "matrixChanges", "materialChanges", "lightChanges" };
		json += ",\"perFrame\":{";
		for (int i = 0; i < AuthoritativeClient::BENCH_DRAW_STAT_COUNT; ++i)
		{
			std::snprintf(part, sizeof(part), "%s\"%s\":%.1f", i == 0 ? "" : ",", STAT_NAMES[i],
				m_benchmark.drawStatFrames > 0 ? m_benchmark.drawStats[i] / m_benchmark.drawStatFrames : 0.0);
			json += part;
		}
		json += "}}";
		AuthorityLog("benchmark result: %s", json.c_str());
		if (!m_settings.benchmarkResult.empty())
		{
			FILE* file = std::fopen(m_settings.benchmarkResult.c_str(), "w");
			if (file != nullptr)
			{
				std::fprintf(file, "%s\n", json.c_str());
				std::fclose(file);
			}
		}
		if (s_benchmarkHook != nullptr)
			s_benchmarkHook(json.c_str(), TRUE);
	}

	/// The server learns that the player left on purpose, and does not wait for them: a surrender. A game that closes
	/// otherwise while the player still plays, as one that the player or the system ends, or that crashed, leaves without
	/// a word: the server waits for the player as for a lost connection, and the player may come back into the match.
	void leave(Bool onPurpose)
	{
		if (m_link == nullptr || m_link->getState() != ServerLink::LINK_CONNECTED)
			return;
		if (!onPurpose && !m_settings.spectator && !m_resultShown && !m_revealedAfterDefeat)
		{
			AuthorityLog("the game closes in the match: the server waits for the player to come back");
			return;
		}
		m_link->disconnect();
		AuthorityLog("left the game");
	}

	/// A new link to the game server, from the config of a new ticket, in place of one that is dead. The old one
	/// goes without a goodbye, which the server would take for leaving the game.
	Bool reconnect(const ClientSettings& settings)
	{
		if (!m_started || m_ended || m_link == nullptr)
		{
			AuthorityLog("no match to connect again to");
			return FALSE;
		}
		if (settings.recordingOffset >= 0 || !settings.watchPath.empty() || m_settings.recordingOffset >= 0 || !m_settings.watchPath.empty())
		{
			AuthorityLog("only a link to a game server connects again");
			return FALSE;
		}
		if (settings.slot != m_settings.slot || settings.spectator != m_settings.spectator)
		{
			AuthorityLog("the new ticket is for slot %d%s, the match plays slot %d%s: not connecting again", settings.slot,
				settings.spectator ? " as a spectator" : "", m_settings.slot, m_settings.spectator ? " as a spectator" : "");
			return FALSE;
		}
		ServerLink* link = new UdpLink(settings);
		if (!link->open())
		{
			delete link;
			AuthorityLog("cannot connect again, the old link stays");
			return FALSE;
		}
		link->setSmoothMotion(m_smoothMotion);
		delete m_link;
		m_link = link;
		// The link took its server and ticket from the new config; the rest stays as the match started, with what
		// the player changed since, like the limit of the frames.
		m_settings.server = settings.server;
		m_settings.joinToken = settings.joinToken;
		m_lastState = ServerLink::LINK_CONNECTING;
		m_serverSilenceShown = false;
		// The ends of the decals on the ground went with the old connection: the new one brings those that are there now.
		clearRadiusDecals();
		// The view of a new connection grows from nothing over its first snapshots: until it is whole, what did
		// not come yet would look gone.
		m_awaitingWholeView = true;
		m_groupsMadeAway = 0;
		m_awaitingSinceMs = steadyMilliseconds();
		++m_reconnects;
		AuthorityLog("connecting to the server again (%u), the world waits for the whole view", m_reconnects);
		TheInGameUI->message(UnicodeString(commandersText(CT_RECONNECTING)));
		return TRUE;
	}

	/// The world of the match came: the server started it.
	bool isShown() const { return m_shown; }

	// TheSuperHackers @bugfix tedovichka 03/11/2026 The camera looks at the base of the player as the server
	// placed it. The map loaded with the start spot that the client chose itself for a random one, which
	// need not be the server's, and the camera looked there, at an empty spot or the edge of the map.
	void lookAtLocalBase()
	{
		const Object* base = localBase();
		if (base == nullptr || TheTacticalView == nullptr)
			return;
		Coord3D position = *base->getPosition();
		TheTacticalView->lookAt(&position);
		AuthorityLog("the camera looks at the base at %.0f, %.0f", static_cast<double>(position.x), static_cast<double>(position.y));
	}

	/// The object of the player that the camera looks at first: the command center, else a structure, else any; none
	/// for a spectator.
	const Object* localBase() const
	{
		Player* local = ThePlayerList != nullptr ? ThePlayerList->getLocalPlayer() : nullptr;
		if (m_settings.spectator || local == nullptr)
			return nullptr;
		const Object* center = nullptr;
		const Object* structure = nullptr;
		const Object* any = nullptr;
		for (const Object* object = TheGameLogic->getFirstObject(); object != nullptr && center == nullptr; object = object->getNextObject())
		{
			if (object->getControllingPlayer() != local)
				continue;
			if (object->isKindOf(KINDOF_COMMANDCENTER))
				center = object;
			else if (structure == nullptr && object->isKindOf(KINDOF_STRUCTURE))
				structure = object;
			else if (any == nullptr)
				any = object;
		}
		return center != nullptr ? center : structure != nullptr ? structure : any;
	}
	UnsignedInt getViewFrame() const { return m_link != nullptr ? static_cast<UnsignedInt>(m_link->getViewFrame()) : 0; }
	/// The logic frame of the game that the view shows, or 0 when it is not known. A player's views
	/// count the frames of the server since it began to wait for the players, a spectator's the
	/// frames of the game.
	UnsignedInt getGameFrame() const
	{
		if (m_gameStartViewFrame == 0 || getViewFrame() < m_gameStartViewFrame)
			return m_settings.spectator ? getViewFrame() : 0;
		return getViewFrame() - m_gameStartViewFrame + 1;
	}

	Int getWaypointPath(ObjectID id, const Coord3D*& points) const
	{
		const std::map<ObjectID, ReplicatedOwnedObject>::const_iterator it = m_owned.find(id);
		if (it == m_owned.end() || it->second.waypoints.empty())
			return 0;
		points = &it->second.waypoints[0];
		return static_cast<Int>(it->second.waypoints.size());
	}

private:
	// The client renders as fast as it can, or up to maxFps from the config. Its logic, which
	// only applies what the server sent, stays at the server's rate: the frame counts of
	// special power timers and other countdowns come from the server. Hotkeys that change
	// the frame rate or the game speed are undone here every frame.
	void enforceFramePacing()
	{
		const Bool limit = m_settings.maxFps > 0;
		TheWritableGlobalData->m_useFpsLimit = limit;
		if (limit)
			TheFramePacer->setFramesPerSecondLimit(m_settings.maxFps);
		TheFramePacer->setLogicTimeScaleFps(LOGICFRAMES_PER_SECOND);
		TheFramePacer->enableLogicTimeScale(TRUE);
	}

	void start()
	{
		m_started = true;

		// Anything the client creates by itself must not take an id the server uses.
		TheGameLogic->setObjectIDCounter(static_cast<ObjectID>(LOCAL_OBJECT_ID_BASE));

		// The power of the players comes from the server: the client sees only some of their
		// buildings, and counting those it would black out powered units, like the laser tanks,
		// that the server keeps running. Whether an object lacks power comes with the object.
		for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
		{
			Player* player = ThePlayerList->getNthPlayer(i);
			if (player != nullptr && player->getEnergy() != nullptr)
				player->getEnergy()->friend_setReplicated(0, 0);
		}

		// The map was loaded like a skirmish game. The client never lets objects collide, because
		// collisions run game logic, like crushing infantry or picking up crates.
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
			object->setStatus(MAKE_OBJECT_STATUS_MASK(OBJECT_STATUS_NO_COLLISIONS), TRUE);
#if RTS_ZEROHOUR
		// TheSuperHackers @performance tedovichka 05/11/2026 Nor does it look for the pairs that would: every frame it
		// built them for thousands of units in a big battle, to drop each one.
		ThePartitionManager->setCollisionsEnabled(FALSE);
		ThePartitionManager->setFoggedStructuresKnown(TRUE);
		// Nor does it keep, for an AI it does not run, the cells of the pathfinder, the value, the threat and the grid of
		// sight of its objects as they move: 1% of the frame of such a battle.
		Object::setAIBookkeeping(FALSE);
#endif

		if (m_settings.spectator)
		{
			// The observer has no units of its own, so nothing would lift its fog. The server sends everything.
			Player* local = ThePlayerList->getLocalPlayer();
			ThePartitionManager->revealMapForPlayerPermanently(local->getPlayerIndex());
			TheRadar->forceOn(local->getPlayerIndex(), TRUE);
			AuthorityLog("watching as a spectator");
		}
		AuthorityLog("map loaded with %u local objects, %u of them shrubbery", static_cast<unsigned>(countObjects()), static_cast<unsigned>(countShrubbery()));
		if (m_settings.recordingOffset >= 0)
			m_link = new RecordingLink(m_settings);
		else if (m_settings.watchPath.empty())
			m_link = new UdpLink(m_settings);
		else
			m_link = new BroadcastLink(m_settings);
		if (!m_link->open())
		{
			delete m_link;
			m_link = nullptr;
			endGame();
			return;
		}
		m_link->setSmoothMotion(m_smoothMotion);
	}

	static UnsignedInt countObjects()
	{
		UnsignedInt count = 0;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
			++count;
		return count;
	}

	/// The shrubbery that is objects, not trees of the tree buffer: what the option of the trees hides.
	static UnsignedInt countShrubbery()
	{
		UnsignedInt count = 0;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
			if (object->isKindOf(KINDOF_SHRUBBERY))
				++count;
		return count;
	}

	void sendLocalCommands()
	{
		GameMessage* message = TheCommandList->getFirstMessage();
		while (message != nullptr)
		{
			GameMessage* next = message->next();
			if (isCommandForServer(message->getType()) && m_settings.spectator)
			{
				// A spectator watches. Its commands would not be carried out anyway.
				deleteInstance(message);
			}
			else if (isCommandForServer(message->getType()))
			{
				// The groups of Ctrl and a number live in the player. The keys that select a group read
				// them here, so the group is made here too, and on the server for its orders.
				const Int group = static_cast<Int>(message->getType()) - static_cast<Int>(GameMessage::MSG_CREATE_TEAM0);
				if (group >= 0 && group < NUM_HOTKEY_SQUADS && ThePlayerList->getLocalPlayer() != nullptr)
				{
					ThePlayerList->getLocalPlayer()->processCreateTeamGameMessage(group, message);
					forgetComingOfGroup(group);
					if (m_awaitingWholeView)
						m_groupsMadeAway |= 1u << group;
				}
				CommandMessage command;
				ConvertToCommandMessage(*message, command);
				if (message->getType() == GameMessage::MSG_QUEUE_UNIT_CREATE)
					logUnitOrder(*message);
				else if (message->getType() == GameMessage::MSG_DO_SPECIAL_POWER)
					logSpecialPowerOrder(*message);
				else if (message->getType() == GameMessage::MSG_SET_RALLY_POINT)
					announceRallyPoint(*message);
				queueCommand(command);
				// The server executes it. Removing it here keeps the local world untouched.
				deleteInstance(message);
			}
			message = next;
		}
	}

	// As doSetRallyPoint() of GameLogicDispatch.cpp, which on the server answers its own local player
	// only: the message and the sound for a rally point that the player set, or could not set.
	static void announceRallyPoint(const GameMessage& message)
	{
		Object* building = TheGameLogic->findObjectByID(message.getArgument(0)->objectID);
		if (building == nullptr || !building->isLocallyControlled())
			return;
		const Coord3D pos = message.getArgument(1)->location;
		LocomotorSet locomotorSet;
		locomotorSet.addLocomotor(TheLocomotorStore->findLocomotorTemplate(NAMEKEY("BasicHumanLocomotor")));
		const Bool reachable = TheAI->pathfinder()->clientSafeQuickDoesPathExist(locomotorSet, building->getPosition(), &pos);
		if (reachable)
		{
			UnicodeString info;
			info.format(TheGameText->fetch("GUI:RallyPointSet").str(), building->getTemplate()->getDisplayName().str());
			TheInGameUI->message(info);
		}
		else
			TheInGameUI->message(TheGameText->fetch("GUI:RallyPointNoPath"));
		AudioEventRTS sound(reachable ? "RallyPointSet" : "UnableToSetRallyPoint");
		sound.setPosition(&pos);
		sound.setPlayerIndex(building->getControllingPlayer()->getPlayerIndex());
		TheAudio->addAudioEvent(&sound);
		const Drawable* drawable = building->getDrawable();
		if (reachable && drawable != nullptr && drawable->isSelected())
			TheControlBar->markUIDirty();
	}

	// TheSuperHackers @bugfix tedovichka 03/11/2026 The setting "Units fire back when attacked" (Retaliation), which the
	// logic of the game gets from Player::update of the local player, which the client of a server does not run: the
	// server kept its default whatever the player chose. It goes when the match shows, and again when the player changes
	// it. The server knows whose setting it is: the command carries only the setting (see EngineCommandPolicy).
	void sendRetaliation()
	{
		if (m_settings.spectator || !m_shown)
			return;
		const Bool enabled = TheGlobalData->m_clientRetaliationModeEnabled;
		if (m_retaliationSent && m_retaliation == enabled)
			return;
		CommandMessage command;
		command.type = GameMessage::MSG_ENABLE_RETALIATION_MODE;
		CommandArgument argument;
		argument.type = COMMAND_ARG_BOOLEAN;
		argument.integer[0] = enabled ? 1 : 0;
		command.arguments.push_back(argument);
		queueCommand(command);
		m_retaliationSent = true;
		m_retaliation = enabled;
		AuthorityLog("the setting of retaliation goes to the server: units %s", enabled ? "fire back when attacked" : "do not fire back");
	}

	// A selection of many units does not fit into one command. It goes as a new group with the
	// first units and additions with the rest, which the server applies in the same order.
	// TheSuperHackers @bugfix tedovichka 05/11/2026 So does a group of Ctrl and a number: its parts after the first start
	// with FALSE, which adds to the group (Player::processCreateTeamGameMessage). In one command, a group of more units
	// made the server refuse every packet of the client after it, and no order of the player came through any more. The
	// text of a beacon keeps what fits; no other command of more arguments than the server takes leaves.
	void queueCommand(const CommandMessage& command)
	{
		if (command.arguments.size() <= MAX_ARGUMENTS_PER_COMMAND)
		{
			m_link->queueCommand(command);
			return;
		}
		const bool select = command.type == GameMessage::MSG_CREATE_SELECTED_GROUP || command.type == GameMessage::MSG_CREATE_SELECTED_GROUP_NO_SOUND;
		const bool deselect = command.type == GameMessage::MSG_REMOVE_FROM_SELECTED_GROUP;
		const bool team = command.type >= GameMessage::MSG_CREATE_TEAM0 && command.type <= GameMessage::MSG_CREATE_TEAM9;
		if (command.type == GameMessage::MSG_SET_BEACON_TEXT)
		{
			CommandMessage shorter = command;
			shorter.arguments.resize(MAX_ARGUMENTS_PER_COMMAND);
			shorter.arguments.back().integer[0] = 0; // the end of the text
			m_link->queueCommand(shorter);
			return;
		}
		if (team)
		{
			CommandArgument adds;
			adds.type = COMMAND_ARG_BOOLEAN;
			adds.integer[0] = 0;
			for (size_t start = 0; start < command.arguments.size();)
			{
				CommandMessage part;
				part.type = command.type;
				if (start != 0)
					part.arguments.push_back(adds);
				const size_t room = MAX_ARGUMENTS_PER_COMMAND - part.arguments.size();
				for (size_t i = start; i < command.arguments.size() && i < start + room; ++i)
					part.arguments.push_back(command.arguments[i]);
				start += room;
				m_link->queueCommand(part);
			}
			return;
		}
		if (!select && !deselect)
		{
			AuthorityLog("command %u has %u arguments, more than the %u that the server takes: not sent", static_cast<unsigned>(command.type),
				static_cast<unsigned>(command.arguments.size()), static_cast<unsigned>(MAX_ARGUMENTS_PER_COMMAND));
			return;
		}
		const size_t first = select ? 1 : 0; // the selection starts with whether it is a new group
		const size_t perCommand = MAX_ARGUMENTS_PER_COMMAND - first;
		for (size_t start = first; start < command.arguments.size(); start += perCommand)
		{
			CommandMessage part;
			part.type = command.type;
			if (select)
			{
				part.arguments.push_back(command.arguments[0]);
				if (start != first)
					part.arguments[0].integer[0] = 0; // adds to the group
			}
			for (size_t i = start; i < command.arguments.size() && i < start + perCommand; ++i)
				part.arguments.push_back(command.arguments[i]);
			m_link->queueCommand(part);
		}
	}

	// The orders to build units go to the log, to tell orders that never left from orders the server refused.
	// Special powers without a target, like the battle plans of the strategy center, go to what is
	// selected. The server logs the same order, so both sides show where it got lost.
	void logSpecialPowerOrder(GameMessage& message)
	{
		if (++m_unitOrdersLogged > 200 || message.getArgumentCount() < 2)
			return;
		const SpecialPowerTemplate* power = TheSpecialPowerStore->findSpecialPowerTemplateByID(static_cast<UnsignedInt>(message.getArgument(0)->integer));
		const DrawableList* selected = TheInGameUI->getAllSelectedDrawables();
		const Drawable* first = selected != nullptr && !selected->empty() ? selected->front() : nullptr;
		AuthorityLog("ordered %s with options 0x%x, %d selected, first %s", power != nullptr ? power->getName().str() : "an unknown special power",
			static_cast<unsigned>(message.getArgument(1)->integer), selected != nullptr ? static_cast<Int>(selected->size()) : 0,
			first != nullptr && first->getObject() != nullptr ? first->getObject()->getTemplate()->getName().str() : "none");
	}

	void logUnitOrder(GameMessage& message)
	{
		if (++m_unitOrdersLogged > 200 || message.getArgumentCount() < 2)
			return;
		const ThingTemplate* unit = TheThingFactory->findByTemplateID(static_cast<UnsignedShort>(message.getArgument(0)->integer));
		const DrawableList* selected = TheInGameUI->getAllSelectedDrawables();
		const Drawable* first = selected != nullptr && !selected->empty() ? selected->front() : nullptr;
		AuthorityLog("ordered %s, production id %d, %d selected, first %s, money %u", unit != nullptr ? unit->getName().str() : "an unknown unit",
			message.getArgument(1)->integer, selected != nullptr ? static_cast<Int>(selected->size()) : 0,
			first != nullptr && first->getObject() != nullptr ? first->getObject()->getTemplate()->getName().str() : "none",
			ThePlayerList->getLocalPlayer()->getMoney()->countMoney());
		// The command of the order is queued right after this.
		if (first != nullptr && first->getObject() != nullptr && m_timedOrders.size() < 64)
		{
			TimedOrder order;
			order.factory = first->getObject()->getID();
			order.productionID = message.getArgument(1)->integer;
			order.sequence = m_link->getLastQueuedCommand() + 1;
			order.sentMs = steadyMilliseconds();
			order.takenMs = 0;
			m_timedOrders.push_back(order);
		}
	}

	// How long an order of the player takes: until the server acknowledges its command, and until the
	// queue of the building shows it, which comes with the private state of the building.
	struct TimedOrder
	{
		ObjectID factory;
		Int productionID;
		uint32_t sequence;
		uint64_t sentMs;
		uint64_t takenMs;
	};
	std::vector<TimedOrder> m_timedOrders;

	void timeOrders()
	{
		if (m_timedOrders.empty())
			return;
		const uint64_t now = steadyMilliseconds();
		const uint32_t acknowledged = m_link->getAcknowledgedCommand();
		for (size_t i = 0; i < m_timedOrders.size();)
		{
			TimedOrder& order = m_timedOrders[i];
			if (order.takenMs == 0 && acknowledged >= order.sequence)
				order.takenMs = now;
			Object* factory = TheGameLogic->findObjectByID(order.factory);
			ProductionUpdateInterface* production = factory != nullptr ? factory->getProductionUpdateInterface() : nullptr;
			Bool shown = FALSE;
			for (const ProductionEntry* entry = production != nullptr ? production->firstProduction() : nullptr; entry != nullptr && !shown;
				entry = production->nextProduction(entry))
				shown = static_cast<Int>(entry->getProductionID()) == order.productionID;
			if (shown || production == nullptr || now - order.sentMs > 15000)
			{
				AuthorityLog("order %d: the server took its command after %d ms, the queue %s after %u ms", order.productionID,
					order.takenMs != 0 ? static_cast<Int>(order.takenMs - order.sentMs) : -1, shown ? "showed it" : "did not show it",
					static_cast<unsigned>(now - order.sentMs));
				m_timedOrders.erase(m_timedOrders.begin() + static_cast<std::ptrdiff_t>(i));
			}
			else
				++i;
		}
	}

	struct KnownSuperweapon
	{
		Int localOwner;
		const SpecialPowerTemplate* power;
		UnsignedInt readyFrame;   ///< In the client's frames
		Bool ready;
	};

	// The superweapons of all players, which the game shows to everybody. The timer of one in the
	// fog comes from here; one the client has also gets the ready frame on its own object.
	void applySuperweapon(const ReplicatedSuperweapon& state)
	{
		const ObjectID id = static_cast<ObjectID>(state.objectID);
		std::map<ObjectID, KnownSuperweapon>::iterator known = m_superweapons.find(id);
		const SpecialPowerTemplate* power = TheSpecialPowerStore->findSpecialPowerTemplate(state.powerName);
		Player* owner = state.removed ? nullptr : findLocalPlayer(state.playerIndex);
		if (!state.removed && owner == nullptr && m_unknownSuperweaponOwners.insert(state.playerIndex).second)
			AuthorityLog("a superweapon of player %d of the server, \"%s\" in its table of %u, whom no player here is",
				state.playerIndex, static_cast<size_t>(state.playerIndex) < m_serverPlayerNames.size() ? m_serverPlayerNames[state.playerIndex].str() : "",
				static_cast<unsigned>(m_serverPlayerNames.size()));
		if (known != m_superweapons.end() && (state.removed || owner == nullptr || power == nullptr
			|| known->second.localOwner != owner->getPlayerIndex() || known->second.power != power))
		{
			TheInGameUI->removeSuperweapon(known->second.localOwner, known->second.power->getName(), id, known->second.power);
			m_superweapons.erase(known);
		}
		if (state.removed || owner == nullptr || power == nullptr)
			return;

		// The client counts its own frames, so the remaining time is what carries over.
		const int64_t local = static_cast<int64_t>(TheGameLogic->getFrame()) + (static_cast<int64_t>(state.readyFrame) - static_cast<int64_t>(state.serverFrame));
		KnownSuperweapon& entry = m_superweapons[id];
		entry.localOwner = owner->getPlayerIndex();
		entry.power = power;
		entry.readyFrame = local < 0 ? 0u : static_cast<UnsignedInt>(local);
		entry.ready = state.ready;
		showSuperweapon(id, entry);
		if (state.built)
			SpecialPowerModule::announceDetected(power->getSpecialPowerType(), owner);
	}

	void showSuperweapon(ObjectID id, const KnownSuperweapon& entry)
	{
		TheInGameUI->friend_addReplicatedSuperweapon(entry.localOwner, entry.power->getName(), id, entry.power);
		Object* object = TheGameLogic->findObjectByID(id);
		SpecialPowerModuleInterface* module = object != nullptr ? object->getSpecialPowerModule(entry.power) : nullptr;
		if (module != nullptr && module->getReadyFrame() != entry.readyFrame)
			module->setReadyFrame(entry.readyFrame);
	}

public:
	Bool getPlayerStats(const Player* player, ReplicatedPlayerStats& out) const
	{
		for (size_t i = 0; player != nullptr && i < m_playerStats.size(); ++i)
		{
			if (findLocalPlayer(m_playerStats[i].playerIndex) == player)
			{
				out = m_playerStats[i];
				return TRUE;
			}
		}
		return FALSE;
	}

	/// TheSuperHackers @feature tedovichka 22/12/2026 The broadcast is the playback of a replay: how it plays.
	Bool getPlayback(ReplicatedPlayback& out) const
	{
		if (!m_hasPlayback)
			return FALSE;
		out = m_playback;
		return TRUE;
	}

	void orderPlayback(Bool paused, UnsignedInt speed, Int seekFrame)
	{
		if (m_link != nullptr && m_hasPlayback)
			m_link->orderPlayback(paused != FALSE, speed, seekFrame);
	}

	/// TheSuperHackers @feature tedovichka 22/12/2026 The end of the game as the server decided it: the players who won and
	/// those who lost, in the order of the server's players; none until the game is over.
	Int getGameResult(Player** players, Bool* won, Int most) const
	{
		if (!m_gameOver)
			return 0;
		Int count = 0;
		for (Int i = 0; i < 64 && count < most; ++i)
		{
			const UnsignedInt64 bit = static_cast<UnsignedInt64>(1) << i;
			if (((m_defeatedPlayers | m_victoriousPlayers) & bit) == 0)
				continue;
			Player* player = findLocalPlayer(i);
			if (player == nullptr)
				continue;
			players[count] = player;
			won[count] = (m_victoriousPlayers & bit) != 0 && (m_defeatedPlayers & bit) == 0;
			++count;
		}
		return count;
	}

	Bool getSuperweaponTimer(ObjectID id, UnsignedInt& readyFrame, Bool& ready) const
	{
		const std::map<ObjectID, KnownSuperweapon>::const_iterator it = m_superweapons.find(id);
		if (it == m_superweapons.end())
			return FALSE;
		readyFrame = it->second.readyFrame;
		ready = it->second.ready || it->second.readyFrame <= TheGameLogic->getFrame();
		return TRUE;
	}

private:
	// A server that crashed or hangs sends nothing more, and the world would stand still forever.
	// Packets that came while this client was busy wait in the socket, so only real silence counts.
	void checkServerSilence()
	{
		const ServerLink::State state = m_link->getState();
		if (state != ServerLink::LINK_CONNECTING && state != ServerLink::LINK_CONNECTED)
			return;
		// A link may have heard something later than now was read, as a recording that is always there.
		const uint64_t now = steadyMilliseconds();
		const uint64_t lastHeard = m_link->getLastHeardMs();
		const uint64_t silence = now > lastHeard ? now - lastHeard : 0;
		if (silence >= SERVER_SILENCE_GIVE_UP_MS)
		{
			AuthorityLog("no packet from the server for %u seconds, leaving the game", static_cast<unsigned>(silence / 1000));
			TheInGameUI->message(UnicodeString(commandersText(CT_SERVER_GONE)));
			m_link->disconnect();
			return;
		}
		if (silence >= SERVER_SILENCE_WARNING_MS)
		{
			if (!m_serverSilenceShown)
			{
				AuthorityLog("no packet from the server for %u seconds", static_cast<unsigned>(silence / 1000));
				TheInGameUI->message(UnicodeString(commandersText(CT_SERVER_SILENT)));
				m_serverSilenceShown = true;
			}
		}
		else if (m_serverSilenceShown)
		{
			AuthorityLog("the server answers again");
			TheInGameUI->message(UnicodeString(commandersText(CT_SERVER_BACK)));
			m_serverSilenceShown = false;
		}
	}

	void handleEvents()
	{
		std::vector<std::vector<uint8_t> > events = m_link->takeEvents();
		for (size_t i = 0; i < events.size(); ++i)
		{
			switch (GetEventKind(events[i]))
			{
				case ENGINE_EVENT_BEACON_TEXT:
				{
					UnsignedInt id;
					UnicodeString text;
					Object* beacon = ReadBeaconTextEvent(events[i], id, text) ? TheGameLogic->findObjectByID(static_cast<ObjectID>(id)) : nullptr;
					if (beacon != nullptr && beacon->getDrawable() != nullptr)
					{
						if (text.isEmpty())
							beacon->getDrawable()->clearCaptionText();
						else
							beacon->getDrawable()->setCaptionText(text);
					}
					break;
				}
				case ENGINE_EVENT_STREAM_PROJECTILE:
				{
					ReplicatedStreamProjectile shot;
					if (ReadStreamProjectileEvent(events[i], shot))
					{
						// The projectile comes with a snapshot that may arrive a little later.
						shot.localFrame = TheGameLogic->getFrame();
						m_pendingStreamProjectiles.push_back(shot);
					}
					break;
				}
				case ENGINE_EVENT_SELECTION:
				{
					// The object comes with a snapshot that may arrive a little later.
					PendingSelection selection;
					if (ReadSelectionEvent(events[i], selection.objectID))
					{
						selection.localFrame = TheGameLogic->getFrame();
						if (!selectForPlayer(selection.objectID))
							m_pendingSelections.push_back(selection);
					}
					break;
				}
				case ENGINE_EVENT_FORMATION:
				{
					UnsignedInt id;
					Bool formed;
					if (ReadFormationEvent(events[i], id, formed))
					{
						if (formed)
							m_formed.insert(static_cast<ObjectID>(id));
						else
							m_formed.erase(static_cast<ObjectID>(id));
						showFormation(static_cast<ObjectID>(id), formed);
					}
					break;
				}
				case ENGINE_EVENT_EXPLORED:
				{
					ExploredRows rows;
					if (!m_settings.spectator && ReadExploredEvent(events[i], rows))
						applyExplored(rows);
					break;
				}
				case ENGINE_EVENT_GROUP:
				{
					ReplicatedGroup group;
					if (!m_settings.spectator && ReadGroupEvent(events[i], group))
						applyGroup(group);
					break;
				}
				case ENGINE_EVENT_ANIMATION:
				{
					// The model conditions of the animation come with a snapshot, maybe a little later (timeAnimations).
					ReplicatedAnimation animation;
					if (ReadAnimationEvent(events[i], animation))
					{
						animation.localFrame = TheGameLogic->getFrame();
						m_pendingAnimations.push_back(animation);
					}
					break;
				}
				case ENGINE_EVENT_LOCKON:
				{
					// The jet may come with a snapshot a little later; the lock-on starts on it then (moveLockons).
					UnsignedInt id;
					UnsignedInt frames;
					if (!ReadLockonEvent(events[i], id, frames))
						break;
					if (frames != 0)
					{
						Lockon& lockon = m_lockons[static_cast<ObjectID>(id)];
						lockon.localFrame = TheGameLogic->getFrame();
						lockon.frames = frames;
						lockon.started = FALSE;
						break;
					}
					JetAIUpdate* jet = jetOf(static_cast<ObjectID>(id));
					if (jet != nullptr)
						jet->friend_setLockonOnClient(0);
					m_lockons.erase(static_cast<ObjectID>(id));
					break;
				}
				case ENGINE_EVENT_FLASH:
				{
					ReplicatedFlash flash;
					Object* object = ReadFlashEvent(events[i], flash) ? TheGameLogic->findObjectByID(static_cast<ObjectID>(flash.objectID)) : nullptr;
					if (object != nullptr && object->getDrawable() != nullptr)
						object->getDrawable()->flashAsSelected(flash.hasColor ? &flash.color : nullptr);
					break;
				}
				case ENGINE_EVENT_OBJECT_LOOK:
				{
					ReplicatedObjectLook look;
					if (ReadObjectLookEvent(events[i], look))
					{
						look.localFrame = TheGameLogic->getFrame();
						if (!PlayReplicatedObjectLook(look))
							m_pendingLooks.push_back(look);
					}
					break;
				}
				case ENGINE_EVENT_GARRISON_GUN:
				{
					ReplicatedGarrisonGun gun;
					if (ReadGarrisonGunEvent(events[i], gun))
						showGarrisonGun(gun);
					break;
				}
				case ENGINE_EVENT_PLAYER_TABLE:
				{
					// The server tells the frame the game started on: a client that joined again counts from it too.
					uint32_t start = 0;
					const std::vector<AsciiString> before = m_serverPlayerNames;
					if (ReadPlayerTableEvent(events[i], m_serverPlayerNames, start) && start != 0)
						m_gameStartViewFrame = start;
					// TheSuperHackers @bugfix tedovichka 05/11/2026 Other names give every object the owner they name:
					// an object kept the owner of the table it came with, the neutral player's for a table that had
					// none of the players of the game, without a color on the unit or the radar.
					if (m_serverPlayerNames != before)
						reapplyOwners();
					break;
				}
				case ENGINE_EVENT_PLAYER_STATS:
				{
					// The numbers of every player, for the list of a spectator (InGameUI), from the server: the client
					// runs the logic of no player and has none of them.
					std::vector<ReplicatedPlayerStats> stats;
					if (!ReadPlayerStatsEvent(events[i], stats))
					{
						AuthorityLog("the numbers of the players for a spectator came unreadable, %u bytes", static_cast<unsigned>(events[i].size()));
						break;
					}
					// The log says, at first and when it changes, how many of them are players here: the list shows those.
					Int mapped = 0;
					for (size_t s = 0; s < stats.size(); ++s)
					{
						if (findLocalPlayer(stats[s].playerIndex) != nullptr)
							++mapped;
						else if (mapped != m_playerStatsMapped && s < 4)
							AuthorityLog("  player %d of the server, \"%s\" in its table, is no player here", stats[s].playerIndex,
								static_cast<size_t>(stats[s].playerIndex) < m_serverPlayerNames.size() ? m_serverPlayerNames[stats[s].playerIndex].str() : "");
					}
					if (mapped != m_playerStatsMapped)
					{
						AuthorityLog("the numbers of %u players for the list of a spectator, %d of them players here (table of %u)",
							static_cast<unsigned>(stats.size()), mapped, static_cast<unsigned>(m_serverPlayerNames.size()));
						if (mapped < static_cast<Int>(stats.size()))
						{
							AsciiString here;
							AsciiString there;
							for (Int p = 0; p < ThePlayerList->getPlayerCount() && p < 24; ++p)
							{
								const Player* local = ThePlayerList->getNthPlayer(p);
								here.concat(local != nullptr ? TheNameKeyGenerator->keyToName(local->getPlayerNameKey()).str() : "-");
								here.concat(" ");
							}
							for (size_t n = 0; n < m_serverPlayerNames.size() && n < 24; ++n)
							{
								there.concat(m_serverPlayerNames[n].isEmpty() ? "-" : m_serverPlayerNames[n].str());
								there.concat(" ");
							}
							AuthorityLog("  the players here: %s", here.str());
							AuthorityLog("  the table of the server: %s", there.str());
						}
						m_playerStatsMapped = mapped;
					}
					// The money of each player, which the control bar shows when the spectator watches him: the client keeps
					// the money the players started with, it runs the logic of none of them.
					for (size_t s = 0; s < stats.size(); ++s)
					{
						Player* player = findLocalPlayer(stats[s].playerIndex);
						if (player != nullptr && player != ThePlayerList->getLocalPlayer())
							setMoney(*player, stats[s].money);
					}
					m_playerStats.swap(stats);
					break;
				}
				case ENGINE_EVENT_PLAYER_STATE:
				{
					UnsignedInt money;
					Bool hasRadar;
					Int moneyEarned;
					if (ReadPlayerStateEvent(events[i], money, hasRadar, moneyEarned))
					{
						setLocalMoney(money);
						setLocalRadar(hasRadar);
					}
					break;
				}
				case ENGINE_EVENT_AUDIO:
				{
					ReplicatedAudioEvent audio;
					if (ReadAudioEvent(events[i], audio))
						playAudio(audio);
					break;
				}
				case ENGINE_EVENT_SUPERWEAPON:
				{
					ReplicatedSuperweapon superweapon;
					if (ReadSuperweaponEvent(events[i], superweapon))
						applySuperweapon(superweapon);
					break;
				}
				case ENGINE_EVENT_SPECIAL_POWER_LAUNCH:
				{
					Int playerIndex;
					AsciiString powerName;
					if (ReadSpecialPowerLaunchEvent(events[i], playerIndex, powerName))
					{
						const SpecialPowerTemplate* power = TheSpecialPowerStore->findSpecialPowerTemplate(powerName);
						Player* owner = findLocalPlayer(playerIndex);
						if (power != nullptr && owner != nullptr)
							SpecialPowerModule::announceLaunch(power->getSpecialPowerType(), owner);
					}
					break;
				}
				case ENGINE_EVENT_RADIUS_DECAL:
				{
					ReplicatedRadiusDecal decal;
					if (ReadRadiusDecalEvent(events[i], decal))
						playRadiusDecal(decal);
					break;
				}
				case ENGINE_EVENT_PLAYER_UPGRADES:
				{
					// The progress of the local player brings its own, with what is in production.
					Int serverIndex = -1;
					std::vector<const UpgradeTemplate*> complete;
					Player* player = nullptr;
					if (ReadPlayerUpgradesEvent(events[i], serverIndex, complete) && (player = findLocalPlayer(serverIndex)) != nullptr
						&& player != ThePlayerList->getLocalPlayer())
						ApplyPlayerUpgrades(*player, complete);
					break;
				}
				case ENGINE_EVENT_SCRIPT_UI:
				{
					ReplicatedScriptUI ui;
					if (ReadScriptUIEvent(events[i], ui))
						ApplyScriptUI(ui);
					break;
				}
				case ENGINE_EVENT_SCRIPT_COMMANDS:
					ApplyScriptCommandsEvent(events[i]);
					break;
				case ENGINE_EVENT_MAP_BOUNDARY:
				{
					Int boundary;
					if (ReadMapBoundaryEvent(events[i], boundary))
						setMapBoundary(boundary);
					break;
				}
				case ENGINE_EVENT_PLAYBACK:
				{
					ReplicatedPlayback playback;
					if (ReadPlaybackEvent(events[i], playback))
					{
						if (!m_hasPlayback)
							AuthorityLog("the broadcast is the playback of a replay of %u logic frames%s", static_cast<unsigned>(playback.length),
								playback.canGoBack ? ", which goes back too" : "");
						m_playback = playback;
						m_hasPlayback = true;
					}
					break;
				}
				case ENGINE_EVENT_FLOATING_TEXT:
				{
					ReplicatedFloatingText text;
					if (ReadFloatingTextEvent(events[i], text) && TheInGameUI != nullptr)
						TheInGameUI->addFloatingText(text.text, &text.position, text.color);
					break;
				}
				case ENGINE_EVENT_WORLD_ANIMATION:
				{
					ReplicatedWorldAnimation animation;
					if (ReadWorldAnimationEvent(events[i], animation))
						PlayReplicatedWorldAnimation(animation);
					break;
				}
				case ENGINE_EVENT_AUDIO_STOP:
				{
					UnsignedInt handle;
					if (ReadAudioStopEvent(events[i], handle))
					{
						const std::map<UnsignedInt, AudioHandle>::iterator it = m_loopingSounds.find(handle);
						if (it != m_loopingSounds.end())
						{
							TheAudio->removeAudioEvent(it->second);
							m_loopingSounds.erase(it);
						}
					}
					break;
				}
				case ENGINE_EVENT_OWNED_OBJECT:
				{
					ReplicatedOwnedObject owned;
					if (ReadOwnedObjectEvent(events[i], owned))
					{
						owned.localFrame = TheGameLogic->getFrame();
						const ObjectID id = static_cast<ObjectID>(owned.objectID);
						if (m_owned.find(id) != m_owned.end())
							m_ownedKnown.insert(id);
						m_owned[id] = owned;
						m_ownedDirty.insert(id);
						++m_privateUpdates;
					}
					break;
				}
				case ENGINE_EVENT_PLAYER_PROGRESS:
				{
					if (ReadPlayerProgressEvent(events[i], m_progress))
					{
						// The first progress brings what the player had already, as after a rejoin.
						ApplyPlayerProgress(*ThePlayerList->getLocalPlayer(), m_progress, m_hasProgress);
						m_hasProgress = true;
						++m_privateUpdates;
					}
					break;
				}
				case ENGINE_EVENT_LOGIC_PARTICLES:
				{
					ReplicatedLogicParticles particles;
					if (ReadLogicParticlesEvent(events[i], particles) && !PlayReplicatedLogicParticles(particles, m_logicParticles))
					{
						// The object comes with a snapshot that may arrive a little later.
						particles.localFrame = TheGameLogic->getFrame();
						m_pendingLogicParticles.push_back(particles);
					}
					break;
				}
				case ENGINE_EVENT_SCORCH:
				{
					ReplicatedScorch scorch;
					if (ReadScorchEvent(events[i], scorch))
						TheGameClient->addScorch(&scorch.position, scorch.radius, static_cast<Scorches>(scorch.type));
					break;
				}
				case ENGINE_EVENT_NOTICE:
				{
					ReplicatedNotice notice;
					if (ReadNoticeEvent(events[i], notice))
						showNotice(notice);
					break;
				}
				case ENGINE_EVENT_STEALTH_REVEALED:
				{
					ReplicatedStealthRevealed revealed;
					if (ReadStealthRevealedEvent(events[i], revealed))
						showStealthRevealed(revealed);
					break;
				}
				case ENGINE_EVENT_ATTACHED_PARTICLES:
				{
					ReplicatedAttachedParticles particles;
					if (ReadAttachedParticlesEvent(events[i], particles) && !PlayReplicatedAttachedParticles(particles))
					{
						// The object comes with a snapshot that may arrive a little later.
						particles.localFrame = TheGameLogic->getFrame();
						m_pendingParticles.push_back(particles);
					}
					break;
				}
				case ENGINE_EVENT_LASER:
				{
					ReplicatedLaserEvent laser;
					if (ReadLaserEvent(events[i], laser))
					{
						// The beam object usually comes with the next snapshot.
						laser.localFrame = TheGameLogic->getFrame();
						if (!PlayReplicatedLaserEvent(laser))
							m_pendingLasers.push_back(laser);
					}
					break;
				}
				case ENGINE_EVENT_BEAM:
				{
					ReplicatedBeamEvent beam;
					if (ReadBeamEvent(events[i], beam))
						playBeam(beam);
					break;
				}
				case ENGINE_EVENT_PAUSE:
				{
					ReplicatedPause pause;
					if (ReadPauseEvent(events[i], pause))
						showPause(pause);
					break;
				}
				case ENGINE_EVENT_GAME_RESULT:
				{
					UnsignedInt64 defeated;
					UnsignedInt64 victorious;
					Bool gameOver;
					if (ReadGameResultEvent(events[i], defeated, victorious, gameOver))
						applyGameResult(defeated, victorious, gameOver);
					break;
				}
				case ENGINE_EVENT_FX:
				{
					ReplicatedFXEvent fx;
					if (ReadFXEvent(events[i], fx))
					{
						PlayReplicatedFXEvent(fx);
						++m_effectsPlayed;
					}
					break;
				}
				default:
					break;
			}
		}
	}

	Player* findLocalPlayer(Int serverPlayerIndex) const
	{
		if (serverPlayerIndex < 0 || static_cast<size_t>(serverPlayerIndex) >= m_serverPlayerNames.size())
			return nullptr;
		const AsciiString& name = m_serverPlayerNames[static_cast<size_t>(serverPlayerIndex)];
		if (name.isEmpty())
			return nullptr;
		return ThePlayerList->findPlayerWithNameKey(TheNameKeyGenerator->nameToKey(name));
	}

	void setLocalMoney(UnsignedInt money)
	{
		setMoney(*ThePlayerList->getLocalPlayer(), money);
	}

	static void setMoney(Player& player, UnsignedInt money)
	{
		Money* had = player.getMoney();
		const UnsignedInt current = had->countMoney();
		if (money > current)
			had->deposit(money - current, FALSE, FALSE);
		else if (money < current)
			had->withdraw(current - money, FALSE);
	}

	// The border of the map that the scripts of the server switched to. As ScriptActions::doBorderSwitch: the permanent
	// reveal of the whole map of a spectator or a defeated player does not survive the switch, so it is undone and made
	// again; so is the radar that they have on, which the new map of the radar (Radar::newMap) turns off.
	// TerrainLogic::setActiveBoundary has the camera keep to the new border.
	void setMapBoundary(Int boundary)
	{
		if (TheTerrainLogic == nullptr || ThePartitionManager == nullptr || boundary == TheTerrainLogic->getActiveBoundary())
			return;
		Player* local = ThePlayerList->getLocalPlayer();
		const bool revealed = local != nullptr && (m_settings.spectator || m_revealedAfterDefeat);
		Region3D before;
		TheTerrainLogic->getExtent(&before);
		// What the server shows for good goes with the cells of the old border: it sends those of the new one.
		if (local != nullptr && m_explored.size() == static_cast<size_t>(ThePartitionManager->getCellCountX()) * static_cast<size_t>(ThePartitionManager->getCellCountY()))
		{
			ExploredWorld world(local->getPlayerIndex());
			for (size_t cell = 0; cell < m_explored.size(); ++cell)
				if (m_explored[cell] == EXPLORED_CELL_SHOWN)
					world.hide(cell);
		}
		m_explored.clear();
		if (revealed)
			ThePartitionManager->undoRevealMapForPlayerPermanently(local->getPlayerIndex());
		TheTerrainLogic->setActiveBoundary(boundary);
		// The switch made the partition anew, as start() found it.
		ThePartitionManager->setCollisionsEnabled(FALSE);
		ThePartitionManager->setFoggedStructuresKnown(TRUE);
		if (revealed)
		{
			ThePartitionManager->revealMapForPlayerPermanently(local->getPlayerIndex());
			TheRadar->forceOn(local->getPlayerIndex(), TRUE);
		}
		ThePartitionManager->refreshShroudForLocalPlayer();
		Region3D extent;
		TheTerrainLogic->getExtent(&extent);
		AuthorityLog("the border of the map is %d of the server's %d, %.0f x %.0f", TheTerrainLogic->getActiveBoundary(), boundary,
			extent.hi.x - extent.lo.x, extent.hi.y - extent.lo.y);
		// The old border held the camera away from a base outside it, at its own edge: it looks at the base now.
		const Object* base = m_shown ? localBase() : nullptr;
		if (base != nullptr && !before.containsWithin(base->getPosition()->asCoord2D()))
			lookAtLocalBase();
	}

	/// The shroud of the local player, for applyExploredRows: what the server explored or shows is looked at or shrouded as the
	/// scripts of the map do (PartitionManager::revealMapForPlayer), a cell at a time.
	class ExploredWorld
	{
	public:
		explicit ExploredWorld(Int playerIndex) : m_playerIndex(playerIndex), m_width(static_cast<size_t>(ThePartitionManager->getCellCountX())) {}

		void explore(size_t cell)
		{
			PartitionCell* at = cellAt(cell);
			if (at->getShroudStatusForPlayer(m_playerIndex) != CELLSHROUD_SHROUDED)
				return;
			at->addLooker(m_playerIndex);
			at->removeLooker(m_playerIndex);
		}
		bool isExplored(size_t cell) const { return cellAt(cell)->getShroudStatusForPlayer(m_playerIndex) != CELLSHROUD_SHROUDED; }
		void show(size_t cell) { cellAt(cell)->addLooker(m_playerIndex); }
		void hide(size_t cell) { cellAt(cell)->removeLooker(m_playerIndex); }
		void cover(size_t cell)
		{
			PartitionCell* at = cellAt(cell);
			at->addShrouder(m_playerIndex);
			at->removeShrouder(m_playerIndex);
		}

	private:
		PartitionCell* cellAt(size_t cell) const
		{
			return ThePartitionManager->getCellAt(static_cast<Int>(cell % m_width), static_cast<Int>(cell / m_width));
		}

		Int m_playerIndex;
		size_t m_width;
	};

	// What the player explored of the map, as the server knows it: what his units saw before this client joined, and what the
	// scripts of the map or a crate revealed.
	void applyExplored(const ExploredRows& rows)
	{
		const Player* local = ThePlayerList->getLocalPlayer();
		if (local == nullptr || TheTerrainLogic == nullptr || ThePartitionManager == nullptr
			|| static_cast<Int>(rows.boundary) != TheTerrainLogic->getActiveBoundary() || static_cast<Int>(rows.width) != ThePartitionManager->getCellCountX())
			return;
		const size_t cells = static_cast<size_t>(rows.width) * static_cast<size_t>(ThePartitionManager->getCellCountY());
		ExploredWorld world(local->getPlayerIndex());
		if (m_explored.size() != cells)
			startExplored(world, cells, m_explored);
		const size_t first = static_cast<size_t>(rows.firstRow) * rows.width;
		if (first + rows.cells.size() <= cells && std::equal(rows.cells.begin(), rows.cells.end(), m_explored.begin() + static_cast<std::ptrdiff_t>(first)))
			return;
		// Held open for all of the cells, the picture of the radar's shroud is not locked again for each.
		TheRadar->beginSetShroudLevel();
		const size_t changed = applyExploredRows(world, m_explored, rows);
		TheRadar->endSetShroudLevel();
		if (!m_exploredLogged)
		{
			m_exploredLogged = true;
			AuthorityLog("the server sends what the player explored: %u cells of the first rows, of %u by %d", static_cast<unsigned>(changed),
				static_cast<unsigned>(rows.width), ThePartitionManager->getCellCountY());
		}
	}

	// A group of Ctrl and a number, as the server has it. A unit whose snapshot is still on its way joins it as it is made
	// (m_groupOfComing).
	void applyGroup(const ReplicatedGroup& group)
	{
		Player* local = ThePlayerList->getLocalPlayer();
		Squad* squad = local != nullptr ? local->getHotkeySquad(group.group) : nullptr;
		// A group that the player made while the client connected again goes to the server only now: it stays.
		if (squad == nullptr || (m_groupsMadeAway >> group.group & 1) != 0)
			return;
		if (group.first)
		{
			squad->clearSquad();
			forgetComingOfGroup(group.group);
		}
		for (size_t i = 0; i < group.objects.size(); ++i)
		{
			const ObjectID id = static_cast<ObjectID>(group.objects[i]);
			Object* object = TheGameLogic->findObjectByID(id);
			// The world that the client loaded may have another object of that id until the first view.
			if (object == nullptr || object->isDestroyed() || object->getControllingPlayer() != local)
			{
				m_groupOfComing[id] = group.group;
				continue;
			}
			const Int in = local->getSquadNumberForObject(object);
			if (in >= 0 && in < NUM_HOTKEY_SQUADS && (m_groupsMadeAway >> in & 1) != 0)
				continue;
			local->removeObjectFromHotkeySquad(object);
			squad->addObject(object);
		}
		if (!group.objects.empty())
			AuthorityLog("group %d has %u units, %u of them still to come", group.group, static_cast<unsigned>(group.objects.size()),
				static_cast<unsigned>(m_groupOfComing.size()));
	}

	void forgetComingOfGroup(Int group)
	{
		for (std::map<ObjectID, Int>::iterator it = m_groupOfComing.begin(); it != m_groupOfComing.end();)
		{
			if (it->second == group)
				m_groupOfComing.erase(it++);
			else
				++it;
		}
	}

	// The radar follows the server. The client's own radar buildings may not have run their
	// upgrades, so the client adds one radar source of its own while the server says so.
	void setLocalRadar(Bool hasRadar)
	{
		const bool serverRadar = hasRadar != FALSE;
		if (!m_radarKnown || serverRadar != m_serverRadar)
			AuthorityLog(serverRadar ? "the server granted radar" : "the server removed radar");
		m_radarKnown = true;
		m_serverRadar = serverRadar;
		enforceRadar();
	}

	// Objects of the puppet world add and remove radar by themselves, like after an upgrade,
	// so the client corrects the radar until it is what the server says.
	void enforceRadar()
	{
		if (!m_radarKnown)
			return;
		Player* player = ThePlayerList->getLocalPlayer();
		if (m_serverRadar)
		{
			if (m_radarDisabledByServer)
			{
				player->enableRadar();
				m_radarDisabledByServer = false;
			}
			if (!player->hasRadar())
			{
				player->addRadar(TRUE);
				++m_radarAdded;
			}
		}
		else
		{
			while (m_radarAdded > 0 && player->hasRadar())
			{
				player->removeRadar(TRUE);
				--m_radarAdded;
			}
			if (player->hasRadar() && !m_radarDisabledByServer)
			{
				player->disableRadar();
				m_radarDisabledByServer = true;
			}
		}
	}

	// The letter beside the selected units of a formation (Drawable::drawUIText) asks only whether they have a formation.
	// A unit whose snapshot is still on its way gets it as it is made (m_formed).
	void showFormation(ObjectID id, Bool formed)
	{
		Object* object = TheGameLogic->findObjectByID(id);
		if (object != nullptr)
			object->setFormationID(formed ? static_cast<FormationID>(NO_FORMATION_ID + 1) : NO_FORMATION_ID);
	}

	// Production queues, upgrades and special power timers of the player's own objects,
	// applied once the object exists.
	void applyPrivateState()
	{
		for (std::set<ObjectID>::iterator it = m_ownedDirty.begin(); it != m_ownedDirty.end();)
		{
			const std::map<ObjectID, ReplicatedOwnedObject>::const_iterator owned = m_owned.find(*it);
			Object* object = TheGameLogic->findObjectByID(*it);
			if (owned == m_owned.end())
			{
				m_ownedDirty.erase(it++);
				continue;
			}
			if (object == nullptr || object->isDestroyed())
			{
				++it; // The snapshot that creates it is still on its way.
				continue;
			}
			// The first private state of an object brings what it had already.
			if (ApplyOwnedObject(*object, owned->second, m_ownedKnown.count(*it) != 0))
				TheControlBar->markUIDirty();
			m_ownedDirty.erase(it++);
		}
		// The interface reads the progress before the next picture smooths it: a number that the server is behind of, for one
		// frame, is a countdown that goes back and on again.
		smoothProgress(0.0f);

		if (m_hasProgress)
			ApplyPlayerPower(*ThePlayerList->getLocalPlayer(), m_progress);
		enforceRadar();
		timeOrders();

		for (size_t i = 0; i < m_pendingLogicParticles.size();)
		{
			const bool expired = TheGameLogic->getFrame() > m_pendingLogicParticles[i].localFrame + LOGICFRAMES_PER_SECOND;
			if (expired || PlayReplicatedLogicParticles(m_pendingLogicParticles[i], m_logicParticles))
			{
				m_pendingLogicParticles[i] = m_pendingLogicParticles.back();
				m_pendingLogicParticles.pop_back();
			}
			else
				++i;
		}

		for (size_t i = 0; i < m_pendingParticles.size();)
		{
			const bool expired = TheGameLogic->getFrame() > m_pendingParticles[i].localFrame + LOGICFRAMES_PER_SECOND;
			if (expired || PlayReplicatedAttachedParticles(m_pendingParticles[i]))
			{
				m_pendingParticles[i] = m_pendingParticles.back();
				m_pendingParticles.pop_back();
			}
			else
				++i;
		}

		for (size_t i = 0; i < m_pendingLooks.size();)
		{
			const bool expired = TheGameLogic->getFrame() > m_pendingLooks[i].localFrame + LOGICFRAMES_PER_SECOND;
			if (expired || PlayReplicatedObjectLook(m_pendingLooks[i]))
				m_pendingLooks.erase(m_pendingLooks.begin() + static_cast<std::ptrdiff_t>(i));
			else
				++i;
		}

		for (size_t i = 0; i < m_pendingLasers.size();)
		{
			const bool expired = TheGameLogic->getFrame() > m_pendingLasers[i].localFrame + LOGICFRAMES_PER_SECOND;
			if (expired || PlayReplicatedLaserEvent(m_pendingLasers[i]))
			{
				m_pendingLasers[i] = m_pendingLasers.back();
				m_pendingLasers.pop_back();
			}
			else
				++i;
		}

		// In the order of the shots of each stream: a hole of the line breaks it where the target changed.
		std::set<UnsignedInt> waitingStreams;
		for (std::deque<ReplicatedStreamProjectile>::iterator it = m_pendingStreamProjectiles.begin(); it != m_pendingStreamProjectiles.end();)
		{
			const bool expired = TheGameLogic->getFrame() > it->localFrame + LOGICFRAMES_PER_SECOND;
			if (expired || (waitingStreams.count(it->streamID) == 0 && PlayReplicatedStreamProjectile(*it)))
				it = m_pendingStreamProjectiles.erase(it);
			else
			{
				waitingStreams.insert(it->streamID);
				++it;
			}
		}

		for (size_t i = 0; i < m_pendingSelections.size();)
		{
			const bool expired = TheGameLogic->getFrame() > m_pendingSelections[i].localFrame + LOGICFRAMES_PER_SECOND;
			if (expired || selectForPlayer(m_pendingSelections[i].objectID))
			{
				m_pendingSelections[i] = m_pendingSelections.back();
				m_pendingSelections.pop_back();
			}
			else
				++i;
		}
	}

	// The clock of a production and a structure that rises move with every drawing, as in the game, not only when a
	// value of the server comes: the progress of a production a few times a second, a construction in whole percent.
	// Presentation only: the client's logic does not run, and the next value of the server sets them right.
	void smoothProgress(Real phase)
	{
		const double frame = static_cast<double>(TheGameLogic->getFrame()) + static_cast<double>(phase);
		for (std::map<EntityId, ProgressSmoother>::iterator it = m_constructionShown.begin(); it != m_constructionShown.end();)
		{
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first));
			if (object == nullptr || object->isDestroyed())
			{
				m_constructionShown.erase(it++);
				continue;
			}
			object->setConstructionPercent(it->second.shown(frame));
			++it;
		}

		std::map<std::pair<ObjectID, Int>, ProgressSmoother> shown;
		for (std::map<ObjectID, ReplicatedOwnedObject>::const_iterator owned = m_owned.begin(); owned != m_owned.end(); ++owned)
		{
			if (owned->second.queue.empty())
				continue;
			if (m_ownedDirty.count(owned->first) != 0)
			{
				// The queue waits to be written into its producer: what was shown of it goes on after that.
				for (std::map<std::pair<ObjectID, Int>, ProgressSmoother>::const_iterator it = m_productionShown.lower_bound(std::make_pair(owned->first, INT_MIN));
					it != m_productionShown.end() && it->first.first == owned->first; ++it)
					shown.insert(*it);
				continue;
			}
			Object* object = TheGameLogic->findObjectByID(owned->first);
			ProductionUpdateInterface* production = object != nullptr && !object->isDestroyed() ? object->getProductionUpdateInterface() : nullptr;
			if (production == nullptr)
				continue;
			std::vector<ReplicatedProductionEntry> queue = owned->second.queue;
			for (size_t i = 0; i < queue.size(); ++i)
			{
				// Every upgrade in a queue has the production id 0.
				const std::pair<ObjectID, Int> key(owned->first, queue[i].upgrade != nullptr
					? -1 - static_cast<Int>(queue[i].upgrade->getUpgradeNameKey()) : static_cast<Int>(queue[i].productionID));
				ProgressSmoother& smoother = shown[key];
				const std::map<std::pair<ObjectID, Int>, ProgressSmoother>::const_iterator before = m_productionShown.find(key);
				if (before != m_productionShown.end())
					smoother = before->second;
				smoother.set(queue[i].percentComplete, owned->second.localFrame);
				queue[i].percentComplete = smoother.shown(frame);
			}
			production->friend_setReplicatedQueue(&queue[0], static_cast<Int>(queue.size()));
		}
		m_productionShown.swap(shown);
	}

	// What the logic of a game does on the screen of the player when it selects an object for them,
	// like a Spectre Gunship as it comes: the object joins what the player selected. The server
	// selected it for the player too, unless a selection that the player made since replaced it there:
	// the player adds it, so that the server selects what the screen shows. False while the object
	// has not come yet.
	Bool selectForPlayer(UnsignedInt objectID)
	{
		Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(objectID));
		if (object == nullptr || object->isDestroyed())
			return FALSE;
		Drawable* drawable = object->getDrawable();
		if (drawable == nullptr || !object->isLocallyControlled() || object->isEffectivelyDead())
			return TRUE;
		if (!drawable->isSelected())
		{
			TheInGameUI->selectDrawable(drawable);
			GameMessage* msg = TheMessageStream->appendMessage(GameMessage::MSG_CREATE_SELECTED_GROUP_NO_SOUND);
			msg->appendBooleanArgument(FALSE);
			msg->appendObjectIDArgument(object->getID());
		}
		return TRUE;
	}

	// TheSuperHackers @bugfix tedovichka 09/11/2026 A beam that the logic of the server made as a drawable with no
	// object, like the beams of the Particle Uplink Cannon: the client makes the drawable of the same template and
	// inits, narrows and destroys it as the logic did there, so the beam widens and narrows as in the game.
	void playBeam(const ReplicatedBeamEvent& beam)
	{
		static NameKeyType key_LaserUpdate = NAMEKEY("LaserUpdate");
		std::map<UnsignedInt, DrawableID>::iterator known = m_beams.find(beam.beamID);
		Drawable* drawable = known != m_beams.end() ? TheGameClient->findDrawableByID(known->second) : nullptr;
		if (beam.action == ReplicatedBeamEvent::BEAM_END)
		{
			if (drawable != nullptr)
				TheGameClient->destroyDrawable(drawable);
			if (known != m_beams.end())
				m_beams.erase(known);
			return;
		}
		if (beam.action == ReplicatedBeamEvent::BEAM_START && drawable == nullptr)
		{
			const ThingTemplate* tmpl = TheThingFactory->findTemplate(beam.templateName);
			drawable = tmpl != nullptr ? TheThingFactory->newDrawable(tmpl) : nullptr;
			if (drawable == nullptr)
				return;
			m_beams[beam.beamID] = drawable->getID();
		}
		if (drawable == nullptr)
			return;
		LaserUpdate* update = static_cast<LaserUpdate*>(drawable->findClientUpdateModule(key_LaserUpdate));
		if (update == nullptr)
			return;
		if (beam.action == ReplicatedBeamEvent::BEAM_DECAY)
		{
			update->setDecayFrames(static_cast<UnsignedInt>(std::max<Int>(beam.frames, 0)));
		}
		else
		{
			update->initLaser(nullptr, nullptr, &beam.start, &beam.end, AsciiString::TheEmptyString,
				beam.action == ReplicatedBeamEvent::BEAM_START ? beam.frames : 0);
		}
	}

	void showGarrisonGun(const ReplicatedGarrisonGun& event)
	{
		std::map<UnsignedInt, GarrisonGun>::iterator known = m_garrisonGuns.find(event.gunID);
		Drawable* gun = known != m_garrisonGuns.end() ? TheGameClient->findDrawableByID(known->second.gun) : nullptr;
		if (event.gone)
		{
			if (gun != nullptr)
				TheGameClient->destroyDrawable(gun);
			if (known != m_garrisonGuns.end())
				m_garrisonGuns.erase(known);
			return;
		}
		if (gun == nullptr)
		{
			static const ThingTemplate* const barrel = TheThingFactory->findTemplate("GarrisonGun");
			const Object* building = TheGameLogic->findObjectByID(static_cast<ObjectID>(event.buildingID));
			gun = barrel != nullptr && building != nullptr ? TheThingFactory->newDrawable(barrel) : nullptr;
			if (gun == nullptr)
				return;
			if (building->getDrawable() != nullptr)
				gun->setFullyObscuredByShroud(building->getDrawable()->getFullyObscuredByShroud());
			const GarrisonGun entry = { gun->getID(), building->getID() };
			m_garrisonGuns[event.gunID] = entry;
		}
		gun->setPosition(&event.position);
		gun->setOrientation(event.angle);
		if (event.firing)
			gun->setModelConditionState(MODELCONDITION_FIRING_A);
		else
			gun->clearModelConditionState(MODELCONDITION_FIRING_A);
	}

	/// The guns of a building that the player sees no more: the server does not tell when they go.
	void dropGarrisonGuns()
	{
		const Player* local = ThePlayerList->getLocalPlayer();
		for (std::map<UnsignedInt, GarrisonGun>::iterator it = m_garrisonGuns.begin(); it != m_garrisonGuns.end();)
		{
			const Object* building = TheGameLogic->findObjectByID(it->second.building);
			if (building != nullptr && !building->isEffectivelyDead() && building->getShroudedStatus(local->getPlayerIndex()) <= OBJECTSHROUD_PARTIAL_CLEAR)
			{
				++it;
				continue;
			}
			Drawable* gun = TheGameClient->findDrawableByID(it->second.gun);
			if (gun != nullptr)
				TheGameClient->destroyDrawable(gun);
			m_garrisonGuns.erase(it++);
		}
	}

	// The victory conditions run on the server. The client shows their result with the same
	// windows that the multiplayer scripts use, and those windows end the game by their timers.
	void applyGameResult(UnsignedInt64 defeated, UnsignedInt64 victorious, Bool gameOver)
	{
		const Player* local = ThePlayerList->getLocalPlayer();
		const UnsignedInt64 newlyDefeated = defeated & ~m_defeatedPlayers;
		m_defeatedPlayers = defeated;
		m_victoriousPlayers = victorious;
		m_gameOver = gameOver != FALSE;
		bool localDefeated = false;
		bool localVictorious = false;
		for (Int i = 0; i < 64; ++i)
		{
			const UnsignedInt64 bit = static_cast<UnsignedInt64>(1) << i;
			if (((defeated | victorious) & bit) == 0)
				continue;
			Player* player = findLocalPlayer(i);
			if (player == nullptr)
				continue;
			if ((defeated & bit) != 0 && player == local)
				localDefeated = true;
			if ((victorious & bit) != 0 && player == local)
				localVictorious = true;
			if ((newlyDefeated & bit) != 0)
			{
				TheInGameUI->message("GUI:PlayerHasBeenDefeated", player->getPlayerDisplayName().str());
				static AudioEventRTS defeatSound("GUIMessageReceived");
				TheAudio->addAudioEvent(&defeatSound);
				AuthorityLog("player %d was defeated", i);
			}
		}

		if (localDefeated && !m_revealedAfterDefeat)
		{
			// A defeated player watches the rest of the game. The server already sends everything.
			ThePartitionManager->revealMapForPlayerPermanently(local->getPlayerIndex());
			TheRadar->forceOn(local->getPlayerIndex(), TRUE);
			m_revealedAfterDefeat = true;
		}

		if (gameOver && !m_resultShown)
		{
			// TheSuperHackers @feature tedovichka 22/12/2026 The spectator of a playback that goes back stays in the game at its end.
			if (!m_hasPlayback || !m_playback.canGoBack)
				beginEndOfGame(localVictorious ? ScriptAction::VICTORY : ScriptAction::DEFEAT);
			m_resultShown = true;
			AuthorityLog("the game is over, %s", localVictorious ? "victory" : "defeat");
		}
		else if (!gameOver && localDefeated && !m_localDefeatShown)
		{
			beginEndOfGame(ScriptAction::LOCALDEFEAT);
			m_localDefeatShown = true;
		}
	}

	// The end of the game for the player, as the multiplayer scripts of a normal game play it, which
	// run on the server for its own local player only: the music of the end at once; then the voice,
	// and the cheer of a victory; the window of the result after six seconds; silence after the
	// music of a defeat. An observer, who has no faction, sees the window at once.
	void beginEndOfGame(ScriptAction::ScriptActionType action)
	{
		const Player* local = ThePlayerList->getLocalPlayer();
		const AsciiString side = local != nullptr ? local->getSide() : AsciiString::TheEmptyString;
		const char* track = nullptr;
		const char* voice = nullptr;
		const Bool victory = action == ScriptAction::VICTORY;
		if (side.startsWith("America"))
		{
			track = victory ? "End_USA" : "End_USA_Failure";
			voice = victory ? "EvaUSA_Victory" : "EvaUSA_Defeat";
		}
		else if (side.startsWith("China"))
		{
			track = victory ? "End_Chi" : "End_Chi_Failure";
			voice = victory ? "EvaChina_Victory" : "EvaChina_Defeat";
		}
		else if (side.startsWith("GLA"))
		{
			track = victory ? "End_GLA" : "End_GLA_Failure";
			voice = victory ? "EvaGLA_Victory" : "EvaGLA_Defeat";
		}
		if (track == nullptr)
		{
			runScriptAction(action);
			return;
		}
		m_endOfGame = EndOfGame();
		m_endOfGame.start = TheGameLogic->getFrame();
		m_endOfGame.action = action;
		m_endOfGame.track = track;
		m_endOfGame.voice = voice;
		// As ScriptActions::doMusicTrackChange(), with the fades of the scripts.
		TheAudio->removeAudioEvent(AHSV_StopTheMusicFade);
		AudioEventRTS music(m_endOfGame.track);
		music.setShouldFade(TRUE);
		music.setPlayerIndex(local->getPlayerIndex());
		TheAudio->addAudioEvent(&music);
	}

	static void playScriptSound(const char* name)
	{
		// As ScriptActions::doPlaySoundEffect().
		AudioEventRTS sound(name);
		sound.setIsLogicalAudio(true);
		sound.setPlayerIndex(ThePlayerList->getLocalPlayer()->getPlayerIndex());
		TheAudio->addAudioEvent(&sound);
	}

	void updateEndOfGame()
	{
		if (m_endOfGame.start == 0)
			return;
		const Bool victory = m_endOfGame.action == ScriptAction::VICTORY;
		const UnsignedInt elapsed = TheGameLogic->getFrame() - m_endOfGame.start;
		const UnsignedInt voiceAt = (victory ? 4 : 5) * LOGICFRAMES_PER_SECOND;
		if (!m_endOfGame.voicePlayed && elapsed >= voiceAt)
		{
			playScriptSound(m_endOfGame.voice.str());
			m_endOfGame.voicePlayed = true;
		}
		if (victory && !m_endOfGame.cheered && elapsed >= 5 * LOGICFRAMES_PER_SECOND)
		{
			playScriptSound("UI_AllCheerSound");
			m_endOfGame.cheered = true;
		}
		if (!m_endOfGame.shown && elapsed >= 6 * LOGICFRAMES_PER_SECOND)
		{
			runScriptAction(m_endOfGame.action);
			m_endOfGame.shown = true;
		}
		if (!victory && !m_endOfGame.silenced && TheAudio->hasMusicTrackCompleted(m_endOfGame.track, 1))
		{
			TheAudio->removeAudioEvent(AHSV_StopTheMusicFade);
			AudioEventRTS silence("Game_Silent");
			silence.setShouldFade(TRUE);
			silence.setPlayerIndex(ThePlayerList->getLocalPlayer()->getPlayerIndex());
			TheAudio->addAudioEvent(&silence);
			m_endOfGame.silenced = true;
		}
	}

	// The server waits for players who lost the connection. The world stands still meanwhile, and
	// orders given during the pause are not carried out. The page of the lobby shows the waiting
	// players with their time and takes the votes; without the lobby, a line of text tells.
	void showPause(const ReplicatedPause& pause)
	{
		const UnsignedInt now = TheGameLogic->getFrame();
		// A player asks for a pause: everybody hears of it, and agrees in the menu of the match.
		if (pause.requestedBy >= 0 && pause.requestedBy != m_pauseRequestedBy)
		{
			Player* asking = findLocalPlayer(pause.requestedBy);
			// Yellow, apart from the chat: it waits for an answer.
			RGBColor yellow;
			yellow.red = 0.95f;
			yellow.green = 0.79f;
			yellow.blue = 0.30f;
			TheInGameUI->messageColor(&yellow, UnicodeString(commandersText(CT_PAUSE_ASKED)),
				asking != nullptr ? asking->getPlayerDisplayName().str() : commandersText(CT_SOMEONE));
			AuthorityLog("player %d asks for a pause", pause.requestedBy);
		}
		m_pauseRequestedBy = pause.requestedBy;
		// TheSuperHackers @feature tedovichka 21/12/2026 A player asks to save and exit: everybody hears of it, and agrees in the
		// menu of the match.
		if (pause.saveExitBy >= 0 && pause.saveExitBy != m_saveExitBy)
		{
			Player* asking = findLocalPlayer(pause.saveExitBy);
			RGBColor yellow;
			yellow.red = 0.95f;
			yellow.green = 0.79f;
			yellow.blue = 0.30f;
			TheInGameUI->messageColor(&yellow, UnicodeString(commandersText(CT_SAVE_EXIT_ASKED)),
				asking != nullptr ? asking->getPlayerDisplayName().str() : commandersText(CT_SOMEONE));
			AuthorityLog("player %d asks to save and exit", pause.saveExitBy);
		}
		m_saveExitBy = pause.saveExitBy;
		if (!pause.isPaused())
		{
			if (m_paused)
			{
				TheInGameUI->message(UnicodeString(commandersText(CT_GAME_GOES_ON)));
				AuthorityLog("the game goes on");
			}
			m_paused = false;
			// The lobby keeps the pause that is asked for in the menu of the match.
			LobbyFrontend::showWaiting(pause.isShown() ? describePause(pause) : AsciiString::TheEmptyString);
			return;
		}
		const bool first = !m_paused;
		m_paused = true;
		if (first)
			AuthorityLog("the game is paused, waiting for %u players", static_cast<unsigned>(pause.waiting.size()));
		if (LobbyFrontend::isActive())
		{
			LobbyFrontend::showWaiting(describePause(pause));
			return;
		}
		if (!first && now < m_pauseShownAt + LOGICFRAMES_PER_SECOND * 15)
			return;
		m_pauseShownAt = now;
		if (pause.waiting.empty())
		{
			UnicodeString text;
			if (soloMatch())
				text = UnicodeString(commandersText(CT_PAUSED_SOLO));
			else
				text.format(commandersText(CT_PAUSED), pause.pauseSecondsLeft);
			TheInGameUI->message(text);
			return;
		}
		UnicodeString names;
		UnsignedInt seconds = 0;
		for (size_t i = 0; i < pause.waiting.size(); ++i)
		{
			seconds = std::max(seconds, pause.waiting[i].secondsLeft);
			Player* player = findLocalPlayer(pause.waiting[i].playerIndex);
			if (player == nullptr)
				continue;
			if (!names.isEmpty())
				names.concat(L", ");
			names.concat(player->getPlayerDisplayName());
		}
		UnicodeString text;
		text.format(commandersText(CT_PAUSED_WAITING), names.str(), seconds);
		TheInGameUI->message(text);
	}

	// The server player index of the player of this client, or -1 for a spectator.
	Int localServerPlayerIndex() const
	{
		const Player* local = ThePlayerList->getLocalPlayer();
		for (size_t i = 0; i < m_serverPlayerNames.size(); ++i)
			if (local != nullptr && findLocalPlayer(static_cast<Int>(i)) == local)
				return static_cast<Int>(i);
		return -1;
	}

	// TheSuperHackers @feature tedovichka 19/12/2026 One human against computer players, as the server counts the humans
	// of the match (its join tokens, MatchWaits::setSolo): his pause lasts until he goes on, and its seconds are how long the
	// server keeps the match at most, a day, not a time to count down.
	static bool soloMatch()
	{
		Int humans = 0;
		for (Int slot = 0; TheGameInfo != nullptr && slot < MAX_SLOTS; ++slot)
		{
			const GameSlot* gameSlot = TheGameInfo->getConstSlot(slot);
			if (gameSlot != nullptr && gameSlot->isHuman())
				++humans;
		}
		return humans == 1;
	}

	static UnsignedInt countBits(UnsignedInt64 mask)
	{
		UnsignedInt count = 0;
		for (; mask != 0; mask &= mask - 1)
			++count;
		return count;
	}

	// The waiting players for the page of the lobby, as LobbyFrontend.h describes message 12.
	AsciiString describePause(const ReplicatedPause& pause) const
	{
		const Int me = localServerPlayerIndex();
		const UnsignedInt64 myBit = me >= 0 && me < 64 ? static_cast<UnsignedInt64>(1) << me : 0;
		bool meWaited = false;
		AsciiString lines;
		for (size_t i = 0; i < pause.waiting.size(); ++i)
		{
			const ReplicatedPause::Waiting& waiting = pause.waiting[i];
			meWaited |= waiting.playerIndex == me;
			Player* player = findLocalPlayer(waiting.playerIndex);
			AsciiString name = player != nullptr ? Utf8(player->getPlayerDisplayName()) : AsciiString("?");
			for (Int c = 0; c < name.getLength(); ++c)
				if (name.getCharAt(c) == '\t' || name.getCharAt(c) == '\n')
					name = AsciiString("?");
			const UnsignedInt color = player != nullptr ? static_cast<UnsignedInt>(player->getPlayerColor()) & 0xFFFFFF : 0x8A95A3;
			const Int mine = ((waiting.kickVoters & myBit) != 0 ? 1 : 0) | ((waiting.waitVoters & myBit) != 0 ? 2 : 0);
			AsciiString line;
			line.format("%d\t%u\t%u\t%u\t%u\t%d\t%u\t%u\t#%06X\t%s\n", waiting.playerIndex, waiting.secondsLeft, countBits(waiting.kickVoters),
				countBits(waiting.waitVoters), waiting.votesNeeded, mine, waiting.waitNeeded, waiting.waitedSeconds, color, name.str());
			lines.concat(line);
		}
		AsciiString text;
		text.format("vote=%d\n", me >= 0 && !meWaited ? 1 : 0);
		text.concat(lines);
		// The pause asked for, and the pause agreed to: the player who asked, the time, the votes, the own one.
		if (pause.requestedBy >= 0)
		{
			Player* asking = findLocalPlayer(pause.requestedBy);
			AsciiString line;
			line.format("request=%d\t%u\t%u\t%u\t%d\t%s\n", pause.requestedBy, pause.requestSecondsLeft, countBits(pause.requestVoters),
				pause.requestNeeded, (pause.requestVoters & myBit) != 0 ? 1 : 0, asking != nullptr ? Utf8(asking->getPlayerDisplayName()).str() : "?");
			text.concat(line);
		}
		// The save and exit asked for: as the pause asked for. Pages before it skip the line.
		if (pause.saveExitBy >= 0)
		{
			Player* asking = findLocalPlayer(pause.saveExitBy);
			AsciiString line;
			line.format("saveexit=%d\t%u\t%u\t%u\t%d\t%s\n", pause.saveExitBy, pause.saveExitSecondsLeft, countBits(pause.saveExitVoters),
				pause.saveExitNeeded, (pause.saveExitVoters & myBit) != 0 ? 1 : 0, asking != nullptr ? Utf8(asking->getPlayerDisplayName()).str() : "?");
			text.concat(line);
		}
		if (pause.pauseSecondsLeft > 0)
		{
			Player* asking = findLocalPlayer(pause.pausedBy);
			AsciiString line;
			line.format("paused=%d\t%u\t%u\t%u\t%d\t%s\n", pause.pausedBy, pause.pauseSecondsLeft, countBits(pause.resumeVoters),
				pause.resumeNeeded, (pause.resumeVoters & myBit) != 0 ? 1 : 0, asking != nullptr ? Utf8(asking->getPlayerDisplayName()).str() : "?");
			text.concat(line);
			// The page shows no countdown for the pause of a solo match. Pages before it skip the line.
			if (soloMatch())
				text.concat("solo=1\n");
		}
		return text;
	}

	// TheSuperHackers @bugfix tedovichka 03/11/2026 The names for the pages of the lobby in UTF-8, which
	// translate writes. Off Windows WideCharToMultiByte is wcstombs (wchar_compat.h), which wrote ? for
	// every character beyond Latin-1, as for Russian names.
	static AsciiString Utf8(const UnicodeString& text)
	{
		AsciiString bytes;
		bytes.translate(text);
		return bytes;
	}

public:
	// A vote of the player about a waiting player or about a pause, which the server takes before the game logic.
	void vote(EngineVote kind, Int serverPlayerIndex)
	{
		static const char* const kinds[] = { "kick", "wait for", "pause, asked by", "go on, paused by", "save the game, by", "save and exit, by" };
		AuthorityLog("the player votes to %s player %d", kind >= 0 && kind < static_cast<Int>(sizeof(kinds) / sizeof(kinds[0])) ? kinds[kind] : "?",
			serverPlayerIndex);
		m_link->queueCommand(MakeVoteCommand(kind, serverPlayerIndex));
	}

private:
	static void runScriptAction(ScriptAction::ScriptActionType type)
	{
		if (TheScriptActions == nullptr)
			return;
		ScriptAction* action = newInstance(ScriptAction)(type);
		TheScriptActions->executeAction(action);
		deleteInstance(action);
	}

	void playAudio(const ReplicatedAudioEvent& audio)
	{
		AudioEventRTS event(audio.name);
		if (audio.hasObject && TheGameLogic->findObjectByID(static_cast<ObjectID>(audio.objectID)) != nullptr)
			event.setObjectID(static_cast<ObjectID>(audio.objectID));
		else if (audio.hasPosition)
			event.setPosition(&audio.position);
		if (audio.playerIndex >= 0)
		{
			const Player* player = findLocalPlayer(audio.playerIndex);
			if (player == nullptr)
				return;
			event.setPlayerIndex(player->getPlayerIndex());
		}
		const AudioHandle handle = TheAudio->addAudioEvent(&event);
		// A looping sound plays until the server stops it.
		if (audio.handle != 0 && handle >= AHSV_FirstHandle)
			m_loopingSounds[audio.handle] = handle;
		if (handle >= AHSV_FirstHandle)
			++m_soundsPlayed;
		else if (handle == AHSV_NotForLocal)
			++m_soundsNotForLocal;
		else if (handle == AHSV_NoSound)
			++m_soundsCulled; // Too far from the camera, too many at once, or the sound type is off
		else if (handle == AHSV_Muted)
			++m_soundsMuted;
		else
			++m_soundsFailed;
	}

	// Makes the local objects exactly what the server sent: nothing more, nothing less.
	// A view that is not complete yet lacks objects that are still on their way. The objects of the
	// map loaded here stay until then, only those that the view had and lost are destroyed.
	void matchWorldToView(const EntityMap& view, bool complete)
	{
		// TheSuperHackers @performance tedovichka 09/11/2026 Each entity of the view by its id, for the walk of the
		// objects below: the view is a sorted vector, and a search of it for each of the 7,000 objects of the benchmark
		// of a game server took a dozen steps over entries of a hundred bytes. The ids are those of the objects of the
		// server, which count up from 1; a view with a greater id than an index this size holds is searched as before.
		const bool indexed = !view.empty() && (view.end() - 1)->first < MAX_VIEW_INDEX;
		if (indexed)
		{
			if (m_viewIndex.size() <= (view.end() - 1)->first)
				m_viewIndex.resize((view.end() - 1)->first + 1, 0);
			uint32_t at = 0;
			for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
				m_viewIndex[it->first] = ++at;
		}
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			if (object->isDestroyed())
				continue;
			const EntityId objectId = static_cast<EntityId>(object->getID());
			EntityMap::const_iterator it = view.end();
			if (!indexed)
				it = view.find(objectId);
			else if (objectId < m_viewIndex.size() && m_viewIndex[objectId] != 0)
				it = view.begin() + (m_viewIndex[objectId] - 1);
			const bool missing = it == view.end() && (complete || m_applied.count(objectId) != 0);
			if (missing || (it != view.end() && it->second.templateId != object->getTemplate()->getTemplateID()))
			{
				// The player always sees their own objects: one that is gone died, in the frame in which
				// the server removed it, so its death never showed. The game announces it all the same.
				if (missing && complete && !object->isEffectivelyDead() && object->getContainedBy() == nullptr)
					announceLoss(*object);
				// A rider of a unit's mode that died at once outside, unseen: his unit is not scuttled.
				ContainerWorld riders(m_applied);
				NetAuthority::releaseVanishedRider(riders, *object);
				TheGameLogic->destroyObject(object);
				m_applied.erase(static_cast<EntityId>(object->getID()));
				m_owned.erase(object->getID());
				m_ownedDirty.erase(object->getID());
				m_formed.erase(object->getID());
			}
		}
		if (indexed)
		{
			for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
				m_viewIndex[it->first] = 0;
		}

		std::vector<ObjectID> beacons;
		for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
		{
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first));
			if (object != nullptr)
				continue; // A destroyed object frees its id next frame.
			object = createObject(it->first, it->second);
			if (object == nullptr)
				continue;
			if (m_snapshots > 1 && IsBeacon(*object))
				beacons.push_back(object->getID());
			m_applied.erase(it->first);
			if (m_owned.count(static_cast<ObjectID>(it->first)) != 0)
				m_ownedDirty.insert(static_cast<ObjectID>(it->first));
			if (m_formed.count(static_cast<ObjectID>(it->first)) != 0)
				showFormation(static_cast<ObjectID>(it->first), TRUE);
			const std::map<ObjectID, Int>::iterator coming = m_groupOfComing.find(static_cast<ObjectID>(it->first));
			if (coming != m_groupOfComing.end())
			{
				ThePlayerList->getLocalPlayer()->getHotkeySquad(coming->second)->addObject(object);
				m_groupOfComing.erase(coming);
			}
		}

		// Containers can come later in the view than their riders, so this runs once all exist.
		ContainerWorld containers(m_applied);
		NetAuthority::applyContainers(containers, view);

		for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
		{
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first));
			if (object != nullptr && !object->isDestroyed())
				applyState(*object, it->first, it->second);
		}

		// A new object stands at the corner of the map until its state places it.
		for (size_t i = 0; i < beacons.size(); ++i)
		{
			const Object* beacon = TheGameLogic->findObjectByID(beacons[i]);
			if (beacon != nullptr)
				announceBeacon(*beacon);
		}
	}

	// Compares the world with the view of the server that plays. The server logs the report, with a
	// hash of the view that tells whether the view itself arrived as the server sent it.
	void checkSync()
	{
		// The view that plays, which the world matches: the server keeps the views it sent for a while, and
		// hashes their states with the tracks, as they came.
		const EntityMap& view = m_link->getView();
		SyncReport report;
		report.snapshotSequence = m_link->getViewSequence();
		report.viewHash = hashView(m_link->getSnapshotView());
		report.viewSize = static_cast<uint32_t>(m_link->getSnapshotView().size());
		report.viewComplete = m_link->isViewComplete();
		// The report carries a few examples to the server; the log gets a few of each kind.
		std::vector<std::pair<SyncDifferenceKind, EntityId> > logged;
		const auto note = [&report, &logged](SyncDifferenceKind kind, EntityId id, const Object* object)
		{
			++report.counts[kind];
			if (report.counts[kind] <= 4)
				logged.push_back(std::make_pair(kind, id));
			if (report.examples.size() >= MAX_SYNC_EXAMPLES)
				return;
			SyncDifference difference;
			difference.id = id;
			difference.kind = kind;
			if (object != nullptr)
			{
				difference.templateId = object->getTemplate()->getTemplateID();
				difference.owner = static_cast<uint8_t>(object->getControllingPlayer() != nullptr ? object->getControllingPlayer()->getPlayerIndex() : 0);
				difference.x = quantizePosition(object->getPosition()->x);
				difference.y = quantizePosition(object->getPosition()->y);
				const BodyModuleInterface* body = object->getBodyModule();
				difference.health = body != nullptr ? quantizeHealth(body->getHealth(), body->getMaxHealth()) : 0;
			}
			report.examples.push_back(difference);
		};

		for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
		{
			const EntityState& state = it->second;
			const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first));
			if (object == nullptr || object->isDestroyed())
			{
				note(SYNC_MISSING, it->first, nullptr);
				continue;
			}
			if (static_cast<uint32_t>(object->getTemplate()->getTemplateID()) != state.templateId)
			{
				note(SYNC_TEMPLATE, it->first, object);
				continue;
			}
			const Player* owner = findLocalPlayer(state.owner);
			if (owner == nullptr)
				owner = ThePlayerList->getNeutralPlayer();
			if (object->getControllingPlayer() != owner)
				note(SYNC_OWNER, it->first, object);
			// Riders follow their container, but those at the stations of a garrison stand where the server has them.
			if ((state.container == 0 && object->getContainedBy() == nullptr) || standsAtGarrisonStation(*object))
			{
				const Real dx = object->getPosition()->x - dequantizePosition(state.x);
				const Real dy = object->getPosition()->y - dequantizePosition(state.y);
				if (dx * dx + dy * dy > SYNC_POSITION_TOLERANCE * SYNC_POSITION_TOLERANCE)
					note(SYNC_POSITION, it->first, object);
			}
			const BodyModuleInterface* body = object->getBodyModule();
			if (body != nullptr && state.health != 0 && body->getMaxHealth() > 0.0f)
			{
				const Int health = quantizeHealth(body->getHealth(), body->getMaxHealth());
				if (std::abs(health - static_cast<Int>(state.health)) > SYNC_HEALTH_TOLERANCE)
					note(SYNC_HEALTH, it->first, object);
			}
		}
		if (report.viewComplete)
		{
			for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
			{
				if (!object->isDestroyed() && object->getID() < LOCAL_OBJECT_ID_BASE && view.count(static_cast<EntityId>(object->getID())) == 0)
					note(SYNC_EXTRA, static_cast<EntityId>(object->getID()), object);
			}
		}

		m_link->sendSyncReport(report);
		if (report.getDifferenceCount() == 0)
			return;
		AuthorityLog("SYNC frame %u, snapshot %u with %u objects%s: %u missing, %u extra, %u template, %u owner, %u position, %u health",
			static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(report.snapshotSequence), static_cast<unsigned>(report.viewSize),
			report.viewComplete ? "" : " (incomplete)", report.counts[SYNC_MISSING], report.counts[SYNC_EXTRA], report.counts[SYNC_TEMPLATE],
			report.counts[SYNC_OWNER], report.counts[SYNC_POSITION], report.counts[SYNC_HEALTH]);
		// A few of each kind, with what the view says of them, to find why.
		static const char* const kinds[SYNC_KIND_COUNT] = { "missing", "extra", "template", "owner", "position", "health" };
		for (int kind = 0; kind < SYNC_KIND_COUNT; ++kind)
		{
			std::string line;
			for (size_t i = 0; i < logged.size(); ++i)
			{
				if (logged[i].first != kind)
					continue;
				const EntityId id = logged[i].second;
				const EntityMap::const_iterator it = view.find(id);
				const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(id));
				const BodyModuleInterface* body = object != nullptr ? object->getBodyModule() : nullptr;
				const Int health = body != nullptr && body->getMaxHealth() > 0.0f ? quantizeHealth(body->getHealth(), body->getMaxHealth()) : -1;
				const ThingTemplate* thing = it != view.end() ? TheThingFactory->findByTemplateID(static_cast<UnsignedShort>(it->second.templateId)) : nullptr;
				char text[256];
				if (it != view.end())
					std::snprintf(text, sizeof(text), " %u %s (template %u) health %u/%d container %u status %08x construction %u%s;", static_cast<unsigned>(id),
						thing != nullptr ? thing->getName().str() : "?", static_cast<unsigned>(it->second.templateId), static_cast<unsigned>(it->second.health), static_cast<int>(health),
						static_cast<unsigned>(it->second.container), static_cast<unsigned>(it->second.publicStatus),
						static_cast<unsigned>(it->second.construction), object == nullptr ? "" : object->isDestroyed() ? " destroyed here" : "");
				else
					std::snprintf(text, sizeof(text), " %u %s;", static_cast<unsigned>(id), object != nullptr ? object->getTemplate()->getName().str() : "?");
				line += text;
			}
			if (!line.empty())
				AuthorityLog("  %s:%s", kinds[kind], line.c_str());
		}
	}

	// The client's side of NetAuthority::applyContainers, which puts a rider into its container or takes it out, like
	// the server did. The container then hides it, and its control bar lists it, so the player can unload it.
	struct ContainerWorld
	{
		explicit ContainerWorld(AppliedStates& applied) : m_applied(applied) {}

		Object* find(EntityId id) const
		{
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(id));
			return object != nullptr && !object->isDestroyed() ? object : nullptr;
		}

		Object* containerOf(Object& object) const { return object.getContainedBy(); }
		EntityId idOf(Object& object) const { return static_cast<EntityId>(object.getID()); }
		bool hasContain(Object& object) const { return object.getContain() != nullptr; }

		bool isRiderChange(Object& container) const
		{
#if RTS_ZEROHOUR
			return container.getContain()->isRiderChangeContain();
#else
			(void)container;
			return false;
#endif
		}

		void remove(Object& container, Object& rider, bool swap)
		{
			ContainModuleInterface* contain = container.getContain();
#if RTS_ZEROHOUR
			// A bike whose rider gets out is scuttled: unselectable from then on, a status that no snapshot carries.
			// A swap of riders (a Rebel or Jarmen Kell on a Combat Cycle) does not scuttle it.
			RiderChangeContain* swapping = swap ? static_cast<RiderChangeContain*>(contain) : nullptr;
			if (swapping != nullptr)
				swapping->friend_setSwappingRider(TRUE);
			contain->removeFromContain(&rider, FALSE);
			if (swapping != nullptr)
				swapping->friend_setSwappingRider(FALSE);
#else
			(void)swap;
			contain->removeFromContain(&rider, FALSE);
#endif
		}

		// Held, a rider who got off kept the command bar greyed out.
		void release(Object& rider) { rider.clearDisabled(DISABLED_HELD); }

		void add(Object& container, Object& rider)
		{
			// The server sends the sound of the rider getting in; the container would play it again.
			ContainModuleInterface* contain = container.getContain();
			contain->enableLoadSounds(FALSE);
			contain->addToContain(&rider);
			contain->enableLoadSounds(TRUE);
		}

		// Everything is applied again: the container changed the rider's position and visibility.
		void changed(EntityId id) { m_applied.erase(id); }

		AppliedStates& m_applied;
	};

	Object* createObject(EntityId id, const EntityState& state)
	{
		const ThingTemplate* thing = TheThingFactory->findByTemplateID(static_cast<UnsignedShort>(state.templateId));
		if (thing == nullptr)
			return nullptr;
		Team* team = teamOf(state.owner);
		if (team == nullptr)
			return nullptr;

		// The object takes the id of the server. Objects that its creation spawns are local and
		// disappear with the next snapshot, because the server's view does not contain them.
		const ObjectID localCounter = TheGameLogic->getObjectIDCounter();
		TheGameLogic->setObjectIDCounter(static_cast<ObjectID>(id));
		Object* object = TheThingFactory->newObject(thing, team, MAKE_OBJECT_STATUS_MASK(OBJECT_STATUS_NO_COLLISIONS));
		TheGameLogic->setObjectIDCounter(localCounter);
		if (object != nullptr)
			trackLogicEffects(*object);
		return object;
	}

	Team* teamOf(uint8_t serverOwner) const
	{
		Player* player = findLocalPlayer(serverOwner);
		if (player == nullptr)
			player = ThePlayerList->getNeutralPlayer();
		return player != nullptr ? player->getDefaultTeam() : nullptr;
	}

	/// The owner of every object again, by the player table as it is now.
	void reapplyOwners()
	{
		for (AppliedStates::const_iterator it = m_applied.begin(); it != m_applied.end(); ++it)
		{
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first));
			if (object == nullptr || object->isDestroyed())
				continue;
			Team* team = teamOf(it->second.owner);
			if (team != nullptr && team != object->getTeam())
				object->setTeam(team);
		}
	}

	// TheSuperHackers @bugfix tedovichka 09/11/2026 A rider that a garrison keeps at one of its stations without enclosing it, like
	// a soldier of a Fire Base (GarrisonContain, IsEnclosingContainer = No), who stands at a STATION bone of the base, at a corner,
	// 7 below its ground. The garrison puts its riders there in its update alone (positionObjectsAtStationGarrisonPoints): when
	// one gets in, redeployOccupants only picks his station, the next update moves him there and keeps him there every frame.
	// The client runs no update, so the soldiers stayed where they were when they got in: they hung in the air
	// instead of taking their places. The position of the server is where the update put the rider: the client takes it, as
	// for an object outside.
	static Bool standsAtGarrisonStation(const Object& rider)
	{
		const Object* container = rider.getContainedBy();
		const ContainModuleInterface* contain = container != nullptr ? container->getContain() : nullptr;
		return contain != nullptr && contain->isGarrisonable() && !contain->isEnclosingContainerFor(&rider);
	}

	void applyState(Object& object, EntityId id, const EntityState& state)
	{
		AppliedStates::iterator appliedIt = m_applied.find(id);
		const bool isNew = appliedIt == m_applied.end();
		// Most objects of a view are as the last view had them: nothing to apply, nothing to copy.
		if (!isNew && appliedIt->second == state)
			return;
		const EntityState previous = isNew ? EntityState() : appliedIt->second;
		const uint32_t changed = isNew ? static_cast<uint32_t>(ENTITY_FIELD_ALL) : getChangedFields(previous, state);
		if (changed == 0)
			return;

		// The order matters. Status and construction come before health: a structure under
		// construction has little health, and only the construction status keeps the body from
		// setting it on fire like a badly damaged one. Veterancy changes the maximum health, so it
		// also comes before health. Model conditions come last, so the server's flags win over
		// what the local body derived from its health.
		if (changed & ENTITY_FIELD_OWNER)
		{
			Team* team = teamOf(state.owner);
			if (team != nullptr && team != object.getTeam())
				object.setTeam(team);
		}
		// Before all that the drawable shows: a unit that comes into view disguised gets the drawable of its disguise
		// at once, and the status, the look and the model conditions below go to that one.
		if ((changed & ENTITY_FIELD_DETAIL) && object.isKindOf(KINDOF_DISGUISER))
			applyDisguise(object, state, isNew);
		const Bool wasUnderConstruction = object.getStatusBits().test(OBJECT_STATUS_UNDER_CONSTRUCTION);
		const Bool wasDead = object.isEffectivelyDead();
		if (changed & ENTITY_FIELD_STATUS)
			ApplyPublicStatus(object, isNew ? 0u : previous.publicStatus, state.publicStatus);
		// A unit of the player that comes dead was made and killed within the frame, like the rangers
		// that leave a destroyed command center of a defeated player; the game announces it as well.
		if (!wasDead && object.isEffectivelyDead())
		{
			announceLoss(object);
			startCollapse(object);
		}
		if (changed & ENTITY_FIELD_CONSTRUCTION)
		{
			object.setConstructionPercent(state.construction == CONSTRUCTION_DONE ? CONSTRUCTION_COMPLETE : static_cast<Real>(state.construction));
			if (state.construction == CONSTRUCTION_DONE)
				m_constructionShown.erase(id);
			else
				m_constructionShown[id].set(static_cast<float>(state.construction), TheGameLogic->getFrame());
		}
		if (changed & ENTITY_FIELD_DETAIL)
		{
			ApplyEntityDetail(object, state.detail);
			if (IsSlaveWithWeapon(object))
				m_masters[object.getID()] = static_cast<ObjectID>(state.detail);
		}
		if (changed & ENTITY_FIELD_VISION_SPIED)
			object.friend_setReplicatedVisionSpied(static_cast<PlayerMaskType>(state.visionSpiedBy));
		// The vision that the logic of the server gives the object: the client runs no updates. A
		// new range looks around again.
		if (changed & ENTITY_FIELD_SHROUD_RANGE)
			object.setShroudClearingRange(static_cast<Real>(state.shroudRange));
		// How the logic of the server made it look: hidden, shadows, tint, decal.
		if (changed & ENTITY_FIELD_LOOK)
			ApplyDrawableLook(object, state.look, previous.look);
		// A structure under construction only sees itself. The dozer on the server refreshes the
		// vision when the structure is done, so here the arrival of that status refreshes it. A
		// new object looks around once it gets its position below.
		if (!isNew && wasUnderConstruction != object.getStatusBits().test(OBJECT_STATUS_UNDER_CONSTRUCTION))
		{
			object.handlePartitionCellMaintenance();
			if (wasUnderConstruction && !object.isEffectivelyDead())
				announceConstruction(object);
		}
		// A container places its riders itself, except a garrison that keeps them at its stations (standsAtGarrisonStation).
		if ((changed & ENTITY_FIELD_POSITION) && (object.getContainedBy() == nullptr || standsAtGarrisonStation(object)))
		{
			Coord3D position;
			position.x = dequantizePosition(state.x);
			position.y = dequantizePosition(state.y);
			position.z = dequantizePosition(state.z);
			const Coord3D from = *object.getPosition();
			object.setPosition(&position);
			// A rider is put at its station, it does not walk there.
			if (!isNew && object.getContainedBy() == nullptr)
				updateVelocity(object, id, from, position, state);
		}
		if (changed & (ENTITY_FIELD_ORIENTATION | ENTITY_FIELD_TILT))
		{
			const Real before = object.getOrientation();
			object.setOrientation(dequantizeAngle(state.orientation));
			if (!isNew)
				updateTurning(object, id, before);
			// The server's pitch and roll on top, in the order the server reads them back.
			if (state.pitch != 0 || state.roll != 0)
			{
				Matrix3D transform = *object.getTransformMatrix();
				transform.Rotate_Y(-dequantizeAngle(state.pitch));
				transform.Rotate_X(dequantizeAngle(state.roll));
				object.setTransformMatrix(&transform);
			}
		}
		if (changed & (ENTITY_FIELD_TURRET | ENTITY_FIELD_TURRET_PITCH))
		{
			AIUpdateInterface* ai = object.getAI();
			if (ai != nullptr)
				ai->friend_setReplicatedTurretAngle(TURRET_MAIN, dequantizeAngle(state.turretAngle), dequantizeAngle(state.turretPitch));
		}
		if (changed & ENTITY_FIELD_VETERANCY)
		{
			// A promotion shows its chevron animation, like on the server; the first state only sets the rank.
			ExperienceTracker* experience = object.getExperienceTracker();
			if (experience != nullptr)
				experience->setVeterancyLevel(static_cast<VeterancyLevel>(state.veterancy), !isNew && state.veterancy > previous.veterancy);
		}
		if (changed & (ENTITY_FIELD_HEALTH | ENTITY_FIELD_VETERANCY))
		{
			const BodyDamageType before = object.getBodyModule() != nullptr ? object.getBodyModule()->getDamageState() : BODY_PRISTINE;
			applyHealth(object, state.health);
			showDamageState(object, before, state.health == 0 && (changed & ENTITY_FIELD_HEALTH) ? BODY_RUBBLE
				: object.getBodyModule() != nullptr ? object.getBodyModule()->getDamageState() : BODY_PRISTINE, isNew);
		}
		// Damage that the server dealt to an own object warns the player like the logic does: a radar
		// ping, "unit under attack" or "our base is under attack". The radar keeps them apart in time.
		if (!isNew && (changed & ENTITY_FIELD_HEALTH) && state.health < previous.health && state.health > 0
			&& object.friend_getRadarData() != nullptr && object.isLocallyControlled() && !object.isEffectivelyDead() && !object.isKindOf(KINDOF_NO_ATTACK_WARNING)
			&& !object.getStatusBits().test(OBJECT_STATUS_UNDER_CONSTRUCTION))
			TheRadar->tryUnderAttackEvent(&object);

		// Repairs and other healing on the server show the healing icon. Construction raises the
		// health of a structure too, but without the icon, as on the server.
		if (!isNew && (changed & ENTITY_FIELD_HEALTH) && state.health > previous.health
			&& !object.getStatusBits().test(OBJECT_STATUS_UNDER_CONSTRUCTION) && object.getBodyModule() != nullptr)
			object.getBodyModule()->friend_setReplicatedHealing();
		if (changed & ENTITY_FIELD_MODEL_CONDITION)
		{
			Drawable* drawable = object.getDrawable();
			if (drawable != nullptr)
				applyModelConditions(*drawable, state);
			ApplyHordeDecalSize(object, state.publicStatus);
			ApplyProjectileClips(object, state.publicStatus);
		}
		// A new shot since the last state: the muzzle flash and the recoil of the barrel, after the
		// model conditions, which choose the barrels. No FXList: the effects of the shot come as events.
		if (!isNew && (changed & ENTITY_FIELD_SHOT) && state.shot != 0)
		{
			Drawable* drawable = object.getDrawable();
			const Int slot = (state.shot >> 8) & 3;
			if (drawable != nullptr && slot < WEAPONSLOT_COUNT)
			{
				const WeaponSlotType weaponSlot = static_cast<WeaponSlotType>(slot);
				Int barrel = (state.shot >> 10) & 63;
				if (barrel >= drawable->getBarrelCount(weaponSlot))
					barrel = 0;
				drawable->handleWeaponFireFX(weaponSlot, barrel, nullptr, 0.0f, 0.0f, 0.0f, nullptr, 0.0f);
			}
		}

		m_applied[id] = state;
	}

	// Treads, wheels, walking and suspension follow the physics velocity, which never changes on a
	// client that does not simulate. It comes from how far the object moved since its last position.
	void updateVelocity(Object& object, EntityId id, const Coord3D& from, const Coord3D& to, const EntityState& state)
	{
		PhysicsBehavior* physics = object.getPhysics();
		if (physics == nullptr)
			return;
		const UnsignedInt now = TheGameLogic->getFrame();
		Motion& motion = m_motion[id];
		const UnsignedInt elapsed = motion.frame != 0 && now > motion.frame ? now - motion.frame : 1;
		const Real frames = static_cast<Real>(elapsed < 4 ? elapsed : 4);
		Coord3D velocity;
		velocity.x = (to.x - from.x) / frames;
		velocity.y = (to.y - from.y) / frames;
		velocity.z = (to.z - from.z) / frames;
		// The rates of the track are how fast the object truly went when the server started it. The steps
		// between frames are rounded to the steps of a position and jump where a new track starts, and as
		// a change of the speed they rocked the suspension of a tank that drives smoothly.
		if (state.velocityX != 0 || state.velocityY != 0 || state.velocityZ != 0)
		{
			const Real perFrame = 1.0f / (static_cast<Real>(MOTION_RATE_STEPS) * POSITION_STEPS_PER_UNIT);
			velocity.x = static_cast<Real>(state.velocityX) * perFrame;
			velocity.y = static_cast<Real>(state.velocityY) * perFrame;
			velocity.z = static_cast<Real>(state.velocityZ) * perFrame;
		}
		// A jump far beyond any unit's speed is a teleport, like leaving a tunnel, not motion.
		if (velocity.x * velocity.x + velocity.y * velocity.y > MAX_REPLICATED_SPEED * MAX_REPLICATED_SPEED)
			velocity.zero();
		physics->friend_setReplicatedVelocity(velocity);
		// A unit that moves drives itself; a turn shows when its orientation arrives, right after.
		const Bool motive = object.getAI() != nullptr && velocity.x * velocity.x + velocity.y * velocity.y > MOTIVE_SPEED * MOTIVE_SPEED;
		physics->friend_setReplicatedMotion(motive, TURN_NONE);
		motion.frame = now;
	}

	// The locomotor of the server tells the physics that a moving unit turns. Here a turn is a change of
	// its orientation while it moves, faster than the slightest steering.
	void updateTurning(Object& object, EntityId id, Real before)
	{
		PhysicsBehavior* physics = object.getPhysics();
		std::map<EntityId, Motion>::const_iterator motion = m_motion.find(id);
		if (physics == nullptr || motion == m_motion.end() || motion->second.frame != TheGameLogic->getFrame() || !physics->isMotive())
			return;
		Real delta = object.getOrientation() - before;
		while (delta > PI)
			delta -= 2.0f * PI;
		while (delta < -PI)
			delta += 2.0f * PI;
		if (std::fabs(delta) > TURN_ANGLE_PER_FRAME)
			physics->friend_setReplicatedMotion(TRUE, delta > 0.0f ? TURN_POSITIVE : TURN_NEGATIVE);
	}

	// Updates of the logic whose effects are for the eyes only: the logic of a game runs them on every
	// machine, and the client runs no updates. It runs their effects here, once a frame, as the logic
	// would: the particle systems at the bones, like the flames that a Dragon Tank shoots, the fire of
	// a firestorm, the forgetting of the projectiles of a stream that are gone, the bob of a boat on
	// the waves and the sway of a chute and its rider.
	static const NameKeyType& boneFXKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("BoneFXUpdate"); return key; }
	static const NameKeyType& firestormKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("FirestormDynamicGeometryInfoUpdate"); return key; }
	static const NameKeyType& streamKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("ProjectileStreamUpdate"); return key; }
	static const NameKeyType& floatKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("FloatUpdate"); return key; }
	static const NameKeyType& parachuteKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("ParachuteContain"); return key; }
	static const NameKeyType& chinookKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("ChinookAIUpdate"); return key; }
	static const NameKeyType& empKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("EMPUpdate"); return key; }
	static const NameKeyType& siloMissileKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("NeutronMissileUpdate"); return key; }

	void trackLogicEffects(const Object& object)
	{
		if (object.findUpdateModule(boneFXKey()) != nullptr || object.findUpdateModule(firestormKey()) != nullptr
			|| object.findUpdateModule(streamKey()) != nullptr || object.findUpdateModule(floatKey()) != nullptr
			|| object.findUpdateModule(parachuteKey()) != nullptr || object.findUpdateModule(chinookKey()) != nullptr
			|| object.findUpdateModule(empKey()) != nullptr || object.findUpdateModule(siloMissileKey()) != nullptr)
			m_logicEffects.insert(object.getID());
	}

	// TheSuperHackers @bugfix tedovichka 30/12/2026 What a body shows of its damage, which its modules make when its state
	// changes and which no event of the server brings: the smoke of a tank that is nearly gone, the flames at the bones of
	// a damaged building. An object that comes into sight damaged shows only what lasts.
	static void showDamageState(Object& object, BodyDamageType before, BodyDamageType now, Bool isNew)
	{
		if (before == now)
			return;
		static const NameKeyType transitionKey = TheNameKeyGenerator->nameToKey("TransitionDamageFX");
		static const NameKeyType boneDamageKey = TheNameKeyGenerator->nameToKey("BoneFXDamage");
		TransitionDamageFX* transition = static_cast<TransitionDamageFX*>(object.findDamageModule(transitionKey));
		if (transition != nullptr)
			transition->friend_showStateOnClient(before, now, isNew);
		BoneFXUpdate* boneFX = object.findDamageModule(boneDamageKey) != nullptr ? static_cast<BoneFXUpdate*>(object.findUpdateModule(boneFXKey())) : nullptr;
		if (boneFX != nullptr)
			boneFX->friend_showStateOnClient(before, now, isNew);
	}

	void playLogicEffects()
	{
		for (std::set<ObjectID>::iterator it = m_logicEffects.begin(); it != m_logicEffects.end();)
		{
			Object* object = TheGameLogic->findObjectByID(*it);
			if (object == nullptr || object->isDestroyed())
			{
				m_logicEffects.erase(it++);
				continue;
			}
			BoneFXUpdate* boneFX = static_cast<BoneFXUpdate*>(object->findUpdateModule(boneFXKey()));
			if (boneFX != nullptr)
				boneFX->friend_updateParticlesOnClient();
			FirestormDynamicGeometryInfoUpdate* firestorm = static_cast<FirestormDynamicGeometryInfoUpdate*>(object->findUpdateModule(firestormKey()));
			if (firestorm != nullptr)
				firestorm->friend_updateEffectsOnClient();
			ProjectileStreamUpdate* stream = static_cast<ProjectileStreamUpdate*>(object->findUpdateModule(streamKey()));
			if (stream != nullptr)
				stream->friend_updateOnClient();
			FloatUpdate* floater = static_cast<FloatUpdate*>(object->findUpdateModule(floatKey()));
			if (floater != nullptr)
				floater->friend_bobOnClient();
			ParachuteContain* parachute = static_cast<ParachuteContain*>(object->findUpdateModule(parachuteKey()));
			if (parachute != nullptr)
				parachute->friend_swayOnClient();
			ChinookAIUpdate* chinook = static_cast<ChinookAIUpdate*>(object->findUpdateModule(chinookKey()));
			if (chinook != nullptr)
			{
				chinook->friend_washOnClient();
				chinook->friend_moveRopesOnClient();
			}
			EMPUpdate* emp = static_cast<EMPUpdate*>(object->findUpdateModule(empKey()));
			if (emp != nullptr)
				emp->friend_pulseOnClient();
			NeutronMissileUpdate* missile = static_cast<NeutronMissileUpdate*>(object->findUpdateModule(siloMissileKey()));
			if (missile != nullptr)
				missile->friend_shakeOnClient();
			++it;
		}
	}

	// A structure that dies collapses: its StructureCollapseUpdate shakes it sideways every frame, with random numbers
	// of the client, while it waits to fall and while it sinks into the ground. The server sends how deep it sank
	// (EntityState::look); the client shakes it here, from its death until it lies collapsed, or until the longest wait
	// before a fall passed and it did not sink, as after a death that does not collapse it.
	static const NameKeyType& collapseKey() { static const NameKeyType key = TheNameKeyGenerator->nameToKey("StructureCollapseUpdate"); return key; }

	void startCollapse(const Object& object)
	{
		const StructureCollapseUpdate* collapse = static_cast<const StructureCollapseUpdate*>(object.findUpdateModule(collapseKey()));
		if (collapse != nullptr && collapse->getMaxShudder() > 0.0f)
			m_collapses[object.getID()] = TheGameLogic->getFrame() + collapse->getMaxCollapseDelay() + LOGICFRAMES_PER_SECOND;
	}

	void shakeCollapses()
	{
		for (std::map<ObjectID, UnsignedInt>::iterator it = m_collapses.begin(); it != m_collapses.end();)
		{
			Object* object = TheGameLogic->findObjectByID(it->first);
			Drawable* drawable = object != nullptr && !object->isDestroyed() ? object->getDrawable() : nullptr;
			const StructureCollapseUpdate* collapse = drawable != nullptr ? static_cast<const StructureCollapseUpdate*>(object->findUpdateModule(collapseKey())) : nullptr;
			if (collapse == nullptr)
			{
				m_collapses.erase(it++);
				continue;
			}
			const Real sunk = drawable->isInstanceIdentity() ? 0.0f : drawable->getInstanceMatrix()->Get_Z_Translation();
			if (object->isEffectivelyDead() && !drawable->getModelConditionFlags().test(MODELCONDITION_POST_COLLAPSE)
				&& (sunk < 0.0f || TheGameLogic->getFrame() <= it->second))
			{
				const Real shudder = collapse->getMaxShudder();
				Matrix3D instance(true);
				instance.Set_Translation(Vector3(GameClientRandomValueReal(-shudder, shudder), GameClientRandomValueReal(-shudder, shudder), sunk));
				drawable->setInstanceMatrix(&instance);
				++it;
				continue;
			}
			// Done shaking: it stays as deep as the server sank it.
			if (sunk != 0.0f)
			{
				Matrix3D instance(true);
				instance.Set_Z_Translation(sunk);
				drawable->setInstanceMatrix(&instance);
			}
			else
				drawable->setInstanceMatrix(nullptr);
			m_collapses.erase(it++);
		}
	}

	// The lock-on of an attacker on a jet: the JetAIUpdate of the jet moves the marker that circles in on it every
	// frame, until the lock-on ends. The server sends when it starts and how long it lasts, or that it ended early.
	static JetAIUpdate* jetOf(ObjectID id)
	{
		static const NameKeyType key = TheNameKeyGenerator->nameToKey("JetAIUpdate");
		Object* object = TheGameLogic->findObjectByID(id);
		return object != nullptr && !object->isDestroyed() ? static_cast<JetAIUpdate*>(object->findUpdateModule(key)) : nullptr;
	}

	void moveLockons()
	{
		for (std::map<ObjectID, Lockon>::iterator it = m_lockons.begin(); it != m_lockons.end();)
		{
			JetAIUpdate* jet = jetOf(it->first);
			Lockon& lockon = it->second;
			if (!lockon.started)
			{
				const UnsignedInt elapsed = TheGameLogic->getFrame() - lockon.localFrame;
				if (elapsed >= lockon.frames)
				{
					m_lockons.erase(it++);
					continue;
				}
				if (jet == nullptr)
				{
					++it;
					continue;
				}
				jet->friend_setLockonOnClient(lockon.frames - elapsed);
				lockon.started = TRUE;
			}
			if (jet == nullptr || !jet->friend_updateLockonOnClient())
				m_lockons.erase(it++);
			else
				++it;
		}
	}

	// TheSuperHackers @bugfix tedovichka 09/11/2026 A decal that the logic of the server drew on the ground, like the mark that shows
	// the owner of a general's power where it will strike, until it struck: the client makes it of the same template for the same
	// owner, which shows it to the players the game showed it to, and moves, fades and removes it as the logic did there.
	void playRadiusDecal(const ReplicatedRadiusDecal& event)
	{
		std::map<UnsignedInt, ShownRadiusDecal*>::iterator known = m_radiusDecals.find(event.decalID);
		if (event.action == ReplicatedRadiusDecal::DECAL_END)
		{
			if (known != m_radiusDecals.end())
			{
				delete known->second;
				m_radiusDecals.erase(known);
			}
			return;
		}
		ShownRadiusDecal* shown = known != m_radiusDecals.end() ? known->second : nullptr;
		if (event.action == ReplicatedRadiusDecal::DECAL_START)
		{
			// A client without a display (-headless) has no shadow manager to draw a decal with.
			const Player* owner = findLocalPlayer(event.ownerIndex);
			if (owner == nullptr || TheProjectedShadowManager == nullptr)
				return;
			if (shown == nullptr)
			{
				shown = new ShownRadiusDecal;
				m_radiusDecals[event.decalID] = shown;
			}
			shown->tmpl.setReplicated(event.texture, static_cast<ShadowType>(event.shadowType), event.minOpacity, event.maxOpacity,
				event.throbFrames, static_cast<Color>(event.color), event.onlyOwner);
			shown->tmpl.createRadiusDecal(event.position, event.radius, owner, shown->decal);
		}
		else if (shown == nullptr)
			return;
		else
			shown->decal.setPosition(event.position);
		shown->throbs = !event.hasOpacity;
		if (event.hasOpacity)
			shown->decal.setOpacity(event.opacity);
		else
			shown->decal.update();
	}

	/// The decals that the logic gave no opacity throb every frame, as the logic's update made them (RadiusDecal::update()).
	void throbRadiusDecals()
	{
		for (std::map<UnsignedInt, ShownRadiusDecal*>::iterator it = m_radiusDecals.begin(); it != m_radiusDecals.end(); ++it)
		{
			if (it->second->throbs)
				it->second->decal.update();
		}
	}

	void clearRadiusDecals()
	{
		for (std::map<UnsignedInt, ShownRadiusDecal*>::iterator it = m_radiusDecals.begin(); it != m_radiusDecals.end(); ++it)
			delete it->second;
		m_radiusDecals.clear();
	}

	// The logic times an animation of an object as it sets the model conditions that the animation is of, like the
	// door of a missile silo that opens in the time the silo waits, and the draw module times the animation it shows
	// then. The event of the timing and the snapshot of the conditions may come apart, so the timing waits here until
	// the drawable shows the conditions it names, for up to a second.
	void timeAnimations()
	{
		for (std::deque<ReplicatedAnimation>::iterator it = m_pendingAnimations.begin(); it != m_pendingAnimations.end();)
		{
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->objectID));
			Drawable* drawable = object != nullptr && !object->isDestroyed() ? object->getDrawable() : nullptr;
			uint64_t conditions[2] = { 0, 0 };
			if (drawable != nullptr)
				ReadModelConditions(*object, conditions);
			if (drawable != nullptr && conditions[0] == it->modelCondition[0] && conditions[1] == it->modelCondition[1])
			{
				if (it->timing == ANIMATION_LOOP_DURATION)
					drawable->setAnimationLoopDuration(it->frames);
				else if (it->timing == ANIMATION_COMPLETION_TIME)
					drawable->setAnimationCompletionTime(it->frames);
				else
					drawable->setAnimationFrame(static_cast<int>(it->frames));
				CLIENT_TRACE(("ANIMATION id=%u timing=%d frames=%u waited=%u applied=1", static_cast<unsigned>(it->objectID),
					static_cast<Int>(it->timing), static_cast<unsigned>(it->frames), static_cast<unsigned>(TheGameLogic->getFrame() - it->localFrame)));
				it = m_pendingAnimations.erase(it);
			}
			else if (TheGameLogic->getFrame() - it->localFrame > LOGICFRAMES_PER_SECOND)
			{
				CLIENT_TRACE(("ANIMATION id=%u timing=%d frames=%u waited=%u applied=0", static_cast<unsigned>(it->objectID),
					static_cast<Int>(it->timing), static_cast<unsigned>(it->frames), static_cast<unsigned>(TheGameLogic->getFrame() - it->localFrame)));
				it = m_pendingAnimations.erase(it);
			}
			else
				++it;
		}
	}

	// What the game logic tells the owner of an object, whom it takes for the local player.
	void showNotice(const ReplicatedNotice& notice) const
	{
		Player* about = findLocalPlayer(notice.playerIndex);
		if (about == nullptr)
			return;
		if (notice.notice == NOTICE_GAME_SAVED)
			return;		// the menu of the lobby tells
		if (notice.notice == NOTICE_PLAYER_RADAR)
		{
			TheRadar->createPlayerEvent(about, &notice.position, static_cast<RadarEventType>(notice.radarEvent));
			return;
		}
		if (about != rts::getObservedOrLocalPlayer())
			return;
		if (notice.notice == NOTICE_EVA)
		{
			const EvaMessage message = Eva::nameToMessage(notice.text);
			if (message != EVA_Invalid)
				TheEva->setShouldPlay(message);
			return;
		}
		if (notice.notice == NOTICE_SOUND)
		{
			AudioEventRTS sound(notice.text);
			sound.setPosition(&notice.position);
			TheAudio->addAudioEvent(&sound);
			return;
		}
		if (notice.notice == NOTICE_INFILTRATION)
		{
			// As Radar::tryInfiltrationEvent().
			TheRadar->createEvent(&notice.position, RADAR_EVENT_INFILTRATION);
			AudioEventRTS sound = TheAudio->getMiscAudio()->m_radarInfiltrationSound;
			sound.setPlayerIndex(about->getPlayerIndex());
			TheAudio->addAudioEvent(&sound);
		}
		else if (notice.notice == NOTICE_MESSAGE_AT)
			TheRadar->createEvent(&notice.position, RADAR_EVENT_INFORMATION);
		TheInGameUI->message(TheGameText->fetch(notice.text.isEmpty() ? "RADAR:Infiltration" : notice.text.str()));
	}

	// What StealthDetectorUpdate tells the player of the detector, and the player of the unit that it found.
	static void showStealthRevealed(const ReplicatedStealthRevealed& revealed)
	{
		const RadarEventType kind = revealed.own ? RADAR_EVENT_STEALTH_NEUTRALIZED : RADAR_EVENT_STEALTH_DISCOVERED;
		if (!revealed.own || revealed.trap)
		{
			if (!TheRadar->tryEvent(kind, &revealed.position))
				return;
		}
		else
			TheRadar->createEvent(&revealed.position, kind);
		const MiscAudio* misc = TheAudio->getMiscAudio();
		AudioEventRTS sound = revealed.own ? misc->m_stealthNeutralizedSound : misc->m_stealthDiscoveredSound;
		sound.setPlayerIndex(ThePlayerList->getLocalPlayer()->getPlayerIndex());
		TheAudio->addAudioEvent(&sound);
		TheInGameUI->message(TheGameText->fetch(revealed.own ? "MESSAGE:StealthNeutralized" : "MESSAGE:StealthDiscovered"));
		if (revealed.evaMessage.isNotEmpty() && TheEva != nullptr)
		{
			const EvaMessage message = Eva::nameToMessage(revealed.evaMessage);
			if (message != EVA_Invalid)
				TheEva->setShouldPlay(message);
		}
	}

	// What SpawnBehavior::computeAggregateStates() does in the logic of a game: when one of an angry mob is chosen, all of it is, and
	// with it the nexus, which takes the orders; the health of the mob shows over its middle.
	void keepSlavesTogether()
	{
		std::map<ObjectID, std::vector<ObjectID> > slaves;
		for (std::map<ObjectID, ObjectID>::iterator it = m_masters.begin(); it != m_masters.end();)
		{
			Object* slave = TheGameLogic->findObjectByID(it->first);
			if (slave == nullptr || slave->isDestroyed())
			{
				it = m_masters.erase(it);
				continue;
			}
			Object* master = it->second != INVALID_ID ? TheGameLogic->findObjectByID(it->second) : nullptr;
			if (master != nullptr && !slave->isEffectivelyDead())
			{
				slaves[it->second].push_back(it->first);
				for (BehaviorModule** module = slave->getBehaviorModules(); *module != nullptr; ++module)
				{
					SlavedUpdateInterface* slaved = (*module)->getSlavedUpdateInterface();
					if (slaved == nullptr)
						continue;
					if (slaved->getSlaverID() != it->second)
						slaved->onEnslave(master);
					break;
				}
			}
			++it;
		}
		for (std::map<ObjectID, std::vector<ObjectID> >::const_iterator it = m_slaves.begin(); it != m_slaves.end(); ++it)
			slaves[it->first];	// a master that lost the last of them
		for (std::map<ObjectID, std::vector<ObjectID> >::iterator it = slaves.begin(); it != slaves.end();)
		{
			Object* master = TheGameLogic->findObjectByID(it->first);
			if (master != nullptr)
				keepTogether(*master, it->second);
			if (master == nullptr || it->second.empty())
				it = slaves.erase(it);
			else
				++it;
		}
		m_slaves.swap(slaves);
	}

	static void keepTogether(Object& master, const std::vector<ObjectID>& slaves)
	{
		static const NameKeyType key = NAMEKEY("SpawnBehavior");
		SpawnBehavior* spawner = static_cast<SpawnBehavior*>(master.findUpdateModule(key));
		if (spawner != nullptr)
			spawner->friend_setSlavesOnClient(slaves);
		if (!master.isKindOf(KINDOF_MOB_NEXUS) || slaves.empty() || master.getDrawable() == nullptr)
			return;
		Coord3D middle;
		middle.zero();
		std::vector<Drawable*> all(1, master.getDrawable());
		for (size_t i = 0; i < slaves.size(); ++i)
		{
			Object* slave = TheGameLogic->findObjectByID(slaves[i]);
			middle.add(*slave->getPosition());
			if (slave->getDrawable() != nullptr)
				all.push_back(slave->getDrawable());
		}
		middle.scale(1.0f / static_cast<Real>(slaves.size()));
		middle.sub(*master.getPosition());
		master.setHealthBoxOffset(middle);

		size_t selected = 0;
		for (size_t i = 0; i < all.size(); ++i)
		{
			Drawable* drawable = all[i];
			selected += drawable->isSelected() ? 1 : 0;
		}
		// the nexus alone chosen, by a group or an order of the logic, stays alone, as in the game
		Drawable* drawable = all[0];
		if (selected == 0 || selected == all.size() || (selected == 1 && drawable->isSelected()))
			return;
		GameMessage* msg = master.isLocallyControlled() ? TheMessageStream->appendMessage(GameMessage::MSG_CREATE_SELECTED_GROUP) : nullptr;
		if (msg != nullptr)
			msg->appendBooleanArgument(FALSE);
		for (size_t i = 0; i < all.size(); ++i)
		{
			drawable = all[i];
			if (drawable->isSelected())
				continue;
			TheInGameUI->selectDrawable(drawable);
			TheInGameUI->setDisplayedMaxWarning(FALSE);
			if (msg != nullptr)
				msg->appendObjectIDArgument(drawable->getObject()->getID());
		}
	}

	// TheSuperHackers @bugfix tedovichka 09/11/2026 What a disguiser, like a bomb truck, poses as on the server: its look
	// turns over the transition of StealthUpdate, which the client runs, see transitionDisguises(). One that comes into
	// view disguised shows its disguise at once. A player the client does not know poses as the neutral one, which the
	// tooltip and the portrait of the disguise can name.
	void applyDisguise(Object& object, const EntityState& state, bool isNew)
	{
		const ThingTemplate* disguise = nullptr;
		Int playerIndex = -1;
		if (ReadDisguiseOfDetail(object, state.detail, disguise, playerIndex))
		{
			const Player* player = findLocalPlayer(playerIndex);
			if (player == nullptr)
				player = ThePlayerList->getNeutralPlayer();
			if (player == nullptr)
				disguise = nullptr;
			else
				playerIndex = player->getPlayerIndex();
		}
		if (ApplyDisguise(object, disguise, playerIndex, isNew))
			m_disguises.insert(object.getID());
	}

	// The transition of the look of each disguiser that the server began to disguise or unmask: it fades out, the
	// drawable turns at the half, and it fades in. After pulseStealth(), whose pulse it overrides meanwhile.
	void transitionDisguises()
	{
		for (std::set<ObjectID>::iterator it = m_disguises.begin(); it != m_disguises.end();)
		{
			Object* object = TheGameLogic->findObjectByID(*it);
			if (object == nullptr || object->isDestroyed() || !StepDisguise(*object))
				m_disguises.erase(it++);
			else
				++it;
		}
	}

	// The StealthUpdate of a stealthed unit pulses its opacity every frame, so that its player sees
	// it shimmer, and a detector lights detected units up with the heat vision at every scan. Both
	// run in the logic of the server, so the client does it here, for the stealth look it was sent.
	static void pulseStealth()
	{
		const UnsignedInt now = TheGameLogic->getFrame();
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			Drawable* drawable = object->getDrawable();
			if (drawable == nullptr || !object->testStatus(OBJECT_STATUS_STEALTHED))
				continue;
			if (object->isKindOf(KINDOF_MINE))
			{
				drawable->setEffectiveOpacity(0.0f, 0.0f);
				continue;
			}
			// Between half and full opacity, at the rate of StealthUpdate, each unit at its own phase.
			const Real phase = static_cast<Real>(now) * STEALTH_PULSE_PHASE_RATE + static_cast<Real>(object->getID() % 8) * (PI / 8.0f);
			drawable->setEffectiveOpacity(0.5f + Sin(phase) * 0.5f);
			const StealthLookType look = drawable->getStealthLook();
			if ((look == STEALTHLOOK_VISIBLE_DETECTED || look == STEALTHLOOK_VISIBLE_FRIENDLY_DETECTED)
				&& (now + object->getID()) % STEALTH_DETECTION_SCAN_FRAMES == 0)
				drawable->setSecondMaterialPassOpacity(1.0f);
		}
	}

	// The logic of the client moves at the 30 frames per second of the server, and the client draws
	// more often. Between two frames of the logic each drawable and its main turret go from where they
	// were drawn last to where the track of the object has them at the next frame, by how far the drawing
	// is into the frame: an object on its track shows where the server has it, not a frame late, and a
	// new track, which the server starts within its tolerance, bends the way smoothly. One that stands
	// shows where the logic has it. All that follows the drawable follows: the shadow, the
	// health bar, the selection, the camera that tracks a unit. The objects themselves stay where the
	// logic has them. This runs at the end of each frame of the logic.
	void recordMotion()
	{
		m_moving.clear();
		if (!m_smoothMotion)
			return;
		const UnsignedInt now = TheGameLogic->getFrame();
		// The frames of the server that the next frame of the logic plays, as the last ones did: one while
		// the client keeps the pace of the server, more in a browser that cannot.
		const UnsignedInt viewFrame = static_cast<UnsignedInt>(m_link->getViewFrame());
		if (m_lastViewFrame != 0 && viewFrame >= m_lastViewFrame)
		{
			const Real played = static_cast<Real>(std::min<UnsignedInt>(viewFrame - m_lastViewFrame, 4));
			m_framesPerUpdate += (played - m_framesPerUpdate) * 0.1f;
		}
		m_lastViewFrame = viewFrame;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			Drawable* drawable = object->getDrawable();
			if (drawable == nullptr || object->isDestroyed())
				continue;
			// TheSuperHackers @performance tedovichka 09/11/2026 A structure or a prop that cannot move and has no turret
			// is drawn where the logic has it: no record and no look-ups for it in each frame of the logic.
			if (object->isKindOf(KINDOF_IMMOBILE) && object->getAI() == nullptr)
				continue;
			const Matrix3D& transform = *object->getTransformMatrix();
			Real turret[2] = { 0.0f, 0.0f };
			AIUpdateInterface* ai = object->getAI();
			const Bool hasTurret = ai != nullptr && ai->getTurretRotAndPitch(TURRET_MAIN, &turret[0], &turret[1]);
			// Where its track has it at the next frame of the logic.
			Matrix3D ahead = transform;
			Real turretAhead[2] = { turret[0], turret[1] };
			const AppliedStates::const_iterator applied = m_applied.find(static_cast<EntityId>(object->getID()));
			if (applied != m_applied.end())
				moveAlongTrack(applied->second, m_framesPerUpdate, ahead, turretAhead);

			// A new entry only: no record of 170 bytes made and thrown away for each object of each frame.
			std::pair<std::unordered_map<ObjectID, Smoothed>::iterator, bool> found = m_smoothed.try_emplace(object->getID());
			Smoothed& smoothed = found.first->second;
			smoothed.seen = now;
			const Bool turned = hasTurret != smoothed.hasTurret || (hasTurret && (turret[0] != smoothed.turretLogic[0] || turret[1] != smoothed.turretLogic[1]));
			if (found.second || smoothed.drawable != drawable->getID() || (!(transform == smoothed.logic) && isJump(smoothed.logic, transform)))
			{
				// New, or a jump: it shows where it is.
				smoothed.drawable = drawable->getID();
				smoothed.from = smoothed.to = smoothed.logic = transform;
				smoothed.turretFrom[0] = smoothed.turretTo[0] = smoothed.turretLogic[0] = turret[0];
				smoothed.turretFrom[1] = smoothed.turretTo[1] = smoothed.turretLogic[1] = turret[1];
				smoothed.hasTurret = hasTurret;
				smoothed.moving = FALSE;
				continue;
			}
			// It stands when the logic left it where it was and its track does not move it, and it settled
			// once it is drawn there. One on a track that the logic did not move, as when the next frame of
			// the server was late, stays drawn where its track had it.
			const Bool standing = transform == smoothed.logic && !turned && ahead == transform && turretAhead[0] == turret[0];
			const Bool settled = smoothed.to == transform && (!hasTurret || (smoothed.turretTo[0] == turret[0] && smoothed.turretTo[1] == turret[1]));
			if (standing && settled)
			{
				if (smoothed.moving)
				{
					drawable->setTransformMatrix(&smoothed.to);
					if (smoothed.hasTurret)
						ai->friend_setReplicatedTurretAngle(TURRET_MAIN, smoothed.turretLogic[0], smoothed.turretLogic[1]);
					smoothed.moving = FALSE;
				}
				continue;
			}
			smoothed.from = smoothed.to;
			smoothed.to = ahead;
			smoothed.logic = transform;
			smoothed.turretFrom[0] = smoothed.hasTurret && hasTurret ? smoothed.turretTo[0] : turret[0];
			smoothed.turretFrom[1] = smoothed.hasTurret && hasTurret ? smoothed.turretTo[1] : turret[1];
			smoothed.turretTo[0] = turretAhead[0];
			smoothed.turretTo[1] = turretAhead[1];
			smoothed.turretLogic[0] = turret[0];
			smoothed.turretLogic[1] = turret[1];
			smoothed.hasTurret = hasTurret;
			smoothed.moving = TRUE;
			m_moving.push_back(object->getID());
		}
		// The objects that are gone, now and then.
		if (now % LOGICFRAMES_PER_SECOND == 0)
		{
			for (std::unordered_map<ObjectID, Smoothed>::iterator it = m_smoothed.begin(); it != m_smoothed.end();)
			{
				if (it->second.seen != now)
					it = m_smoothed.erase(it);
				else
					++it;
			}
		}
	}

	/// Where the track of a state has the object some frames of the server on: its position, its orientation
	/// and the angle of its main turret moved on by their rates.
	static void moveAlongTrack(const EntityState& state, Real frames, Matrix3D& transform, Real (&turret)[2])
	{
		if (state.velocityX == 0 && state.velocityY == 0 && state.velocityZ == 0 && state.orientationRate == 0 && state.turretRate == 0)
			return;
		const Real step = frames / (static_cast<Real>(MOTION_RATE_STEPS) * POSITION_STEPS_PER_UNIT);
		Vector3 position = transform.Get_Translation();
		position.X += static_cast<Real>(state.velocityX) * step;
		position.Y += static_cast<Real>(state.velocityY) * step;
		position.Z += static_cast<Real>(state.velocityZ) * step;
		const Real turn = frames * 2.0f * PI / (static_cast<Real>(MOTION_RATE_STEPS) * 65536.0f);
		if (state.orientationRate != 0)
			transform.In_Place_Pre_Rotate_Z(static_cast<Real>(state.orientationRate) * turn);
		transform.Set_Translation(position);
		turret[0] += static_cast<Real>(state.turretRate) * turn;
	}

	static Bool isJump(const Matrix3D& from, const Matrix3D& to)
	{
		const Vector3 step = to.Get_Translation() - from.Get_Translation();
		return step.Length2() > MAX_SMOOTHED_STEP * MAX_SMOOTHED_STEP;
	}

	static Real lerpAngle(Real from, Real to, Real t)
	{
		Real difference = to - from;
		while (difference > PI)
			difference -= 2.0f * PI;
		while (difference < -PI)
			difference += 2.0f * PI;
		return from + difference * t;
	}

	static Bool sameRotation(const Matrix3D& a, const Matrix3D& b)
	{
		for (Int row = 0; row < 3; ++row)
		{
			if (a[row][0] != b[row][0] || a[row][1] != b[row][1] || a[row][2] != b[row][2])
				return FALSE;
		}
		return TRUE;
	}

	// Everything that moved shows where the logic has it, and stays there.
	void settleDrawables()
	{
		for (size_t i = 0; i < m_moving.size(); ++i)
		{
			Object* object = TheGameLogic->findObjectByID(m_moving[i]);
			if (object != nullptr && object->getDrawable() != nullptr)
				object->getDrawable()->setTransformMatrix(object->getTransformMatrix());
		}
		restoreTurrets();
		m_moving.clear();
	}

	// The turrets of the logic are where the server has them again before the next frame applies
	// what changed. The drawables need nothing: their objects set them when they move.
	void restoreTurrets()
	{
		for (size_t i = 0; i < m_moving.size(); ++i)
		{
			std::unordered_map<ObjectID, Smoothed>::const_iterator it = m_smoothed.find(m_moving[i]);
			Object* object = TheGameLogic->findObjectByID(m_moving[i]);
			if (it == m_smoothed.end() || object == nullptr || !it->second.hasTurret || object->getAI() == nullptr)
				continue;
			object->getAI()->friend_setReplicatedTurretAngle(TURRET_MAIN, it->second.turretLogic[0], it->second.turretLogic[1]);
		}
	}

public:
	/// Before each drawing: the drawables that moved in the last frame of the logic, between where
	/// they were and where they are, and the progress of productions and constructions.
	void smoothDrawables()
	{
		if (!m_settings.benchmark.empty())
			driveBenchmark();
		Real t = TheFramePacer->getLogicFramePhase();
		t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
		smoothProgress(t);
		if (m_moving.empty())
			return;
		for (size_t i = 0; i < m_moving.size(); ++i)
		{
			std::unordered_map<ObjectID, Smoothed>::const_iterator it = m_smoothed.find(m_moving[i]);
			Object* object = TheGameLogic->findObjectByID(m_moving[i]);
			Drawable* drawable = object != nullptr ? object->getDrawable() : nullptr;
			if (it == m_smoothed.end() || drawable == nullptr)
				continue;
			const Smoothed& smoothed = it->second;
			Matrix3D transform = smoothed.to;
			if (sameRotation(smoothed.from, smoothed.to))
			{
				Vector3 position;
				Vector3::Lerp(smoothed.from.Get_Translation(), smoothed.to.Get_Translation(), t, &position);
				transform.Set_Translation(position);
			}
			else
				Matrix3D::Lerp(smoothed.from, smoothed.to, t, transform);
			drawable->setTransformMatrix(&transform);
			AIUpdateInterface* ai = object->getAI();
			if (ai != nullptr && smoothed.hasTurret && (smoothed.turretFrom[0] != smoothed.turretTo[0] || smoothed.turretFrom[1] != smoothed.turretTo[1]))
				ai->friend_setReplicatedTurretAngle(TURRET_MAIN, lerpAngle(smoothed.turretFrom[0], smoothed.turretTo[0], t),
					lerpAngle(smoothed.turretFrom[1], smoothed.turretTo[1], t));
		}
	}

	/// The benchmark around each update of the engine: the time of the frame, from one start to the next, and
	/// the time the engine worked in it.
	void benchmarkFrameBegin()
	{
		if (m_settings.benchmark.empty() || !m_benchmark.playing)
			return;
		const uint64_t now = steadyMicroseconds();
		if (m_benchmark.frameStartUs != 0)
			m_benchmark.frameMs.push_back(static_cast<float>(now - m_benchmark.frameStartUs) / 1000.0f);
		m_benchmark.frameStartUs = now;
		m_benchmark.markUs = now;
		for (float& ms : m_benchmark.partMs)
			ms = 0.0f;
	}

	void benchmarkFrameEnd()
	{
		if (m_settings.benchmark.empty() || !m_benchmark.playing || m_benchmark.frameStartUs == 0)
			return;
		benchmarkMark(AuthoritativeClient::BENCH_OTHER);
		m_benchmark.cpuMs.push_back(static_cast<float>(steadyMicroseconds() - m_benchmark.frameStartUs) / 1000.0f);
		for (int part = 0; part < BENCH_PART_COUNT_LOCAL; ++part)
			m_benchmark.parts[part].push_back(m_benchmark.partMs[part]);
	}

	/// The device's counts of a frame, after the warm up.
	void benchmarkDrawStats(const unsigned (&counts)[AuthoritativeClient::BENCH_DRAW_STAT_COUNT])
	{
		// Only once the warm up is over (warmupFrames is set at its end).
		if (m_settings.benchmark.empty() || !m_benchmark.playing || m_benchmark.warmupFrames == 0)
			return;
		for (int i = 0; i < AuthoritativeClient::BENCH_DRAW_STAT_COUNT; ++i)
			m_benchmark.drawStats[i] += counts[i];
		++m_benchmark.drawStatFrames;
	}

	/// The time since the mark before belongs to the part named.
	void benchmarkMark(AuthoritativeClient::BenchmarkPart part)
	{
		if (m_settings.benchmark.empty() || !m_benchmark.playing || m_benchmark.markUs == 0)
			return;
		const uint64_t now = steadyMicroseconds();
		m_benchmark.partMs[part] += static_cast<float>(now - m_benchmark.markUs) / 1000.0f;
		m_benchmark.markUs = now;
	}

	/// From the settings of the lobby, also during a game: the next frame keeps it.
	void setMaxFps(Int fps)
	{
		m_settings.maxFps = fps;
	}

	/// From the settings of the lobby, also during a game.
	void setSmoothMotion(bool smooth)
	{
		if (smooth == m_smoothMotion)
			return;
		m_smoothMotion = smooth;
		if (m_link != nullptr)
			m_link->setSmoothMotion(smooth);
		if (!smooth)
		{
			settleDrawables();
			m_smoothed.clear();
		}
		AuthorityLog("motion %s", smooth ? "smooth, the snapshots play evenly" : "in the steps of the logic, the snapshots play as they come");
	}

private:
	// Objects whose position stopped changing stand still again.
	void stopResting()
	{
		const UnsignedInt now = TheGameLogic->getFrame();
		for (std::map<EntityId, Motion>::iterator it = m_motion.begin(); it != m_motion.end();)
		{
			if (now <= it->second.frame + 2)
			{
				++it;
				continue;
			}
			Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first));
			PhysicsBehavior* physics = object != nullptr ? object->getPhysics() : nullptr;
			if (physics != nullptr)
			{
				Coord3D still;
				still.zero();
				physics->friend_setReplicatedVelocity(still);
				physics->friend_setReplicatedMotion(FALSE, TURN_NONE);
			}
			m_motion.erase(it++);
		}
	}

	// The dozer on the server tells its player that a structure is done: a message, a radar event
	// and the dozer's voice. The client does it when the structure stops being under construction.
	static void announceConstruction(const Object& structure)
	{
		if (!structure.isLocallyControlled() || !structure.isKindOf(KINDOF_STRUCTURE))
			return;
		// As in Player::onStructureConstructionComplete(): the buttons, and the shortcuts of the
		// powers on the right of the screen, like the intelligence of the strategy center, look again.
		TheControlBar->markUIDirty();
		UnicodeString name = structure.getTemplate()->getDisplayName();
		if (name.isEmpty())
			name.format(TheGameText->fetch("INI:MissingDisplayName").str(), structure.getTemplate()->getName().str());
		UnicodeString message;
		message.format(TheGameText->fetch("DOZER:ConstructionComplete").str(), name.str());
		TheInGameUI->message(message);
		TheRadar->createEvent(structure.getPosition(), RADAR_EVENT_CONSTRUCTION);

		// The builder is the nearest own dozer or worker.
		const Object* dozer = nullptr;
		Real nearest = 0.0f;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			if (!object->isKindOf(KINDOF_DOZER) || !object->isLocallyControlled() || object->isEffectivelyDead())
				continue;
			const Real dx = object->getPosition()->x - structure.getPosition()->x;
			const Real dy = object->getPosition()->y - structure.getPosition()->y;
			const Real distance = dx * dx + dy * dy;
			if (dozer == nullptr || distance < nearest)
			{
				dozer = object;
				nearest = distance;
			}
		}
		if (dozer != nullptr)
		{
			AudioEventRTS voice = *dozer->getTemplate()->getVoiceTaskComplete();
			voice.setObjectID(dozer->getID());
			TheAudio->addAudioEvent(&voice);
		}
	}

	// The server shows a beacon only to its player and the allies, who learn about it as in
	// GameLogic::onPlaceBeacon(): a message, a sound, a radar event and EVA.
	static void announceBeacon(const Object& beacon)
	{
		Player* owner = beacon.getControllingPlayer();
		Player* local = ThePlayerList->getLocalPlayer();
		if (owner == nullptr || local == nullptr)
			return;
		UnicodeString message;
		message.format(TheGameText->fetch("GUI:BeaconPlaced"), owner->getPlayerDisplayName().str());
		TheInGameUI->message(message);
		AudioEventRTS sound("BeaconPlaced");
		sound.setPlayerIndex(owner->getPlayerIndex());
		sound.setPosition(beacon.getPosition());
		TheAudio->addAudioEvent(&sound);
		TheRadar->createEvent(beacon.getPosition(), RADAR_EVENT_INFORMATION);
		if (local->getRelationship(owner->getDefaultTeam()) == ALLIES)
			TheEva->setShouldPlay(EVA_BeaconDetected);
		TheControlBar->markUIDirty();
	}

	// The logic announces the loss of an own unit or building when it dies on the server. Sold
	// buildings go without a word.
	static void announceLoss(const Object& object)
	{
		CLIENT_TRACE(("LOSS id=%u t=%s viewed=%d sold=%d", static_cast<unsigned>(object.getID()), object.getTemplate()->getName().str(),
			object.isLocallyViewed() ? 1 : 0, object.getStatusBits().test(OBJECT_STATUS_SOLD) ? 1 : 0));
		if (!object.isLocallyViewed() || object.getStatusBits().test(OBJECT_STATUS_SOLD))
			return;
		if (object.isKindOf(KINDOF_STRUCTURE) && object.isKindOf(KINDOF_MP_COUNT_FOR_VICTORY))
		{
			TheEva->setShouldPlay(EVA_BuldingLost);
		}
		else if (object.isKindOf(KINDOF_INFANTRY) || object.isKindOf(KINDOF_VEHICLE))
		{
			TheEva->setShouldPlay(EVA_UnitLost);
			// Like the logic, a radar event lets the spacebar jump to the place.
			TheRadar->tryEvent(RADAR_EVENT_FAKE, object.getPosition());
		}
	}

	// The server sends health relative to the maximum health. The body only takes a percentage of
	// its initial health, which differs from the maximum after veterancy or upgrades.
	static void applyHealth(Object& object, uint8_t health)
	{
		BodyModuleInterface* body = object.getBodyModule();
		if (body == nullptr || health == 0)
			return; // A dying object keeps its last health, the dead flag takes it out of play.
		const Real maximum = body->getMaxHealth();
		const Real initial = body->getInitialHealth();
		if (!(maximum > 0.0f) || !(initial > 0.0f))
			return;
		const Real target = maximum * static_cast<Real>(health) / 255.0f;
		// Rounded up, so a living object never shows zero health.
		const Int percent = static_cast<Int>(std::ceil(target * 100.0f / initial));
		body->setInitialHealth(percent > 0 ? percent : 1);
	}

	static void applyModelConditions(Drawable& drawable, const EntityState& state)
	{
		const ModelConditionFlags& current = drawable.getModelConditionFlags();
		ModelConditionFlags clear;
		ModelConditionFlags set;
		const Int count = current.size() < 128 ? current.size() : 128;
		for (Int i = 0; i < count; ++i)
		{
			const bool wanted = ((state.modelCondition[i / 64] >> (i % 64)) & 1) != 0;
			const bool present = current.test(i) != 0;
			if (wanted && !present)
				set.set(i);
			else if (!wanted && present)
				clear.set(i);
		}
		drawable.clearAndSetModelConditionFlags(clear, set);
	}

	void endGame()
	{
		if (m_ended)
			return;
		m_ended = true;
		AuthorityLog("the server ended the connection");
		s_dataRejectedBy = m_link != nullptr ? m_link->getDataRejection() : 0;
		s_frameRateRejectedBy = m_link != nullptr ? m_link->getFrameRateRejection() : 0;
		s_protocolRejectedBy = m_link != nullptr ? m_link->getProtocolRejection() : 0;
		// Not the end of the game, nor a refusal of the server: the connection went, as when the network of the
		// player froze and the server dropped the session. The lobby can join the match again.
		// TheSuperHackers @bugfix tedovichka 21/12/2026 Nor a server that ended the game itself, as one that every player agreed
		// to save and exit: the lobby has its ending.
		s_connectionLost = m_link != nullptr && m_link->getState() == ServerLink::LINK_DISCONNECTED && !m_resultShown
			&& m_endOfGame.start == 0 && s_dataRejectedBy == 0 && s_frameRateRejectedBy == 0 && s_protocolRejectedBy == 0 && s_ownLeave == 0
			&& !m_link->isGameEndedByServer();
		if (s_connectionLost)
			AuthorityLog("the connection to the server was lost before the game was over");
		// After the result the victory or defeat window ends the game by its timer.
		if (!m_resultShown)
			TheCommandList->appendMessage(newInstance(GameMessage)(GameMessage::MSG_CLEAR_GAME_DATA));
	}

	ClientSettings m_settings;
	ServerLink* m_link;
	std::vector<AsciiString> m_serverPlayerNames;
	// TheSuperHackers @performance tedovichka 09/11/2026 The states applied last, by entity, in a hash map: each frame
	// looks up every object of the view in it two or three times (applyState, recordMotion), and the sorted vector of
	// EntityMap searched each in a dozen steps over entries of a hundred bytes. In the benchmark of a game server the
	// puppet world took 15% of the client's frame.
	AppliedStates m_applied;
	static constexpr EntityId MAX_VIEW_INDEX = 1u << 22;	///< 16 MB of index at most
	std::vector<uint32_t> m_viewIndex;	///< matchWorldToView: by entity id, its place in the view + 1, or 0
	bool m_started;
	bool m_ended;
	bool m_radarKnown;
	bool m_serverRadar;
	bool m_radarDisabledByServer;
	Int m_radarAdded;
	std::map<ObjectID, ReplicatedOwnedObject> m_owned;
	std::set<ObjectID> m_ownedDirty;
	std::set<ObjectID> m_formed;       ///< The player's units in a formation that he made
	std::map<ObjectID, Int> m_groupOfComing;   ///< The group of Ctrl and a number of the units that did not come yet
	UnsignedInt m_groupsMadeAway = 0;  ///< A bit for each group that the player made while the client connected again
	std::vector<uint8_t> m_explored;   ///< ExploredCell of each cell of the map, as the server sent them last (applyExplored)
	bool m_exploredLogged = false;
	std::set<ObjectID> m_ownedKnown;   ///< Objects whose private state came at least twice
	/// The construction percent of the structures under construction and the progress of the productions of the
	/// player's objects, by object and production id, as they show between the values of the server.
	std::map<EntityId, ProgressSmoother> m_constructionShown;
	std::map<std::pair<ObjectID, Int>, ProgressSmoother> m_productionShown;
	ReplicatedPlayerProgress m_progress;
	bool m_hasProgress;
	std::vector<ReplicatedPlayerStats> m_playerStats;   ///< Of every player, for a spectator, as the server sent them last
	Int m_playerStatsMapped;                            ///< How many of them are players here, as the log said last
	std::set<Int> m_unknownSuperweaponOwners;           ///< Players of the server whose superweapons have no player here, logged
	UnsignedInt m_privateUpdates;
	std::vector<ReplicatedLaserEvent> m_pendingLasers;
	std::vector<ReplicatedObjectLook> m_pendingLooks;   ///< Of objects that are not here yet, in the order they came
	struct GarrisonGun
	{
		DrawableID gun;
		ObjectID building;
	};
	std::map<UnsignedInt, GarrisonGun> m_garrisonGuns;   ///< By the id of the server's drawable
	std::map<UnsignedInt, DrawableID> m_beams;   ///< The beams with no object (ReplicatedBeamEvent): the server's drawable, the client's
	std::vector<ReplicatedAttachedParticles> m_pendingParticles;
	std::vector<ReplicatedLogicParticles> m_pendingLogicParticles;
	LogicParticleMap m_logicParticles;               ///< The systems that the server's logic may end
	struct PendingSelection
	{
		UnsignedInt objectID;
		UnsignedInt localFrame;  ///< Client frame when the event came
		PendingSelection() : objectID(0), localFrame(0) {}
	};
	std::vector<PendingSelection> m_pendingSelections;
	std::map<ObjectID, ObjectID> m_masters;               ///< The mob or the stinger site of each soldier who belongs to one
	std::map<ObjectID, std::vector<ObjectID> > m_slaves;  ///< The other way round, of the last frame
	std::deque<ReplicatedStreamProjectile> m_pendingStreamProjectiles;
	std::set<ObjectID> m_logicEffects;  ///< Objects with updates whose effects the client plays, see playLogicEffects()
	std::map<ObjectID, UnsignedInt> m_collapses;  ///< Dead structures that shake, to the last frame they may wait to fall, see shakeCollapses()
	std::set<ObjectID> m_disguises;  ///< Disguisers whose look turns, see transitionDisguises()
	struct Lockon
	{
		UnsignedInt localFrame;  ///< Client frame the server's lock-on came in
		UnsignedInt frames;      ///< How long it lasts from then
		Bool started;            ///< The jet was there, and runs it
	};
	std::map<ObjectID, Lockon> m_lockons;  ///< Jets that an attacker locks on to, see moveLockons()
	std::deque<ReplicatedAnimation> m_pendingAnimations;  ///< Timings of animations that wait for their model conditions, see timeAnimations()
	/// A decal that the logic of the server drew on the ground (ReplicatedRadiusDecal), with the template it is made of, which
	/// the decal reads as long as it shows.
	struct ShownRadiusDecal
	{
		RadiusDecalTemplate tmpl;
		RadiusDecal decal;
		Bool throbs;   ///< The logic gave it no opacity: it throbs, as the update of the logic made it
		ShownRadiusDecal() : throbs(TRUE) {}
	};
	std::map<UnsignedInt, ShownRadiusDecal*> m_radiusDecals;  ///< By the id of the server, see playRadiusDecal()
	struct Motion
	{
		UnsignedInt frame;  ///< Client frame of the last position
		Motion() : frame(0) {}
	};
	std::map<EntityId, Motion> m_motion;
	// Where each drawable was at the frame before and is now, for the frames that the client draws in between.
	struct Smoothed
	{
		Matrix3D from;        ///< Where it was drawn at the end of the frame before
		Matrix3D to;          ///< Where its track has it at the next frame
		Matrix3D logic;       ///< Where the logic has it in this frame
		Real turretFrom[2];   ///< Angle and pitch of the main turret
		Real turretTo[2];
		Real turretLogic[2];
		Bool hasTurret;
		Bool moving;          ///< It moved in the last frame of the logic
		UnsignedInt seen;     ///< The last frame it was there
		DrawableID drawable;  ///< A new object with the id of one that is gone has a new drawable
	};
	std::unordered_map<ObjectID, Smoothed> m_smoothed;
	std::vector<ObjectID> m_moving;
	BenchmarkRun m_benchmark;
	UnsignedInt m_lastViewFrame;       ///< The frame of the server that the frame of the logic before played
	Real m_framesPerUpdate;            ///< Frames of the server a frame of the logic plays, on average
	bool m_smoothMotion;
	bool m_shown;
	bool m_retaliationSent = false;    ///< The setting of retaliation went to the server
	Bool m_retaliation = TRUE;         ///< As it went
	UnsignedInt m_gameStartViewFrame;  ///< The view frame of the first frame of the game, or 0
	UnsignedInt m_restartRejoins = 0;  ///< Joins again of a server that started again (isUnknownSession)
	static const UnsignedInt MAX_RESTART_REJOINS = 3;
	std::map<UnsignedInt, AudioHandle> m_loopingSounds;  ///< Server handle to local handle of looping sounds
	std::map<ObjectID, KnownSuperweapon> m_superweapons;
	UnsignedInt64 m_defeatedPlayers;
	UnsignedInt64 m_victoriousPlayers = 0;
	bool m_gameOver = false;
	bool m_resultShown;
	ReplicatedPlayback m_playback;
	bool m_hasPlayback = false;
	struct EndOfGame
	{
		UnsignedInt start = 0;  ///< The client frame at which it began, or 0
		ScriptAction::ScriptActionType action = ScriptAction::DEFEAT;
		AsciiString track;
		AsciiString voice;
		bool voicePlayed = false;
		bool cheered = false;
		bool shown = false;
		bool silenced = false;
	};
	EndOfGame m_endOfGame;
	bool m_localDefeatShown;
	bool m_revealedAfterDefeat;
	bool m_paused;
	UnsignedInt m_pauseShownAt;
	Int m_pauseRequestedBy = -1;
	Int m_saveExitBy = -1;
	bool m_serverSilenceShown;
	bool m_awaitingWholeView = false;  ///< Connected again: the world waits for the whole view of the new connection
	uint64_t m_awaitingSinceMs = 0;
	UnsignedInt m_reconnects = 0;
	static constexpr uint64_t WHOLE_VIEW_WAIT_MS = 10000;
	UnsignedInt m_soundsPlayed;
	UnsignedInt m_soundsNotForLocal;
	UnsignedInt m_soundsFailed;
	UnsignedInt m_soundsCulled;
	UnsignedInt m_soundsMuted;
	UnsignedInt m_effectsPlayed;
	ServerLink::State m_lastState;
	UnsignedInt m_updates;
	Bool m_syncCheckDue;
	UnsignedInt m_snapshots;
	UnsignedInt m_unitOrdersLogged;
};

std::string s_configPath;
bool s_requested = false;
ClientSettings s_settings;
PuppetWorld* s_world = nullptr;
AsciiString s_startFailure;      ///< Why the last start of a game failed, for the page
Int s_playerCameraHeight = 100;  ///< How high the player lets the camera go, in percent of the game's limit
bool s_benchmarkCamera = false;  ///< A benchmark holds the camera at the height of its recording

/// How high the camera may go, in percent of the game's own limit, and how wide the terrain draws for it.
void applyCameraHeight(Int percent)
{
	// The game's own limit stays, for the next change.
	static const Real s_gameMaxCameraHeight = TheGlobalData->m_maxCameraHeight;
	const Int height = percent < 50 ? 50 : percent > 300 ? 300 : percent;
	const Real limit = s_gameMaxCameraHeight * static_cast<Real>(height) / 100.0f;
	if (limit == TheGlobalData->m_maxCameraHeight)
		return;
	TheWritableGlobalData->m_maxCameraHeight = limit;
	// The terrain draws wider around a higher camera, or the edges of the screen show nothing.
	TheWritableGlobalData->m_terrainDrawScale = height > 100 ? static_cast<Real>(height) / 100.0f : 1.0f;
	// The view takes its limit from there when it sets its default view, as a map does when it loads.
	if (TheTacticalView != nullptr)
		TheTacticalView->setDefaultView(DEG_TO_RADF(TheGlobalData->m_cameraPitch), DEG_TO_RADF(TheGlobalData->m_cameraYaw), 1.0f);
	AuthorityLog("the camera may go up to %.0f, %d%% of the game's limit", static_cast<double>(limit), height);
}

/// After a benchmark the camera goes as high as the player lets it again.
void releaseBenchmarkCamera()
{
	if (!s_benchmarkCamera)
		return;
	s_benchmarkCamera = false;
	applyCameraHeight(s_playerCameraHeight);
}

} // namespace

// ------------------------------------------------------------------------------------------------
void AuthoritativeClient::request(const char* configPath)
{
	s_configPath = configPath != nullptr ? configPath : "";
	s_requested = true;
}

Bool AuthoritativeClient::isRequested()
{
	return s_requested;
}

Bool AuthoritativeClient::startGame()
{
	OpenAuthorityLog(s_configPath.c_str());
	AuthorityLog("client starting with config \"%s\"", s_configPath.c_str());
	s_startFailure.clear();
	// TheSuperHackers @bugfix tedovichka 04/11/2026 Each config starts afresh: what the config before said and this one does
	// not stays out of it, as the recording and the spectator of a benchmark, or the relay of a match watched, which the
	// next match of the same engine took for its own (the native client keeps its engine between matches, and runs its
	// benchmark in it). The frame limit and the smooth motion that the lobby set during a game carry over, as before.
	{
		ClientSettings fresh;
		fresh.maxFps = s_settings.maxFps;
		fresh.smoothMotion = s_settings.smoothMotion;
		s_settings = fresh;
	}
	if (!loadSettings(s_configPath, s_settings))
		return FALSE;

	// The map loads like a skirmish game with the same options as on the server. The local
	// player is the slot of this client, found by the made up address of that slot.
	// The skirmish menu normally creates the game info. The client skips that menu.
	if (TheSkirmishGameInfo == nullptr)
	{
		TheSkirmishGameInfo = NEW SkirmishGameInfo;
		TheSkirmishGameInfo->init();
		TheSkirmishGameInfo->clearSlotList();
	}
	TheSkirmishGameInfo->reset();
	TheSkirmishGameInfo->enterGame();
	if (!ParseAsciiStringToGameInfo(TheSkirmishGameInfo, AsciiString(s_settings.gameOptions.c_str())))
	{
		AuthorityLog("the game options are not valid");
		return FALSE;
	}
	// A map the cache does not know would load an empty world under the objects of the server: the match does
	// not start. A custom map is among the maps of the user data, under the name the lobby gives it.
	const AsciiString map = findMatchMap(TheSkirmishGameInfo->getMap());
	if (map.isEmpty())
	{
		s_startFailure.format("the map %s is not there", TheSkirmishGameInfo->getMap().str());
		AuthorityLog("%s", s_startFailure.str());
		return FALSE;
	}
	if (map.compareNoCase(TheSkirmishGameInfo->getMap()) != 0)
	{
		AuthorityLog("the map is the custom map %s", map.str());
		TheSkirmishGameInfo->setMap(map);
	}
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		GameSlot* slot = TheSkirmishGameInfo->getSlot(i);
		if (slot != nullptr && slot->isHuman())
			slot->setIP(FAKE_SLOT_IP_BASE + static_cast<UnsignedInt>(i));
	}
	GameSlot* localSlot = TheSkirmishGameInfo->getSlot(s_settings.slot);
	if (localSlot == nullptr || !localSlot->isHuman())
	{
		AuthorityLog("slot %d is no human player", s_settings.slot);
		return FALSE;
	}
	TheSkirmishGameInfo->setLocalIP(FAKE_SLOT_IP_BASE + static_cast<UnsignedInt>(s_settings.slot));
	TheSkirmishGameInfo->startGame(0);
	AuthorityLog("game options accepted, the local slot is %d", TheSkirmishGameInfo->getLocalSlotNum());

	TheWritableGlobalData->m_pendingFile = TheSkirmishGameInfo->getMap();
	// The camera starts at its highest point and may come down from there. The map sets the view
	// from this limit when it loads, so it changes before. A benchmark holds the height of its recording
	// (the default when it names none) whatever the player chose, so that the runs of all players see the
	// same; zoom 1 of its camera is at that height.
	releaseBenchmarkCamera();
	if (s_settings.benchmark.empty())
	{
		setCameraHeight(s_settings.cameraHeight);
	}
	else
	{
		applyCameraHeight(s_settings.cameraHeight);
		s_benchmarkCamera = true;
	}
	InitRandom(TheSkirmishGameInfo->getSeed());

	GameMessage* message = TheMessageStream->appendMessage(GameMessage::MSG_NEW_GAME);
	message->appendIntegerArgument(GAME_SKIRMISH);
	message->appendIntegerArgument(DIFFICULTY_NORMAL);
	message->appendIntegerArgument(0);

	delete s_world;
	s_ownLeave = 0;
	s_world = new PuppetWorld(s_settings);
	AuthorityLog("loading the map %s as slot %d", TheSkirmishGameInfo->getMap().str(), s_settings.slot);
	return TRUE;
}

AsciiString AuthoritativeClient::takeStartFailure()
{
	const AsciiString failure = s_startFailure;
	s_startFailure.clear();
	return failure;
}

AsciiString AuthoritativeClient::findMatchMap(const AsciiString& map)
{
	if (TheMapCache == nullptr || map.isEmpty())
		return AsciiString::TheEmptyString;
	if (TheMapCache->findMap(map) != nullptr)
		return map;
	AsciiString gameMaps = TheMapCache->getMapDir();
	gameMaps.concat('\\');
	if (map.startsWithNoCase(gameMaps.str()))
	{
		AsciiString userMap = TheMapCache->getUserMapDir();
		userMap.concat('\\');
		userMap.concat(map.str() + gameMaps.getLength());
		if (TheMapCache->findMap(userMap) != nullptr)
			return userMap;
	}
	// A custom map in the game's own folder of maps, where the desktop client installs them, which only the
	// official maps of the archives have in the cache: it loads from there, an older copy maybe, so last.
	return TheFileSystem->doesFileExist(map.str()) ? map : AsciiString::TheEmptyString;
}

Bool AuthoritativeClient::isPuppetActive()
{
	return s_world != nullptr;
}

Bool AuthoritativeClient::isMatchShown()
{
	return s_world != nullptr && s_world->isShown();
}

Bool AuthoritativeClient::takeDataRejection(UnsignedInt& serverChecksum)
{
	serverChecksum = s_dataRejectedBy;
	s_dataRejectedBy = 0;
	return serverChecksum != 0;
}

UnsignedInt AuthoritativeClient::getProtocolVersion()
{
	return PROTOCOL_VERSION;
}

Bool AuthoritativeClient::takeProtocolRejection(UnsignedInt& serverVersion)
{
	serverVersion = s_protocolRejectedBy;
	s_protocolRejectedBy = 0;
	return serverVersion != 0;
}

Bool AuthoritativeClient::takeConnectionLoss()
{
	const Bool lost = s_connectionLost;
	s_connectionLost = FALSE;
	return lost;
}

Int AuthoritativeClient::takeOwnLeave()
{
	const Int leave = s_ownLeave;
	s_ownLeave = 0;
	return leave;
}

Bool AuthoritativeClient::takeFrameRateRejection(UnsignedInt& serverFramesPerSecond)
{
	serverFramesPerSecond = s_frameRateRejectedBy;
	s_frameRateRejectedBy = 0;
	return serverFramesPerSecond != 0;
}

UnsignedInt AuthoritativeClient::getViewFrame()
{
	return s_world != nullptr ? s_world->getViewFrame() : 0;
}

UnsignedInt AuthoritativeClient::getGameFrame()
{
	return s_world != nullptr ? s_world->getGameFrame() : 0;
}

void AuthoritativeClient::updatePuppet()
{
	if (s_world != nullptr)
		s_world->update();
}

void AuthoritativeClient::leaveGame()
{
	if (s_world == nullptr)
		return;
	s_world->leave(FALSE);
	delete s_world;
	s_world = nullptr;
	releaseBenchmarkCamera();
}

void AuthoritativeClient::surrender()
{
	if (s_world == nullptr)
		return;
	AuthorityLog("the player surrenders");
	s_ownLeave = 2;
	s_world->leave(TRUE);
	TheGameLogic->exitGame();
}

Bool AuthoritativeClient::reconnect(const char* configPath)
{
	const std::string path = configPath != nullptr ? configPath : "";
	AuthorityLog("the lobby has a new ticket for the match in \"%s\"", path.c_str());
	ClientSettings settings;
	if (s_world == nullptr || !loadSettings(path, settings))
		return FALSE;
	return s_world->reconnect(settings) ? TRUE : FALSE;
}

void AuthoritativeClient::vote(Int kind, Int serverPlayerIndex)
{
	if (s_world != nullptr && kind >= VOTE_KICK && kind <= VOTE_SAVE_EXIT)
		s_world->vote(static_cast<EngineVote>(kind), serverPlayerIndex);
}

void AuthoritativeClient::abandon()
{
	if (s_world == nullptr)
		return;
	AuthorityLog("the lobby ends the game, its server failed");
	s_ownLeave = 1;
	s_world->leave(TRUE);
	TheGameLogic->exitGame();
}

void AuthoritativeClient::smoothDrawables()
{
	if (s_world != nullptr)
		s_world->smoothDrawables();
}

void AuthoritativeClient::frameBegin()
{
	if (s_world != nullptr)
		s_world->benchmarkFrameBegin();
}

void AuthoritativeClient::frameEnd()
{
	if (s_world != nullptr)
		s_world->benchmarkFrameEnd();
}

void AuthoritativeClient::benchmarkMark(BenchmarkPart part)
{
	if (s_world != nullptr)
		s_world->benchmarkMark(part);
}

void AuthoritativeClient::benchmarkDrawStats(const unsigned (&counts)[BENCH_DRAW_STAT_COUNT])
{
	if (s_world != nullptr)
		s_world->benchmarkDrawStats(counts);
}

void AuthoritativeClient::setBenchmarkHook(BenchmarkHook hook)
{
	s_benchmarkHook = hook;
}

Bool AuthoritativeClient::isBenchmark()
{
	return !s_settings.benchmark.empty();
}

Bool AuthoritativeClient::isRecordedBenchmark()
{
	return isBenchmark() && s_settings.recordingOffset >= 0;
}

Int AuthoritativeClient::getBenchmarkDetail()
{
	return isBenchmark() ? s_settings.detail : -1;
}

void AuthoritativeClient::setMaxFps(Int fps)
{
	s_settings.maxFps = fps;
	if (s_world != nullptr)
		s_world->setMaxFps(fps);
}

void AuthoritativeClient::setSmoothMotion(Bool smooth)
{
	s_settings.smoothMotion = smooth != FALSE;
	if (s_world != nullptr)
		s_world->setSmoothMotion(smooth != FALSE);
}

void AuthoritativeClient::setCameraHeight(Int percent)
{
	s_playerCameraHeight = percent < 50 ? 50 : percent > 300 ? 300 : percent;
	// A benchmark keeps the height of its recording, the same for every player; the player's comes after it.
	if (s_benchmarkCamera)
	{
		AuthorityLog("the camera height of the player, %d%%, waits for the end of the benchmark", s_playerCameraHeight);
		return;
	}
	applyCameraHeight(s_playerCameraHeight);
}

Bool AuthoritativeClient::getPlayerStats(const Player* player, ReplicatedPlayerStats& out)
{
	return s_world != nullptr && s_world->getPlayerStats(player, out);
}

Bool AuthoritativeClient::getPlayback(ReplicatedPlayback& out)
{
	return s_world != nullptr && s_world->getPlayback(out);
}

void AuthoritativeClient::orderPlayback(Bool paused, UnsignedInt speed, Int seekFrame)
{
	if (s_world != nullptr)
		s_world->orderPlayback(paused, speed, seekFrame);
}

Int AuthoritativeClient::getGameResult(Player** players, Bool* won, Int most)
{
	return s_world != nullptr ? s_world->getGameResult(players, won, most) : 0;
}

Bool AuthoritativeClient::getSuperweaponTimer(ObjectID id, UnsignedInt& readyFrame, Bool& ready)
{
	return s_world != nullptr && s_world->getSuperweaponTimer(id, readyFrame, ready);
}

Int AuthoritativeClient::getWaypointPath(ObjectID id, const Coord3D*& points)
{
	points = nullptr;
	return s_world != nullptr ? s_world->getWaypointPath(id, points) : 0;
}

#endif // RTS_HAS_AUTHORITATIVE_SERVER
