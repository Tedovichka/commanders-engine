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

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "ClientConnection.h"
#include "FrameClock.h"
#include "GameServer.h"
#include "LatencySimulator.h"
#include "Protocol.h"
#include "UdpSocket.h"
#include "WorkerPool.h"

using namespace NetAuthority;

namespace
{

const NetAddress SERVER_ADDRESS = makeAddress(10, 0, 0, 1, 8088);
const NetAddress CLIENT_A = makeAddress(10, 0, 0, 2, 5000);
const NetAddress CLIENT_B = makeAddress(10, 0, 0, 3, 5000);
const NetAddress ATTACKER = makeAddress(10, 0, 0, 66, 5000);
const uint64_t TOKEN_A = 0x1111222233334444ull;
const uint64_t TOKEN_B = 0x5555666677778888ull;
const uint64_t TOKEN_SPECTATOR = 0x9999AAAABBBBCCCCull;

// A network that loses, duplicates and reorders datagrams in a repeatable way.
class FakeNetwork
{
public:
	struct Packet
	{
		NetAddress from;
		NetAddress to;
		std::vector<uint8_t> data;
	};

	class Endpoint : public DatagramSink
	{
	public:
		Endpoint(FakeNetwork& network, const NetAddress& self) : m_network(network), m_self(self) {}
		virtual void sendDatagram(const NetAddress& to, const uint8_t* data, size_t size) override
		{
			m_network.post(m_self, to, data, size);
		}
	private:
		FakeNetwork& m_network;
		NetAddress m_self;
	};

	FakeNetwork() : m_counter(0), m_lossPercent(0), m_duplicatePercent(0), m_reorder(false), m_largest(0) {}

	void setConditions(uint32_t lossPercent, uint32_t duplicatePercent, bool reorder)
	{
		m_lossPercent = lossPercent;
		m_duplicatePercent = duplicatePercent;
		m_reorder = reorder;
	}

	void post(const NetAddress& from, const NetAddress& to, const uint8_t* data, size_t size)
	{
		Packet packet;
		packet.from = from;
		packet.to = to;
		packet.data.assign(data, data + size);
		m_largest = size > m_largest ? size : m_largest;
		if (roll() < m_lossPercent)
			return;
		m_packets.push_back(packet);
		if (roll() < m_duplicatePercent)
			m_packets.push_back(packet);
	}

	std::vector<Packet> takeAll()
	{
		std::vector<Packet> packets(m_packets.begin(), m_packets.end());
		m_packets.clear();
		if (m_reorder && packets.size() > 1)
		{
			for (size_t i = 0; i + 1 < packets.size(); i += 2)
				std::swap(packets[i], packets[i + 1]);
		}
		return packets;
	}

	size_t getQueuedCount() const { return m_packets.size(); }
	size_t getLargestDatagram() const { return m_largest; }

private:
	uint32_t roll()
	{
		uint32_t x = ++m_counter * 2654435761u;
		x ^= x >> 13;
		return x % 100;
	}

	std::deque<Packet> m_packets;
	uint32_t m_counter;
	uint32_t m_lossPercent;
	uint32_t m_duplicatePercent;
	bool m_reorder;
	size_t m_largest;
};

// A server endpoint that the threads of a pool may send through at once, as through a socket: the server then sends
// the snapshot of each client from the thread that built it. It counts the threads that sent.
class SharedEndpoint : public DatagramSink
{
public:
	SharedEndpoint(FakeNetwork& network, const NetAddress& self) : m_inner(network, self) {}
	virtual void sendDatagram(const NetAddress& to, const uint8_t* data, size_t size) override
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		m_inner.sendDatagram(to, data, size);
		m_threads.insert(std::this_thread::get_id());
	}
	virtual bool canSendFromThreads() const override { return true; }
	size_t getThreadCount() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_threads.size();
	}
private:
	mutable std::mutex m_mutex;
	FakeNetwork::Endpoint m_inner;
	std::set<std::thread::id> m_threads;
};

class AllowAllPolicy : public CommandPolicy
{
public:
	virtual bool isCommandAllowed(int, const CommandMessage& command) const override { return command.type != 666; }
};

class FixedViews : public SlotViewProvider
{
public:
	virtual const EntityMap& getViewForSlot(int slot) const override { return views[static_cast<size_t>(slot)]; }
	std::vector<EntityMap> views;
};

CommandMessage makeCommand(uint32_t type, int32_t value)
{
	CommandMessage command;
	command.type = type;
	CommandArgument argument;
	argument.type = COMMAND_ARG_INTEGER;
	argument.integer[0] = value;
	command.arguments.push_back(argument);
	return command;
}

// One server, two clients, and the plumbing to run frames between them.
struct Harness
{
	explicit Harness(const ServerConfig& config)
		: serverEndpoint(network, SERVER_ADDRESS)
		, clientEndpointA(network, CLIENT_A)
		, clientEndpointB(network, CLIENT_B)
		, server(config, serverEndpoint, &policy, 0xC0FFEEull)
		, clientA(SERVER_ADDRESS, TOKEN_A, clientEndpointA)
		, clientB(SERVER_ADDRESS, TOKEN_B, clientEndpointB)
		, frame(0)
	{
		views.views.resize(config.joinTokens.size() + config.spectatorTokens.size());
	}

	void deliver()
	{
		const std::vector<FakeNetwork::Packet> packets = network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			const FakeNetwork::Packet& p = packets[i];
			if (p.to == SERVER_ADDRESS)
				server.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_A)
				clientA.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_B)
				clientB.onDatagram(p.from, p.data.data(), p.data.size());
		}
	}

	void runFrame()
	{
		++frame;
		clientA.update();
		clientB.update();
		deliver();
		server.update(frame);
		std::vector<ServerCommand> commands = server.takeCommands();
		received.insert(received.end(), commands.begin(), commands.end());
		server.sendSnapshots(frame, views);
		deliver();
	}

	void runFrames(int count)
	{
		for (int i = 0; i < count; ++i)
			runFrame();
	}

	FakeNetwork network;
	FakeNetwork::Endpoint serverEndpoint;
	FakeNetwork::Endpoint clientEndpointA;
	FakeNetwork::Endpoint clientEndpointB;
	AllowAllPolicy policy;
	FixedViews views;
	GameServer server;
	ClientConnection clientA;
	ClientConnection clientB;
	std::vector<ServerCommand> received;
	uint32_t frame;
};

ServerConfig makeConfig()
{
	ServerConfig config;
	config.joinTokens.push_back(TOKEN_A);
	config.joinTokens.push_back(TOKEN_B);
	return config;
}

} // namespace

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityProtocol, CommandsRoundTripEveryArgumentType)
{
	CommandMessage command;
	command.type = 1049;
	for (int type = 0; type < COMMAND_ARG_TYPE_COUNT; ++type)
	{
		CommandArgument argument;
		argument.type = static_cast<CommandArgumentType>(type);
		argument.integer[0] = -7 * type;
		argument.integer[1] = 100000 + type;
		argument.integer[2] = INT32_MIN;
		argument.integer[3] = INT32_MAX;
		argument.real[0] = 1.5f * static_cast<float>(type);
		argument.real[1] = -0.0f;
		argument.real[2] = 1e30f;
		command.arguments.push_back(argument);
	}

	ByteWriter writer;
	writeCommand(writer, command);
	ByteReader reader(writer.getBytes().data(), writer.getSize());
	CommandMessage decoded;
	ASSERT_TRUE(readCommand(reader, decoded));
	EXPECT_TRUE(reader.isAtEnd());
	EXPECT_TRUE(decoded == command);
}

