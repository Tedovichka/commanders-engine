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

#include <cstdint>
#include <vector>

#include "EntityState.h"
#include "FrameClock.h"
#include "SnapshotPlayout.h"

using namespace NetAuthority;

namespace
{

/// The rate of the server of the tests: a playout that knows no other has it.
const uint32_t RATE = DEFAULT_GAME_FRAMES_PER_SECOND;

/// A view that tells which frame it is from: its one unit moves a step a frame and stands at x = frame.
EntityMap viewOfFrame(uint32_t frame)
{
	EntityMap view;
	EntityState state;
	state.x = static_cast<int32_t>(frame);
	state.velocityX = MOTION_RATE_STEPS;
	state.motionFrame = frame;
	view.pushBack(1, state);
	return view;
}

void arrive(SnapshotPlayout& playout, uint32_t frame)
{
	playout.pushSnapshot(frame, frame, true, viewOfFrame(frame));
}

uint32_t shownFrame(const SnapshotPlayout& playout)
{
	return static_cast<uint32_t>(playout.getView().begin()->second.x);
}

void arriveEvent(SnapshotPlayout& playout, uint8_t tag)
{
	std::vector<std::vector<uint8_t> > events(1, std::vector<uint8_t>(1, tag));
	playout.pushEvents(events);
}

/// Starts a playout with the first frame and one frame to spare behind it, as after a late snapshot.
void startWithSpareFrame(SnapshotPlayout& playout, uint32_t& next)
{
	arrive(playout, 1);
	playout.play();
	playout.play(); // frame 2 is late
	arrive(playout, 2);
	arrive(playout, 3);
	playout.play();
	next = 4;
}

} // namespace

TEST(NetAuthorityPlayout, FirstSnapshotPlaysAtOnce)
{
	SnapshotPlayout playout;
	EXPECT_FALSE(playout.hasView());
	playout.play();
	EXPECT_FALSE(playout.hasView());

	arrive(playout, 10);
	playout.play();
	ASSERT_TRUE(playout.hasView());
	EXPECT_EQ(shownFrame(playout), 10u);
	EXPECT_EQ(playout.getSequence(), 10u);
	EXPECT_TRUE(playout.isComplete());
	EXPECT_TRUE(playout.takeViewChanged());
	EXPECT_FALSE(playout.takeViewChanged());
}

TEST(NetAuthorityPlayout, EvenSnapshotsPlayWithoutDelay)
{
	SnapshotPlayout playout;
	for (uint32_t frame = 1; frame <= 200; ++frame)
	{
		arrive(playout, frame);
		playout.play();
		ASSERT_EQ(shownFrame(playout), frame);
		EXPECT_EQ(playout.getWaitingFrames(), 0u);
	}
	EXPECT_EQ(playout.getStalls(), 0u);
	EXPECT_EQ(playout.getFramesGivenBack(), 0u);
}

TEST(NetAuthorityPlayout, OneLateSnapshotLeavesASpareFrameThatAbsorbsTheJitter)
{
	// The snapshots come in pairs every other frame, as when the tick of the client falls just
	// between their arrivals: without the playout the units would stop and jump every frame.
	SnapshotPlayout playout;
	arrive(playout, 1);
	playout.play();
	uint32_t next = 2;
	uint32_t shown = 1;
	for (int call = 0; call < 400; ++call)
	{
		if (call % 2 == 1)
		{
			arrive(playout, next++);
			arrive(playout, next++);
		}
		playout.play();
		const uint32_t now = shownFrame(playout);
		if (call > 0)
			ASSERT_EQ(now, shown + 1) << "call " << call;
		shown = now;
	}
	EXPECT_EQ(playout.getStalls(), 1u);
	EXPECT_EQ(playout.getFramesGivenBack(), 0u);
}

TEST(NetAuthorityPlayout, ASpareFrameGoesBackAfterAWhile)
{
	SnapshotPlayout playout;
	uint32_t next;
	startWithSpareFrame(playout, next);
	ASSERT_EQ(shownFrame(playout), 2u);
	ASSERT_EQ(playout.getWaitingFrames(), 1u);

	uint32_t shown = 2;
	uint32_t doubleSteps = 0;
	for (uint32_t call = 0; call < SnapshotPlayout::spareCalls(RATE) + 50; ++call)
	{
		arrive(playout, next++);
		playout.play();
		const uint32_t now = shownFrame(playout);
		ASSERT_TRUE(now == shown + 1 || now == shown + 2) << "call " << call;
		if (now == shown + 2)
			++doubleSteps;
		shown = now;
	}
	EXPECT_EQ(doubleSteps, 1u);
	EXPECT_EQ(playout.getFramesGivenBack(), 1u);
	EXPECT_EQ(playout.getWaitingFrames(), 0u);
	EXPECT_EQ(playout.getStalls(), 1u);
}

