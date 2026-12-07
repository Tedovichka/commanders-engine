// Clients of the authoritative server that play nothing: each joins with its token and acknowledges every
// snapshot and event, so that a test game of the server builds and sends what real clients get, also under
// the sanitizers, where the game of the clients does not run.
//   fake-clients [--data <checksum of the data of the game in hex>] [--attack <seconds> [--every <seconds>]
//                [--target <x>,<y>] [--frames-per-second <n>]] <server address> <port> <seconds> <join token in hex>...
// TheSuperHackers @feature tedovichka 03/11/2026 Lines on the standard input steer the clients, for the tests of
// pauses and endings (tools/softlock): "vote kick|wait|pause|resume <player index>" sends that vote of the game from
// every client, "leave" leaves the game on purpose, as at the end of the time.
// TheSuperHackers @feature tedovichka 03/11/2026 With --attack, the battle test of tools/battle-test: that long
// after its army came, each client selects all its units and orders them to attack-move to the target, by default
// the middle of the armies of all the clients, as a player would. --every orders it again so often. With
// --frames-per-second, the logic rate of the server, those seconds are of the game, counted in the frames of its
// snapshots, not of the clock: the orders come on the same frames whatever the speed of the server (bench-server).
// TheSuperHackers @feature tedovichka 03/11/2026 With --retaliation on|off, each client sends that setting of its player
// ("Units fire back when attacked") once the match shows, as the client of the game does, and counts the shots of its
// army: the test of retaliation (tools/retaliation-test).

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <poll.h>
#include <unistd.h>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "ByteStream.h"
#include "ClientConnection.h"
#include "UdpSocket.h"

using namespace NetAuthority;

namespace
{

// GameMessage::Type of Core/GameEngine/Include/Common/MessageStream.h, which this program does not include.
const uint32_t MSG_CREATE_SELECTED_GROUP = 1001;
const uint32_t MSG_DO_ATTACKMOVETO = 1069;
const uint32_t MSG_ENABLE_RETALIATION_MODE = 1097;
// ENGINE_EVENT_OWNED_OBJECT of NetAuthorityEngine.h: private state of an object of the receiving player, its id first.
const uint8_t ENGINE_EVENT_OWNED_OBJECT = 5;

/// The army of a client has come once this many new objects of one player are in its view.
const size_t ARMY_SIZE = 10;

struct FakeClient
{
	UdpSocket socket;
	std::unique_ptr<ClientConnection> connection;
	size_t events = 0;
	uint64_t bytes = 0;         ///< Received since the last report
	uint64_t datagrams = 0;
	int owner = -1;             ///< The player index of the client: the owner of the most new objects in its view
	bool baseline = false;      ///< The first view came, before the army
	EntityId newestAtStart = 0; ///< The newest object of the first view
	double armyAt = -1.0;       ///< When its army came, seconds from the start
	uint32_t armyFrame = 0;     ///< The frame of the server of the snapshot that showed the army
	double orderedAt = -1.0;
	std::set<EntityId> army;    ///< Its units: its new objects until the first order, not the shots of the battle after
	float armyX = 0.0f;         ///< The middle of its army until the first order
	float armyY = 0.0f;
	float armyZ = 0.0f;
	size_t units = 0;           ///< Its units in its view, those that live
	bool retaliationSent = false;
	EntityId ownedObject = 0;   ///< An object that a private event of its player named, which tells the player for sure
	std::map<EntityId, uint16_t> lastShots; ///< EntityState::shot of its units as last seen
	uint64_t shots = 0;         ///< Shots of its units seen
};

/// SIGINT or SIGTERM: the clients leave the game, as at the end of their time.
volatile std::sig_atomic_t s_stop = 0;

void onStop(int)
{
	s_stop = 1;
}

// ENGINE_COMMAND_VOTE and EngineVote of Core/GameEngine/Include/GameNetwork/NetAuthorityEngine.h.
const uint32_t ENGINE_COMMAND_VOTE = 0x7F000001;

/// A line of the standard input, if one came: the vote it asks for, or leave.
bool readControl(std::vector<std::unique_ptr<FakeClient> >& clients, std::string& pending)
{
	pollfd input = { STDIN_FILENO, POLLIN, 0 };
	if (poll(&input, 1, 0) <= 0 || (input.revents & POLLIN) == 0)
		return false;
	char buffer[256];
	const ssize_t size = read(STDIN_FILENO, buffer, sizeof(buffer));
	if (size <= 0)
		return false;
	pending.append(buffer, static_cast<size_t>(size));
	bool leave = false;
	for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1))
	{
		const std::string line = pending.substr(0, end);
		char kind[16];
		int player = 0;
		if (line == "leave")
		{
			leave = true;
			continue;
		}
		if (std::sscanf(line.c_str(), "vote %15s %d", kind, &player) != 2)
			continue;
		const std::string vote = kind;
		const int code = vote == "kick" ? 0 : vote == "wait" ? 1 : vote == "pause" ? 2 : vote == "resume" ? 3 : -1;
		if (code < 0)
			continue;
		CommandMessage command;
		command.type = ENGINE_COMMAND_VOTE;
		CommandArgument argument;
		argument.type = COMMAND_ARG_INTEGER;
		argument.integer[0] = code;
		command.arguments.push_back(argument);
		argument.integer[0] = player;
		command.arguments.push_back(argument);
		for (size_t i = 0; i < clients.size(); ++i)
			clients[i]->connection->queueCommand(command);
		std::printf("vote %s %d sent\n", kind, player);
		std::fflush(stdout);
	}
	return leave;
}

