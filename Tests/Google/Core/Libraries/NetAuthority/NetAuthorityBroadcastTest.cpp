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
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "Broadcast.h"
#include "ByteStream.h"
#include "EntityState.h"

using namespace NetAuthority;

namespace
{

/// The world of a made up game: units come, move, get hurt and go.
EntityMap viewOfFrame(uint32_t frame)
{
	EntityMap view;
	for (EntityId id = 1; id <= 60; ++id)
	{
		// Each unit lives for a while, and some come back with the same id later.
		const uint32_t born = (id * 7) % 40;
		const uint32_t dies = born + 20 + id % 30;
		if (frame < born || frame >= dies)
			continue;
		EntityState state;
		state.templateId = 100 + id % 5;
		state.owner = static_cast<uint8_t>(id % 4);
		state.x = static_cast<int32_t>(id * 100 + frame * (id % 3));
		state.y = static_cast<int32_t>(id * 50);
		state.health = static_cast<uint8_t>(255 - (frame - born) * 3);
		state.orientation = static_cast<uint16_t>(frame * 100 * (id % 2));
		view.pushBack(id, state);
	}
	return view;
}

std::vector<uint8_t> eventOfFrame(uint32_t frame)
{
	return std::vector<uint8_t>(1, static_cast<uint8_t>(frame));
}

/// The stream of frames first to last, with a keyframe after the frame keyframeAt.
struct Stream
{
	std::vector<uint8_t> hello;
	std::vector<std::vector<uint8_t> > frames;    ///< One record per frame
	std::vector<uint8_t> keyframe;
	uint32_t keyframeAt = 0;
};

/// The rate of the game of the streams of the tests, which their hello says; the cushions of the receiver go by it.
const uint32_t STREAM_FRAMES_PER_SECOND = 60;
/// The checksum of the data of the game of the streams of the tests.
const uint32_t STREAM_DATA_CHECKSUM = 0x1234ABCDu;

Stream makeStream(uint32_t frames, uint32_t keyframeAt)
{
	Stream stream;
	stream.keyframeAt = keyframeAt;
	writeBroadcastHello(STREAM_FRAMES_PER_SECOND, 7, STREAM_DATA_CHECKSUM, stream.hello);
	BroadcastEncoder encoder;
	for (uint32_t frame = 1; frame <= frames; ++frame)
	{
		EntityMap view = viewOfFrame(frame);
		stream.frames.push_back(std::vector<uint8_t>());
		encoder.writeFrame(frame, view, EventList(1, eventOfFrame(frame)), stream.frames.back());
		if (frame == keyframeAt)
			EXPECT_TRUE(encoder.writeKeyframe(EventList(1, std::vector<uint8_t>(1, 200)), stream.keyframe));
	}
	return stream;
}

void playAll(BroadcastReceiver& receiver)
{
	for (int i = 0; i < 1000 && receiver.getQueuedFrames() > 0; ++i)
		receiver.play();
}

} // namespace

TEST(NetAuthorityBroadcast, ASpectatorInTheStreamHasEveryView)
{
	const Stream stream = makeStream(80, 30);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	EXPECT_TRUE(receiver.hasHello());
	EXPECT_EQ(receiver.getDelaySeconds(), 7u);
	// The relay starts a spectator with a keyframe; for one who came at the very start the first
	// frame is full, and is the keyframe of the stream.
	std::vector<uint8_t> start;
	BroadcastEncoder first;
	EntityMap view = viewOfFrame(1);
	std::vector<uint8_t> unused;
	first.writeFrame(1, view, EventList(), unused);
	ASSERT_TRUE(first.writeKeyframe(EventList(), start));
	ASSERT_TRUE(receiver.receive(start.data(), start.size()));
	for (uint32_t frame = 2; frame <= 80; ++frame)
	{
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
		receiver.play();
	}
	playAll(receiver);
	EXPECT_TRUE(receiver.hasStarted());
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 80u);
	EXPECT_TRUE(receiver.getSnapshots().getView() == viewOfFrame(80));
	EXPECT_FALSE(receiver.isBroken());
}

TEST(NetAuthorityBroadcast, ASpectatorStartsWithAKeyframe)
{
	const Stream stream = makeStream(80, 30);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	// The keyframe plays once a cushion of frames waits, it included.
	const uint32_t cushionEnd = 30 + static_cast<uint32_t>(BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND)) - 1;
	receiver.play();
	EXPECT_FALSE(receiver.hasStarted());
	for (uint32_t frame = 31; frame <= cushionEnd; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	receiver.play();
	ASSERT_TRUE(receiver.hasStarted());
	EXPECT_TRUE(receiver.getSnapshots().getView() == viewOfFrame(30));
	// The state events of the keyframe come at once.
	std::vector<bool> late;
	const EventList events = receiver.takeEvents(&late);
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events[0][0], 200);
	EXPECT_FALSE(late[0]);

	for (uint32_t frame = cushionEnd + 1; frame <= 80; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	playAll(receiver);
	EXPECT_TRUE(receiver.getSnapshots().getView() == viewOfFrame(80));
}

