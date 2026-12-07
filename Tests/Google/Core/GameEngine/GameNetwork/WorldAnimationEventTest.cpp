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

// The 2D animations that the logic of the server shows over a place, like the dollar that rises where a crate of money
// was picked up (ENGINE_EVENT_WORLD_ANIMATION of GameNetwork/NetAuthorityEngine.h): they come back as they went, and a
// broken event, or one with a time, a rise or options the animation cannot use, is refused whole.

#include <gtest/gtest.h>

#include <limits>

#include "GameNetwork/NetAuthorityEngine.h"

namespace
{

const UnsignedInt FADE_ON_EXPIRE = 0x1;         // WORLD_ANIM_FADE_ON_EXPIRE of GameClient/InGameUI.h
const UnsignedInt PLAY_ONCE_AND_DESTROY = 0x2;  // WORLD_ANIM_PLAY_ONCE_AND_DESTROY

/// The dollar that CrateCollide::onCollide shows where a SupplyDropZoneCrate of Crate.ini was picked up, by its
/// ExecuteAnimation: MoneyPickUp of Animation2D.ini for 4 seconds, rising 15 a second, fading as it ends.
ReplicatedWorldAnimation crateDollar()
{
	ReplicatedWorldAnimation animation;
	animation.animation = "MoneyPickUp";
	animation.position.x = 1234.5f;
	animation.position.y = 2345.25f;
	animation.position.z = 17.0f;
	animation.options = FADE_ON_EXPIRE;
	animation.durationInSeconds = 4.0f;
	animation.zRisePerSecond = 15.0f;
	return animation;
}

ReplicatedWorldAnimation roundTrip(const ReplicatedWorldAnimation& animation)
{
	std::vector<uint8_t> event;
	WriteWorldAnimationEvent(animation, event);
	EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_WORLD_ANIMATION);
	ReplicatedWorldAnimation read;
	EXPECT_TRUE(ReadWorldAnimationEvent(event, read));
	return read;
}

} // namespace

TEST(WorldAnimationEvent, ComesBackWithItsTemplatePlaceTimeAndRise)
{
	const ReplicatedWorldAnimation animation = crateDollar();
	const ReplicatedWorldAnimation read = roundTrip(animation);
	EXPECT_EQ(read.animation.compare(animation.animation), 0);
	EXPECT_NEAR(read.position.x, animation.position.x, 0.1f);
	EXPECT_NEAR(read.position.y, animation.position.y, 0.1f);
	EXPECT_NEAR(read.position.z, animation.position.z, 0.1f);
	EXPECT_EQ(read.options, FADE_ON_EXPIRE);
	EXPECT_EQ(read.durationInSeconds, animation.durationInSeconds);
	EXPECT_EQ(read.zRisePerSecond, animation.zRisePerSecond);
}

TEST(WorldAnimationEvent, EveryOptionAndASinkingAnimationComeBack)
{
	ReplicatedWorldAnimation animation = crateDollar();
	animation.options = FADE_ON_EXPIRE | PLAY_ONCE_AND_DESTROY;
	animation.zRisePerSecond = -2.0f;
	ReplicatedWorldAnimation read = roundTrip(animation);
	EXPECT_EQ(read.options, FADE_ON_EXPIRE | PLAY_ONCE_AND_DESTROY);
	EXPECT_EQ(read.zRisePerSecond, -2.0f);

	animation.options = 0;
	animation.zRisePerSecond = 0.0f;
	read = roundTrip(animation);
	EXPECT_EQ(read.options, 0u);
	EXPECT_EQ(read.zRisePerSecond, 0.0f);
}

TEST(WorldAnimationEvent, ABrokenEventIsRefusedAndLeavesTheAnimationAsItWas)
{
	std::vector<uint8_t> event;
	WriteWorldAnimationEvent(crateDollar(), event);

	ReplicatedWorldAnimation kept;
	kept.animation = "Kept";
	std::vector<uint8_t> cut(event.begin(), event.end() - 1);
	EXPECT_FALSE(ReadWorldAnimationEvent(cut, kept));
	std::vector<uint8_t> longer(event);
	longer.push_back(0);
	EXPECT_FALSE(ReadWorldAnimationEvent(longer, kept));
	std::vector<uint8_t> otherKind(event);
	otherKind[0] = ENGINE_EVENT_FLOATING_TEXT;
	EXPECT_FALSE(ReadWorldAnimationEvent(otherKind, kept));
	EXPECT_EQ(kept.animation.compare("Kept"), 0);
}

TEST(WorldAnimationEvent, ATimeARiseOrOptionsTheAnimationCannotUseAreRefused)
{
	ReplicatedWorldAnimation animation = crateDollar();
	ReplicatedWorldAnimation read;
	std::vector<uint8_t> event;

	animation.durationInSeconds = 0.0f;   // InGameUI::addWorldAnimation shows none
	WriteWorldAnimationEvent(animation, event);
	EXPECT_FALSE(ReadWorldAnimationEvent(event, read));

	animation = crateDollar();
	animation.durationInSeconds = std::numeric_limits<float>::quiet_NaN();
	WriteWorldAnimationEvent(animation, event);
	EXPECT_FALSE(ReadWorldAnimationEvent(event, read));

	animation = crateDollar();
	animation.durationInSeconds = std::numeric_limits<float>::infinity();   // its last frame would not fit
	WriteWorldAnimationEvent(animation, event);
	EXPECT_FALSE(ReadWorldAnimationEvent(event, read));

	animation = crateDollar();
	animation.zRisePerSecond = std::numeric_limits<float>::quiet_NaN();
	WriteWorldAnimationEvent(animation, event);
	EXPECT_FALSE(ReadWorldAnimationEvent(event, read));

	animation = crateDollar();
	animation.options = 0x4;              // no such option
	WriteWorldAnimationEvent(animation, event);
	EXPECT_FALSE(ReadWorldAnimationEvent(event, read));

	animation = crateDollar();
	animation.animation.clear();
	WriteWorldAnimationEvent(animation, event);
	EXPECT_FALSE(ReadWorldAnimationEvent(event, read));
}