const char* stateName(ClientConnection::State state)
{
	switch (state)
	{
		case ClientConnection::STATE_CONNECTING: return "connecting";
		case ClientConnection::STATE_CONNECTED: return "connected";
		case ClientConnection::STATE_REJECTED: return "rejected";
		default: return "disconnected";
	}
}

/// Finds the player of the client and counts its objects; the first time it has an army, where it stands.
/// The player is the owner of most objects newer than those of the first view: the army that the scenario
/// made, of which no other player sees anything at its start. The objects of the map, of the civilians, which
/// the view has more of, are older.
void lookAtArmy(FakeClient& client, double now)
{
	const EntityMap& view = client.connection->getSnapshots().getView();
	if (!client.baseline)
	{
		if (view.empty())
			return;
		for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
			client.newestAtStart = std::max(client.newestAtStart, it->first);
		client.baseline = true;
		return;
	}
	// A private event names an object of the player: then the player is sure, whatever the client sees of others.
	if (client.owner < 0 && client.ownedObject != 0)
	{
		const EntityMap::const_iterator owned = view.find(client.ownedObject);
		if (owned != view.end())
			client.owner = owned->second.owner;
	}
	if (client.owner < 0)
	{
		std::map<int, size_t> owned;
		for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
		{
			if (it->first > client.newestAtStart)
				++owned[it->second.owner];
		}
		size_t most = 0;
		for (std::map<int, size_t>::const_iterator it = owned.begin(); it != owned.end(); ++it)
		{
			if (it->second > most)
			{
				most = it->second;
				client.owner = it->first;
			}
		}
		if (most < ARMY_SIZE)
		{
			client.owner = -1;
			return;
		}
	}
	// The scenario makes the army in one frame, but a snapshot may leave some of it for the next ones.
	if (client.orderedAt < 0.0)
	{
		for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
		{
			if (it->first > client.newestAtStart && it->second.owner == client.owner)
				client.army.insert(it->first);
		}
	}
	client.units = 0;
	double x = 0.0;
	double y = 0.0;
	double z = 0.0;
	for (std::set<EntityId>::const_iterator id = client.army.begin(); id != client.army.end(); ++id)
	{
		const EntityMap::const_iterator it = view.find(*id);
		if (it == view.end())
			continue;
		// The count in the low byte of the shot goes from 1 to 255 and round again; 0 is no shot yet.
		const uint16_t shot = it->second.shot;
		const std::map<EntityId, uint16_t>::iterator last = client.lastShots.find(*id);
		const int before = last != client.lastShots.end() ? (last->second & 0xFF) : 0;
		const int now = shot & 0xFF;
		if (now != before)
			client.shots += static_cast<uint64_t>(before == 0 ? now : (now - before + 255) % 255);
		client.lastShots[*id] = shot;
		++client.units;
		x += dequantizePosition(it->second.x);
		y += dequantizePosition(it->second.y);
		z += dequantizePosition(it->second.z);
	}
	if (client.armyAt < 0.0)
	{
		client.armyAt = now;
		client.armyFrame = client.connection->getSnapshots().getLatestFrame();
	}
	if (client.orderedAt < 0.0 && client.units > 0)
	{
		client.armyX = static_cast<float>(x / client.units);
		client.armyY = static_cast<float>(y / client.units);
		client.armyZ = static_cast<float>(z / client.units);
	}
}