TEST(NetAuthorityPlayout, ABunchOfLateSnapshotsGoesBackFast)
{
	SnapshotPlayout playout;
	arrive(playout, 1);
	playout.play();
	// A hiccup of the network: nothing for a quarter second, then all of it at once.
	for (int call = 0; call < 8; ++call)
		playout.play();
	uint32_t next = 2;
	for (int i = 0; i < 9; ++i)
		arrive(playout, next++);

	// Until one frame is to spare after each play, which goes back slowly, as the last spare frame.
	uint32_t calls = 0;
	while (playout.getWaitingFrames() > 2 && calls < 1000)
	{
		playout.play();
		arrive(playout, next++);
		++calls;
	}
	// Seven frames back, half a second apart, much faster than the four seconds of a single spare frame.
	EXPECT_LT(calls, 7 * (SnapshotPlayout::surplusCalls(RATE) + 2));
	EXPECT_EQ(playout.getStalls(), 1u);
	EXPECT_EQ(shownFrame(playout) + playout.getWaitingFrames() + 1, next);
}

TEST(NetAuthorityPlayout, FarBehindPlaysAllButOneAtOnce)
{
	SnapshotPlayout playout;
	arrive(playout, 1);
	playout.play();
	const uint32_t last = SnapshotPlayout::skipAbove(RATE) + 20;
	for (uint32_t frame = 2; frame <= last; ++frame)
		arrive(playout, frame);
	playout.play();
	EXPECT_EQ(shownFrame(playout), last - 1);
	EXPECT_EQ(playout.getWaitingFrames(), 1u);
	EXPECT_EQ(playout.getFramesSkipped(), last - 3);
}

TEST(NetAuthorityPlayout, ALostSnapshotIsDrawnBetweenTheFramesAroundIt)
{
	SnapshotPlayout playout;
	arrive(playout, 1);
	playout.play();
	arrive(playout, 2);
	playout.play();
	arrive(playout, 4); // 3 was lost, the next has every difference since 2
	playout.play();
	EXPECT_EQ(shownFrame(playout), 3u);
	EXPECT_EQ(playout.getFrame(), 3u);
	EXPECT_TRUE(playout.isBetweenSnapshots());
	EXPECT_EQ(playout.getSequence(), 2u);
	EXPECT_EQ(playout.getSnapshotView().begin()->second.x, 2);
	EXPECT_EQ(playout.getSnapshotView().begin()->second.motionFrame, 2u);
	EXPECT_TRUE(playout.takeViewChanged());
	EXPECT_FALSE(playout.takeViewChanged());
	arrive(playout, 5);
	playout.play();
	EXPECT_EQ(shownFrame(playout), 4u);
	EXPECT_FALSE(playout.isBetweenSnapshots());
	EXPECT_TRUE(playout.takeViewChanged());
}

TEST(NetAuthorityPlayout, SnapshotsOfEveryOtherFramePlayEveryFrameAfterOneStall)
{
	SnapshotPlayout playout;
	arrive(playout, 2);
	playout.play();
	EXPECT_EQ(shownFrame(playout), 2u);
	playout.play(); // 4 is not there yet
	for (uint32_t frame = 4; frame <= 400; frame += 2)
	{
		arrive(playout, frame);
		playout.play();
		EXPECT_EQ(shownFrame(playout), frame - 1);
		EXPECT_TRUE(playout.isBetweenSnapshots());
		playout.play();
		EXPECT_EQ(shownFrame(playout), frame);
		EXPECT_FALSE(playout.isBetweenSnapshots());
	}
	EXPECT_EQ(playout.getStalls(), 1u);
	EXPECT_EQ(playout.getFramesGivenBack(), 0u);
}