TEST(NetAuthorityBroadcast, FramesPlayAtThePaceOfTheGameWithACushion)
{
	const uint32_t cushion = static_cast<uint32_t>(BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND));
	const uint32_t behind = static_cast<uint32_t>(BroadcastReceiver::catchUpAbove(STREAM_FRAMES_PER_SECOND)) + 10;
	const uint32_t last = 10 + cushion + behind;
	const Stream stream = makeStream(last, 10);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	for (uint32_t frame = 11; frame <= 10 + cushion - 2; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	// One frame fewer than the cushion waits, so nothing plays yet.
	receiver.play();
	EXPECT_FALSE(receiver.hasStarted());
	ASSERT_TRUE(receiver.receive(stream.frames[10 + cushion - 2].data(), stream.frames[10 + cushion - 2].size()));
	receiver.play();
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 10u);
	// Then one frame per call, the logic frame of the client.
	for (uint32_t frame = 11; frame <= 10 + cushion - 1; ++frame)
	{
		receiver.play();
		EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), frame);
	}
	// The queue ran dry: the next frame waits for a cushion again.
	receiver.play();
	EXPECT_EQ(receiver.getUnderruns(), 1u);
	ASSERT_TRUE(receiver.receive(stream.frames[10 + cushion - 1].data(), stream.frames[10 + cushion - 1].size()));
	receiver.play();
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 10u + cushion - 1);
	// Far behind, more than catchUpAbove() waiting, two frames play per call.
	for (uint32_t frame = 10 + cushion + 1; frame <= last; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	receiver.takeEvents();
	receiver.play();
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 10u + cushion + 1);
}

TEST(NetAuthorityBroadcast, TheLastFramesPlayWhenNoMoreCome)
{
	const Stream stream = makeStream(30, 10);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	for (uint32_t frame = 11; frame <= 20; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	uint64_t now = 1000;
	for (; now < 1500; now += 10)
		receiver.play(now);
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 20u);
	// The game waits, and one frame comes: it waits for a cushion, then plays as none follows.
	ASSERT_TRUE(receiver.receive(stream.frames[20].data(), stream.frames[20].size()));
	const uint64_t came = now;
	for (; now < came + BroadcastReceiver::REST_MS; now += 10)
		receiver.play(now);
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 20u);
	for (; now < came + BroadcastReceiver::REST_MS + 50; now += 10)
		receiver.play(now);
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 21u);
	// The game goes on with a cushion again.
	ASSERT_TRUE(receiver.receive(stream.frames[21].data(), stream.frames[21].size()));
	receiver.play(now + 20);
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 21u);
}

TEST(NetAuthorityBroadcast, FarBehindAllButTheCushionPlaysAtOnce)
{
	const uint32_t last = 10 + static_cast<uint32_t>(BroadcastReceiver::skipAbove(STREAM_FRAMES_PER_SECOND)) + 50;
	const Stream stream = makeStream(last, 10);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	for (uint32_t frame = 11; frame <= last; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	receiver.play();
	EXPECT_EQ(receiver.getQueuedFrames(), BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND));
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), last - BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND));
	std::vector<bool> late;
	const EventList events = receiver.takeEvents(&late);
	// The state of the keyframe, then one event per frame; only the last frame played is now.
	ASSERT_EQ(events.size(), 1u + (last - BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND) - 10u));
	EXPECT_FALSE(late.front());
	EXPECT_TRUE(late[1]);
	EXPECT_FALSE(late.back());
	EXPECT_EQ(events.back()[0], static_cast<uint8_t>(last - BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND)));
	EXPECT_EQ(receiver.getFramesSkipped(), last - BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND) - 10u);
}

TEST(NetAuthorityBroadcast, ANewConnectionGoesOnWithoutGoingBack)
{
	const Stream stream = makeStream(60, 20);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	for (uint32_t frame = 21; frame <= 40; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	playAll(receiver);
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 40u);

	// The relay starts the new connection with the keyframe before: its frames play no more.
	receiver.restart();
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	const uint32_t fresh = static_cast<uint32_t>(BroadcastReceiver::playCushion(STREAM_FRAMES_PER_SECOND)) + 1;
	for (uint32_t frame = 21; frame <= 40 + fresh; ++frame)
		ASSERT_TRUE(receiver.receive(stream.frames[frame - 1].data(), stream.frames[frame - 1].size()));
	EXPECT_EQ(receiver.getQueuedFrames(), fresh);
	receiver.takeEvents();
	playAll(receiver);
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 40u + fresh);
	EXPECT_TRUE(receiver.getSnapshots().getView() == viewOfFrame(40 + fresh));
	// Only the events of the new frames.
	EXPECT_EQ(receiver.takeEvents().size(), fresh);
}