TEST(NetAuthorityProtocol, RejectsInvalidCommandsAndHeaders)
{
	ByteWriter badType;
	badType.writeVarU64(1049);
	badType.writeVarU64(1);
	badType.writeU8(COMMAND_ARG_TYPE_COUNT);
	ByteReader badTypeReader(badType.getBytes().data(), badType.getSize());
	CommandMessage out;
	EXPECT_FALSE(readCommand(badTypeReader, out));

	// More arguments than the bytes that follow could hold.
	ByteWriter tooMany;
	tooMany.writeVarU64(1049);
	tooMany.writeVarU64(MAX_ARGUMENTS_PER_COMMAND + 1);
	ByteReader tooManyReader(tooMany.getBytes().data(), tooMany.getSize());
	EXPECT_FALSE(readCommand(tooManyReader, out));

	// More arguments than the server takes, all there: read whole, for the server to refuse.
	CommandMessage big = makeCommand(1049, 7);
	while (big.arguments.size() <= MAX_ARGUMENTS_PER_COMMAND)
		big.arguments.push_back(big.arguments[0]);
	ByteWriter bigWriter;
	writeCommand(bigWriter, big);
	ByteReader bigReader(bigWriter.getBytes().data(), bigWriter.getSize());
	ASSERT_TRUE(readCommand(bigReader, out));
	EXPECT_TRUE(bigReader.isAtEnd());
	EXPECT_TRUE(out == big);

	ByteWriter header;
	writePacketHeader(header, PACKET_CLIENT_HELLO, 0);
	std::vector<uint8_t> wrongVersion = header.getBytes();
	wrongVersion[2] = PROTOCOL_VERSION + 1;
	ByteReader versionReader(wrongVersion.data(), wrongVersion.size());
	PacketHeader parsed;
	EXPECT_FALSE(readPacketHeader(versionReader, parsed));
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityServer, ClientsJoinWithTheirTokens)
{
	Harness h(makeConfig());
	h.runFrames(2);
	EXPECT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(h.clientB.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(h.clientA.getSlot(), 0);
	EXPECT_EQ(h.clientB.getSlot(), 1);
	EXPECT_EQ(h.server.getConnectedCount(), 2);
}

TEST(NetAuthorityServer, UnknownTokenIsRejected)
{
	Harness h(makeConfig());
	FakeNetwork::Endpoint attackerEndpoint(h.network, ATTACKER);
	ClientConnection attacker(SERVER_ADDRESS, 0xBADBADull, attackerEndpoint);
	attacker.update();
	const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	for (size_t i = 0; i < packets.size(); ++i)
		h.server.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
	const std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	attacker.onDatagram(replies[0].from, replies[0].data.data(), replies[0].data.size());
	EXPECT_EQ(attacker.getState(), ClientConnection::STATE_REJECTED);
	EXPECT_EQ(attacker.getCloseReason(), REJECT_UNKNOWN_TOKEN);
	EXPECT_EQ(h.server.getConnectedCount(), 0);
}

TEST(NetAuthorityServer, AClientOfOtherGameDataIsRejected)
{
	ServerConfig config = makeConfig();
	config.dataChecksum = 0x1234ABCDu;
	Harness h(config);
	FakeNetwork::Endpoint otherEndpoint(h.network, ATTACKER);
	ClientConnection other(SERVER_ADDRESS, TOKEN_A, otherEndpoint);
	other.setDataChecksum(0x1234ABCEu);
	other.update();
	const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	for (size_t i = 0; i < packets.size(); ++i)
	{
		if (packets[i].from == ATTACKER)
			h.server.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
	}
	const std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	other.onDatagram(replies[0].from, replies[0].data.data(), replies[0].data.size());
	EXPECT_EQ(other.getState(), ClientConnection::STATE_REJECTED);
	EXPECT_EQ(other.getCloseReason(), REJECT_GAME_DATA);
	EXPECT_EQ(other.getServerDataChecksum(), 0x1234ABCDu);
	EXPECT_EQ(h.server.getConnectedCount(), 0);
	const std::vector<GameServer::DataReject> rejects = h.server.takeDataRejects();
	ASSERT_EQ(rejects.size(), 1u);
	EXPECT_EQ(rejects[0].checksum, 0x1234ABCEu);
	EXPECT_EQ(rejects[0].slot, 0);

	// The same token with the data of the server joins.
	FakeNetwork::Endpoint sameEndpoint(h.network, ATTACKER);
	ClientConnection same(SERVER_ADDRESS, TOKEN_A, sameEndpoint);
	same.setDataChecksum(0x1234ABCDu);
	same.update();
	const std::vector<FakeNetwork::Packet> hello = h.network.takeAll();
	for (size_t i = 0; i < hello.size(); ++i)
	{
		if (hello[i].from == ATTACKER)
			h.server.onDatagram(hello[i].from, hello[i].data.data(), hello[i].data.size());
	}
	EXPECT_EQ(h.server.getConnectedCount(), 1);
}

TEST(NetAuthorityServer, AClientOfAnotherRateOfTheLogicIsRejectedAndLearnsTheServers)
{
	ServerConfig config = makeConfig();
	config.framesPerSecond = 45;
	Harness h(config);
	const auto hello = [&h](ClientConnection& client)
	{
		client.update();
		const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			if (packets[i].from == ATTACKER)
				h.server.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
		}
		const std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
		for (size_t i = 0; i < replies.size(); ++i)
		{
			if (replies[i].to == ATTACKER)
				client.onDatagram(replies[i].from, replies[i].data.data(), replies[i].data.size());
		}
	};
	FakeNetwork::Endpoint otherEndpoint(h.network, ATTACKER);
	ClientConnection other(SERVER_ADDRESS, TOKEN_A, otherEndpoint);
	other.setFramesPerSecond(30);
	hello(other);
	EXPECT_EQ(other.getState(), ClientConnection::STATE_REJECTED);
	EXPECT_EQ(other.getCloseReason(), REJECT_FRAME_RATE);
	EXPECT_EQ(other.getServerFramesPerSecond(), 45u);
	const std::vector<GameServer::DataReject> rejects = h.server.takeDataRejects();
	ASSERT_EQ(rejects.size(), 1u);
	EXPECT_EQ(rejects[0].framesPerSecond, 30u);
	EXPECT_EQ(h.server.getConnectedCount(), 0);

	// The same rate joins, and the welcome says it.
	FakeNetwork::Endpoint sameEndpoint(h.network, ATTACKER);
	ClientConnection same(SERVER_ADDRESS, TOKEN_A, sameEndpoint);
	same.setFramesPerSecond(45);
	hello(same);
	EXPECT_EQ(same.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(same.getServerFramesPerSecond(), 45u);
	EXPECT_EQ(h.server.getConnectedCount(), 1);
}

TEST(NetAuthorityServer, SnapshotsSpreadEvenlyOverARateTheyDoNotDivide)
{
	ServerConfig config = makeConfig();
	config.framesPerSecond = 45;
	config.snapshotsPerSecond = 30;
	Harness h(config);
	uint32_t snapshots = 0;
	uint32_t gap = 0;
	uint32_t longestGap = 0;
	for (uint32_t frame = 1; frame <= 450; ++frame)
	{
		if (h.server.isSnapshotFrame(frame))
		{
			++snapshots;
			gap = 0;
		}
		else
			longestGap = std::max(longestGap, ++gap);
	}
	EXPECT_EQ(snapshots, 300u);
	EXPECT_EQ(longestGap, 1u);
}

TEST(NetAuthorityServer, AClientOfAnotherProtocolHearsWhyInItsOwnVersion)
{
	// The hello of an engine of protocol 11, as a tab of the browser of before an update keeps it.
	Harness h(makeConfig());
	ByteWriter hello;
	writePacketHeaderOfVersion(hello, 11, PACKET_CLIENT_HELLO, 0);
	hello.writeVarU64(TOKEN_A);
	hello.writeVarU64(0x1234ABCDu);
	h.server.onDatagram(ATTACKER, hello.getBytes().data(), hello.getSize());
	const std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	// What the reader of protocol 11 takes: its own header, a reject, the reason; then the version of the server.
	const std::vector<uint8_t>& reply = replies[0].data;
	ASSERT_GE(reply.size(), 7u);
	EXPECT_EQ(reply[0], PROTOCOL_MAGIC_0);
	EXPECT_EQ(reply[1], PROTOCOL_MAGIC_1);
	EXPECT_EQ(reply[2], 11u);
	EXPECT_EQ(reply[3], static_cast<uint8_t>(PACKET_SERVER_REJECT));
	EXPECT_EQ(reply[4], 0u);
	EXPECT_EQ(reply[5], static_cast<uint8_t>(REJECT_PROTOCOL_VERSION));
	ByteReader rest(reply.data() + 6, reply.size() - 6);
	uint32_t version = 0;
	ASSERT_TRUE(rest.readVarU32(version));
	EXPECT_EQ(version, static_cast<uint32_t>(PROTOCOL_VERSION));
	const std::vector<GameServer::DataReject> rejects = h.server.takeDataRejects();
	ASSERT_EQ(rejects.size(), 1u);
	EXPECT_EQ(rejects[0].protocolVersion, 11u);
	EXPECT_EQ(rejects[0].slot, 0);
	EXPECT_EQ(h.server.getConnectedCount(), 0);

	// The next hello within a second is answered too, but the log hears of it once.
	h.server.onDatagram(ATTACKER, hello.getBytes().data(), hello.getSize());
	EXPECT_EQ(h.network.takeAll().size(), 1u);
	EXPECT_TRUE(h.server.takeDataRejects().empty());

	// A client of this version that a newer server rejects learns the newer version.
	FakeNetwork::Endpoint endpoint(h.network, ATTACKER);
	ClientConnection client(SERVER_ADDRESS, TOKEN_A, endpoint);
	ByteWriter reject;
	writePacketHeader(reject, PACKET_SERVER_REJECT, 0);
	reject.writeU8(static_cast<uint8_t>(REJECT_PROTOCOL_VERSION));
	reject.writeVarU64(PROTOCOL_VERSION + 1u);
	client.onDatagram(SERVER_ADDRESS, reject.getBytes().data(), reject.getSize());
	EXPECT_EQ(client.getState(), ClientConnection::STATE_REJECTED);
	EXPECT_EQ(client.getCloseReason(), REJECT_PROTOCOL_VERSION);
	EXPECT_EQ(client.getServerProtocolVersion(), static_cast<uint32_t>(PROTOCOL_VERSION + 1u));
}

TEST(NetAuthorityServer, CommandsArriveExactlyOnceInOrderOverABadNetwork)
{
	Harness h(makeConfig());
	h.network.setConditions(30, 20, true);
	for (int frame = 0; frame < 200 && h.clientA.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	for (int32_t i = 0; i < 300; ++i)
	{
		h.clientA.queueCommand(makeCommand(1001, i));
		if (i % 3 == 0)
			h.runFrame();
	}
	for (int frame = 0; frame < 300 && h.clientA.getPendingCommandCount() > 0; ++frame)
		h.runFrame();

	std::vector<int32_t> fromA;
	for (size_t i = 0; i < h.received.size(); ++i)
	{
		if (h.received[i].slot == 0)
			fromA.push_back(h.received[i].command.arguments[0].integer[0]);
		EXPECT_NE(h.received[i].slot, 1);
	}
	ASSERT_EQ(fromA.size(), 300u);
	for (size_t i = 0; i < fromA.size(); ++i)
		EXPECT_EQ(fromA[i], static_cast<int32_t>(i));
	EXPECT_EQ(h.clientA.getPendingCommandCount(), 0u);
}

TEST(NetAuthorityServer, PolicyAndRateLimitStopCommands)
{
	ServerConfig config = makeConfig();
	config.commandBurst = 10;
	config.commandsPerSecond = 30;
	Harness h(config);
	h.runFrames(2);

	h.clientA.queueCommand(makeCommand(666, 0));
	for (int32_t i = 0; i < 40; ++i)
		h.clientA.queueCommand(makeCommand(1001, i));
	h.runFrames(3);

	EXPECT_EQ(h.server.getStatistics(0).rejectedByPolicy, 1u);
	EXPECT_GT(h.server.getStatistics(0).rejectedByRateLimit, 0u);
	EXPECT_LE(h.server.getStatistics(0).acceptedCommands, 13u);
	EXPECT_EQ(h.clientA.getPendingCommandCount(), 0u);
}

// A command of too many arguments made every packet after it malformed: the client repeated it, never acknowledged,
// and no order of the player arrived any more.
TEST(NetAuthorityServer, ACommandOfTooManyArgumentsIsRefusedAndTheOnesAfterItArrive)
{
	Harness h(makeConfig());
	h.runFrames(2);
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	CommandMessage big = makeCommand(1001, -1);
	while (big.arguments.size() <= MAX_ARGUMENTS_PER_COMMAND)
		big.arguments.push_back(big.arguments[0]);
	h.clientA.queueCommand(big);
	for (int32_t i = 0; i < 3; ++i)
		h.clientA.queueCommand(makeCommand(1001, i));
	h.runFrames(5);

	EXPECT_EQ(h.server.getStatistics(0).rejectedTooLarge, 1u);
	EXPECT_EQ(h.server.getStatistics(0).malformedPackets, 0u);
	EXPECT_EQ(h.server.getStatistics(0).acceptedCommands, 3u);
	EXPECT_EQ(h.clientA.getPendingCommandCount(), 0u);
	std::vector<int32_t> fromA;
	for (size_t i = 0; i < h.received.size(); ++i)
		if (h.received[i].slot == 0)
			fromA.push_back(h.received[i].command.arguments[0].integer[0]);
	EXPECT_EQ(fromA, (std::vector<int32_t>{ 0, 1, 2 }));
}

// Commands of many arguments go in several datagrams, each within MAX_COMMANDS_DATAGRAM, and all arrive in order.
TEST(NetAuthorityServer, LargeCommandsGoInSeveralDatagramsAndArriveInOrder)
{
	Harness h(makeConfig());
	h.runFrames(2);
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	for (int32_t i = 0; i < 6; ++i)
	{
		CommandMessage large = makeCommand(1001, i);
		while (large.arguments.size() < 1500)
			large.arguments.push_back(large.arguments[0]);
		h.clientA.queueCommand(large);
	}
	h.clientA.update();
	const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	ASSERT_EQ(packets.size(), 1u);
	EXPECT_LE(packets[0].data.size(), MAX_COMMANDS_DATAGRAM);
	h.server.onDatagram(packets[0].from, packets[0].data.data(), packets[0].data.size());
	for (int frame = 0; frame < 100 && h.clientA.getPendingCommandCount() > 0; ++frame)
		h.runFrame();
	h.runFrames(2);

	EXPECT_EQ(h.clientA.getPendingCommandCount(), 0u);
	EXPECT_EQ(h.server.getStatistics(0).acceptedCommands, 6u);
	EXPECT_EQ(h.server.getStatistics(0).malformedPackets, 0u);
	std::vector<int32_t> fromA;
	for (size_t i = 0; i < h.received.size(); ++i)
		if (h.received[i].slot == 0)
		{
			EXPECT_EQ(h.received[i].command.arguments.size(), 1500u);
			fromA.push_back(h.received[i].command.arguments[0].integer[0]);
		}
	EXPECT_EQ(fromA, (std::vector<int32_t>{ 0, 1, 2, 3, 4, 5 }));
}

TEST(NetAuthorityServer, PacketsFromAnotherAddressAreIgnored)
{
	Harness h(makeConfig());
	h.runFrames(2);
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	// Capture a genuine command packet of client A and replay it from the attacker's address.
	h.clientA.queueCommand(makeCommand(1001, 42));
	h.clientA.update();
	std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	ASSERT_EQ(packets.size(), 1u);
	h.server.onDatagram(ATTACKER, packets[0].data.data(), packets[0].data.size());
	EXPECT_TRUE(h.server.takeCommands().empty());
	// A session that the server knows does not hear that it is gone from another address.
	EXPECT_EQ(h.network.getQueuedCount(), 0u);

	h.server.onDatagram(packets[0].from, packets[0].data.data(), packets[0].data.size());
	const std::vector<ServerCommand> commands = h.server.takeCommands();
	ASSERT_EQ(commands.size(), 1u);
	EXPECT_EQ(commands[0].slot, 0);
}

TEST(NetAuthorityServer, AClientWhoseAddressFellSilentGoesOnFromANewOne)
{
	Harness h(makeConfig());
	h.runFrames(2);
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	// The tunnel of client A stalls for over a second: nothing of it arrives.
	for (int frame = 0; frame < 70; ++frame)
	{
		h.server.update(++h.frame);
		h.network.takeAll();
	}

	// Its new tunnel brings its packets from a new address, with its session.
	const NetAddress moved = makeAddress(127, 0, 0, 1, 7000);
	h.clientA.queueCommand(makeCommand(1001, 42));
	h.clientA.update();
	std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	ASSERT_EQ(packets.size(), 1u);
	h.server.onDatagram(moved, packets[0].data.data(), packets[0].data.size());
	std::vector<ServerCommand> commands = h.server.takeCommands();
	ASSERT_EQ(commands.size(), 1u);
	EXPECT_EQ(commands[0].slot, 0);
	EXPECT_EQ(h.server.getStatistics(0).addressMoves, 1u);

	// The server answers there, and a late packet of the old tunnel does not take it back.
	h.server.sendSnapshots(++h.frame, h.views);
	packets = h.network.takeAll();
	bool answeredThere = false;
	for (size_t i = 0; i < packets.size(); ++i)
		answeredThere = answeredThere || packets[i].to == moved;
	EXPECT_TRUE(answeredThere);
	h.clientA.queueCommand(makeCommand(1001, 43));
	h.clientA.update();
	packets = h.network.takeAll();
	ASSERT_EQ(packets.size(), 1u);
	h.server.onDatagram(CLIENT_A, packets[0].data.data(), packets[0].data.size());
	EXPECT_TRUE(h.server.takeCommands().empty());
	EXPECT_EQ(h.server.getStatistics(0).addressMoves, 1u);
}

TEST(NetAuthorityServer, SnapshotsConvergeOverABadNetwork)
{
	Harness h(makeConfig());
	h.network.setConditions(25, 10, true);
	for (int frame = 0; frame < 200 && h.clientB.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();

	for (int frame = 0; frame < 120; ++frame)
	{
		EntityState tank;
		tank.templateId = 7;
		tank.owner = 1;
		tank.x = frame * 8;
		h.views.views[1][100] = tank;
		if (frame == 60)
			h.views.views[1][200] = tank;
		if (frame == 90)
			h.views.views[1].erase(200);
		h.runFrame();
	}
	h.network.setConditions(0, 0, false);
	h.runFrames(3);
	EXPECT_TRUE(h.clientB.getSnapshots().getView() == h.views.views[1]);
	EXPECT_TRUE(h.clientA.getSnapshots().getView().empty());
}

TEST(NetAuthorityServer, AClientBehindASlowLinkGetsItsWholeViewAndKeepsIt)
{
	ServerConfig config = makeConfig();
	config.maxSnapshotBytes = 8 * 1024;
	Harness h(config);
	for (int frame = 0; frame < 200 && (h.clientA.getState() != ClientConnection::STATE_CONNECTED
		|| h.clientB.getState() != ClientConnection::STATE_CONNECTED); ++frame)
		h.runFrame();
	ASSERT_EQ(h.clientB.getState(), ClientConnection::STATE_CONNECTED);

	// A world that no single snapshot carries, and a client whose snapshots arrive 90 frames late: longer than
	// the history of the server lasts if it sends one every frame.
	const EntityId count = 1500;
	for (EntityId id = 1; id <= count; ++id)
	{
		EntityState unit;
		unit.templateId = 7;
		unit.owner = 1;
		unit.x = static_cast<int32_t>(id) * 16;
		h.views.views[1][id] = unit;
	}
	const uint32_t delay = 90;
	std::deque<std::pair<uint32_t, FakeNetwork::Packet> > late;
	const auto deliver = [&h, &late]()
	{
		const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			const FakeNetwork::Packet& p = packets[i];
			if (p.to == SERVER_ADDRESS)
				h.server.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_A)
				h.clientA.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_B)
				late.push_back(std::make_pair(h.frame + delay, p));
		}
		while (!late.empty() && late.front().first <= h.frame)
		{
			const FakeNetwork::Packet& p = late.front().second;
			h.clientB.onDatagram(p.from, p.data.data(), p.data.size());
			late.pop_front();
		}
	};

	bool whole = false;
	size_t fewestAfterWhole = count;
	for (int frame = 0; frame < 1200; ++frame)
	{
		// Some units move all the time.
		for (EntityId id = 1; id <= 20; ++id)
			h.views.views[1][id].x += 8;
		++h.frame;
		h.clientA.update();
		h.clientB.update();
		deliver();
		h.server.update(h.frame);
		h.server.takeCommands();
		h.server.sendSnapshots(h.frame, h.views);
		deliver();
		const size_t known = h.clientB.getSnapshots().getView().size();
		if (known == count)
			whole = true;
		else if (whole && known < fewestAfterWhole)
			fewestAfterWhole = known;
	}
	// It got the whole world, and no unit of it went away again.
	EXPECT_TRUE(whole);
	EXPECT_EQ(fewestAfterWhole, static_cast<size_t>(count));
	EXPECT_GT(h.server.getStatistics(1).snapshotsHeldBack, 0u);
}

