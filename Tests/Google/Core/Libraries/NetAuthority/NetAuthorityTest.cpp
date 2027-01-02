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
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <set>
#include <vector>

#include "ByteStream.h"
#include "DelayedView.h"
#include "EntityState.h"
#include "InterestManager.h"
#include "MotionTracker.h"
#include "SnapshotCodec.h"
#include "SnapshotPlayout.h"
#include "ViewStream.h"
#include "WorkerPool.h"

using namespace NetAuthority;

namespace
{

EntityState makeTank(uint8_t owner, float x, float y)
{
	EntityState state;
	state.templateId = 1234;
	state.owner = owner;
	state.x = quantizePosition(x);
	state.y = quantizePosition(y);
	state.z = quantizePosition(10.0f);
	state.orientation = quantizeAngle(1.0f);
	state.turretAngle = quantizeAngle(-0.5f);
	state.health = UINT8_MAX;
	state.modelCondition[0] = 0x5;
	return state;
}

EntityInfo makeEntity(EntityId id, const EntityState& state, bool isStructure = false)
{
	EntityInfo info;
	info.id = id;
	info.state = state;
	info.isStructure = isStructure;
	return info;
}

// Players see a square area around their own entities. Players 0 and 2 are allies.
class TestOracle : public VisibilityOracle
{
public:
	explicit TestOracle(const std::vector<EntityInfo>* entities) : m_entities(entities) {}

	virtual bool canSeeEntity(int player, const EntityInfo& entity) const override
	{
		return canSeeLocation(player, entity.state.x, entity.state.y);
	}

	virtual bool canSeeLocation(int player, int32_t x, int32_t y) const override
	{
		const int32_t range = quantizePosition(100.0f);
		for (size_t i = 0; i < m_entities->size(); ++i)
		{
			const EntityState& looker = (*m_entities)[i].state;
			if (looker.owner != player && !areAllies(player, looker.owner))
				continue;
			const int64_t dx = static_cast<int64_t>(looker.x) - x;
			const int64_t dy = static_cast<int64_t>(looker.y) - y;
			if (dx >= -range && dx <= range && dy >= -range && dy <= range)
				return true;
		}
		return false;
	}

	virtual bool areAllies(int player, int otherPlayer) const override
	{
		return (player == 0 && otherPlayer == 2) || (player == 2 && otherPlayer == 0);
	}

	virtual bool canSeeInFog(int player, const EntityInfo& entity) const override
	{
		(void)player;
		return entity.state.owner == 9; // Owner 9 stands for the neutral player of the map.
	}

private:
	const std::vector<EntityInfo>* m_entities;
};

std::vector<uint8_t> roundTripVarS64(int64_t value)
{
	ByteWriter writer;
	writer.writeVarS64(value);
	return writer.getBytes();
}

} // namespace

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityByteStream, VariableLengthIntegersRoundTrip)
{
	const int64_t values[] = { 0, 1, -1, 63, -64, 64, 300, -300, INT32_MAX, INT32_MIN, INT64_MAX, INT64_MIN };
	ByteWriter writer;
	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
		writer.writeVarS64(values[i]);
	writer.writeVarU64(UINT64_MAX);

	ByteReader reader(writer.getBytes().data(), writer.getSize());
	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
	{
		int64_t value = 0;
		ASSERT_TRUE(reader.readVarS64(value));
		EXPECT_EQ(value, values[i]);
	}
	uint64_t big = 0;
	ASSERT_TRUE(reader.readVarU64(big));
	EXPECT_EQ(big, UINT64_MAX);
	EXPECT_TRUE(reader.isAtEnd());
}

TEST(NetAuthorityByteStream, SmallValuesUseOneByte)
{
	EXPECT_EQ(roundTripVarS64(0).size(), 1u);
	EXPECT_EQ(roundTripVarS64(-64).size(), 1u);
	EXPECT_EQ(roundTripVarS64(63).size(), 1u);
	EXPECT_EQ(roundTripVarS64(64).size(), 2u);
}

TEST(NetAuthorityByteStream, RejectsTruncatedAndOverlongIntegers)
{
	const uint8_t truncated[] = { 0x80, 0x80 };
	ByteReader truncatedReader(truncated, sizeof(truncated));
	uint64_t value = 0;
	EXPECT_FALSE(truncatedReader.readVarU64(value));

	const uint8_t overlong[] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F };
	ByteReader overlongReader(overlong, sizeof(overlong));
	EXPECT_FALSE(overlongReader.readVarU64(value));

	const uint8_t tooBigForU32[] = { 0x80, 0x80, 0x80, 0x80, 0x10 };
	ByteReader u32Reader(tooBigForU32, sizeof(tooBigForU32));
	uint32_t small = 0;
	EXPECT_FALSE(u32Reader.readVarU32(small));
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityEntityState, QuantizationKeepsUsefulPrecision)
{
	EXPECT_EQ(quantizePosition(0.0f), 0);
	EXPECT_EQ(quantizePosition(1.0f), 8);
	EXPECT_EQ(quantizePosition(-1.0f), -8);
	EXPECT_NEAR(dequantizePosition(quantizePosition(1234.56f)), 1234.56f, 1.0f / 16.0f);

	EXPECT_EQ(quantizeAngle(0.0f), 0);
	EXPECT_EQ(quantizeAngle(6.28318530717958647692f), 0);
	EXPECT_EQ(quantizeAngle(-3.14159265358979323846f), 32768);
	EXPECT_NEAR(dequantizeAngle(quantizeAngle(1.0f)), 1.0f, 0.001f);

	EXPECT_EQ(quantizeHealth(0.0f, 100.0f), 0);
	EXPECT_EQ(quantizeHealth(100.0f, 100.0f), UINT8_MAX);
	EXPECT_EQ(quantizeHealth(0.01f, 100.0f), 1);
	EXPECT_EQ(quantizeHealth(50.0f, 0.0f), 0);
}

TEST(NetAuthorityEntityState, DeltaRoundTripsEveryField)
{
	const EntityState baseline = makeTank(1, 100.0f, 200.0f);
	EntityState state = baseline;
	state.templateId = 99;
	state.owner = 3;
	state.x += 5;
	state.y -= 7;
	state.z += 1;
	state.orientation = static_cast<uint16_t>(baseline.orientation - 10);
	state.turretAngle = static_cast<uint16_t>(baseline.turretAngle + 40000);
	state.health = 17;
	state.veterancy = 2;
	state.modelCondition[0] ^= 0x100;
	state.modelCondition[1] ^= 0x8000000000000000ull;
	state.publicStatus = 0xF0F0;
	state.construction = 42;
	state.container = 77;
	state.turretPitch = quantizeAngle(0.3f);
	state.pitch = quantizeAngle(-0.8f);
	state.roll = quantizeAngle(0.1f);
	state.shot = static_cast<uint16_t>(17 | (1 << 8) | (5 << 10));
	state.detail = 312;
	state.visionSpiedBy = (static_cast<uint64_t>(1) << 3) | (static_cast<uint64_t>(1) << 63);
	state.shroudRange = 250;
	state.look = 0xFFFF;
	state.velocityX = 33;
	state.velocityY = -48;
	state.velocityZ = 2;
	state.orientationRate = -700;
	state.turretRate = 1200;
	state.motionFrame = 5000;

	EXPECT_EQ(getChangedFields(baseline, state), static_cast<uint32_t>(ENTITY_FIELD_ALL));

	ByteWriter writer;
	writeEntityDelta(writer, baseline, state);
	ByteReader reader(writer.getBytes().data(), writer.getSize());
	EntityState decoded;
	ASSERT_TRUE(readEntityDelta(reader, baseline, decoded));
	EXPECT_TRUE(reader.isAtEnd());
	EXPECT_TRUE(decoded == state);

	// Read past without its baseline, it ends where it ends.
	ByteReader past(writer.getBytes().data(), writer.getSize());
	ASSERT_TRUE(skipEntityDelta(past));
	EXPECT_TRUE(past.isAtEnd());
}

TEST(NetAuthorityEntityState, ConstructionPercentIsQuantized)
{
	EXPECT_EQ(quantizeConstruction(-1.0f), CONSTRUCTION_DONE);
	EXPECT_EQ(quantizeConstruction(0.0f), 0);
	EXPECT_EQ(quantizeConstruction(49.9f), 49);
	EXPECT_EQ(quantizeConstruction(100.0f), 100);
	EXPECT_EQ(quantizeConstruction(250.0f), 100);
}

