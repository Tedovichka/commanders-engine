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

#include <string>

#include "PlaybackControl.h"

using NetAuthority::PlaybackControl;

TEST(NetAuthorityPlaybackControl, ReadsWhatTheLobbyWrites)
{
	PlaybackControl control;
	control.paused = true;
	control.speed = 4;
	control.seekFrame = 5400;
	control.seekCount = 3;
	PlaybackControl read;
	read.parse(control.toText());
	EXPECT_EQ(control, read);
	EXPECT_EQ("paused 1\nspeed 4\nseek 5400 3\n", control.toText());
}

TEST(NetAuthorityPlaybackControl, KeepsWhatALineDoesNotSay)
{
	PlaybackControl control;
	control.parse("speed 2\r\nseek 900 1\n");
	EXPECT_FALSE(control.paused);
	EXPECT_EQ(2u, control.speed);
	EXPECT_EQ(900u, control.seekFrame);
	EXPECT_EQ(1u, control.seekCount);
	// Lines it cannot read, of a later version, or without the count of a seek change nothing.
	control.parse("paused 2\nseek 100\nspeed\nloop 1\nseek x 4\npaused yes\n");
	EXPECT_FALSE(control.paused);
	EXPECT_EQ(2u, control.speed);
	EXPECT_EQ(900u, control.seekFrame);
	EXPECT_EQ(1u, control.seekCount);
	control.parse("paused 1");
	EXPECT_TRUE(control.paused);
}

TEST(NetAuthorityPlaybackControl, PlaysAtOneTwoFourOrEightTimesTheSpeed)
{
	EXPECT_EQ(1u, NetAuthority::playbackSpeedOf(0));
	EXPECT_EQ(1u, NetAuthority::playbackSpeedOf(1));
	EXPECT_EQ(2u, NetAuthority::playbackSpeedOf(3));
	EXPECT_EQ(4u, NetAuthority::playbackSpeedOf(7));
	EXPECT_EQ(8u, NetAuthority::playbackSpeedOf(1000));
	EXPECT_EQ(2u, NetAuthority::nextPlaybackSpeed(1));
	EXPECT_EQ(8u, NetAuthority::nextPlaybackSpeed(4));
	EXPECT_EQ(1u, NetAuthority::nextPlaybackSpeed(8));
	PlaybackControl control;
	control.parse("speed 99999999999\n");
	EXPECT_EQ(1u, control.speed);
	control.parse("speed 16\n");
	EXPECT_EQ(8u, control.speed);
}

TEST(NetAuthorityPlaybackControl, AsksTheNewestStateWithTheNewestSeekOfThoseThatWaited)
{
	NetAuthority::PlaybackOrders orders;
	EXPECT_FALSE(orders.isWaiting());
	EXPECT_EQ("", orders.take());
	orders.play(true, 1);
	EXPECT_TRUE(orders.isWaiting());
	EXPECT_EQ("paused=1&speed=1", orders.take());
	EXPECT_FALSE(orders.isWaiting());
	// While a request is under way: a seek, another one, then a faster speed. The next request has them all.
	orders.seek(900, true, 1);
	orders.seek(1800, true, 1);
	orders.play(false, 4);
	EXPECT_EQ("paused=0&speed=4&seek=1800", orders.take());
	EXPECT_EQ("", orders.take());
	orders.play(false, 3);
	EXPECT_EQ("paused=0&speed=2", orders.take());
}

TEST(NetAuthorityPlaybackControl, AsksBesideTheBroadcast)
{
	EXPECT_EQ("/relay/0a1b/control/77ff?paused=0&speed=1", NetAuthority::playbackControlPath("/relay/0a1b/watch/77ff", "paused=0&speed=1"));
	EXPECT_EQ("https://site.example/relay/m/control/u?seek=3",
		NetAuthority::playbackControlPath("https://site.example/relay/m/watch/u", "seek=3"));
	EXPECT_EQ("", NetAuthority::playbackControlPath("/somewhere/else", "seek=3"));
}