TEST(NetAuthorityServer, EventsAreDeliveredReliablyInOrder)
{
	Harness h(makeConfig());
	h.network.setConditions(30, 20, true);
	for (int frame = 0; frame < 200 && h.clientA.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();

	std::vector<std::vector<uint8_t> > received;
	for (uint8_t i = 0; i < 100; ++i)
	{
		ASSERT_TRUE(h.server.queueEvent(0, std::vector<uint8_t>(3, i)));
		h.runFrame();
		std::vector<std::vector<uint8_t> > events = h.clientA.takeEvents();
		received.insert(received.end(), events.begin(), events.end());
	}
	for (int frame = 0; frame < 100; ++frame)
	{
		h.runFrame();
		std::vector<std::vector<uint8_t> > events = h.clientA.takeEvents();
		received.insert(received.end(), events.begin(), events.end());
	}
	ASSERT_EQ(received.size(), 100u);
	for (size_t i = 0; i < received.size(); ++i)
		EXPECT_EQ(received[i][0], static_cast<uint8_t>(i));
	EXPECT_EQ(h.clientA.getSkippedEvents(), 0u);
}

TEST(NetAuthorityServer, ManyEventsArriveWithinARoundTripOverASlowLink)
{
	Harness h(makeConfig());
	for (int frame = 0; frame < 200 && h.clientA.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	// What the server sends client A arrives 15 frames late, as a quarter of a second through tunnels.
	const uint32_t delay = 15;
	std::deque<std::pair<uint32_t, FakeNetwork::Packet> > late;
	const auto deliver = [&h, &late]()
	{
		const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			const FakeNetwork::Packet& p = packets[i];
			if (p.to == SERVER_ADDRESS)
				h.server.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_A)
				late.push_back(std::make_pair(h.frame + 15, p));
			else if (p.to == CLIENT_B)
				h.clientB.onDatagram(p.from, p.data.data(), p.data.size());
		}
		while (!late.empty() && late.front().first <= h.frame)
		{
			const FakeNetwork::Packet& p = late.front().second;
			h.clientA.onDatagram(p.from, p.data.data(), p.data.size());
			late.pop_front();
		}
	};
	const auto step = [&h, &deliver]()
	{
		++h.frame;
		h.clientA.update();
		h.clientB.update();
		deliver();
		h.server.update(h.frame);
		h.server.takeCommands();
		h.server.sendSnapshots(h.frame, h.views);
		deliver();
	};

	// A busy game: 50 events a frame for a second, as sounds, effects and the private state of a player.
	size_t received = 0;
	uint32_t lastArrival = 0;
	for (int frame = 0; frame < 60; ++frame)
	{
		for (int i = 0; i < 50; ++i)
			ASSERT_TRUE(h.server.queueEvent(0, std::vector<uint8_t>(40, static_cast<uint8_t>(i))));
		step();
		received += h.clientA.takeEvents().size();
	}
	for (int frame = 0; frame < 60 && received < 3000; ++frame)
	{
		step();
		received += h.clientA.takeEvents().size();
		lastArrival = static_cast<uint32_t>(frame);
	}
	// All came within the delay of the link and a few frames, not one window of packets a round trip after another.
	EXPECT_EQ(received, 3000u);
	EXPECT_LE(lastArrival, delay + 5);
	EXPECT_EQ(h.clientA.getSkippedEvents(), 0u);
	// The statistics tell the wait of the events: the delay of the link and a little. Some went again only
	// while the round trip that the server knew was that of the link before it slowed down.
	step();
	const SlotStatistics& stats = h.server.getStatistics(0);
	EXPECT_EQ(stats.eventsAcknowledged, 3000u);
	EXPECT_LE(stats.longestEventWait, delay + 5);
	EXPECT_LE(stats.eventResends, 5u);
	EXPECT_GE(stats.mostPendingEvents, 50u);
}