TEST(NetAuthorityEntityState, UnchangedStateCostsOneByte)
{
	const EntityState state = makeTank(1, 100.0f, 200.0f);
	ByteWriter writer;
	writeEntityDelta(writer, state, state);
	EXPECT_EQ(writer.getSize(), 1u);
}

TEST(NetAuthorityEntityState, MovingUnitCostsFewBytes)
{
	const EntityState baseline = makeTank(1, 100.0f, 200.0f);
	EntityState state = baseline;
	state.x += quantizePosition(1.0f);
	state.y += quantizePosition(0.5f);
	ByteWriter writer;
	writeEntityDelta(writer, baseline, state);
	EXPECT_LE(writer.getSize(), 4u);
}

TEST(NetAuthorityEntityState, RejectsUnknownFieldsAndOutOfRangeValues)
{
	ByteWriter unknownField;
	unknownField.writeVarU64(1u << 20);
	ByteReader unknownReader(unknownField.getBytes().data(), unknownField.getSize());
	EntityState out;
	EXPECT_FALSE(readEntityDelta(unknownReader, EntityState(), out));

	ByteWriter badHealth;
	badHealth.writeVarU64(ENTITY_FIELD_HEALTH);
	badHealth.writeVarS64(300);
	ByteReader healthReader(badHealth.getBytes().data(), badHealth.getSize());
	EXPECT_FALSE(readEntityDelta(healthReader, EntityState(), out));
}

// ------------------------------------------------------------------------------------------------
namespace
{

/// A sender and a receiver with the acknowledgements between them as the client sends them.
struct ViewLink
{
	explicit ViewLink(size_t maxBytes = 0) : sender(maxBytes) {}

	std::vector<uint8_t> send(uint32_t frame, const EntityMap& view) { return sender.buildSnapshot(frame, view); }
	ViewReceiver::Result arrive(const std::vector<uint8_t>& packet) { return receiver.receive(packet.data(), packet.size()); }
	void acknowledge()
	{
		sender.acknowledge(receiver.getAcknowledgedSequence(), receiver.getReceivedBefore(), receiver.getPartial());
		if (receiver.wantsReset())
			sender.requestReset(receiver.getAcknowledgedSequence());
	}

	ViewSender sender;
	ViewReceiver receiver;
};

} // namespace

TEST(NetAuthorityViewStream, FirstSnapshotCarriesTheWholeView)
{
	EntityMap view;
	view[5] = makeTank(1, 10.0f, 10.0f);
	view[9] = makeTank(2, 20.0f, 20.0f);

	ViewLink link;
	ASSERT_EQ(link.arrive(link.send(100, view)), ViewReceiver::RESULT_APPLIED);
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_EQ(link.receiver.getLatestFrame(), 100u);
	EXPECT_TRUE(link.receiver.isLatestComplete());
	EXPECT_TRUE(link.sender.getCurrentSentView() == view);
}

TEST(NetAuthorityViewStream, OnlyWhatChangedGoes)
{
	EntityMap view;
	for (EntityId id = 1; id <= 200; ++id)
		view[id] = makeTank(1, static_cast<float>(id), 0.0f);

	ViewLink link;
	const std::vector<uint8_t> full = link.send(1, view);
	ASSERT_EQ(link.arrive(full), ViewReceiver::RESULT_APPLIED);
	link.acknowledge();

	// Ten units move, everything else stays.
	for (EntityId id = 1; id <= 10; ++id)
		view[id].x += 4;
	const std::vector<uint8_t> delta = link.send(2, view);
	ASSERT_EQ(link.arrive(delta), ViewReceiver::RESULT_APPLIED);
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_LT(delta.size(), full.size() / 20);
}

// The scheme of Quake 3 sent a change in every snapshot until one was acknowledged: here it goes once.
TEST(NetAuthorityViewStream, AChangeGoesOnceWhileItsAcknowledgementIsOnTheWay)
{
	EntityMap view;
	for (EntityId id = 1; id <= 100; ++id)
		view[id] = makeTank(1, static_cast<float>(id), 0.0f);
	ViewLink link;
	ASSERT_EQ(link.arrive(link.send(1, view)), ViewReceiver::RESULT_APPLIED);
	link.acknowledge();

	view[7].health = 100;
	const std::vector<uint8_t> change = link.send(2, view);
	ASSERT_EQ(link.arrive(change), ViewReceiver::RESULT_APPLIED);
	for (uint32_t frame = 3; frame < 10; ++frame)
	{
		const std::vector<uint8_t> quiet = link.send(frame, view);
		EXPECT_LT(quiet.size(), 10u);
		ASSERT_EQ(link.arrive(quiet), ViewReceiver::RESULT_APPLIED);
	}
	EXPECT_GT(change.size(), 10u);
	EXPECT_TRUE(link.receiver.getView() == view);
	link.acknowledge();
	EXPECT_EQ(link.sender.getLostSnapshots(), 0u);
}

TEST(NetAuthorityViewStream, WhatALostSnapshotCarriedGoesAgain)
{
	EntityMap view;
	view[1] = makeTank(1, 0.0f, 0.0f);
	view[2] = makeTank(1, 50.0f, 0.0f);
	ViewLink link;
	ASSERT_EQ(link.arrive(link.send(1, view)), ViewReceiver::RESULT_APPLIED);
	link.acknowledge();

	view[1].x += 8;
	view[3] = makeTank(2, 70.0f, 0.0f);
	link.send(2, view); // lost
	view.erase(2);
	const std::vector<uint8_t> third = link.send(3, view);
	ASSERT_EQ(link.arrive(third), ViewReceiver::RESULT_APPLIED);
	EXPECT_FALSE(link.receiver.isLatestComplete()); // 2 never came
	EXPECT_EQ(link.receiver.getView().count(1), 1u);
	EXPECT_EQ(link.receiver.getView().count(3), 0u);
	link.acknowledge();
	EXPECT_EQ(link.sender.getLostSnapshots(), 1u);
	EXPECT_EQ(link.sender.getObjectsSentAgain(), 2u);

	ASSERT_EQ(link.arrive(link.send(4, view)), ViewReceiver::RESULT_APPLIED);
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_TRUE(link.receiver.isLatestComplete());
}

// A change goes against the one before it while that one is still on its way. When that one comes late,
// the client cannot read the change yet, leaves it, does not acknowledge its snapshot, and gets it again.
TEST(NetAuthorityViewStream, AChangeAgainstALateOneComesAgain)
{
	EntityMap view;
	view[1] = makeTank(1, 0.0f, 0.0f);
	view[2] = makeTank(1, 50.0f, 0.0f);
	ViewLink link;
	ASSERT_EQ(link.arrive(link.send(1, view)), ViewReceiver::RESULT_APPLIED);
	link.acknowledge();

	view[1].x += 8;
	view[2].health = 10;
	const std::vector<uint8_t> second = link.send(2, view);
	view[1].x += 8;
	const std::vector<uint8_t> third = link.send(3, view);
	EXPECT_LT(third.size(), 14u); // a step of a unit against the snapshot before
	ASSERT_EQ(link.arrive(third), ViewReceiver::RESULT_APPLIED);
	EXPECT_EQ(link.receiver.getView().find(1)->second.x, 0);  // its base is not there yet
	EXPECT_EQ(link.receiver.getAcknowledgedSequence(), 3u);
	EXPECT_EQ(link.receiver.getPartial(), 1u);                // with a delta it could not read
	EXPECT_EQ(link.arrive(second), ViewReceiver::RESULT_STALE);
	EXPECT_EQ(link.receiver.getView().find(1)->second.x, 8);
	EXPECT_EQ(link.receiver.getView().find(2)->second.health, 10);
	EXPECT_EQ(link.receiver.getReceivedBefore() & 1u, 1u);
	EXPECT_FALSE(link.receiver.isLatestComplete());
	link.acknowledge();
	EXPECT_EQ(link.sender.getObjectsSentAgain(), 1u);
	ASSERT_EQ(link.arrive(link.send(4, view)), ViewReceiver::RESULT_APPLIED);
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_TRUE(link.receiver.isLatestComplete());
}

