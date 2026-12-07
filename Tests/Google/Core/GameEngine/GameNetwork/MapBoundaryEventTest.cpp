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

// The border of the map that the scripts of the server switched to (ENGINE_EVENT_MAP_BOUNDARY of
// GameNetwork/NetAuthorityEngine.h): it comes back as it went, and a broken event, or a border no map has, is refused.

#include <gtest/gtest.h>

#include "GameNetwork/NetAuthorityEngine.h"

namespace
{

Int roundTrip(Int boundary)
{
	std::vector<uint8_t> event;
	WriteMapBoundaryEvent(boundary, event);
	EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_MAP_BOUNDARY);
	Int read = -1;
	EXPECT_TRUE(ReadMapBoundaryEvent(event, read));
	return read;
}

} // namespace

TEST(MapBoundaryEvent, ComesBackWithItsBorder)
{
	// AOD - General & his army Final Remade by Twinsen starts with border 0 and its scripts switch to border 16.
	EXPECT_EQ(roundTrip(0), 0);
	EXPECT_EQ(roundTrip(16), 16);
	EXPECT_EQ(roundTrip(1000), 1000);
}

TEST(MapBoundaryEvent, ABrokenEventOrABorderOfNoMapIsRefused)
{
	std::vector<uint8_t> event;
	WriteMapBoundaryEvent(16, event);
	Int read = -1;

	std::vector<uint8_t> longer = event;
	longer.push_back(0);
	EXPECT_FALSE(ReadMapBoundaryEvent(longer, read));

	std::vector<uint8_t> shorter(event.begin(), event.end() - 1);
	EXPECT_FALSE(ReadMapBoundaryEvent(shorter, read));

	std::vector<uint8_t> other = event;
	other[0] = ENGINE_EVENT_SCRIPT_COMMANDS;
	EXPECT_FALSE(ReadMapBoundaryEvent(other, read));

	WriteMapBoundaryEvent(1001, event);
	EXPECT_FALSE(ReadMapBoundaryEvent(event, read));
	EXPECT_EQ(read, -1);
}