TEST(NetAuthorityPlayout, BetweenSnapshotsEachObjectFollowsItsTrack)
{
	EntityMap first;
	EntityMap second;
	EntityState walker;
	walker.x = 100;
	walker.velocityX = 10 * MOTION_RATE_STEPS;
	walker.motionFrame = 10;
	walker.health = 200;
	first.pushBack(1, walker);
	walker.x = 120;                         // turned at frame 12, where the old track had it
	walker.velocityX = 0;
	walker.velocityY = 5 * MOTION_RATE_STEPS;
	walker.motionFrame = 12;
	walker.health = 100;                    // damage shows with its snapshot
	second.pushBack(1, walker);
	EntityState jumper;
	jumper.motionFrame = 10;
	first.pushBack(2, jumper);
	jumper.x = 40000;                       // out of a tunnel at the other end of the map, at frame 13
	jumper.motionFrame = 13;
	second.pushBack(2, jumper);
	EntityState rider;
	rider.velocityX = MOTION_RATE_STEPS;
	rider.motionFrame = 10;
	first.pushBack(3, rider);
	rider.x = 80;
	rider.velocityX = 0;
	rider.container = 2;                    // got into a transport at frame 12
	rider.motionFrame = 12;
	second.pushBack(3, rider);
	EntityState gone;
	first.pushBack(4, gone);
	EntityState newcomer;
	second.pushBack(5, newcomer);

	SnapshotPlayout playout;
	playout.pushSnapshot(1, 10, true, first);
	playout.play();
	EXPECT_EQ(playout.getView().find(1)->second.x, 100);
	playout.pushSnapshot(2, 14, true, second);
	playout.play(); // frame 11: every new track starts later
	ASSERT_TRUE(playout.isBetweenSnapshots());
	{
		const EntityMap& view = playout.getView();
		ASSERT_EQ(view.size(), 4u);
		EXPECT_EQ(view.find(1)->second.x, 110);
		EXPECT_EQ(view.find(1)->second.y, 0);
		EXPECT_EQ(view.find(1)->second.health, 200);
		EXPECT_EQ(view.find(2)->second.x, 0);
		EXPECT_EQ(view.find(3)->second.x, 1);
		EXPECT_TRUE(view.count(5) == 0);
	}
	playout.play(); // frame 12
	playout.play(); // frame 13: the walker turned, the jumper jumped, the rider still waits for its snapshot
	{
		const EntityMap& view = playout.getView();
		EXPECT_EQ(view.find(1)->second.x, 120);
		EXPECT_EQ(view.find(1)->second.y, 5);
		EXPECT_EQ(view.find(1)->second.health, 200);
		EXPECT_EQ(view.find(2)->second.x, 40000);
		EXPECT_EQ(view.find(3)->second.x, 3);
		EXPECT_EQ(view.find(3)->second.container, 0u);
		EXPECT_TRUE(view.count(4) == 1);
	}
	playout.play(); // frame 14, the snapshot itself
	EXPECT_FALSE(playout.isBetweenSnapshots());
	EXPECT_EQ(playout.getView().find(1)->second.y, 10);
	EXPECT_EQ(playout.getView().find(1)->second.health, 100);
	EXPECT_EQ(playout.getView().find(3)->second.x, 80);
	EXPECT_TRUE(playout.getView().count(4) == 0);
	EXPECT_TRUE(playout.getSnapshotView() == second);
}
TEST(NetAuthorityPlayout, EventsPlayWithTheSnapshotThatCameBeforeThem)
{
	SnapshotPlayout playout;
	arriveEvent(playout, 0); // like the player table, before any snapshot
	playout.play();
	EventList events = playout.takeEvents();
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events[0][0], 0);

	uint32_t next;
	startWithSpareFrame(playout, next);
	playout.takeEvents();
	arrive(playout, next);
	arriveEvent(playout, 4);
	playout.play(); // plays 3
	EXPECT_EQ(shownFrame(playout), 3u);
	EXPECT_TRUE(playout.takeEvents().empty());
	arrive(playout, next + 1);
	playout.play(); // plays 4
	EXPECT_EQ(shownFrame(playout), 4u);
	events = playout.takeEvents();
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events[0][0], 4);
}

TEST(NetAuthorityPlayout, OffPlaysTheNewestAtOnce)
{
	SnapshotPlayout playout;
	playout.setEnabled(false);
	arrive(playout, 1);
	arrive(playout, 2);
	arrive(playout, 3);
	arriveEvent(playout, 3);
	playout.play();
	EXPECT_EQ(shownFrame(playout), 3u);
	EXPECT_EQ(playout.getWaitingFrames(), 0u);
	EXPECT_EQ(playout.takeEvents().size(), 1u);
}