TEST(NetAuthorityViewStream, AChangeAgainstALostOneComesAgain)
{
	EntityMap view;
	view[1] = makeTank(1, 0.0f, 0.0f);
	ViewLink link;
	ASSERT_EQ(link.arrive(link.send(1, view)), ViewReceiver::RESULT_APPLIED);
	link.acknowledge();
	view[1].x += 8;
	link.send(2, view); // lost
	for (uint32_t frame = 3; frame < 8; ++frame)
	{
		view[1].x += 8;
		ASSERT_EQ(link.arrive(link.send(frame, view)), ViewReceiver::RESULT_APPLIED);
	}
	// Every one went against the lost one or one after it: the client has none of them.
	EXPECT_EQ(link.receiver.getView().find(1)->second.x, 0);
	EXPECT_FALSE(link.receiver.wantsReset());
	link.acknowledge();
	ASSERT_EQ(link.arrive(link.send(8, view)), ViewReceiver::RESULT_APPLIED);
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_TRUE(link.receiver.isLatestComplete());
}

// A large world through a small budget: every snapshot stays small, and the client gets all of it.
TEST(NetAuthorityViewStream, LargeViewsArriveWithinTheBudget)
{
	EntityMap view;
	for (EntityId id = 1; id <= 3000; ++id)
		view[id * 7] = makeTank(static_cast<uint8_t>(id % 32), static_cast<float>(id * 3), static_cast<float>(id % 97) * 40.0f);

	const size_t budget = 2000;
	ViewLink link(budget);
	size_t largest = 0;
	size_t previousCount = 0;
	uint32_t frame = 0;
	for (; frame < 200 && !(link.receiver.getView() == view); ++frame)
	{
		const std::vector<uint8_t> packet = link.send(frame, view);
		largest = packet.size() > largest ? packet.size() : largest;
		ASSERT_EQ(link.arrive(packet), ViewReceiver::RESULT_APPLIED);
		link.acknowledge();
		// In a world that stands still, the client only ever gains objects.
		EXPECT_GE(link.receiver.getView().size(), previousCount);
		previousCount = link.receiver.getView().size();
	}
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_LE(largest, budget);
	EXPECT_GT(frame, 20u);
	EXPECT_FALSE(link.sender.isBehind());
}

// Snapshots are lost, come out of order and are acknowledged late while everything moves, comes and goes.
// The client ends with the exact view, and what it shows is never older than what it had.
TEST(NetAuthorityViewStream, ALossyNetworkEndsWithTheExactView)
{
	EntityMap view;
	for (EntityId id = 1; id <= 1500; ++id)
		view[id] = makeTank(1, static_cast<float>(id), 0.0f);

	ViewLink link(1500);
	std::deque<std::vector<uint8_t> > delayed;
	std::deque<std::pair<uint32_t, uint64_t> > acknowledgements;
	uint32_t seed = 12345;
	const auto random = [&seed](uint32_t below) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % below; };
	for (uint32_t frame = 1; frame <= 600; ++frame)
	{
		for (EntityId id = 1 + frame % 3; id <= 1500; id += 3)
			view[id].x += 8;
		if (frame % 20 == 0)
			view[100000 + frame] = makeTank(2, 0.0f, static_cast<float>(frame));
		if (frame % 30 == 0)
			view.erase(100000 + frame - 20);

		const std::vector<uint8_t> packet = link.send(frame, view);
		const uint32_t fate = random(100);
		if (fate < 15)
			continue; // Lost
		if (fate < 25)
		{
			delayed.push_back(packet); // Comes later, after newer ones
			continue;
		}
		ASSERT_NE(link.arrive(packet), ViewReceiver::RESULT_MALFORMED);
		if (!delayed.empty() && random(3) == 0)
		{
			EXPECT_NE(link.arrive(delayed.front()), ViewReceiver::RESULT_MALFORMED);
			delayed.pop_front();
		}
		acknowledgements.push_back(std::make_pair(link.receiver.getAcknowledgedSequence(), static_cast<uint64_t>(link.receiver.getReceivedBefore()) | static_cast<uint64_t>(link.receiver.getPartial()) << 32));
		if (acknowledgements.size() > 6)
		{
			if (random(10) != 0) // An acknowledgement may be lost too
				link.sender.acknowledge(acknowledgements.front().first, static_cast<uint32_t>(acknowledgements.front().second), static_cast<uint32_t>(acknowledgements.front().second >> 32));
			acknowledgements.pop_front();
		}
	}
	EXPECT_FALSE(link.receiver.wantsReset());
	EXPECT_GT(link.sender.getLostSnapshots(), 50u);

	// The world stops and the network heals.
	for (uint32_t frame = 601; frame < 800 && !(link.receiver.getView() == view && link.receiver.isLatestComplete()); ++frame)
	{
		ASSERT_EQ(link.arrive(link.send(frame, view)), ViewReceiver::RESULT_APPLIED);
		link.acknowledge();
	}
	EXPECT_TRUE(link.receiver.getView() == view);
	EXPECT_TRUE(link.receiver.isLatestComplete());
	EXPECT_TRUE(link.sender.getCurrentSentView() == view);
}

TEST(NetAuthorityViewStream, AnObjectBackInSightAfterALostSnapshotGoesWhenItLeavesAgain)
{
	// It leaves the sight, comes back in a snapshot that is lost, leaves and comes back once more. The lost
	// snapshot takes what was sent back to the confirmed removal, but the snapshots after it carried the object.
	ViewLink link;
	EntityMap with;
	with[7] = makeTank(1, 10.0f, 10.0f);
	const EntityMap without;
	link.arrive(link.send(1, with));
	link.acknowledge();
	link.arrive(link.send(2, without));
	link.send(3, with);
	link.arrive(link.send(4, without));
	EntityMap moved = with;
	moved[7].x += 80;
	link.arrive(link.send(5, moved));
	moved[7].x += 80;
	link.arrive(link.send(6, moved));
	ASSERT_EQ(link.receiver.getView(), moved);
	link.acknowledge();
	for (uint32_t frame = 7; frame < 12; ++frame)
	{
		link.arrive(link.send(frame, without));
		link.acknowledge();
	}
	EXPECT_TRUE(link.receiver.getView().empty());
}

TEST(NetAuthorityViewStream, AMissingBaseStartsTheViewAgain)
{
	EntityMap view;
	view[1] = makeTank(1, 0.0f, 0.0f);
	view[2] = makeTank(1, 50.0f, 0.0f);
	ViewLink link;
	ASSERT_EQ(link.arrive(link.send(1, view)), ViewReceiver::RESULT_APPLIED);
	link.acknowledge();

	// A client that lost its states, as after a crash of its memory: the next change has no base there.
	ViewLink forgetful;
	forgetful.sender = link.sender;
	view[1].x += 8;
	ASSERT_EQ(forgetful.arrive(forgetful.send(2, view)), ViewReceiver::RESULT_MISSING_BASE);
	EXPECT_TRUE(forgetful.receiver.wantsReset());
	forgetful.acknowledge();
	ASSERT_EQ(forgetful.arrive(forgetful.send(3, view)), ViewReceiver::RESULT_APPLIED);
	EXPECT_FALSE(forgetful.receiver.wantsReset());
	EXPECT_TRUE(forgetful.receiver.getView() == view);
}

TEST(NetAuthorityViewStream, RejectsMalformedData)
{
	EntityMap view;
	view[1] = makeTank(1, 0.0f, 0.0f);
	ViewSender sender;
	std::vector<uint8_t> packet = sender.buildSnapshot(1, view);

	ViewReceiver receiver;
	for (size_t length = 0; length < packet.size(); ++length)
		EXPECT_NE(receiver.receive(packet.data(), length), ViewReceiver::RESULT_APPLIED);

	std::vector<uint8_t> trailing = packet;
	trailing.push_back(0);
	EXPECT_EQ(receiver.receive(trailing.data(), trailing.size()), ViewReceiver::RESULT_MALFORMED);

	// A count larger than the data must not allocate or read out of bounds.
	ByteWriter hostile;
	hostile.writeVarU64(1);
	hostile.writeVarU64(1);
	hostile.writeVarU64(SNAPSHOT_COMPLETE);
	hostile.writeVarU64(0);
	hostile.writeVarU64(UINT32_MAX);
	EXPECT_EQ(receiver.receive(hostile.getBytes().data(), hostile.getSize()), ViewReceiver::RESULT_MALFORMED);

	EXPECT_EQ(receiver.receive(packet.data(), packet.size()), ViewReceiver::RESULT_APPLIED);
	EXPECT_TRUE(receiver.getView() == view);
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityMotion, ATrackGivesTheSameValuesOnBothSides)
{
	EntityState state = makeTank(1, 100.0f, 200.0f);
	state.velocityX = 4 * MOTION_RATE_STEPS + 3;
	state.velocityY = -MOTION_RATE_STEPS;
	state.orientationRate = -100;
	state.motionFrame = 1000;
	const EntityState later = stateAt(state, 1030);
	EXPECT_EQ(later.x, state.x + (4 * 16 + 3) * 30 / 16);
	EXPECT_EQ(later.y, state.y - 30);
	EXPECT_EQ(later.orientation, static_cast<uint16_t>(state.orientation - 100 * 30 / 16));
	EXPECT_EQ(later.motionFrame, 1030u);
	EXPECT_TRUE(stateAt(later, 1030) == later);
}