/// Selects all units of the client and orders them to attack-move: commands have at most
/// MAX_ARGUMENTS_PER_COMMAND arguments, so the selection goes in parts, the first one a new group.
unsigned orderAttackMove(FakeClient& client, float x, float y, float z)
{
	const EntityMap& view = client.connection->getSnapshots().getView();
	CommandMessage select;
	unsigned selected = 0;
	for (std::set<EntityId>::const_iterator id = client.army.begin();; ++id)
	{
		const bool last = id == client.army.end();
		const EntityMap::const_iterator it = last ? view.end() : view.find(*id);
		if (!last && (it == view.end() || it->second.container != 0))
			continue;
		if (select.arguments.size() == MAX_ARGUMENTS_PER_COMMAND || (last && select.arguments.size() > 1))
		{
			client.connection->queueCommand(select);
			select.arguments.clear();
		}
		if (last)
			break;
		if (select.arguments.empty())
		{
			select.type = MSG_CREATE_SELECTED_GROUP;
			CommandArgument newGroup;
			newGroup.type = COMMAND_ARG_BOOLEAN;
			newGroup.integer[0] = selected == 0 ? 1 : 0;
			select.arguments.push_back(newGroup);
		}
		CommandArgument unit;
		unit.type = COMMAND_ARG_OBJECTID;
		unit.integer[0] = static_cast<int32_t>(*id);
		select.arguments.push_back(unit);
		++selected;
	}
	if (selected == 0)
		return 0;
	CommandMessage attack;
	attack.type = MSG_DO_ATTACKMOVETO;
	CommandArgument where;
	where.type = COMMAND_ARG_LOCATION;
	where.real[0] = x;
	where.real[1] = y;
	where.real[2] = z;
	attack.arguments.push_back(where);
	client.connection->queueCommand(attack);
	return selected;
}

} // namespace

