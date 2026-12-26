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

// A unit that joined or left a formation of its player (ENGINE_EVENT_FORMATION of GameNetwork/NetAuthorityEngine.h), for
// the letter beside it: the event comes back as it went, and a broken one is refused and changes nothing.

#include <gtest/gtest.h>

#include "GameNetwork/NetAuthorityEngine.h"

TEST(FormationEvent, ComesBackWithItsUnitAndWhetherItIsInAFormation)
{
	for (const Bool formed : { TRUE, FALSE })
	{
		std::vector<uint8_t> event;
		WriteFormationEvent(70949u, formed, event);
		EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_FORMATION);
		// A client that catches up still has to know it.
		EXPECT_TRUE(IsStateEvent(event));
		UnsignedInt objectID = 0;
		Bool read = !formed;
		EXPECT_TRUE(ReadFormationEvent(event, objectID, read));
		EXPECT_EQ(objectID, 70949u);
		EXPECT_EQ(read, formed);
	}
}

TEST(FormationEvent, ABrokenEventIsRefusedAndChangesNothing)
{
	std::vector<uint8_t> event;
	WriteFormationEvent(949u, TRUE, event);

	UnsignedInt objectID = 7;
	Bool formed = FALSE;
	std::vector<uint8_t> cut(event.begin(), event.end() - 1);
	EXPECT_FALSE(ReadFormationEvent(cut, objectID, formed));
	std::vector<uint8_t> longer(event);
	longer.push_back(0);
	EXPECT_FALSE(ReadFormationEvent(longer, objectID, formed));
	std::vector<uint8_t> otherState(event);
	otherState.back() = 2;
	EXPECT_FALSE(ReadFormationEvent(otherState, objectID, formed));
	std::vector<uint8_t> otherKind(event);
	otherKind[0] = ENGINE_EVENT_SELECTION;
	EXPECT_FALSE(ReadFormationEvent(otherKind, objectID, formed));
	EXPECT_EQ(objectID, 7u);
	EXPECT_FALSE(formed);
}