// A new track goes as its rates and the step from where the old track had the object: a few bytes.
TEST(NetAuthorityMotion, ANewTrackCostsFewBytes)
{
	EntityState old = makeTank(1, 100.0f, 200.0f);
	old.velocityX = 4 * MOTION_RATE_STEPS;
	old.motionFrame = 1000;
	EntityState turned = stateAt(old, 1100);
	turned.x += 9;
	turned.velocityX = 0;
	turned.velocityY = 4 * MOTION_RATE_STEPS;
	ByteWriter writer;
	writeEntityDelta(writer, old, turned);
	EXPECT_LE(writer.getSize(), 12u);
	ByteReader reader(writer.getBytes().data(), writer.getSize());
	EntityState decoded;
	ASSERT_TRUE(readEntityDelta(reader, old, decoded));
	EXPECT_TRUE(decoded == turned);
}

TEST(NetAuthorityMotion, AUnitOnAStraightLineKeepsItsTrack)
{
	MotionTracker tracker;
	EntityState first;
	for (uint32_t frame = 1; frame <= 300; ++frame)
	{
		EntityState truth = makeTank(1, 0.0f, 0.0f);
		truth.x = static_cast<int32_t>(frame * 5);   // five steps a frame
		truth.turretAngle = static_cast<uint16_t>(frame * 37);
		EntityState tracked = truth;
		tracker.track(frame, 9, tracked);
		tracker.forgetOthers(frame);
		// Never further from the truth than the tolerances.
		const EntityState shown = stateAt(tracked, frame);
		EXPECT_LE(std::abs(shown.x - truth.x), 8);
		EXPECT_LE(std::abs(static_cast<int16_t>(static_cast<uint16_t>(shown.turretAngle - truth.turretAngle))), MotionTracker::Tolerances().angle);
		if (frame == 10)
			first = tracked;
	}
	// Once the rates are known the track holds: a handful of tracks in 300 frames.
	EXPECT_LE(tracker.takeNewTracks(), 4u);
	EXPECT_EQ(tracker.getTrackCount(), 1u);
	tracker.forgetOthers(301);
	EXPECT_EQ(tracker.getTrackCount(), 0u);
	(void)first;
}

// Thousands of objects come and go in any order: each keeps its track while it stays, and only one
// that was not there the frame before is new.
TEST(NetAuthorityMotion, ManyObjectsComeAndGoAndKeepTheirTracks)
{
	MotionTracker tracker;
	std::set<EntityId> before;
	uint32_t seed = 99;
	const auto random = [&seed](uint32_t below) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % below; };
	for (uint32_t frame = 1; frame <= 400; ++frame)
	{
		std::set<EntityId> now;
		for (EntityId id : before)
			if (random(50) != 0)
				now.insert(id);
		for (uint32_t n = random(200); n > 0; --n)
			now.insert(1 + random(20000));
		uint64_t expectedNew = 0;
		std::vector<EntityId> order(now.begin(), now.end());
		for (size_t i = order.size(); i > 1; --i)
			std::swap(order[i - 1], order[random(static_cast<uint32_t>(i))]);
		for (EntityId id : order)
		{
			EntityState state = makeTank(1, static_cast<float>(id % 300), static_cast<float>(id / 300));
			tracker.track(frame, id, state);
			expectedNew += before.count(id) == 0 ? 1 : 0;
		}
		tracker.forgetOthers(frame);
		uint64_t reasons[MotionTracker::REASON_COUNT];
		tracker.takeReasons(reasons);
		ASSERT_EQ(reasons[MotionTracker::REASON_NEW], expectedNew) << "frame " << frame;
		ASSERT_EQ(tracker.getTrackCount(), now.size());
		before.swap(now);
	}
}

TEST(NetAuthorityMotion, TracksOnThreadsAreTheTracksOnOne)
{
	MotionTracker alone;
	MotionTracker onThreads;
	WorkerPool pool(3);
	uint32_t seed = 7;
	const auto random = [&seed](uint32_t below) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % below; };
	std::vector<EntityInfo> objects(6000);
	for (size_t i = 0; i < objects.size(); ++i)
		objects[i].id = static_cast<EntityId>(i * 3 + 1);
	for (uint32_t frame = 1; frame <= 120; ++frame)
	{
		// They move on curves, some come and some go.
		if (frame % 10 == 0)
		{
			objects.erase(objects.begin() + random(static_cast<uint32_t>(objects.size())));
			EntityInfo newcomer;
			newcomer.id = static_cast<EntityId>(20000 + frame);
			objects.push_back(newcomer);
		}
		for (EntityInfo& object : objects)
		{
			const float t = static_cast<float>(frame) * (0.01f + static_cast<float>(object.id % 7) * 0.003f);
			object.state = makeTank(1, static_cast<float>(object.id % 500) + 40.0f * std::cos(t), static_cast<float>(object.id / 500) + 40.0f * std::sin(t));
			object.state.orientation = quantizeAngle(t * 2.0f);
		}
		std::vector<EntityInfo> one = objects;
		for (EntityInfo& object : one)
			alone.track(frame, object.id, object.state);
		alone.forgetOthers(frame);
		std::vector<EntityInfo> many = objects;
		onThreads.trackAll(frame, many, &pool);
		for (size_t i = 0; i < objects.size(); ++i)
			ASSERT_EQ(one[i].state, many[i].state) << "frame " << frame << ", object " << objects[i].id;
		ASSERT_EQ(alone.getTrackCount(), onThreads.getTrackCount());
		ASSERT_EQ(alone.takeNewTracks(), onThreads.takeNewTracks());
	}
}