TEST(NetAuthorityPlayout, FlushPlaysEverythingThatCame)
{
	SnapshotPlayout playout;
	uint32_t next;
	startWithSpareFrame(playout, next);
	arrive(playout, next);
	arriveEvent(playout, 9);
	playout.flush();
	EXPECT_EQ(shownFrame(playout), next);
	EXPECT_EQ(playout.getWaitingFrames(), 0u);
	EventList events = playout.takeEvents();
	ASSERT_EQ(events.size(), 1u);
	EXPECT_EQ(events[0][0], 9);
}

TEST(NetAuthorityPlayout, ASpareFrameNeededAgainSoonStaysLongerNextTime)
{
	SnapshotPlayout playout;
	uint32_t next;
	startWithSpareFrame(playout, next);
	while (playout.getFramesGivenBack() == 0)
	{
		arrive(playout, next++);
		playout.play();
	}
	EXPECT_EQ(playout.getSpareCalls(), SnapshotPlayout::spareCalls(RATE));
	for (int call = 0; call < 10; ++call)
	{
		arrive(playout, next++);
		playout.play();
	}
	playout.play(); // late again
	EXPECT_EQ(playout.getStalls(), 2u);
	EXPECT_EQ(playout.getSpareCalls(), 2 * SnapshotPlayout::spareCalls(RATE));

	// A stall long after a spare frame went back changes nothing.
	SnapshotPlayout calm;
	startWithSpareFrame(calm, next = 0);
	next = 4;
	while (calm.getFramesGivenBack() == 0)
	{
		arrive(calm, next++);
		calm.play();
	}
	for (uint32_t call = 0; call < 2 * SnapshotPlayout::spareCalls(RATE) + 10; ++call)
	{
		arrive(calm, next++);
		calm.play();
	}
	calm.play();
	EXPECT_EQ(calm.getStalls(), 2u);
	EXPECT_EQ(calm.getSpareCalls(), SnapshotPlayout::spareCalls(RATE));
}

TEST(NetAuthorityPlayout, APauseOfTheGameCountsAsOneStall)
{
	SnapshotPlayout playout;
	arrive(playout, 1);
	playout.play();
	for (int call = 0; call < 100; ++call)
		playout.play();
	EXPECT_EQ(playout.getStalls(), 1u);
	arrive(playout, 2);
	playout.play();
	EXPECT_EQ(shownFrame(playout), 2u);
}

namespace
{

/// The time of a call of a client that makes `callsPerFrame` calls a frame of the server, in milliseconds:
/// the frames of the server do not last whole milliseconds, so the calls come a millisecond early or late.
uint64_t callTime(int call, double callsPerFrame)
{
	return 1000 + static_cast<uint64_t>((call + 1) * 1000.0 / (RATE * callsPerFrame));
}

} // namespace

TEST(NetAuthorityPlayout, TheClockGivesOneFrameACallAtThePaceOfTheServer)
{
	const uint32_t F = RATE;
	PlayClock even(F);
	even.take(1000);
	for (int call = 0; call < 10 * static_cast<int>(F); ++call)
		ASSERT_EQ(even.take(callTime(call, 1.0)), 1u) << "call " << call;
	// A client at half the pace takes two a call.
	PlayClock slow(F);
	slow.take(1000);
	uint32_t frames = 0;
	for (int call = 0; call < 5 * static_cast<int>(F); ++call)
	{
		const uint32_t taken = slow.take(callTime(call, 0.5));
		ASSERT_GE(taken, 1u);
		ASSERT_LE(taken, 3u);
		frames += taken;
	}
	EXPECT_NEAR(static_cast<double>(frames), 10.0 * F, 2.0);
	// A client at twice the pace takes a frame every other call.
	PlayClock fast(F);
	fast.take(1000);
	frames = 0;
	for (int call = 0; call < 20 * static_cast<int>(F); ++call)
		frames += fast.take(callTime(call, 2.0));
	EXPECT_NEAR(static_cast<double>(frames), 10.0 * F, 3.0);
}

