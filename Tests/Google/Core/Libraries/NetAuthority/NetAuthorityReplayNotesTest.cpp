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

#include "ReplayNotes.h"

using NetAuthority::ReplayNotes;

TEST(NetAuthorityReplayNotes, ReadsWhatTheLiveServerWrites)
{
	const std::string text = ReplayNotes::header("8ee1bdb41", "pathSearch=fast\ngroupSpots=square\ndeterministic=0\n")
		+ ReplayNotes::stopLine(1200, 0, 17) + ReplayNotes::stopLine(1200, 1, 3) + ReplayNotes::stopLine(4500, 0, 250);
	ReplayNotes notes;
	std::string error;
	ASSERT_TRUE(notes.parse(text, error)) << error;
	EXPECT_EQ("8ee1bdb41", notes.getBuild());
	EXPECT_EQ("pathSearch=fast\ngroupSpots=square\ndeterministic=0\n", notes.getSettings());
	EXPECT_EQ(3u, notes.getStopCount());
	EXPECT_EQ(17, notes.stopOf(1200, 0));
	EXPECT_EQ(3, notes.stopOf(1200, 1));
	EXPECT_EQ(250, notes.stopOf(4500, 0));
	EXPECT_EQ(-1, notes.stopOf(1200, 2));
	EXPECT_EQ(-1, notes.stopOf(1201, 0));
}

TEST(NetAuthorityReplayNotes, ALastLineWithoutItsEndDoesNotCount)
{
	const std::string text = ReplayNotes::header("abc", "") + ReplayNotes::stopLine(10, 0, 5) + "stop 11 0 4";
	ReplayNotes notes;
	std::string error;
	ASSERT_TRUE(notes.parse(text, error)) << error;
	EXPECT_EQ(5, notes.stopOf(10, 0));
	EXPECT_EQ(-1, notes.stopOf(11, 0));
	EXPECT_EQ("", notes.getSettings());
}

TEST(NetAuthorityReplayNotes, RefusesBrokenNotes)
{
	const char* broken[] = {
		"build abc\nstop 1 0\n",
		"build abc\nstop 1 0 x\n",
		"build abc\nstop 1 0 99999999999\n",
		"build abc\nstop 1 0 2\nstop 1 0 3\n",
		"build abc\nsetting =fast\n",
		"build abc\nsetting pathSearch\n",
		"build abc\nwhatever\n",
	};
	for (const char* text : broken)
	{
		ReplayNotes notes;
		std::string error;
		EXPECT_FALSE(notes.parse(text, error)) << text;
		EXPECT_FALSE(error.empty()) << text;
	}
}

TEST(NetAuthorityReplayNotes, SkipsCommentsAndTheEndsOfWindowsLines)
{
	ReplayNotes notes;
	std::string error;
	ASSERT_TRUE(notes.parse("# notes\r\nbuild abc\r\n\r\nsetting census=on\r\nstop 7 0 1\r\n", error)) << error;
	EXPECT_EQ("abc", notes.getBuild());
	EXPECT_EQ("census=on\n", notes.getSettings());
	EXPECT_EQ(1, notes.stopOf(7, 0));
}