TEST(NetAuthorityMotion, ClientsStayOnTheServerThroughTheWaitForThePlayersAndAPause)
{
	// The server counts its frames from when it began to wait for the players, and on through the pauses;
	// the logic counts only the frames it ran. The tracker counts the frames of the server and looks at the
	// world every one of them, paused or not, as the server does, and the client plays the snapshots by the
	// frames of the server: what it shows stays near where the objects are in the logic frame of that
	// server frame. With the frames of the logic every track was the wait ahead, and with no look during
	// the pause whatever moved went on along its track to its end.
	const uint32_t WAIT = 177;            // Server frames before the game starts
	const uint32_t PAUSE_AT = 240;        // The logic frame of the pause
	const uint32_t PAUSE = 120;           // Its server frames
	const uint32_t LOGIC_FRAMES = 600;
	const uint32_t OBJECTS = 40;
	const auto truth = [](EntityId id, uint32_t logic)
	{
		EntityState state = makeTank(1, 0.0f, 0.0f);
		const float t = static_cast<float>(logic);
		if (id % 2 == 0)
		{
			// Straight on, up to three units a frame.
			const float speed = 0.5f + static_cast<float>(id % 6) * 0.5f;
			state.x = quantizePosition(100.0f * static_cast<float>(id) + speed * t);
			state.y = quantizePosition(500.0f);
		}
		else
		{
			// On a circle, turning as it goes, its turret the other way.
			const float angle = t * (0.005f + static_cast<float>(id % 5) * 0.003f);
			state.x = quantizePosition(2000.0f + 300.0f * std::cos(angle));
			state.y = quantizePosition(2000.0f + 300.0f * std::sin(angle) + 10.0f * static_cast<float>(id));
			state.orientation = quantizeAngle(angle + 1.5707964f);
			state.turretAngle = quantizeAngle(-2.0f * angle);
		}
		return state;
	};

	MotionTracker tracker;
	ViewSender sender;
	ViewReceiver receiver;
	SnapshotPlayout playout;
	std::vector<uint32_t> logicOfServerFrame(1, 0);
	uint32_t logic = 0;
	uint32_t pauseLeft = PAUSE;
	uint32_t compared = 0;
	int32_t worstPosition = 0;
	int32_t worstAngle = 0;
	EntityMap view;
	for (uint32_t frame = 1; logic < LOGIC_FRAMES; ++frame)
	{
		const bool started = frame > WAIT;
		const bool paused = logic == PAUSE_AT && pauseLeft > 0;
		if (paused)
			--pauseLeft;
		else if (started)
			++logic;
		logicOfServerFrame.push_back(logic);
		if (started)
		{
			std::vector<EntityInfo> entities(OBJECTS);
			for (EntityId id = 1; id <= OBJECTS; ++id)
			{
				entities[id - 1].id = id;
				entities[id - 1].state = truth(id, logic);
			}
			tracker.trackAll(frame, entities, nullptr);
			view.clear();
			for (const EntityInfo& entity : entities)
				view.pushBack(entity.id, entity.state);
		}
		// 30 snapshots a second, acknowledged at once.
		if (frame % 2 == 0)
		{
			const std::vector<uint8_t> packet = sender.buildSnapshot(frame, view);
			ASSERT_EQ(receiver.receive(packet.data(), packet.size()), ViewReceiver::RESULT_APPLIED);
			playout.pushSnapshot(receiver.getLatestSequence(), receiver.getLatestFrame(), receiver.isLatestComplete(), receiver.getView());
			sender.acknowledge(receiver.getAcknowledgedSequence(), receiver.getReceivedBefore(), receiver.getPartial());
		}
		playout.play();
		if (!playout.hasView() || playout.getFrame() <= WAIT + 1)
			continue;
		const uint32_t then = logicOfServerFrame[playout.getFrame()];
		for (EntityMap::const_iterator it = playout.getView().begin(); it != playout.getView().end(); ++it)
		{
			const EntityState real = truth(it->first, then);
			worstPosition = std::max(worstPosition, std::max(std::abs(it->second.x - real.x), std::abs(it->second.y - real.y)));
			worstAngle = std::max(worstAngle, std::abs(static_cast<int32_t>(static_cast<int16_t>(static_cast<uint16_t>(it->second.orientation - real.orientation)))));
			worstAngle = std::max(worstAngle, std::abs(static_cast<int32_t>(static_cast<int16_t>(static_cast<uint16_t>(it->second.turretAngle - real.turretAngle)))));
			++compared;
		}
	}
	EXPECT_GT(compared, OBJECTS * 500);
	// The tolerance of the tracker, and a frame of motion where a frame between two snapshots took the
	// track of the snapshot before: three units a frame at most.
	const MotionTracker::Tolerances tolerances;
	EXPECT_LE(worstPosition, tolerances.position + static_cast<int32_t>(3.0f * POSITION_STEPS_PER_UNIT) + 2);
	EXPECT_LE(worstAngle, 2 * tolerances.angle);
}

TEST(NetAuthorityMotion, AShiftedTrackShowsThePlaceThatManyFramesLater)
{
	EntityState state = makeTank(1, 100.0f, 200.0f);
	state.velocityX = 4 * MOTION_RATE_STEPS + 3;
	state.velocityY = -MOTION_RATE_STEPS;
	state.velocityZ = MOTION_RATE_STEPS / 2;
	state.orientationRate = -100;
	state.turretRate = 55;
	state.motionFrame = 1000;
	const EntityState shifted = shiftTrack(state, 88);
	EXPECT_EQ(shifted.motionFrame, 1088u);
	for (uint32_t frame = 990; frame < 1100; frame += 7)
	{
		const EntityState shown = stateAt(shifted, frame + 88);
		const EntityState then = stateAt(state, frame);
		EXPECT_EQ(shown.x, then.x);
		EXPECT_EQ(shown.y, then.y);
		EXPECT_EQ(shown.z, then.z);
		EXPECT_EQ(shown.orientation, then.orientation);
		EXPECT_EQ(shown.turretAngle, then.turretAngle);
	}
	// What stands still keeps its bytes: nothing goes again for it.
	EntityState still = makeTank(2, 300.0f, 400.0f);
	still.motionFrame = 1000;
	EXPECT_TRUE(shiftTrack(still, 88) == still);
	EXPECT_TRUE(shiftTrack(state, 0) == state);
}

TEST(NetAuthorityMotion, ADelayedViewIsEmptyBeforeTheGameAndForItsDelay)
{
	std::vector<EntityInfo> entities(1);
	entities[0].id = 7;
	entities[0].state = makeTank(1, 100.0f, 200.0f);
	entities[0].state.velocityX = 2 * MOTION_RATE_STEPS;
	DelayedView delayed(3);
	EXPECT_FALSE(delayed.hasFrame());
	EXPECT_TRUE(delayed.viewFor(10).empty());
	// Logic frame 0 is before the game.
	delayed.record(0, 10, entities);
	EXPECT_FALSE(delayed.hasFrame());
	// The frames of the game on frames 11 to 14 of the server, the unit on one track from frame 11.
	entities[0].state.motionFrame = 11;
	const EntityState first = entities[0].state;
	for (uint32_t logic = 1; logic <= 3; ++logic)
	{
		delayed.record(logic, 10 + logic, entities);
		EXPECT_TRUE(delayed.hasFrame());
		EXPECT_TRUE(delayed.viewFor(10 + logic).empty()) << "logic frame " << logic;
	}
	// Three frames later the first frame of the game shows, where the unit was on frame 11.
	delayed.record(4, 14, entities);
	ASSERT_EQ(delayed.viewFor(14).size(), 1u);
	EXPECT_EQ(delayed.getLogicFrame(), 1u);
	EXPECT_EQ(stateAt(delayed.viewFor(14).begin()->second, 14).x, stateAt(first, 11).x);
	// Paused: the same logic frame again changes nothing, and the unit stands where it was, with no track that would
	// take it on between two snapshots; the frames of the pause send it with the same bytes.
	delayed.record(4, 15, entities);
	EXPECT_EQ(delayed.getLogicFrame(), 1u);
	const EntityMap paused = delayed.viewFor(15);
	EXPECT_EQ(stateAt(paused.begin()->second, 15).x, stateAt(first, 11).x);
	EXPECT_EQ(paused.begin()->second.velocityX, 0);
	EXPECT_TRUE(delayed.viewFor(16) == paused);
}

