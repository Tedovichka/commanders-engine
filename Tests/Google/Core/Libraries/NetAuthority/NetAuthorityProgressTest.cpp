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

#include <cmath>
#include <cstdint>

#include "EntityState.h"
#include "ProgressSmoother.h"

using namespace NetAuthority;

namespace
{

/// The server's production of a unit of 300 frames (10 s): 1/3 percent a frame, sent every 7 frames, as the private
/// state of the owner (PROGRESS_INTERVAL of AuthoritativeServer.cpp).
const float RATE = 100.0f / 300.0f;
const uint32_t INTERVAL = 7;

float production(uint32_t frame) { return std::fmin(100.0f, RATE * static_cast<float>(frame)); }

} // namespace

TEST(NetAuthorityProgress, FirstValueShowsAsItIs)
{
	ProgressSmoother smoother;
	smoother.set(0.0f, 10);
	EXPECT_FLOAT_EQ(smoother.shown(10), 0.0f);
	EXPECT_FLOAT_EQ(smoother.shown(30), 0.0f);
}

// The clock moves every frame, not every 7, and stays within one step of the server's value.
TEST(NetAuthorityProgress, ProductionMovesEveryFrame)
{
	ProgressSmoother smoother;
	uint32_t changes = 0;
	float last = -1.0f;
	for (uint32_t frame = 0; frame <= 280; ++frame)
	{
		if (frame % INTERVAL == 0)
			smoother.set(production(frame), frame);
		const float shown = smoother.shown(frame);
		if (shown != last)
			++changes;
		last = shown;
		const float server = production(frame - frame % INTERVAL);
		EXPECT_GE(shown, server) << "frame " << frame;
		EXPECT_LE(shown, server + RATE * INTERVAL + 1e-3f) << "frame " << frame;
		if (frame >= INTERVAL)
			EXPECT_NEAR(shown, production(frame), 1e-3f) << "frame " << frame;
	}
	// The first interval waits for a rate; from then on, a new value every frame.
	EXPECT_GE(changes, 280u - INTERVAL);
}

// A construction comes in whole percent, when it crosses one: 3 frames a percent for a structure of 300 frames.
TEST(NetAuthorityProgress, ConstructionRisesBetweenWholePercents)
{
	ProgressSmoother smoother;
	uint32_t changes = 0;
	float last = -1.0f;
	for (uint32_t frame = 0; frame <= 290; ++frame)
	{
		const float exact = RATE * static_cast<float>(frame);
		smoother.set(static_cast<float>(quantizeConstruction(exact)), frame);
		const float shown = smoother.shown(frame);
		if (shown != last)
			++changes;
		last = shown;
		EXPECT_GE(shown, std::floor(exact)) << "frame " << frame;
		EXPECT_LE(shown, std::floor(exact) + 1.0f) << "frame " << frame;
	}
	EXPECT_GE(changes, 280u);
}

// A production that waits, as for power or money: the server sends nothing new. The clock stops one step ahead at
// worst, and goes on once the server passed that.
TEST(NetAuthorityProgress, WaitingStopsWithinOneStep)
{
	ProgressSmoother smoother;
	smoother.set(10.0f, 0);
	smoother.set(12.0f, 7);
	EXPECT_FLOAT_EQ(smoother.shown(14), 14.0f);
	EXPECT_FLOAT_EQ(smoother.shown(100), 14.0f);
	smoother.set(12.5f, 100);
	EXPECT_FLOAT_EQ(smoother.shown(100), 14.0f);
	// The new rate: half a percent in 93 frames.
	EXPECT_FLOAT_EQ(smoother.shown(193), 14.0f);
	smoother.set(14.5f, 200);
	EXPECT_FLOAT_EQ(smoother.shown(200), 14.5f);
}

// Values that come late and early by a frame or two, as the network brings them: the clock never goes back.
TEST(NetAuthorityProgress, NeverGoesBackWithUnevenValues)
{
	ProgressSmoother smoother;
	const uint32_t late[] = { 0, 2, 0, 3, 1, 0, 2, 1 };
	float last = 0.0f;
	uint32_t next = 0;
	for (uint32_t frame = 0; frame <= 290; ++frame)
	{
		if (frame == next * INTERVAL + late[next % 8])
		{
			smoother.set(production(next * INTERVAL), frame);
			++next;
		}
		for (const double phase : { 0.0, 0.5 })
		{
			const float shown = smoother.shown(frame + phase);
			EXPECT_GE(shown, last) << "frame " << frame;
			EXPECT_LE(shown, production(frame) + 2.0f * RATE * INTERVAL) << "frame " << frame;
			last = shown;
		}
	}
	EXPECT_GE(last, 90.0f);
}

// The same value again, as with every snapshot of a construction between two whole percents, keeps the rate.
TEST(NetAuthorityProgress, SameValueKeepsTheRate)
{
	ProgressSmoother smoother;
	smoother.set(40.0f, 0);
	smoother.set(41.0f, 4);
	smoother.set(41.0f, 5);
	smoother.set(41.0f, 6);
	EXPECT_FLOAT_EQ(smoother.shown(6), 41.5f);
	EXPECT_FLOAT_EQ(smoother.shown(8), 42.0f);
	EXPECT_FLOAT_EQ(smoother.shown(9), 42.0f);
}

TEST(NetAuthorityProgress, StopsAtHundred)
{
	ProgressSmoother smoother;
	smoother.set(90.0f, 0);
	smoother.set(98.0f, 7);
	EXPECT_FLOAT_EQ(smoother.shown(9), 100.0f);
	EXPECT_FLOAT_EQ(smoother.shown(14), 100.0f);
	smoother.set(100.0f, 9);
	EXPECT_FLOAT_EQ(smoother.shown(20), 100.0f);
}

// A lower value starts over: the next production of the queue, or one that was cancelled and ordered again.
TEST(NetAuthorityProgress, LowerValueStartsOver)
{
	ProgressSmoother smoother;
	smoother.set(50.0f, 0);
	smoother.set(60.0f, 7);
	smoother.set(0.0f, 10);
	EXPECT_FLOAT_EQ(smoother.shown(10), 0.0f);
	EXPECT_FLOAT_EQ(smoother.shown(20), 0.0f);
	smoother.set(2.0f, 17);
	EXPECT_NEAR(smoother.shown(20), 2.0f + 3.0f * 2.0f / 7.0f, 1e-4f);
}

// Two values on the same frame: the later one counts, the rate stays.
TEST(NetAuthorityProgress, TwoValuesOnOneFrame)
{
	ProgressSmoother smoother;
	smoother.set(10.0f, 0);
	smoother.set(17.0f, 7);
	smoother.set(18.0f, 7);
	EXPECT_FLOAT_EQ(smoother.shown(7), 18.0f);
	EXPECT_FLOAT_EQ(smoother.shown(8), 19.0f);
}

// A drawing between two frames shows the value between them.
TEST(NetAuthorityProgress, ShowsBetweenFrames)
{
	ProgressSmoother smoother;
	smoother.set(10.0f, 0);
	smoother.set(17.0f, 7);
	EXPECT_FLOAT_EQ(smoother.shown(6.5), 17.0f);
	EXPECT_FLOAT_EQ(smoother.shown(7.5), 17.5f);
	EXPECT_FLOAT_EQ(smoother.shown(13.25), 23.25f);
	EXPECT_FLOAT_EQ(smoother.shown(14.5), 24.0f);
}