TEST(NetAuthorityPlayout, AClientAtHalfThePaceKeepsUpByTheClock)
{
	// The client makes a call every two frames of the server: by the clock it plays two a call, and the
	// frames that wait do not grow.
	SnapshotPlayout playout;
	uint32_t next = 1;
	arrive(playout, next++);
	playout.play(1000);
	uint32_t shown = shownFrame(playout);
	for (int call = 0; call < 600; ++call)
	{
		arrive(playout, next++);
		arrive(playout, next++);
		playout.play(callTime(call, 0.5));
		const uint32_t frame = shownFrame(playout);
		ASSERT_GE(frame, shown + 1) << "call " << call;
		ASSERT_LE(frame, shown + 3) << "call " << call;
		shown = frame;
	}
	EXPECT_LE(playout.getWaitingFrames(), 3u);
	EXPECT_LE(playout.getStalls(), 2u);
	EXPECT_EQ(playout.getFramesSkipped(), 0u);
}

TEST(NetAuthorityPlayout, AClientAtThePaceOfTheServerPlaysOneFrameACallByTheClock)
{
	SnapshotPlayout playout;
	for (uint32_t frame = 1; frame <= 600; ++frame)
	{
		arrive(playout, frame);
		playout.play(callTime(static_cast<int>(frame), 1.0));
		ASSERT_EQ(shownFrame(playout), frame);
	}
	EXPECT_EQ(playout.getStalls(), 0u);
}

TEST(NetAuthorityPlayout, AFasterClientPlaysNoFasterThanTheServer)
{
	// Two calls a frame of the server, a snapshot every other call: the playout keeps the pace of the server.
	SnapshotPlayout playout;
	uint32_t next = 1;
	for (int call = 0; call < 1200; ++call)
	{
		if (call % 2 == 0)
			arrive(playout, next++);
		playout.play(callTime(call, 2.0));
	}
	EXPECT_LE(playout.getWaitingFrames(), 2u);
	EXPECT_LE(playout.getStalls(), 2u);
	EXPECT_GE(shownFrame(playout) + 3, next - 1);
}

TEST(NetAuthorityPlayout, AServerOfAnotherRatePlaysByItsOwnClock)
{
	// The welcome of a server of 60 frames a second sets the playout to it: a client that draws 60 a second
	// plays one frame a call, one that draws 30 two.
	SnapshotPlayout playout;
	playout.setFramesPerSecond(60);
	EXPECT_EQ(playout.getFramesPerSecond(), 60u);
	EXPECT_EQ(playout.getSpareCalls(), SnapshotPlayout::spareCalls(60));
	uint64_t now = 1000;
	uint32_t next = 1;
	arrive(playout, next++);
	playout.play(now);
	for (int call = 0; call < 300; ++call)
	{
		now += call % 3 == 0 ? 34 : 33;
		arrive(playout, next++);
		arrive(playout, next++);
		playout.play(now);
	}
	EXPECT_LE(playout.getWaitingFrames(), 3u);
	EXPECT_EQ(playout.getFramesSkipped(), 0u);
}

TEST(NetAuthorityPlayout, TheShownChangesNameWhatChangedCameAndWent)
{
	SnapshotPlayout playout;
	EntityMap first;
	EntityState standing;
	standing.templateId = 3;
	first.pushBack(1, standing);
	first.pushBack(2, standing);
	EntityState moving = standing;
	moving.velocityX = MOTION_RATE_STEPS;
	moving.motionFrame = 1;
	first.pushBack(3, moving);
	playout.pushSnapshot(1, 1, true, first);
	playout.play();
	std::vector<EntityId> changed;
	std::vector<EntityId> removed;
	ASSERT_TRUE(playout.takeShownChanges(changed, removed));
	EXPECT_EQ(changed, std::vector<EntityId>({ 1, 2, 3 }));
	EXPECT_TRUE(removed.empty());

	// The next snapshot: 2 went, 4 came, 3 moved on its track, 1 stands.
	EntityMap second;
	second.pushBack(1, standing);
	second.pushBack(3, moving);
	second.pushBack(4, standing);
	playout.pushSnapshot(2, 2, true, second);
	playout.play();
	ASSERT_TRUE(playout.takeShownChanges(changed, removed));
	EXPECT_EQ(changed, std::vector<EntityId>({ 3, 4 }));
	EXPECT_EQ(removed, std::vector<EntityId>({ 2 }));

	// Nothing new: nothing changed.
	playout.play();
	ASSERT_TRUE(playout.takeShownChanges(changed, removed));
	EXPECT_TRUE(changed.empty());
	EXPECT_TRUE(removed.empty());
}