TEST(NetAuthorityMotion, ASpectatorOfTheServerSeesWhereEverythingWasThroughTheWaitTheDelayAndAPause)
{
	// A spectator who connects to the server, as the one of a benchmark that comes before the game starts, gets
	// snapshots of the frames of the server and plays them as a player's client does. Its view is the game some logic
	// frames ago (the spectator delay), and stands while the game is paused. What it shows stays near where the
	// objects were in the logic frame of the view. With the tracks in the frames of the game the spectator drew
	// whatever moved the whole wait for the players ahead, and the delay too.
	const uint32_t WAIT = 177;            // Server frames before the game starts
	const uint32_t PAUSE_AT = 240;        // The logic frame of the pause
	const uint32_t PAUSE = 120;           // Its server frames
	const uint32_t LOGIC_FRAMES = 600;
	const uint32_t OBJECTS = 40;
	const auto truth = [](EntityId id, uint32_t logic)
	{
		EntityState state = makeTank(1, 0.0f, 0.0f);
		const float t = static_cast<float>(logic);
		if (id % 2 == 0)
		{
			// Straight on, up to three units a frame, and up a slope.
			const float speed = 0.5f + static_cast<float>(id % 6) * 0.5f;
			state.x = quantizePosition(100.0f * static_cast<float>(id) + speed * t);
			state.y = quantizePosition(500.0f);
			state.z = quantizePosition(10.0f + 0.2f * t);
		}
		else
		{
			// On a circle, turning as it goes, its turret the other way.
			const float angle = t * (0.005f + static_cast<float>(id % 5) * 0.003f);
			state.x = quantizePosition(2000.0f + 300.0f * std::cos(angle));
			state.y = quantizePosition(2000.0f + 300.0f * std::sin(angle) + 10.0f * static_cast<float>(id));
			state.orientation = quantizeAngle(angle + 1.5707964f);
			state.turretAngle = quantizeAngle(-2.0f * angle);
		}
		return state;
	};

	for (const uint32_t delay : { 0u, 60u })
	{
		MotionTracker tracker;
		DelayedView delayed(delay);
		ViewSender sender;
		ViewReceiver receiver;
		SnapshotPlayout playout;
		// The logic frame of the view that went out on each frame of the server.
		std::vector<uint32_t> shownLogicOfServerFrame(1, 0);
		uint32_t logic = 0;
		uint32_t pauseLeft = PAUSE;
		uint32_t compared = 0;
		int32_t worstPosition = 0;
		int32_t worstAngle = 0;
		for (uint32_t frame = 1; logic < LOGIC_FRAMES; ++frame)
		{
			const bool started = frame > WAIT;
			const bool paused = logic == PAUSE_AT && pauseLeft > 0;
			if (paused)
				--pauseLeft;
			else if (started)
				++logic;
			if (started)
			{
				// The server looks at the world every frame, paused or not, as the game server does; a logic frame
				// seen again is no frame of the view.
				std::vector<EntityInfo> entities(OBJECTS);
				for (EntityId id = 1; id <= OBJECTS; ++id)
				{
					entities[id - 1].id = id;
					entities[id - 1].state = truth(id, logic);
				}
				tracker.trackAll(frame, entities, nullptr);
				delayed.record(logic, frame, entities);
			}
			const EntityMap& view = delayed.viewFor(frame);
			shownLogicOfServerFrame.push_back(delayed.getLogicFrame());
			// 30 snapshots a second, acknowledged at once.
			if (frame % 2 == 0)
			{
				const std::vector<uint8_t> packet = sender.buildSnapshot(frame, view);
				ASSERT_EQ(receiver.receive(packet.data(), packet.size()), ViewReceiver::RESULT_APPLIED);
				playout.pushSnapshot(receiver.getLatestSequence(), receiver.getLatestFrame(), receiver.isLatestComplete(), receiver.getView());
				sender.acknowledge(receiver.getAcknowledgedSequence(), receiver.getReceivedBefore(), receiver.getPartial());
			}
			playout.play();
			if (!playout.hasView() || playout.getView().empty())
				continue;
			const uint32_t then = shownLogicOfServerFrame[playout.getFrame()];
			for (EntityMap::const_iterator it = playout.getView().begin(); it != playout.getView().end(); ++it)
			{
				const EntityState real = truth(it->first, then);
				worstPosition = std::max(worstPosition, std::max(std::abs(it->second.x - real.x), std::abs(it->second.y - real.y)));
				worstPosition = std::max(worstPosition, std::abs(it->second.z - real.z));
				worstAngle = std::max(worstAngle, std::abs(static_cast<int32_t>(static_cast<int16_t>(static_cast<uint16_t>(it->second.orientation - real.orientation)))));
				worstAngle = std::max(worstAngle, std::abs(static_cast<int32_t>(static_cast<int16_t>(static_cast<uint16_t>(it->second.turretAngle - real.turretAngle)))));
				++compared;
			}
		}
		EXPECT_GT(compared, OBJECTS * 500) << "delay " << delay;
		// The tolerance of the tracker, and a frame of motion where a frame between two snapshots took the track of
		// the snapshot before: three units a frame at most.
		const MotionTracker::Tolerances tolerances;
		EXPECT_LE(worstPosition, tolerances.position + static_cast<int32_t>(3.0f * POSITION_STEPS_PER_UNIT) + 2) << "delay " << delay;
		EXPECT_LE(worstAngle, 2 * tolerances.angle) << "delay " << delay;
	}
}

TEST(NetAuthorityMotion, AUnitThatBrakesIsNotShownDrivingOnAndSetBack)
{
	// Eight steps a frame, then it brakes to a halt within ten frames, as a tank does.
	MotionTracker tracker;
	EntityState shown;
	int32_t x = 0;
	int32_t speed = 80;
	int32_t before = 0;
	int32_t furthestBack = 0;
	for (uint32_t frame = 1; frame <= 100; ++frame)
	{
		if (frame > 60 && speed > 0)
			speed -= 8;
		x += speed;
		EntityState tracked = makeTank(1, 0.0f, 0.0f);
		tracked.x = x / 10;
		tracker.track(frame, 9, tracked);
		tracker.forgetOthers(frame);
		shown = stateAt(tracked, frame);
		furthestBack = std::max(furthestBack, before - shown.x);
		before = shown.x;
	}
	EXPECT_LE(furthestBack, 2);
	EXPECT_EQ(shown.x, x / 10);
	EXPECT_EQ(shown.velocityX, 0);
}

TEST(NetAuthorityMotion, ATurnThatEndsIsNotShownGoingOnAndTurnedBack)
{
	// Six degrees a frame, then the tank and its turret have their heading, at once or within three frames.
	for (const bool eased : { false, true })
	{
		MotionTracker tracker;
		int32_t angle = 60000;
		int32_t shown = angle;
		int32_t before = angle;
		int32_t furthestBack = 0;
		for (uint32_t frame = 1; frame <= 60; ++frame)
		{
			angle += frame <= 20 ? 1092 : eased && frame <= 23 ? 1092 - 300 * static_cast<int32_t>(frame - 20) : 0;
			EntityState tracked = makeTank(1, 0.0f, 0.0f);
			tracked.orientation = tracked.turretAngle = angle % 65536;
			tracker.track(frame, 9, tracked);
			tracker.forgetOthers(frame);
			const EntityState now = stateAt(tracked, frame);
			EXPECT_EQ(now.orientation, now.turretAngle);
			shown = now.orientation;
			if (frame > 20)
				furthestBack = std::max(furthestBack, static_cast<int32_t>(static_cast<int16_t>(before - shown)));
			before = shown;
		}
		EXPECT_LE(furthestBack, 182);	// a degree
		EXPECT_EQ(shown, angle % 65536);
	}
}

// A tank that a blast threw lands on a slope, skids up it and stands: it is not shown rising or turning on with what was
// left of its rates.
TEST(NetAuthorityMotion, WhatSkidsUpASlopeAndStopsStandsStill)
{
	for (int32_t steepness = 1; steepness <= 8; ++steepness)
	{
		MotionTracker tracker;
		int32_t x = 0;
		uint32_t stopped = 0;
		for (uint32_t frame = 1; frame <= 160; ++frame)
		{
			const int32_t speed = frame < 20 ? 24 : std::max(0, 24 - 2 * static_cast<int32_t>(frame - 20));
			x += speed;
			if (speed == 0 && stopped == 0)
				stopped = frame;
			EntityState truth = makeTank(1, 0.0f, 0.0f);
			truth.x = x;
			truth.z = 400 + x * steepness / 32;
			truth.orientation = static_cast<uint16_t>(20000 + x * steepness);
			EntityState tracked = truth;
			tracker.track(frame, 9, tracked);
			tracker.forgetOthers(frame);
			const EntityState shown = stateAt(tracked, frame);
			if (stopped == 0 || frame < stopped + 10)
				continue;
			EXPECT_EQ(shown.z, truth.z) << "steepness " << steepness << ", frame " << frame;
			EXPECT_LE(std::abs(static_cast<int16_t>(static_cast<uint16_t>(shown.orientation - truth.orientation))), MotionTracker::Tolerances().angle / 8)
				<< "steepness " << steepness << ", frame " << frame;
		}
	}
}

TEST(NetAuthorityMotion, AStopAJumpAndATurnStartNewTracks)
{
	MotionTracker tracker;
	int32_t x = 0;
	int32_t y = 0;
	uint64_t tracks = 0;
	for (uint32_t frame = 1; frame <= 200; ++frame)
	{
		if (frame < 60)
			x += 6;          // moving
		else if (frame < 100)
			;                // stopped
		else if (frame == 100)
			x += 40000;      // out of a tunnel at the other end
		else
			y += 6;          // moving on another way
		EntityState truth = makeTank(1, 0.0f, 0.0f);
		truth.x = x;
		truth.y = y;
		EntityState tracked = truth;
		tracker.track(frame, 3, tracked);
		const EntityState shown = stateAt(tracked, frame);
		EXPECT_LE(std::abs(shown.x - truth.x), 8) << "frame " << frame;
		EXPECT_LE(std::abs(shown.y - truth.y), 8) << "frame " << frame;
		if (frame == 100)
			EXPECT_EQ(tracked.velocityX, 0); // a jump is no motion
		tracks += tracker.takeNewTracks();
	}
	EXPECT_LE(tracks, 12u);
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityEntityMap, KeepsIdsInOrderWhateverTheOrderOfInsertion)
{
	EntityMap map;
	const EntityId ids[] = { 7, 3, 9, 1, 5, 8, 2 };
	for (EntityId id : ids)
		map[id].x = static_cast<int32_t>(id * 10);
	EXPECT_FALSE(map.insert(EntityMap::value_type(5, EntityState())).second);
	EXPECT_TRUE(map.insert(EntityMap::value_type(4, EntityState())).second);
	EXPECT_EQ(map.erase(9), 1u);
	EXPECT_EQ(map.erase(6), 0u);

	std::vector<EntityId> order;
	for (EntityMap::const_iterator it = map.begin(); it != map.end(); ++it)
		order.push_back(it->first);
	EXPECT_EQ(order, (std::vector<EntityId>{ 1, 2, 3, 4, 5, 7, 8 }));
	ASSERT_NE(map.find(7), map.end());
	EXPECT_EQ(map.find(7)->second.x, 70);
	EXPECT_EQ(map.find(9), map.end());
	EXPECT_EQ(map.count(4), 1u);
}

