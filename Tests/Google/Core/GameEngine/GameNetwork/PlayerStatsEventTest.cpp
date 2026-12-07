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

// The numbers of every player that the server sends its spectators for their list (ENGINE_EVENT_PLAYER_STATS of
// GameNetwork/NetAuthorityEngine.h): they come back as they went, and a broken event is refused whole.

#include <gtest/gtest.h>

#include "GameNetwork/NetAuthorityEngine.h"

namespace
{

ReplicatedPlayerStats stats(Int index, Int seed)
{
	ReplicatedPlayerStats s;
	s.playerIndex = index;
	s.money = 12000u + static_cast<UnsignedInt>(seed);
	s.moneyPerMinute = 2100u + static_cast<UnsignedInt>(seed);
	s.rankLevel = 1 + seed % 5;
	s.unitsNow = 40 + seed;
	s.buildingsNow = 12 + seed;
	s.unitsBuilt = 90 + seed;
	s.unitsLost = 22 + seed;
	s.unitsDestroyed = 63 + seed;
	s.buildingsBuilt = 15 + seed;
	s.buildingsLost = 3 + seed;
	s.buildingsDestroyed = 4 + seed;
	s.moneyEarned = 85000 + seed;
	s.score = 14125 + seed;
	return s;
}

} // namespace

TEST(PlayerStatsEvent, EveryNumberOfEveryPlayerComesBackAsItWent)
{
	std::vector<ReplicatedPlayerStats> players;
	for (Int i = 0; i < 32; ++i)
		players.push_back(stats(i + 2, i * 7));
	players[5].money = 0xFFFFFFFFu;
	players[6].score = -250;   // the score of a player who lost more than he won
	std::vector<uint8_t> event;
	WritePlayerStatsEvent(players, event);
	ASSERT_FALSE(event.empty());
	EXPECT_EQ(GetEventKind(event), ENGINE_EVENT_PLAYER_STATS);

	std::vector<ReplicatedPlayerStats> read;
	ASSERT_TRUE(ReadPlayerStatsEvent(event, read));
	ASSERT_EQ(read.size(), players.size());
	for (size_t i = 0; i < players.size(); ++i)
		EXPECT_TRUE(read[i] == players[i]) << "player " << i;
}

TEST(PlayerStatsEvent, NoPlayersIsAnEmptyList)
{
	std::vector<uint8_t> event;
	WritePlayerStatsEvent(std::vector<ReplicatedPlayerStats>(), event);
	std::vector<ReplicatedPlayerStats> read(3);
	ASSERT_TRUE(ReadPlayerStatsEvent(event, read));
	EXPECT_TRUE(read.empty());
}

TEST(PlayerStatsEvent, ABrokenEventIsRefusedAndLeavesTheListAsItWas)
{
	std::vector<ReplicatedPlayerStats> players(1, stats(3, 1));
	std::vector<uint8_t> event;
	WritePlayerStatsEvent(players, event);

	std::vector<ReplicatedPlayerStats> kept(2, stats(9, 9));
	std::vector<uint8_t> cut(event.begin(), event.end() - 1);
	EXPECT_FALSE(ReadPlayerStatsEvent(cut, kept));
	std::vector<uint8_t> longer(event);
	longer.push_back(0);
	EXPECT_FALSE(ReadPlayerStatsEvent(longer, kept));
	std::vector<uint8_t> otherKind(event);
	otherKind[0] = ENGINE_EVENT_PLAYER_PROGRESS;
	EXPECT_FALSE(ReadPlayerStatsEvent(otherKind, kept));
	EXPECT_EQ(kept.size(), 2u);
	EXPECT_EQ(kept[0].playerIndex, 9);
}