TEST(NetAuthorityBroadcast, TheEndComesAfterTheFramesBeforeIt)
{
	const Stream stream = makeStream(30, 10);
	BroadcastReceiver receiver;
	ASSERT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
	ASSERT_TRUE(receiver.receive(stream.keyframe.data(), stream.keyframe.size()));
	ASSERT_TRUE(receiver.receive(stream.frames[10].data(), stream.frames[10].size()));
	std::vector<uint8_t> end;
	writeBroadcastEnd(BROADCAST_END_GAME_OVER, end);
	ASSERT_TRUE(receiver.receive(end.data(), end.size()));
	// The end does not wait for a cushion.
	receiver.play();
	EXPECT_FALSE(receiver.isEnded());
	receiver.play();
	EXPECT_TRUE(receiver.isEnded());
	EXPECT_EQ(receiver.getEndReason(), static_cast<uint32_t>(BROADCAST_END_GAME_OVER));
	EXPECT_EQ(receiver.getSnapshots().getLatestFrame(), 11u);
}

TEST(NetAuthorityBroadcast, RecordsMayArriveInAnyPieces)
{
	const Stream stream = makeStream(50, 5);
	std::vector<uint8_t> all = stream.hello;
	all.insert(all.end(), stream.keyframe.begin(), stream.keyframe.end());
	for (uint32_t frame = 6; frame <= 50; ++frame)
		all.insert(all.end(), stream.frames[frame - 1].begin(), stream.frames[frame - 1].end());
	std::vector<uint8_t> wait;
	writeBroadcastWait(12, wait);
	all.insert(all.begin() + static_cast<std::ptrdiff_t>(stream.hello.size()), wait.begin(), wait.end());

	BroadcastReceiver receiver;
	size_t position = 0;
	for (size_t piece = 1; position < all.size(); piece = piece * 3 % 97 + 1)
	{
		const size_t size = std::min(piece, all.size() - position);
		ASSERT_TRUE(receiver.receive(all.data() + position, size));
		position += size;
	}
	EXPECT_EQ(receiver.getSecondsUntilStart(), 12u);
	playAll(receiver);
	EXPECT_TRUE(receiver.getSnapshots().getView() == viewOfFrame(50));
}

TEST(NetAuthorityBroadcast, ABrokenStreamStopsTheReceiver)
{
	BroadcastReceiver receiver;
	const uint8_t zeroSize[] = { 0, 0, 0, 0, BROADCAST_FRAME };
	EXPECT_FALSE(receiver.receive(zeroSize, sizeof(zeroSize)));
	EXPECT_TRUE(receiver.isBroken());

	// Frames need the hello first.
	BroadcastReceiver noHello;
	const Stream stream = makeStream(5, 1);
	EXPECT_FALSE(noHello.receive(stream.keyframe.data(), stream.keyframe.size()));

	// A hello of another version.
	BroadcastReceiver other;
	ByteWriter body;
	body.writeVarU64(BROADCAST_VERSION + 1);
	body.writeVarU64(30);
	body.writeVarU64(0);
	std::vector<uint8_t> hello(4);
	hello[0] = static_cast<uint8_t>(body.getSize() + 1);
	hello.push_back(BROADCAST_HELLO);
	hello.insert(hello.end(), body.getBytes().begin(), body.getBytes().end());
	EXPECT_FALSE(other.receive(hello.data(), hello.size()));

	// After restart() a new connection may go on.
	receiver.restart();
	EXPECT_TRUE(receiver.receive(stream.hello.data(), stream.hello.size()));
}