TEST(NetAuthorityInterest, TheOrderOfTheEntitiesDoesNotMatter)
{
	std::vector<EntityInfo> sorted;
	for (EntityId id = 1; id <= 40; ++id)
		sorted.push_back(makeEntity(id, makeTank(static_cast<uint8_t>(id % 3), static_cast<float>(id * 300 % 7000), 0.0f)));
	std::vector<EntityInfo> shuffled(sorted.rbegin(), sorted.rend());
	std::swap(shuffled[3], shuffled[17]);

	TestOracle sortedOracle(&sorted);
	TestOracle shuffledOracle(&shuffled);
	InterestManager a(3);
	InterestManager b(3);
	a.update(sorted, sortedOracle);
	b.update(shuffled, shuffledOracle);
	for (int player = 0; player < 3; ++player)
		EXPECT_EQ(a.getView(player), b.getView(player)) << "player " << player;
}

TEST(NetAuthorityWorkerPool, RunsEveryPieceOnceEveryTime)
{
	WorkerPool pool(3);
	for (int round = 0; round < 200; ++round)
	{
		const int count = round % 17;
		std::vector<int> runs(static_cast<size_t>(count), 0);
		pool.parallelFor(count, [&runs](int i) { ++runs[static_cast<size_t>(i)]; });
		for (int i = 0; i < count; ++i)
			ASSERT_EQ(runs[static_cast<size_t>(i)], 1) << "round " << round << " piece " << i;
	}
}

TEST(NetAuthorityInterest, ThreadsComputeTheSameViews)
{
	std::vector<EntityInfo> entities;
	for (EntityId id = 1; id <= 300; ++id)
		entities.push_back(makeEntity(id, makeTank(static_cast<uint8_t>(id % 8), static_cast<float>(id * 137 % 9000), 0.0f)));
	TestOracle oracle(&entities);
	WorkerPool pool(3);
	InterestManager serial(8);
	InterestManager parallel(8);
	for (int frame = 0; frame < 5; ++frame)
	{
		serial.update(entities, oracle);
		parallel.update(entities, oracle, &pool);
		for (int player = 0; player < 8; ++player)
			EXPECT_EQ(serial.getView(player), parallel.getView(player)) << "player " << player;
		entities.erase(entities.begin() + frame * 7);
	}
}

// ------------------------------------------------------------------------------------------------
TEST(NetAuthorityInterest, EnemiesInFogAreNotSent)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 50.0f, 0.0f)));    // seen by player 0
	entities.push_back(makeEntity(3, makeTank(1, 5000.0f, 0.0f)));  // in the fog for player 0

	TestOracle oracle(&entities);
	InterestManager interest(3);
	interest.update(entities, oracle);

	const EntityMap& view = interest.getView(0);
	EXPECT_EQ(view.count(1), 1u);
	EXPECT_EQ(view.count(2), 1u);
	EXPECT_EQ(view.count(3), 0u);
	EXPECT_EQ(interest.getView(1).size(), 3u);
}

TEST(NetAuthorityInterest, AlliesShareTheirEntities)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(2, 9000.0f, 0.0f)));

	TestOracle oracle(&entities);
	InterestManager interest(3);
	interest.update(entities, oracle);

	EXPECT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_EQ(interest.getView(1).count(2), 0u);
}

TEST(NetAuthorityInterest, StealthedEnemiesNeedDetection)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	EntityInfo stealthed = makeEntity(2, makeTank(1, 10.0f, 0.0f));
	stealthed.isStealthed = true;
	entities.push_back(stealthed);

	TestOracle oracle(&entities);
	InterestManager interest(2);
	interest.update(entities, oracle);
	EXPECT_EQ(interest.getView(0).count(2), 0u);
	EXPECT_EQ(interest.getView(1).count(2), 1u);

	entities[1].detectedByPlayers = static_cast<uint64_t>(1) << 0;
	interest.update(entities, oracle);
	EXPECT_EQ(interest.getView(0).count(2), 1u);
}

TEST(NetAuthorityInterest, OnlyActivePlayersGetAView)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(1, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(40, 10.0f, 0.0f)));

	TestOracle oracle(&entities);
	InterestManager interest(MAX_REPLICATION_PLAYERS);
	interest.setPlayerActive(1, false);
	interest.update(entities, oracle);
	EXPECT_TRUE(interest.getView(1).empty());
	EXPECT_EQ(interest.getView(40).count(2), 1u);  // players past 32 have views too

	interest.setPlayerActive(1, true);
	interest.update(entities, oracle);
	EXPECT_EQ(interest.getView(1).count(1), 1u);
	EXPECT_FALSE(interest.isPlayerActive(MAX_REPLICATION_PLAYERS));
}

TEST(NetAuthorityInterest, StructuresLeaveFrozenGhostsInTheFog)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 50.0f, 0.0f), true));  // enemy structure
	entities.push_back(makeEntity(3, makeTank(1, 60.0f, 0.0f)));        // enemy unit next to it

	TestOracle oracle(&entities);
	InterestManager interest(2);
	interest.update(entities, oracle);
	ASSERT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_FALSE(interest.isGhost(0, 2));
	const EntityState lastSeen = interest.getView(0).find(2)->second;

	// Player 0 walks away. The structure gets damaged out of sight.
	entities[0].state.x = quantizePosition(5000.0f);
	entities[1].state.health = 10;
	interest.update(entities, oracle);

	const EntityMap& view = interest.getView(0);
	ASSERT_EQ(view.count(2), 1u);
	EXPECT_TRUE(interest.isGhost(0, 2));
	EXPECT_TRUE(view.find(2)->second == lastSeen);
	EXPECT_EQ(view.count(3), 0u);
}

// TheSuperHackers @feature tedovichka 21/12/2026 A saved game keeps what each player knows of the structures: a new manager
// that gets it before its first update has the views of the manager that went on, ghosts and all.
TEST(NetAuthorityInterest, KnownStructuresCarryTheViewsOverToANewManager)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 50.0f, 0.0f), true));     // enemy structure, seen, then a ghost
	entities.push_back(makeEntity(3, makeTank(1, 60.0f, 0.0f)));           // enemy unit beside it
	entities.push_back(makeEntity(4, makeTank(9, 3000.0f, 0.0f), true));   // structure of the map, shown in the fog
	entities.push_back(makeEntity(5, makeTank(0, -3000.0f, 0.0f), true));  // own structure, far away

	TestOracle oracle(&entities);
	InterestManager before(2);
	before.update(entities, oracle);
	entities[0].state.x = quantizePosition(5000.0f);
	entities[1].state.health = 10;
	before.update(entities, oracle);
	ASSERT_TRUE(before.isGhost(0, 2));
	ASSERT_TRUE(before.isGhost(0, 4));

	InterestManager after(2);
	for (int player = 0; player < 2; ++player)
		after.setKnownStructures(player, before.getKnownStructures(player));
	EXPECT_EQ(before.getKnownStructures(0).size(), 3u);

	// The game goes on the same in both: the structure is destroyed out of sight, the player comes back to its place.
	for (int step = 0; step < 3; ++step)
	{
		if (step == 1)
			entities.erase(entities.begin() + 1);
		if (step == 2)
			entities[0].state.x = quantizePosition(0.0f);
		before.update(entities, oracle);
		after.update(entities, oracle);
		EXPECT_EQ(after.hashViews(), before.hashViews()) << "step " << step;
		for (int player = 0; player < 2; ++player)
			EXPECT_TRUE(after.getView(player) == before.getView(player)) << "step " << step << ", player " << player;
	}
	EXPECT_EQ(after.getView(0).count(2), 0u);
	EXPECT_TRUE(after.isGhost(0, 4));
}