// The game drops a datagram of events that it read too late: the client keeps the events after it, and
// the server sends the hole again, not everything after it.
TEST(NetAuthorityServer, AHoleOfEventsGoesAgainAloneWhileTheEventsAfterItWait)
{
	Harness h(makeConfig());
	for (int frame = 0; frame < 200 && h.clientA.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	bool dropped = false;
	size_t eventBytesAfterDrop = 0;
	const auto deliver = [&h, &dropped, &eventBytesAfterDrop]()
	{
		const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			const FakeNetwork::Packet& p = packets[i];
			if (p.to == SERVER_ADDRESS)
			{
				h.server.onDatagram(p.from, p.data.data(), p.data.size());
				continue;
			}
			ByteReader reader(p.data.data(), p.data.size());
			PacketHeader header;
			const bool events = readPacketHeader(reader, header) && header.type == PACKET_SERVER_EVENTS;
			if (p.to == CLIENT_A && events && !dropped)
			{
				dropped = true;
				continue;
			}
			if (p.to == CLIENT_A && events && dropped)
				eventBytesAfterDrop += p.data.size();
			if (p.to == CLIENT_A)
				h.clientA.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_B)
				h.clientB.onDatagram(p.from, p.data.data(), p.data.size());
		}
	};

	// 50 events a frame for a second, the first datagram of them lost.
	std::vector<std::vector<uint8_t> > received;
	for (int frame = 0; frame < 200 && received.size() < 3000; ++frame)
	{
		for (int i = 0; frame < 60 && i < 50; ++i)
			ASSERT_TRUE(h.server.queueEvent(0, std::vector<uint8_t>(40, static_cast<uint8_t>(frame))));
		++h.frame;
		h.clientA.update();
		h.clientB.update();
		deliver();
		h.server.update(h.frame);
		h.server.takeCommands();
		h.server.sendSnapshots(h.frame, h.views);
		deliver();
		std::vector<std::vector<uint8_t> > events = h.clientA.takeEvents();
		received.insert(received.end(), events.begin(), events.end());
	}
	ASSERT_TRUE(dropped);
	ASSERT_EQ(received.size(), 3000u);
	for (size_t i = 0; i < received.size(); ++i)
		ASSERT_EQ(received[i][0], static_cast<uint8_t>(i / 50));
	EXPECT_EQ(h.clientA.getSkippedEvents(), 0u);
	// The 3000 events of 40 bytes, and the hole of 64 of them once more: nothing like all of them twice.
	EXPECT_LT(eventBytesAfterDrop, 3000u * 44u + 64u * 44u * 2u);
}