TEST(NetAuthorityBroadcast, HttpAnswersComePlainOrInChunks)
{
	const std::string body = "the broadcast of a game, in pieces of any size";
	std::string chunked = "HTTP/1.1 200 OK\r\nContent-Type: application/x-commanders-broadcast\r\nTransfer-Encoding: Chunked\r\n\r\n";
	for (size_t i = 0; i < body.size(); i += 7)
	{
		const std::string piece = body.substr(i, 7);
		char size[8];
		std::snprintf(size, sizeof(size), "%zX;x=y\r\n", piece.size());
		chunked += size + piece + "\r\n";
	}
	chunked += "0\r\n\r\n";

	for (size_t step = 1; step <= 13; step += 4)
	{
		HttpResponseReader reader;
		std::vector<uint8_t> out;
		for (size_t i = 0; i < chunked.size(); i += step)
			reader.receive(reinterpret_cast<const uint8_t*>(chunked.data()) + i, std::min(step, chunked.size() - i), out);
		EXPECT_EQ(reader.getStatus(), 200);
		EXPECT_EQ(reader.getState(), HttpResponseReader::STATE_DONE);
		EXPECT_EQ(std::string(out.begin(), out.end()), body);
	}

	HttpResponseReader plain;
	std::vector<uint8_t> out;
	const std::string answer = "HTTP/1.1 403 Forbidden\r\nContent-Length: 4\r\n\r\nnope";
	plain.receive(reinterpret_cast<const uint8_t*>(answer.data()), answer.size(), out);
	EXPECT_EQ(plain.getStatus(), 403);
	EXPECT_EQ(std::string(out.begin(), out.end()), "nope");

	HttpResponseReader broken;
	const std::string wrong = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n";
	broken.receive(reinterpret_cast<const uint8_t*>(wrong.data()), wrong.size(), out);
	EXPECT_EQ(broken.getState(), HttpResponseReader::STATE_MALFORMED);
}

TEST(NetAuthorityBroadcast, RelayAddressesAndTokens)
{
	NetAddress address;
	std::string path;
	ASSERT_TRUE(parseHttpAddress("http://127.0.0.1:5080/relay/abc/watch/def", address, path));
	EXPECT_TRUE(address == makeAddress(127, 0, 0, 1, 5080));
	EXPECT_EQ(path, "/relay/abc/watch/def");
	ASSERT_TRUE(parseHttpAddress("http://10.0.0.2:80", address, path));
	EXPECT_EQ(path, "/");
	EXPECT_FALSE(parseHttpAddress("https://127.0.0.1:5080/relay", address, path));
	EXPECT_FALSE(parseHttpAddress("http://lobby.example:5080/relay", address, path));
	EXPECT_FALSE(parseHttpAddress("http://127.0.0.1/relay", address, path));
	EXPECT_FALSE(parseHttpAddress("http://127.0.0.1:99999/relay", address, path));
	EXPECT_EQ(formatToken(0x00AB0000000000CDull), "00AB0000000000CD");
}

TEST(NetAuthorityBroadcast, ASpectatorOfOtherDataRefusesTheBroadcast)
{
	// The same data: it plays, at the rate of the hello.
	const Stream stream = makeStream(10, 1);
	BroadcastReceiver same;
	same.setDataChecksum(STREAM_DATA_CHECKSUM);
	same.setFramesPerSecond(30);
	ASSERT_TRUE(same.receive(stream.hello.data(), stream.hello.size()));
	EXPECT_EQ(same.getRefusedDataChecksum(), 0u);
	EXPECT_EQ(same.getFramesPerSecond(), STREAM_FRAMES_PER_SECOND);

	// Other data: refused, with the checksum of the broadcast.
	BroadcastReceiver other;
	other.setDataChecksum(0x0BADC0DEu);
	EXPECT_FALSE(other.receive(stream.hello.data(), stream.hello.size()));
	EXPECT_TRUE(other.isBroken());
	EXPECT_EQ(other.getRefusedDataChecksum(), STREAM_DATA_CHECKSUM);
}

TEST(NetAuthorityBroadcast, AHelloOfVersionOneKeepsTheRateOfTheSpectator)
{
	// A relay of before version 2 wrote 60 into its hello whatever the game stepped: the spectator keeps its own.
	std::vector<uint8_t> hello;
	ByteWriter body;
	body.writeVarU64(1);
	body.writeVarU64(60);
	body.writeVarU64(5);
	const uint32_t size = static_cast<uint32_t>(body.getSize() + 1);
	for (int i = 0; i < 4; ++i)
		hello.push_back(static_cast<uint8_t>(size >> (8 * i)));
	hello.push_back(static_cast<uint8_t>(BROADCAST_HELLO));
	hello.insert(hello.end(), body.getBytes().begin(), body.getBytes().end());
	BroadcastReceiver receiver;
	receiver.setDataChecksum(STREAM_DATA_CHECKSUM);
	receiver.setFramesPerSecond(30);
	ASSERT_TRUE(receiver.receive(hello.data(), hello.size()));
	EXPECT_TRUE(receiver.hasHello());
	EXPECT_EQ(receiver.getDelaySeconds(), 5u);
	EXPECT_EQ(receiver.getFramesPerSecond(), 30u);
	EXPECT_EQ(receiver.getRefusedDataChecksum(), 0u);
}