TEST(NetAuthorityInterest, KnownStructuresTakeTheirOrderAndOneOfTwice)
{
	InterestManager interest(1);
	std::vector<InterestManager::KnownStructure> known(3);
	known[0].id = 7;
	known[0].ghost = true;
	known[1].id = 3;
	known[2].id = 7;
	interest.setKnownStructures(0, known);
	ASSERT_EQ(interest.getView(0).size(), 2u);
	EXPECT_EQ(interest.getView(0).begin()->first, 3u);
	EXPECT_FALSE(interest.isGhost(0, 3));
	EXPECT_TRUE(interest.isGhost(0, 7));
	interest.setKnownStructures(5, known);
	EXPECT_TRUE(interest.getKnownStructures(5).empty());
}

TEST(NetAuthorityInterest, DestroyedStructureStaysUntilItsLocationIsSeen)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 50.0f, 0.0f), true));

	TestOracle oracle(&entities);
	InterestManager interest(2);
	interest.update(entities, oracle);

	// Player 0 walks away and the structure is destroyed out of sight.
	entities[0].state.x = quantizePosition(5000.0f);
	entities.pop_back();
	interest.update(entities, oracle);
	EXPECT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_TRUE(interest.isGhost(0, 2));

	// Player 0 comes back and sees the empty place.
	entities[0].state.x = quantizePosition(0.0f);
	interest.update(entities, oracle);
	EXPECT_EQ(interest.getView(0).count(2), 0u);
	EXPECT_FALSE(interest.isGhost(0, 2));
}

TEST(NetAuthorityInterest, GhostBecomesLiveWhenSeenAgain)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 50.0f, 0.0f), true));

	TestOracle oracle(&entities);
	InterestManager interest(2);
	interest.update(entities, oracle);
	entities[0].state.x = quantizePosition(5000.0f);
	entities[1].state.health = 10;
	interest.update(entities, oracle);
	ASSERT_TRUE(interest.isGhost(0, 2));

	entities[0].state.x = quantizePosition(0.0f);
	interest.update(entities, oracle);
	EXPECT_FALSE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.health, 10);
}

// An enemy's infantry captures the player's oil derrick, whose sight was the player's only one there: the ghost shows
// the derrick as the enemy's, not as the player's own, which the player's infantry would never capture back.
TEST(NetAuthorityInterest, OwnStructureCapturedOutOfSightShowsItsNewOwner)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 5000.0f, 0.0f)));      // a unit of player 0, far away
	entities.push_back(makeEntity(2, makeTank(0, 50.0f, 0.0f), true));  // the derrick of player 0

	TestOracle oracle(&entities);
	InterestManager interest(2);
	interest.update(entities, oracle);
	ASSERT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_FALSE(interest.isGhost(0, 2));

	entities[1].state.owner = 1;
	interest.update(entities, oracle);
	ASSERT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_TRUE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.owner, 1);
	EXPECT_FALSE(interest.isGhost(1, 2));

	// What happens to it later stays out of sight.
	entities[1].state.health = 10;
	interest.update(entities, oracle);
	EXPECT_TRUE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.health, UINT8_MAX);

	// The player comes back and sees it as it is.
	entities[0].state.x = quantizePosition(0.0f);
	interest.update(entities, oracle);
	EXPECT_FALSE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.owner, 1);
	EXPECT_EQ(interest.getView(0).find(2)->second.health, 10);
}

// The same for a structure of an ally (players 0 and 2 are allies).
TEST(NetAuthorityInterest, AlliedStructureCapturedOutOfSightShowsItsNewOwner)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 5000.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(2, 50.0f, 0.0f), true));

	TestOracle oracle(&entities);
	InterestManager interest(3);
	interest.update(entities, oracle);
	entities[1].state.owner = 1;
	interest.update(entities, oracle);

	ASSERT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_TRUE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.owner, 1);
}

// An enemy structure seen once and captured by another player out of sight keeps the state the player last saw.
TEST(NetAuthorityInterest, EnemyStructureCapturedOutOfSightStaysAsLastSeen)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 50.0f, 0.0f), true));

	TestOracle oracle(&entities);
	InterestManager interest(4);
	interest.update(entities, oracle);
	entities[0].state.x = quantizePosition(5000.0f);
	interest.update(entities, oracle);
	ASSERT_TRUE(interest.isGhost(0, 2));

	entities[1].state.owner = 3;
	interest.update(entities, oracle);
	EXPECT_TRUE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.owner, 1);
}

TEST(NetAuthorityInterest, MapStructuresInTheFogAreKnownFrozen)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(9, 5000.0f, 0.0f), true));  // supply dock of the map, far in the fog
	entities.push_back(makeEntity(3, makeTank(1, 5000.0f, 50.0f), true)); // enemy structure, never seen
	entities.push_back(makeEntity(4, makeTank(9, 5000.0f, 90.0f)));       // neutral unit in the fog

	TestOracle oracle(&entities);
	InterestManager interest(2);
	interest.update(entities, oracle);
	ASSERT_EQ(interest.getView(0).count(2), 1u);
	EXPECT_TRUE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).count(3), 0u);
	EXPECT_EQ(interest.getView(0).count(4), 0u);

	// The supply dock empties in the fog. The player keeps the state of the first knowledge.
	const EntityState firstKnown = interest.getView(0).find(2)->second;
	entities[1].state.health = 1;
	interest.update(entities, oracle);
	EXPECT_TRUE(interest.getView(0).find(2)->second == firstKnown);

	// The player goes there and sees the real state.
	entities[0].state.x = quantizePosition(5000.0f);
	interest.update(entities, oracle);
	EXPECT_FALSE(interest.isGhost(0, 2));
	EXPECT_EQ(interest.getView(0).find(2)->second.health, 1);
}

TEST(NetAuthorityInterest, EventsFollowTheirScope)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 9000.0f, 0.0f)));
	TestOracle oracle(&entities);

	GameEventInfo superweapon;
	superweapon.scope = EVENT_SCOPE_EVERYONE;
	EXPECT_TRUE(shouldReceiveEvent(0, superweapon, oracle));

	GameEventInfo upgrade;
	upgrade.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
	upgrade.owner = 1;
	EXPECT_FALSE(shouldReceiveEvent(0, upgrade, oracle));
	EXPECT_TRUE(shouldReceiveEvent(1, upgrade, oracle));

	GameEventInfo ownerOnly;
	ownerOnly.scope = EVENT_SCOPE_OWNER_ONLY;
	ownerOnly.owner = 0;
	EXPECT_TRUE(shouldReceiveEvent(0, ownerOnly, oracle));
	EXPECT_FALSE(shouldReceiveEvent(2, ownerOnly, oracle));

	GameEventInfo explosion;
	explosion.scope = EVENT_SCOPE_AT_LOCATION;
	explosion.owner = 1;
	explosion.x = quantizePosition(9000.0f);
	EXPECT_FALSE(shouldReceiveEvent(0, explosion, oracle));
	explosion.x = quantizePosition(20.0f);
	EXPECT_TRUE(shouldReceiveEvent(0, explosion, oracle));
}

// The server pipeline end to end: interest management feeds one snapshot stream per player.
TEST(NetAuthorityPipeline, PlayerNeverReceivesEntitiesInTheFog)
{
	std::vector<EntityInfo> entities;
	entities.push_back(makeEntity(1, makeTank(0, 0.0f, 0.0f)));
	entities.push_back(makeEntity(2, makeTank(1, 5000.0f, 0.0f)));
	TestOracle oracle(&entities);
	InterestManager interest(2);
	ViewSender sender;
	ViewReceiver receiver;

	std::set<EntityId> everReceived;
	for (uint32_t frame = 1; frame <= 60; ++frame)
	{
		// The enemy tank drives towards player 0 and turns back at frame 30.
		const float enemyX = frame <= 30 ? 5000.0f - frame * 170.0f : -100.0f + (frame - 30) * 170.0f;
		entities[1].state.x = quantizePosition(enemyX);
		interest.update(entities, oracle);

		const std::vector<uint8_t> packet = sender.buildSnapshot(frame, interest.getView(0));
		ASSERT_EQ(receiver.receive(packet.data(), packet.size()), ViewReceiver::RESULT_APPLIED);
		sender.acknowledge(receiver.getAcknowledgedSequence(), receiver.getReceivedBefore(), receiver.getPartial());
		EXPECT_TRUE(receiver.getView() == interest.getView(0));

		for (EntityMap::const_iterator it = receiver.getView().begin(); it != receiver.getView().end(); ++it)
		{
			everReceived.insert(it->first);
			if (it->first == 2)
				EXPECT_TRUE(oracle.canSeeEntity(0, entities[1]));
		}
	}
	EXPECT_EQ(everReceived.count(2), 1u);
	EXPECT_EQ(receiver.getView().count(2), 0u);
}