int main(int argc, char** argv)
{
	// The server rejects a client of other data, which the checksum of the hello tells.
	uint32_t dataChecksum = 0;
	double attackSeconds = -1.0;
	double everySeconds = 0.0;
	bool hasTarget = false;
	double framesPerSecond = 0.0;
	int retaliation = -1;
	float targetX = 0.0f;
	float targetY = 0.0f;
	while (argc > 2 && argv[1][0] == '-' && argv[1][1] == '-')
	{
		const std::string option = argv[1];
		if (option == "--data")
			dataChecksum = static_cast<uint32_t>(std::strtoul(argv[2], nullptr, 16));
		else if (option == "--attack")
			attackSeconds = std::strtod(argv[2], nullptr);
		else if (option == "--every")
			everySeconds = std::strtod(argv[2], nullptr);
		else if (option == "--frames-per-second")
			framesPerSecond = std::strtod(argv[2], nullptr);
		else if (option == "--target" && std::sscanf(argv[2], "%f,%f", &targetX, &targetY) == 2)
			hasTarget = true;
		else if (option == "--retaliation" && (std::string(argv[2]) == "on" || std::string(argv[2]) == "off"))
			retaliation = std::string(argv[2]) == "on" ? 1 : 0;
		else
		{
			std::fprintf(stderr, "unknown option %s %s\n", argv[1], argv[2]);
			return 2;
		}
		argv += 2;
		argc -= 2;
	}
	if (argc < 5)
	{
		std::fprintf(stderr, "usage: fake-clients [--data <hex>] [--attack <seconds> [--every <seconds>] [--target <x>,<y>] [--frames-per-second <n>]] [--retaliation on|off] <server address> <port> <seconds> <join token in hex>...\n");
		return 2;
	}
	uint32_t ip = 0;
	if (!UdpSocket::parseIPv4(argv[1], ip))
	{
		std::fprintf(stderr, "not an address: %s\n", argv[1]);
		return 2;
	}
	const NetAddress server(ip, static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 10)));
	const double seconds = std::strtod(argv[3], nullptr);
	UdpSocket::startupNetworking();
	std::signal(SIGINT, onStop);
	std::signal(SIGTERM, onStop);

	std::vector<std::unique_ptr<FakeClient> > clients;
	for (int i = 4; i < argc; ++i)
	{
		std::unique_ptr<FakeClient> client(new FakeClient);
		if (!client->socket.open(0))
		{
			std::fprintf(stderr, "cannot open a socket\n");
			return 1;
		}
		client->connection.reset(new ClientConnection(server, std::strtoull(argv[i], nullptr, 16), client->socket));
		client->connection->setDataChecksum(dataChecksum);
		clients.push_back(std::move(client));
	}

	std::vector<uint8_t> buffer(UdpSocket::MAX_DATAGRAM_SIZE);
	std::string control;
	const auto start = std::chrono::steady_clock::now();
	auto lastReport = start;
	for (;;)
	{
		const auto now = std::chrono::steady_clock::now();
		const double elapsed = std::chrono::duration<double>(now - start).count();
		if (elapsed >= seconds || s_stop || readControl(clients, control))
			break;
		for (size_t i = 0; i < clients.size(); ++i)
		{
			FakeClient& client = *clients[i];
			NetAddress from;
			int size;
			while ((size = client.socket.receiveFrom(from, buffer.data(), buffer.size())) > 0)
			{
				client.bytes += static_cast<uint64_t>(size);
				++client.datagrams;
				client.connection->onDatagram(from, buffer.data(), static_cast<size_t>(size));
			}
			const std::vector<std::vector<uint8_t> > events = client.connection->takeEvents();
			client.events += events.size();
			for (size_t e = 0; e < events.size() && client.ownedObject == 0; ++e)
			{
				if (events[e].size() < 2 || events[e][0] != ENGINE_EVENT_OWNED_OBJECT)
					continue;
				ByteReader reader(events[e].data() + 1, events[e].size() - 1);
				uint64_t id = 0;
				if (reader.readVarU64(id))
					client.ownedObject = static_cast<EntityId>(id);
			}
			if ((attackSeconds >= 0.0 || retaliation >= 0) && client.connection->takeSnapshotApplied())
				lookAtArmy(client, elapsed);
			if (retaliation >= 0 && !client.retaliationSent && client.baseline)
			{
				CommandMessage command;
				command.type = MSG_ENABLE_RETALIATION_MODE;
				CommandArgument argument;
				argument.type = COMMAND_ARG_BOOLEAN;
				argument.integer[0] = retaliation;
				command.arguments.push_back(argument);
				client.connection->queueCommand(command);
				client.retaliationSent = true;
				std::printf("[%6.1f] client %u: retaliation %s sent\n", elapsed, static_cast<unsigned>(i), retaliation != 0 ? "on" : "off");
				std::fflush(stdout);
			}
		}

		// The orders: the target is the middle of the armies of all the clients that have one.
		if (attackSeconds >= 0.0)
		{
			for (size_t i = 0; i < clients.size(); ++i)
			{
				FakeClient& client = *clients[i];
				if (client.armyAt < 0.0)
					continue;
				// Seconds since the army came: of the game, by the frames of the snapshots, or of the clock.
				const double since = framesPerSecond > 0.0
					? static_cast<double>(client.connection->getSnapshots().getLatestFrame() - client.armyFrame) / framesPerSecond
					: elapsed - client.armyAt;
				if (since < attackSeconds || (client.orderedAt >= 0.0 && (everySeconds <= 0.0 || since < client.orderedAt + everySeconds)))
					continue;
				if (!hasTarget)
				{
					double sumX = 0.0;
					double sumY = 0.0;
					size_t armies = 0;
					for (size_t j = 0; j < clients.size(); ++j)
					{
						if (clients[j]->armyAt < 0.0)
							continue;
						sumX += clients[j]->armyX;
						sumY += clients[j]->armyY;
						++armies;
					}
					targetX = static_cast<float>(sumX / armies);
					targetY = static_cast<float>(sumY / armies);
					hasTarget = true;
				}
				const float x = targetX;
				const float y = targetY;
				const float z = client.armyZ;
				const unsigned selected = orderAttackMove(client, x, y, z);
				client.orderedAt = since;
				std::printf("[%6.1f] client %u (player %d): %u units ordered to attack-move to %.0f %.0f\n", elapsed,
					static_cast<unsigned>(i), client.owner, selected, x, y);
				std::fflush(stdout);
			}
		}
		for (size_t i = 0; i < clients.size(); ++i)
			clients[i]->connection->update();

		if (now - lastReport >= std::chrono::seconds(10))
		{
			const double interval = std::chrono::duration<double>(now - lastReport).count();
			lastReport = now;
			for (size_t i = 0; i < clients.size(); ++i)
			{
				FakeClient& client = *clients[i];
				std::printf("[%6.1f] client %u: %s, snapshot %u, view %u entities, %u own, %llu shots of them, %u events, received %.1f KB/s in %.0f datagrams/s\n",
					elapsed, static_cast<unsigned>(i), stateName(client.connection->getState()),
					static_cast<unsigned>(client.connection->getSnapshots().getLatestSequence()),
					static_cast<unsigned>(client.connection->getSnapshots().getView().size()), static_cast<unsigned>(client.units),
					static_cast<unsigned long long>(client.shots), static_cast<unsigned>(client.events), client.bytes / 1024.0 / interval,
					client.datagrams / interval);
				client.bytes = 0;
				client.datagrams = 0;
			}
			std::fflush(stdout);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}
	for (size_t i = 0; i < clients.size(); ++i)
	{
		if (clients[i]->owner >= 0)
			std::printf("client %u (player %d): %u of its %u units live, they fired %llu shots\n", static_cast<unsigned>(i), clients[i]->owner,
				static_cast<unsigned>(clients[i]->units), static_cast<unsigned>(clients[i]->army.size()),
				static_cast<unsigned long long>(clients[i]->shots));
	}
	std::fflush(stdout);
	// The players leave on purpose: a game of the server ends soon after the last one.
	for (size_t i = 0; i < clients.size(); ++i)
		clients[i]->connection->disconnect();
	return 0;
}
