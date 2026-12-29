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

// What a player who joins again gets back (GameNetwork/NetAuthorityEngine.h): the map he explored (ENGINE_EVENT_EXPLORED)
// and his groups of Ctrl and a number (ENGINE_EVENT_GROUP). The events come back as they went, fit into the largest event,
// and a broken one is refused and changes nothing. The rows themselves: NetAuthorityExploredTest.cpp.

#include <gtest/gtest.h>

#include "GameNetwork/NetAuthorityEngine.h"

TEST(ExploredEvent, ComesBackWithItsRows)
{
	NetAuthority::ExploredRows rows;
	rows.boundary = 16;
	rows.width = 3;
	rows.firstRow = 2;
	rows.cells = { 0, 1, 1, 2, 2, 0 };
	std::vector<uint8_t> event;
	WriteExploredEvent(rows, event);
	EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_EXPLORED);
	EXPECT_TRUE(IsStateEvent(event));
	NetAuthority::ExploredRows read;
	ASSERT_TRUE(ReadExploredEvent(event, read));
	EXPECT_EQ(read.boundary, 16u);
	EXPECT_EQ(read.width, 3u);
	EXPECT_EQ(read.firstRow, 2u);
	EXPECT_EQ(read.cells, rows.cells);

	event.push_back(0);
	EXPECT_FALSE(ReadExploredEvent(event, read));
	event.pop_back();
	event[0] = ENGINE_EVENT_GROUP;
	EXPECT_FALSE(ReadExploredEvent(event, read));
}

TEST(GroupEvent, ComesBackWithItsUnits)
{
	ReplicatedGroup group;
	group.group = 9;
	group.first = FALSE;
	for (size_t i = 0; i < MAX_GROUP_EVENT_UNITS; ++i)
		group.objects.push_back(0xfffff000u + static_cast<UnsignedInt>(i));
	std::vector<uint8_t> event;
	WriteGroupEvent(group, event);
	EXPECT_LE(event.size(), NetAuthority::MAX_EVENT_SIZE);
	EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_GROUP);
	EXPECT_TRUE(IsStateEvent(event));
	ReplicatedGroup read;
	ASSERT_TRUE(ReadGroupEvent(event, read));
	EXPECT_EQ(read.group, 9);
	EXPECT_FALSE(read.first);
	EXPECT_EQ(read.objects, group.objects);

	WriteGroupEvent(ReplicatedGroup(), event);
	ASSERT_TRUE(ReadGroupEvent(event, read));
	EXPECT_EQ(read.group, 0);
	EXPECT_TRUE(read.first);
	EXPECT_TRUE(read.objects.empty());
}

TEST(GroupEvent, ABrokenEventIsRefusedAndChangesNothing)
{
	ReplicatedGroup group;
	group.group = 1;
	group.objects = { 300u, 70949u };
	std::vector<uint8_t> event;
	WriteGroupEvent(group, event);
	ReplicatedGroup read;
	read.group = 7;
	for (size_t size = 0; size < event.size(); ++size)
		EXPECT_FALSE(ReadGroupEvent(std::vector<uint8_t>(event.begin(), event.begin() + static_cast<std::ptrdiff_t>(size)), read)) << size;
	std::vector<uint8_t> longer(event);
	longer.push_back(0);
	EXPECT_FALSE(ReadGroupEvent(longer, read));
	std::vector<uint8_t> noSuchGroup(event);
	noSuchGroup[1] = 10;
	EXPECT_FALSE(ReadGroupEvent(noSuchGroup, read));
	EXPECT_EQ(read.group, 7);
	EXPECT_TRUE(read.objects.empty());
}