// A 32 player game: thousands of objects, a lossy network, and no datagram above the MTU.
TEST(NetAuthorityServer, LargeWorldsArriveInSmallDatagrams)
{
	Harness h(makeConfig());
	h.network.setConditions(10, 5, true);
	for (int frame = 0; frame < 200 && h.clientB.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();

	for (EntityId id = 1; id <= 4000; ++id)
	{
		EntityState unit;
		unit.templateId = 100 + id % 50;
		unit.owner = static_cast<uint8_t>(id % 32);
		unit.x = static_cast<int32_t>(id * 37 % 30000);
		unit.y = static_cast<int32_t>(id * 91 % 30000);
		unit.health = 200;
		unit.modelCondition[0] = id * 2654435761u;
		h.views.views[1][id] = unit;
	}
	for (int frame = 0; frame < 150; ++frame)
	{
		for (EntityId id = 1 + static_cast<EntityId>(frame % 4); id <= 4000; id += 4)
			h.views.views[1][id].x += 8;
		h.runFrame();
	}
	h.network.setConditions(0, 0, false);
	for (int frame = 0; frame < 100 && !(h.clientB.getSnapshots().getView() == h.views.views[1]); ++frame)
		h.runFrame();
	EXPECT_TRUE(h.clientB.getSnapshots().getView() == h.views.views[1]);
	EXPECT_GT(h.clientB.getCompletedTransfers(), 0u);
	EXPECT_LE(h.network.getLargestDatagram(), MAX_DATAGRAM_PAYLOAD + 64);
	EXPECT_EQ(h.server.getStatistics(1).snapshotsTooLarge, 0u);
}

// The snapshots of a large game are built on the threads of a pool, and through a sink that takes datagrams from
// several threads each goes out from the thread that built it: the clients get the same views as from the main thread.
TEST(NetAuthorityServer, SnapshotsGoOutFromTheThreadsThatBuildThem)
{
	FakeNetwork network;
	SharedEndpoint serverEndpoint(network, SERVER_ADDRESS);
	FakeNetwork::Endpoint endpointA(network, CLIENT_A);
	FakeNetwork::Endpoint endpointB(network, CLIENT_B);
	AllowAllPolicy policy;
	const ServerConfig config = makeConfig();
	GameServer server(config, serverEndpoint, &policy, 0xC0FFEEull);
	ClientConnection clientA(SERVER_ADDRESS, TOKEN_A, endpointA);
	ClientConnection clientB(SERVER_ADDRESS, TOKEN_B, endpointB);
	FixedViews views;
	views.views.resize(config.joinTokens.size());
	WorkerPool pool(3);
	uint32_t frame = 0;
	const auto deliver = [&]()
	{
		const std::vector<FakeNetwork::Packet> packets = network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			const FakeNetwork::Packet& p = packets[i];
			if (p.to == SERVER_ADDRESS)
				server.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_A)
				clientA.onDatagram(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_B)
				clientB.onDatagram(p.from, p.data.data(), p.data.size());
		}
	};
	const auto runFrame = [&]()
	{
		++frame;
		clientA.update();
		clientB.update();
		deliver();
		server.update(frame);
		server.takeCommands();
		server.sendSnapshots(frame, views, &pool);
		deliver();
	};
	for (int i = 0; i < 200 && (clientA.getState() != ClientConnection::STATE_CONNECTED
		|| clientB.getState() != ClientConnection::STATE_CONNECTED); ++i)
		runFrame();
	ASSERT_EQ(clientA.getState(), ClientConnection::STATE_CONNECTED);
	ASSERT_EQ(clientB.getState(), ClientConnection::STATE_CONNECTED);

	// Two views of 2500 objects each: more than PARALLEL_ENTITIES in all, so that the pool builds them.
	for (EntityId id = 1; id <= 2500; ++id)
	{
		EntityState unit;
		unit.templateId = 100 + id % 50;
		unit.owner = static_cast<uint8_t>(id % 32);
		unit.x = static_cast<int32_t>(id * 37 % 30000);
		unit.y = static_cast<int32_t>(id * 91 % 30000);
		unit.health = 200;
		views.views[0][id] = unit;
		unit.templateId += 1;
		views.views[1][id + 10000] = unit;
	}
	for (int i = 0; i < 60; ++i)
	{
		for (EntityId id = 1 + static_cast<EntityId>(i % 4); id <= 2500; id += 4)
		{
			views.views[0][id].x += 8;
			views.views[1][id + 10000].y += 8;
		}
		runFrame();
	}
	for (int i = 0; i < 100 && !(clientA.getSnapshots().getView() == views.views[0]
		&& clientB.getSnapshots().getView() == views.views[1]); ++i)
		runFrame();
	EXPECT_TRUE(clientA.getSnapshots().getView() == views.views[0]);
	EXPECT_TRUE(clientB.getSnapshots().getView() == views.views[1]);
	EXPECT_EQ(server.getStatistics(0).snapshotsTooLarge, 0u);
	EXPECT_EQ(server.getStatistics(1).snapshotsTooLarge, 0u);
	EXPECT_GE(serverEndpoint.getThreadCount(), 1u);
}

TEST(NetAuthorityServer, SnapshotsGoOutEveryIntervalFrames)
{
	ServerConfig config = makeConfig();
	config.snapshotsPerSecond = config.framesPerSecond / 2;
	Harness h(config);
	for (int frame = 0; frame < 200 && h.clientB.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();
	ASSERT_EQ(h.clientB.getState(), ClientConnection::STATE_CONNECTED);
	EntityState unit;
	unit.templateId = 7;
	h.views.views[1][1] = unit;
	const uint32_t before = h.server.getStatistics(1).snapshots;
	for (int frame = 0; frame < 120; ++frame)
	{
		h.views.views[1][1].x += 8;
		h.runFrame();
		EXPECT_EQ(h.clientB.getSnapshots().getLatestFrame() % 2, 0u);
	}
	EXPECT_EQ(h.server.getStatistics(1).snapshots - before, 60u);
	EXPECT_TRUE(h.server.isSnapshotFrame(h.frame - h.frame % 2));
	EXPECT_FALSE(h.server.isSnapshotFrame(h.frame - h.frame % 2 + 1));
	EXPECT_EQ(h.clientB.getSnapshots().getView().find(1)->second.x, h.views.views[1][1].x - (h.frame % 2 == 0 ? 0 : 8));
}

TEST(NetAuthorityServer, ManyLargeEventsArriveInOrderInSmallDatagrams)
{
	Harness h(makeConfig());
	h.network.setConditions(20, 10, true);
	for (int frame = 0; frame < 200 && h.clientA.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();

	for (uint32_t i = 0; i < 600; ++i)
		ASSERT_TRUE(h.server.queueEvent(0, std::vector<uint8_t>(150 + i % 100, static_cast<uint8_t>(i))));
	// A fifth of the datagrams lost: the events from a lost one go again soon, but a resend lost as well
	// waits twice as long, as for a tunnel that was only slow.
	std::vector<std::vector<uint8_t> > received;
	for (int frame = 0; frame < 800 && received.size() < 600; ++frame)
	{
		h.runFrame();
		std::vector<std::vector<uint8_t> > events = h.clientA.takeEvents();
		received.insert(received.end(), events.begin(), events.end());
	}
	ASSERT_EQ(received.size(), 600u);
	for (size_t i = 0; i < received.size(); ++i)
	{
		EXPECT_EQ(received[i].size(), 150 + i % 100);
		EXPECT_EQ(received[i][0], static_cast<uint8_t>(i));
	}
	EXPECT_EQ(h.clientA.getSkippedEvents(), 0u);
	EXPECT_LE(h.network.getLargestDatagram(), MAX_DATAGRAM_PAYLOAD + 64);
}

// The client reports the hash of its view, and the server knows whether it matches what it sent.
TEST(NetAuthorityServer, SyncReportsShowWhetherTheViewArrivedIntact)
{
	Harness h(makeConfig());
	for (int frame = 0; frame < 50 && h.clientB.getState() != ClientConnection::STATE_CONNECTED; ++frame)
		h.runFrame();
	for (EntityId id = 1; id <= 50; ++id)
	{
		EntityState unit;
		unit.templateId = id;
		unit.x = static_cast<int32_t>(id * 100);
		h.views.views[1][id] = unit;
	}
	// The client checks on the snapshots of the sync checks, whose views the server keeps.
	h.runFrames(5);
	for (int frame = 0; frame < 40 && h.clientB.getSnapshots().getLatestSequence() % SYNC_SNAPSHOTS != 0; ++frame)
		h.runFrame();
	ASSERT_EQ(h.clientB.getSnapshots().getLatestSequence() % SYNC_SNAPSHOTS, 0u);

	SyncReport report;
	report.snapshotSequence = h.clientB.getSnapshots().getLatestSequence();
	report.viewHash = hashView(h.clientB.getSnapshots().getView());
	report.viewSize = static_cast<uint32_t>(h.clientB.getSnapshots().getView().size());
	report.viewComplete = h.clientB.getSnapshots().isLatestComplete();
	report.counts[SYNC_POSITION] = 1;
	SyncDifference difference;
	difference.id = 7;
	difference.kind = SYNC_POSITION;
	difference.x = 12345;
	report.examples.push_back(difference);
	h.clientB.sendSyncReport(report);
	report.viewHash ^= 1;
	h.clientB.sendSyncReport(report);
	h.deliver();

	const std::vector<ReceivedSyncReport> reports = h.server.takeSyncReports();
	ASSERT_EQ(reports.size(), 2u);
	EXPECT_EQ(reports[0].slot, 1);
	EXPECT_TRUE(reports[0].viewKnown);
	EXPECT_TRUE(reports[0].viewMatches);
	EXPECT_TRUE(reports[0].report.viewComplete);
	EXPECT_EQ(reports[0].report.getDifferenceCount(), 1u);
	ASSERT_EQ(reports[0].report.examples.size(), 1u);
	EXPECT_EQ(reports[0].report.examples[0].x, 12345);
	EXPECT_TRUE(reports[1].viewKnown);
	EXPECT_FALSE(reports[1].viewMatches);
	EXPECT_TRUE(h.server.getSentView(1, report.snapshotSequence) != nullptr);
}

TEST(NetAuthorityServer, SilentClientTimesOutAndCannotRejoin)
{
	ServerConfig config = makeConfig();
	config.timeoutFrames = 10;
	Harness h(config);
	h.runFrames(2);
	ASSERT_TRUE(h.server.isConnected(1));

	// Client B goes silent, client A keeps talking.
	for (int frame = 0; frame < 15; ++frame)
	{
		++h.frame;
		h.clientA.update();
		h.deliver();
		h.network.takeAll();
		h.server.update(h.frame);
	}
	EXPECT_TRUE(h.server.isConnected(0));
	EXPECT_FALSE(h.server.isConnected(1));
	const std::vector<int> disconnected = h.server.takeDisconnectedSlots();
	ASSERT_EQ(disconnected.size(), 1u);
	EXPECT_EQ(disconnected[0], 1);

	FakeNetwork::Endpoint endpoint(h.network, CLIENT_B);
	ClientConnection again(SERVER_ADDRESS, TOKEN_B, endpoint);
	again.update();
	h.deliver();
	const std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	again.onDatagram(replies[0].from, replies[0].data.data(), replies[0].data.size());
	EXPECT_EQ(again.getState(), ClientConnection::STATE_REJECTED);
}

TEST(NetAuthorityServer, AClientOfADroppedSessionHearsThatItIsGone)
{
	ServerConfig config = makeConfig();
	config.timeoutFrames = 10;
	Harness h(config);
	h.runFrames(2);
	ASSERT_EQ(h.clientB.getState(), ClientConnection::STATE_CONNECTED);

	// Client B is cut off until the server drops its session, and the disconnect of the server is lost with the rest.
	for (int frame = 0; frame < 15; ++frame)
	{
		++h.frame;
		h.clientA.update();
		const std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			if (packets[i].to == SERVER_ADDRESS)
				h.server.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
			else if (packets[i].to == CLIENT_A)
				h.clientA.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
		}
		h.server.update(h.frame);
	}
	h.network.takeAll();
	ASSERT_FALSE(h.server.isConnected(1));
	ASSERT_EQ(h.clientB.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_TRUE(h.server.takeDataRejects().empty());

	// Its network comes back: its first packet hears that the session is gone, no bigger than it.
	h.clientB.update();
	std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	ASSERT_EQ(packets.size(), 1u);
	const std::vector<uint8_t> stale = packets[0].data;
	h.server.onDatagram(CLIENT_B, stale.data(), stale.size());
	std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	EXPECT_EQ(replies[0].to, CLIENT_B);
	EXPECT_LE(replies[0].data.size(), stale.size());
	const std::vector<GameServer::DataReject> notes = h.server.takeDataRejects();
	ASSERT_EQ(notes.size(), 1u);
	EXPECT_TRUE(notes[0].unknownSession);
	EXPECT_EQ(notes[0].slot, 1);
	EXPECT_EQ(notes[0].from, CLIENT_B);

	// That answer is lost too. The packets right after it hear nothing; a quarter of a second later one does.
	h.server.onDatagram(CLIENT_B, stale.data(), stale.size());
	EXPECT_EQ(h.network.getQueuedCount(), 0u);
	for (uint32_t frame = 0; frame < config.framesPerSecond / 4; ++frame)
		h.server.update(++h.frame);
	h.network.takeAll();
	h.server.onDatagram(CLIENT_B, stale.data(), stale.size());
	replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	h.clientB.onDatagram(replies[0].from, replies[0].data.data(), replies[0].data.size());
	// For the reason the server dropped it.
	EXPECT_EQ(h.clientB.getState(), ClientConnection::STATE_DISCONNECTED);
	EXPECT_EQ(h.clientB.getCloseReason(), DISCONNECT_TIMEOUT);
	// One note for the log a second.
	EXPECT_TRUE(h.server.takeDataRejects().empty());
}

TEST(NetAuthorityServer, OnlyAClientOfAnUnknownSessionHearsThatItIsGone)
{
	Harness h(makeConfig());
	h.runFrames(2);
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);

	// A session of no client of this server, as of a server before it: told, with no slot for the log.
	ByteWriter commands;
	writePacketHeader(commands, PACKET_CLIENT_COMMANDS, 0x0123456789ABCDEFull);
	for (int i = 0; i < 7; ++i)
		commands.writeVarU64(0);
	h.server.onDatagram(ATTACKER, commands.getBytes().data(), commands.getSize());
	std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	ASSERT_EQ(replies.size(), 1u);
	EXPECT_EQ(replies[0].to, ATTACKER);
	EXPECT_EQ(replies[0].data.back(), DISCONNECT_UNKNOWN_SESSION);
	const std::vector<GameServer::DataReject> notes = h.server.takeDataRejects();
	ASSERT_EQ(notes.size(), 1u);
	EXPECT_EQ(notes[0].slot, -1);

	// No answer to a client that leaves, to a packet with no session, to a packet of the server that comes back,
	// or to one too small to carry the answer.
	ByteWriter leaving;
	writePacketHeader(leaving, PACKET_CLIENT_DISCONNECT, 0x0123456789ABCDEFull);
	h.server.onDatagram(CLIENT_B, leaving.getBytes().data(), leaving.getSize());
	ByteWriter noSession;
	writePacketHeader(noSession, PACKET_CLIENT_COMMANDS, 0);
	for (int i = 0; i < 7; ++i)
		noSession.writeVarU64(0);
	h.server.onDatagram(CLIENT_B, noSession.getBytes().data(), noSession.getSize());
	ByteWriter echo;
	writePacketHeader(echo, PACKET_SERVER_SNAPSHOT, 0x0123456789ABCDEFull);
	echo.writeVarU64(0);
	h.server.onDatagram(CLIENT_B, echo.getBytes().data(), echo.getSize());
	ByteWriter tiny;
	writePacketHeader(tiny, PACKET_CLIENT_COMMANDS, 0x0123456789ABCDEFull);
	h.server.onDatagram(CLIENT_B, tiny.getBytes().data(), tiny.getSize());
	EXPECT_EQ(h.network.getQueuedCount(), 0u);

	// The clients of the server go on as before.
	h.runFrames(2);
	EXPECT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(h.clientB.getState(), ClientConnection::STATE_CONNECTED);
}

TEST(NetAuthorityServer, SilentClientIsLostAndRecovers)
{
	ServerConfig config = makeConfig();
	config.lostAfterFrames = 5;
	config.timeoutFrames = 100;
	Harness h(config);
	h.runFrames(2);
	ASSERT_TRUE(h.server.isConnected(1));

	// Client B goes silent for a while, client A keeps talking.
	for (int frame = 0; frame < 8; ++frame)
	{
		++h.frame;
		h.clientA.update();
		h.deliver();
		h.network.takeAll();
		h.server.update(h.frame);
	}
	EXPECT_FALSE(h.server.isLost(0));
	EXPECT_TRUE(h.server.isLost(1));
	EXPECT_TRUE(h.server.isConnected(1));

	// Its packets arrive again: the same connection goes on.
	h.runFrames(2);
	EXPECT_FALSE(h.server.isLost(1));
	EXPECT_EQ(h.server.getConnectionGeneration(1), 1u);
	EXPECT_TRUE(h.server.takeDisconnections().empty());
}

// A server whose datagrams go through the latency simulator, as a test server with fake latency, and a client
// whose datagrams arrive at once, on a steady clock of whole milliseconds.
struct TimedHarness
{
	TimedHarness(const ServerConfig& config, uint32_t roundTripMs)
		: serverEndpoint(network, SERVER_ADDRESS)
		, clientEndpoint(network, CLIENT_A)
		, latency(serverEndpoint, roundTripMs, roundTripMs, 7)
		, server(config, latency, &policy, 0xC0FFEEull)
		, client(SERVER_ADDRESS, TOKEN_A, clientEndpoint)
		, frame(0)
		, frameMs(0)
		, silent(false)
	{
		views.views.resize(config.joinTokens.size());
	}

	uint64_t now() const { return 1000000 + static_cast<uint64_t>(frameMs); }

	void deliver()
	{
		const std::vector<FakeNetwork::Packet> packets = network.takeAll();
		for (size_t i = 0; i < packets.size(); ++i)
		{
			const FakeNetwork::Packet& p = packets[i];
			if (silent)
				continue;
			if (p.to == SERVER_ADDRESS)
				latency.receive(p.from, p.data.data(), p.data.size());
			else if (p.to == CLIENT_A)
				client.onDatagram(p.from, p.data.data(), p.data.size());
		}
	}

	// As the frame of the game server: it reads, steps, sends the snapshots, and lets out what is due.
	void runFrame()
	{
		++frame;
		frameMs = frame * 1000.0 / DEFAULT_GAME_FRAMES_PER_SECOND;
		client.update();
		latency.setTime(now());
		server.setTime(now());
		deliver();
		latency.update([this](const NetAddress& from, const uint8_t* data, size_t size) { server.onDatagram(from, data, size); });
		server.update(frame);
		server.takeCommands();
		server.sendSnapshots(frame, views);
		latency.update([this](const NetAddress& from, const uint8_t* data, size_t size) { server.onDatagram(from, data, size); });
		deliver();
	}

	void runFrames(int count)
	{
		for (int i = 0; i < count; ++i)
			runFrame();
	}

	FakeNetwork network;
	FakeNetwork::Endpoint serverEndpoint;
	FakeNetwork::Endpoint clientEndpoint;
	LatencySimulator latency;
	AllowAllPolicy policy;
	FixedViews views;
	GameServer server;
	ClientConnection client;
	uint32_t frame;
	double frameMs;
	bool silent;     ///< Every datagram either way is lost
};

// A server whose game runs faster than the real time (timeScale of a test stand) tells its clients the rate at which its
// frames come, which they play at; its logic rate, which a client must share, stays the same.
TEST(NetAuthorityServer, TheWelcomeTellsTheRateTheFramesComeAt)
{
	ServerConfig config = makeConfig();
	config.playFramesPerSecond = 4 * DEFAULT_GAME_FRAMES_PER_SECOND;
	Harness h(config);
	h.runFrames(3);
	ASSERT_EQ(h.clientA.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(h.clientA.getServerFramesPerSecond(), 4 * DEFAULT_GAME_FRAMES_PER_SECOND);

	Harness plain(makeConfig());
	plain.runFrames(3);
	EXPECT_EQ(plain.clientA.getServerFramesPerSecond(), DEFAULT_GAME_FRAMES_PER_SECOND);
}

TEST(NetAuthorityServer, ConnectionQualityMeasuresTheRoundTripInRealTime)
{
	// Without latency: the snapshot of a frame arrives in it, and the client acknowledges it with the next frame,
	// which the server reads then. That is what the frames add, and no way at all.
	TimedHarness direct(makeConfig(), 0);
	direct.runFrames(60);
	ConnectionQuality quality = direct.server.getConnectionQuality(0);
	ASSERT_TRUE(quality.measured);
	EXPECT_LE(quality.roundTripMs, 2u);
	EXPECT_GE(quality.packetIntervalMs, 33u);
	EXPECT_LE(quality.packetIntervalMs, 34u);
	EXPECT_LE(quality.jitterMs, 1u);
	EXPECT_GT(quality.snapshotsKnown, 50u);
	EXPECT_EQ(quality.snapshotsLost, 0u);
	EXPECT_LT(quality.silentMs, 40u);
	EXPECT_FALSE(direct.server.getConnectionQuality(1).measured);

	// With a fake round trip of 200 ms the simulator lets the datagrams out at the frames after they are due.
	TimedHarness slow(makeConfig(), 200);
	slow.runFrames(150);
	quality = slow.server.getConnectionQuality(0);
	ASSERT_TRUE(quality.measured);
	EXPECT_GE(quality.roundTripMs, 200u - 1000u / DEFAULT_GAME_FRAMES_PER_SECOND);
	EXPECT_LE(quality.roundTripMs, 200u + 2 * 1000u / DEFAULT_GAME_FRAMES_PER_SECOND);
	EXPECT_LE(quality.jitterMs, 1000u / DEFAULT_GAME_FRAMES_PER_SECOND);
	EXPECT_EQ(quality.snapshotsLost, 0u);
}

TEST(NetAuthorityServer, ConnectionQualityCountsLossAndSilence)
{
	TimedHarness h(makeConfig(), 0);
	h.runFrames(30);
	// A fifth of the datagrams lost either way: about a fifth of the snapshots, which the acknowledgements tell.
	h.network.setConditions(20, 0, false);
	h.runFrames(150);
	ConnectionQuality quality = h.server.getConnectionQuality(0);
	ASSERT_GT(quality.snapshotsKnown, 100u);
	EXPECT_GE(quality.snapshotsLost * 100, quality.snapshotsKnown * 10);
	EXPECT_LE(quality.snapshotsLost * 100, quality.snapshotsKnown * 30);
	h.network.setConditions(0, 0, false);

	// Silent for four seconds: the silence shows, and the slot is not lost before ten seconds. Once the round trips
	// of before are older than the window, there is none.
	h.silent = true;
	h.runFrames(4 * DEFAULT_GAME_FRAMES_PER_SECOND);
	quality = h.server.getConnectionQuality(0);
	EXPECT_GE(quality.silentMs, 3900u);
	EXPECT_LE(quality.silentMs, 4100u);
	EXPECT_FALSE(h.server.isLost(0));
	h.runFrames(2 * DEFAULT_GAME_FRAMES_PER_SECOND);
	EXPECT_FALSE(h.server.getConnectionQuality(0).measured);

	// Back: the same connection goes on, and the snapshots sent meanwhile count as lost. The first acknowledgement,
	// of a snapshot from before the silence, is no round trip.
	h.silent = false;
	h.runFrames(2 * DEFAULT_GAME_FRAMES_PER_SECOND);
	quality = h.server.getConnectionQuality(0);
	EXPECT_TRUE(quality.measured);
	EXPECT_LE(quality.roundTripMs, 2u);
	EXPECT_LT(quality.silentMs, 40u);
	EXPECT_GT(quality.snapshotsLost, 0u);
	EXPECT_EQ(h.server.getConnectionGeneration(0), 1u);
	EXPECT_TRUE(h.server.takeDisconnections().empty());
}

TEST(NetAuthorityServer, ByDefaultASlotIsLostAfterTenSecondsAndTimesOutAfterFifteen)
{
	TimedHarness h(makeConfig(), 0);
	h.runFrames(30);
	h.silent = true;
	h.runFrames(10 * DEFAULT_GAME_FRAMES_PER_SECOND - 2);
	EXPECT_FALSE(h.server.isLost(0));
	h.runFrames(2);
	EXPECT_TRUE(h.server.isLost(0));
	EXPECT_TRUE(h.server.isConnected(0));
	h.runFrames(5 * DEFAULT_GAME_FRAMES_PER_SECOND - 2);
	EXPECT_TRUE(h.server.isConnected(0));
	h.runFrames(2);
	EXPECT_FALSE(h.server.isConnected(0));
	// The silence goes on counting while the player may come back.
	EXPECT_GE(h.server.getConnectionQuality(0).silentMs, 15000u);
	EXPECT_FALSE(h.server.getConnectionQuality(0).measured);
}

TEST(NetAuthorityServer, DisconnectionsTellLeavingFromTimingOut)
{
	ServerConfig config = makeConfig();
	config.timeoutFrames = 10;
	Harness h(config);
	h.runFrames(2);

	h.clientA.disconnect();
	h.deliver();
	for (int frame = 0; frame < 15; ++frame)
	{
		++h.frame;
		h.deliver();
		h.network.takeAll();
		h.server.update(h.frame);
	}

	const std::vector<Disconnection> disconnections = h.server.takeDisconnections();
	ASSERT_EQ(disconnections.size(), 2u);
	EXPECT_EQ(disconnections[0].slot, 0);
	EXPECT_EQ(disconnections[0].reason, DISCONNECT_REQUESTED);
	EXPECT_EQ(disconnections[1].slot, 1);
	EXPECT_EQ(disconnections[1].reason, DISCONNECT_TIMEOUT);
}

TEST(NetAuthorityServer, TimedOutClientRejoinsWhenAllowed)
{
	ServerConfig config = makeConfig();
	config.timeoutFrames = 10;
	config.allowRejoin = true;
	Harness h(config);
	h.runFrames(2);

	for (int frame = 0; frame < 15; ++frame)
	{
		++h.frame;
		h.clientA.update();
		h.deliver();
		h.network.takeAll();
		h.server.update(h.frame);
	}
	ASSERT_FALSE(h.server.isConnected(1));
	h.server.takeDisconnections();

	// The player starts the game again and connects with the same join token.
	FakeNetwork::Endpoint endpoint(h.network, CLIENT_B);
	ClientConnection again(SERVER_ADDRESS, TOKEN_B, endpoint);
	again.update();
	h.deliver();
	const std::vector<FakeNetwork::Packet> replies = h.network.takeAll();
	for (size_t i = 0; i < replies.size(); ++i)
	{
		if (replies[i].to == CLIENT_B)
			again.onDatagram(replies[i].from, replies[i].data.data(), replies[i].data.size());
	}
	EXPECT_EQ(again.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_TRUE(h.server.isConnected(1));
	EXPECT_EQ(h.server.getConnectionGeneration(1), 2u);
}

TEST(NetAuthorityServer, SpectatorWatchesButNeverCommands)
{
	ServerConfig config = makeConfig();
	config.spectatorTokens.push_back(TOKEN_SPECTATOR);
	Harness h(config);
	FakeNetwork::Endpoint endpoint(h.network, makeAddress(10, 0, 0, 9, 5000));
	ClientConnection spectator(SERVER_ADDRESS, TOKEN_SPECTATOR, endpoint);
	h.runFrames(1);
	spectator.update();
	h.deliver();
	std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	for (size_t i = 0; i < packets.size(); ++i)
		spectator.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
	ASSERT_EQ(spectator.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(spectator.getSlot(), 2);
	EXPECT_TRUE(h.server.isSpectator(2));
	EXPECT_FALSE(h.server.isSpectator(1));
	EXPECT_EQ(h.server.getPlayerSlotCount(), 2);
	EXPECT_EQ(h.server.getSlotCount(), 3);

	spectator.queueCommand(makeCommand(1001, 7));
	spectator.update();
	h.deliver();
	EXPECT_TRUE(h.server.takeCommands().empty());
	EXPECT_EQ(h.server.getStatistics(2).rejectedByPolicy, 1u);
}

TEST(NetAuthorityServer, NewAddressReplacesTheOldConnection)
{
	Harness h(makeConfig());
	h.runFrames(2);
	ASSERT_TRUE(h.server.isConnected(0));

	const NetAddress moved = makeAddress(10, 0, 0, 2, 6000);
	FakeNetwork::Endpoint endpoint(h.network, moved);
	ClientConnection rebound(SERVER_ADDRESS, TOKEN_A, endpoint);
	rebound.update();
	std::vector<FakeNetwork::Packet> packets = h.network.takeAll();
	for (size_t i = 0; i < packets.size(); ++i)
		h.server.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
	packets = h.network.takeAll();
	for (size_t i = 0; i < packets.size(); ++i)
	{
		if (packets[i].to == moved)
			rebound.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
		else if (packets[i].to == CLIENT_A)
			h.clientA.onDatagram(packets[i].from, packets[i].data.data(), packets[i].data.size());
	}
	EXPECT_EQ(rebound.getState(), ClientConnection::STATE_CONNECTED);
	EXPECT_EQ(h.server.getConnectionGeneration(0), 2u);
	EXPECT_EQ(h.server.getConnectionGeneration(1), 1u);
	EXPECT_EQ(h.clientA.getState(), ClientConnection::STATE_DISCONNECTED);
	EXPECT_TRUE(h.server.isConnected(0));
	EXPECT_TRUE(h.server.takeDisconnectedSlots().empty());
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityLatency, HoldsEachAddressBackWithinItsRange)
{
	FakeNetwork network;
	FakeNetwork::Endpoint endpoint(network, SERVER_ADDRESS);
	LatencySimulator simulator(endpoint, 50, 200, 42);
	const uint8_t byte = 7;
	simulator.setTime(1000);
	simulator.sendDatagram(CLIENT_A, &byte, 1);
	simulator.sendDatagram(CLIENT_B, &byte, 1);
	const uint32_t a = simulator.getRoundTripMs(CLIENT_A);
	const uint32_t b = simulator.getRoundTripMs(CLIENT_B);
	EXPECT_GE(a, 50u);
	EXPECT_LE(a, 200u);
	EXPECT_GE(b, 50u);
	EXPECT_LE(b, 200u);
	EXPECT_NE(a, b);
	EXPECT_EQ(simulator.takeNewAddresses().size(), 2u);

	std::vector<NetAddress> received;
	const LatencySimulator::Receiver receiver = [&received](const NetAddress& from, const uint8_t*, size_t) { received.push_back(from); };
	simulator.update(receiver);
	EXPECT_TRUE(network.takeAll().empty());
	simulator.setTime(1000 + (a > b ? a : b) / 2);
	simulator.update(receiver);
	EXPECT_EQ(network.takeAll().size(), 2u);

	// The other half of the round trip on the way in.
	simulator.setTime(5000);
	simulator.receive(CLIENT_A, &byte, 1);
	simulator.setTime(5000 + (a - a / 2) - 1);
	simulator.update(receiver);
	EXPECT_TRUE(received.empty());
	simulator.setTime(5000 + (a - a / 2));
	simulator.update(receiver);
	ASSERT_EQ(received.size(), 1u);
	EXPECT_EQ(received[0], CLIENT_A);

	// On, it keeps datagrams in a queue of its own: one thread at a time. Off, it is as its inner sink.
	EXPECT_FALSE(simulator.canSendFromThreads());
	SharedEndpoint shared(network, SERVER_ADDRESS);
	EXPECT_TRUE(LatencySimulator(shared, 0, 0, 1).canSendFromThreads());
	EXPECT_FALSE(LatencySimulator(shared, 50, 200, 1).canSendFromThreads());

	// Turned off, it passes datagrams straight on.
	LatencySimulator off(endpoint, 0, 0, 1);
	EXPECT_FALSE(off.isEnabled());
	EXPECT_FALSE(off.canSendFromThreads());
	off.sendDatagram(CLIENT_A, &byte, 1);
	EXPECT_EQ(network.takeAll().size(), 1u);
}

TEST(NetAuthorityUdp, ParsesAddresses)
{
	uint32_t ip = 0;
	EXPECT_TRUE(UdpSocket::parseIPv4("127.0.0.1", ip));
	EXPECT_EQ(ip, 0x7F000001u);
	EXPECT_FALSE(UdpSocket::parseIPv4("256.0.0.1", ip));
	EXPECT_FALSE(UdpSocket::parseIPv4("1.2.3", ip));
	EXPECT_FALSE(UdpSocket::parseIPv4("1.2.3.4.5", ip));
	EXPECT_FALSE(UdpSocket::parseIPv4("", ip));
}

TEST(NetAuthorityUdp, ServerAndClientTalkOverLoopback)
{
	UdpSocket serverSocket;
	UdpSocket clientSocket;
	ASSERT_TRUE(serverSocket.open(0));
	ASSERT_TRUE(clientSocket.open(0));
	const NetAddress serverAddress(0x7F000001u, serverSocket.getLocalPort());

	AllowAllPolicy policy;
	GameServer server(makeConfig(), serverSocket, &policy, 12345);
	ClientConnection client(serverAddress, TOKEN_B, clientSocket);
	FixedViews views;
	views.views.resize(2);
	EntityState tank;
	tank.templateId = 9;
	views.views[1][5] = tank;

	std::vector<uint8_t> buffer(UdpSocket::MAX_DATAGRAM_SIZE);
	std::vector<ServerCommand> commands;
	bool commandQueued = false;
	for (uint32_t frame = 1; frame <= 400 && (commands.empty() || client.getSnapshots().getView().empty()); ++frame)
	{
		client.update();
		NetAddress from;
		int size;
		while ((size = serverSocket.receiveFrom(from, buffer.data(), buffer.size())) > 0)
			server.onDatagram(from, buffer.data(), static_cast<size_t>(size));
		server.update(frame);
		std::vector<ServerCommand> taken = server.takeCommands();
		commands.insert(commands.end(), taken.begin(), taken.end());
		server.sendSnapshots(frame, views);
		while ((size = clientSocket.receiveFrom(from, buffer.data(), buffer.size())) > 0)
			client.onDatagram(from, buffer.data(), static_cast<size_t>(size));
		if (client.getState() == ClientConnection::STATE_CONNECTED && !commandQueued)
		{
			client.queueCommand(makeCommand(1001, 77));
			commandQueued = true;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ASSERT_EQ(commands.size(), 1u);
	EXPECT_EQ(commands[0].slot, 1);
	EXPECT_EQ(commands[0].command.arguments[0].integer[0], 77);
	EXPECT_TRUE(client.getSnapshots().getView() == views.views[1]);
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityFrameClock, PacesFramesAndGivesRandomTokens)
{
	FrameClock clock(1000);
	const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	for (int i = 0; i < 20; ++i)
		clock.waitForNextFrame();
	const long long elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	EXPECT_GE(elapsedMs, 15);
	EXPECT_LT(elapsedMs, 1000);

	const uint64_t a = makeSecureRandom64();
	const uint64_t b = makeSecureRandom64();
	EXPECT_NE(a, b);
}
