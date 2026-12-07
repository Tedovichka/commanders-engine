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

// The order of the HUD of a match (GameClient/SpectatorHud.h): the list of the players of a spectator in groups by team,
// sorted by a column with their totals, Tab through it, and the timers of the superweapons, the ready and nearest first.

#include <gtest/gtest.h>

#include "GameClient/SpectatorHud.h"

namespace
{

SpectatorRow row(Int key, Int team, Int slot, Int score, Int money = 0)
{
	SpectatorRow r;
	r.key = key;
	r.team = team;
	r.slot = slot;
	r.nameOrder = key;
	r.values[SPECTATOR_COLUMN_SCORE] = score;
	r.values[SPECTATOR_COLUMN_MONEY] = money;
	r.values[SPECTATOR_COLUMN_RANK] = 1;
	return r;
}

std::vector<Int> keys(const std::vector<SpectatorRow>& rows)
{
	std::vector<Int> out;
	for (size_t i = 0; i < rows.size(); ++i)
		out.push_back(rows[i].key);
	return out;
}

SuperweaponTimerEntry timer(Int key, Int seconds, Bool ready, Int order)
{
	SuperweaponTimerEntry e;
	e.key = key;
	e.seconds = seconds;
	e.ready = ready;
	e.order = order;
	return e;
}

} // namespace

TEST(SpectatorHud, TeamsInTheirOrderThePlayersWithoutATeamLastEachByTheColumn)
{
	std::vector<SpectatorRow> rows;
	rows.push_back(row(0, -1, 0, 900));
	rows.push_back(row(1, 1, 1, 100));
	rows.push_back(row(2, 0, 2, 50));
	rows.push_back(row(3, 1, 3, 700));
	rows.push_back(row(4, 0, 4, 400));
	std::vector<SpectatorGroup> groups;
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_SCORE, FALSE, groups);
	EXPECT_EQ(keys(rows), (std::vector<Int>{ 4, 2, 3, 1, 0 }));
	ASSERT_EQ(groups.size(), 3u);
	EXPECT_EQ(groups[0].team, 0);
	EXPECT_EQ(groups[0].first, 0u);
	EXPECT_EQ(groups[0].count, 2u);
	EXPECT_EQ(groups[1].team, 1);
	EXPECT_EQ(groups[2].team, -1);
	EXPECT_EQ(groups[2].count, 1u);
}

TEST(SpectatorHud, ReversedTheSmallestFirstAndTheNamesFromZToA)
{
	std::vector<SpectatorRow> rows;
	rows.push_back(row(0, 0, 0, 300));
	rows.push_back(row(1, 0, 1, 100));
	rows.push_back(row(2, 0, 2, 200));
	std::vector<SpectatorGroup> groups;
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_SCORE, TRUE, groups);
	EXPECT_EQ(keys(rows), (std::vector<Int>{ 1, 2, 0 }));
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_NAME, FALSE, groups);
	EXPECT_EQ(keys(rows), (std::vector<Int>{ 0, 1, 2 }));
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_NAME, TRUE, groups);
	EXPECT_EQ(keys(rows), (std::vector<Int>{ 2, 1, 0 }));
}

TEST(SpectatorHud, UnknownValuesGoLastAndEqualOnesKeepTheOrderOfTheSlots)
{
	std::vector<SpectatorRow> rows;
	rows.push_back(row(0, 0, 3, -1));
	rows.push_back(row(1, 0, 2, 50));
	rows.push_back(row(2, 0, 1, 50));
	rows.push_back(row(3, 0, 0, 10));
	std::vector<SpectatorGroup> groups;
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_SCORE, FALSE, groups);
	EXPECT_EQ(keys(rows), (std::vector<Int>{ 2, 1, 3, 0 }));
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_SCORE, TRUE, groups);
	EXPECT_EQ(keys(rows), (std::vector<Int>{ 3, 2, 1, 0 }));
}

TEST(SpectatorHud, TheTotalsOfATeamAddUpWhatIsKnownButNotTheRank)
{
	std::vector<SpectatorRow> rows;
	rows.push_back(row(0, 0, 0, 100, 2000));
	rows.push_back(row(1, 0, 1, 50, 500));
	rows.push_back(row(2, 0, 2, -1, 1));
	std::vector<SpectatorGroup> groups;
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_SCORE, FALSE, groups);
	ASSERT_EQ(groups.size(), 1u);
	EXPECT_EQ(groups[0].totals[SPECTATOR_COLUMN_SCORE], 150);
	EXPECT_EQ(groups[0].totals[SPECTATOR_COLUMN_MONEY], 2501);
	EXPECT_EQ(groups[0].totals[SPECTATOR_COLUMN_RANK], -1);
	EXPECT_EQ(groups[0].totals[SPECTATOR_COLUMN_NAME], -1);
	// No row knows the units yet.
	EXPECT_EQ(groups[0].totals[SPECTATOR_COLUMN_UNITS], -1);
	EXPECT_FALSE(SpectatorColumnAddsUp(SPECTATOR_COLUMN_RANK));
	EXPECT_TRUE(SpectatorColumnAddsUp(SPECTATOR_COLUMN_INCOME));
}

TEST(SpectatorHud, TabGoesThroughTheListRoundItsEnds)
{
	std::vector<SpectatorRow> rows;
	rows.push_back(row(7, 0, 0, 3));
	rows.push_back(row(4, 0, 1, 2));
	rows.push_back(row(9, 1, 2, 1));
	EXPECT_EQ(NextSpectatorRow(rows, 7, 1), 4);
	EXPECT_EQ(NextSpectatorRow(rows, 9, 1), 7);
	EXPECT_EQ(NextSpectatorRow(rows, 7, -1), 9);
	EXPECT_EQ(NextSpectatorRow(rows, -1, 1), 7);
	EXPECT_EQ(NextSpectatorRow(rows, 42, -1), 9);
	EXPECT_EQ(NextSpectatorRow(std::vector<SpectatorRow>(), 7, 1), -1);
}

TEST(SpectatorHud, TheReadySuperweaponsFirstThenTheNearestEqualOnesInTheGamesOrder)
{
	std::vector<SuperweaponTimerEntry> timers;
	timers.push_back(timer(0, 240, FALSE, 0));
	timers.push_back(timer(1, 0, TRUE, 1));
	timers.push_back(timer(2, 30, FALSE, 2));
	timers.push_back(timer(3, 0, FALSE, 3));   // out of power at 0:00: not ready
	timers.push_back(timer(4, 30, FALSE, 4));
	timers.push_back(timer(5, 0, TRUE, 5));
	SortSuperweaponTimers(timers);
	const Int expected[] = { 1, 5, 3, 2, 4, 0 };
	ASSERT_EQ(timers.size(), 6u);
	for (size_t i = 0; i < timers.size(); ++i)
		EXPECT_EQ(timers[i].key, expected[i]) << "at " << i;
}

TEST(SpectatorHud, TheTableShowsFewerTallerLinesForALargerText)
{
	EXPECT_EQ(SpectatorTableLinesShown(0), 0);
	EXPECT_EQ(SpectatorTableLinesShown(-3), 0);
	EXPECT_EQ(SpectatorTableLinesShown(8), 7);
	EXPECT_EQ(SpectatorTableLinesShown(9), 6);
	EXPECT_EQ(SpectatorTableLinesShown(10), 6);
	EXPECT_EQ(SpectatorTableLinesShown(12), 5);
	EXPECT_EQ(SpectatorTableLinesShown(16), 4);
}

TEST(SpectatorHud, TheLinesOfTheTableAreEachTeamBeforeItsPlayers)
{
	std::vector<SpectatorRow> rows;
	rows.push_back(row(0, 1, 0, 300));
	rows.push_back(row(1, 0, 1, 100));
	rows.push_back(row(2, 1, 2, 200));
	std::vector<SpectatorGroup> groups;
	ArrangeSpectatorRows(rows, SPECTATOR_COLUMN_SCORE, FALSE, groups);
	std::vector<SpectatorLine> lines;
	SpectatorTableLines(groups, TRUE, lines);
	ASSERT_EQ(lines.size(), 5u);
	EXPECT_EQ(lines[0].row, -1);
	EXPECT_EQ(lines[0].group, 0);
	EXPECT_EQ(rows[lines[1].row].key, 1);
	EXPECT_EQ(lines[2].row, -1);
	EXPECT_EQ(lines[2].group, 1);
	EXPECT_EQ(rows[lines[3].row].key, 0);
	EXPECT_EQ(rows[lines[4].row].key, 2);
	// Without team lines, the players alone in the same order.
	SpectatorTableLines(groups, FALSE, lines);
	ASSERT_EQ(lines.size(), 3u);
	EXPECT_EQ(rows[lines[0].row].key, 1);
	EXPECT_EQ(rows[lines[1].row].key, 0);
	EXPECT_EQ(rows[lines[2].row].key, 2);
}

TEST(SpectatorHud, AScrollStaysWithinTheList)
{
	EXPECT_EQ(ClampScroll(5, 10, 7), 3);
	EXPECT_EQ(ClampScroll(2, 10, 7), 2);
	EXPECT_EQ(ClampScroll(-2, 10, 7), 0);
	EXPECT_EQ(ClampScroll(3, 5, 7), 0);
	EXPECT_EQ(ClampScroll(3, 7, 7), 0);
}

TEST(SpectatorHud, ScrollingToALineMovesAsLittleAsItCan)
{
	EXPECT_EQ(ScrollToLine(0, 9, 20, 7), 3);    // below the view: it becomes the last line in view
	EXPECT_EQ(ScrollToLine(5, 2, 20, 7), 2);    // above it: the first
	EXPECT_EQ(ScrollToLine(5, 8, 20, 7), 5);    // in view: no move
	EXPECT_EQ(ScrollToLine(0, 19, 20, 7), 13);
	EXPECT_EQ(ScrollToLine(4, 25, 20, 7), 4);   // no such line: no move
	EXPECT_EQ(ScrollToLine(4, 3, 5, 7), 0);     // all fit
}

TEST(SpectatorHud, TheThumbOfTheBarShowsTheShareAndThePlaceInView)
{
	Int top = 0;
	Int height = 0;
	ScrollThumb(100, 98, 20, 7, 0, 6, top, height);
	EXPECT_EQ(height, 34);
	EXPECT_EQ(top, 100);
	ScrollThumb(100, 98, 20, 7, 13, 6, top, height);
	EXPECT_EQ(top, 164);
	ScrollThumb(100, 98, 20, 7, 6, 6, top, height);
	EXPECT_EQ(top, 130);
	ScrollThumb(100, 98, 400, 7, 0, 6, top, height);
	EXPECT_EQ(height, 6);   // at least the smallest
	ScrollThumb(100, 98, 5, 7, 0, 6, top, height);
	EXPECT_EQ(top, 100);    // all fit: the whole track
	EXPECT_EQ(height, 98);
}

TEST(SpectatorHud, DraggingTheThumbScrollsTheListBackToWhereItShowed)
{
	EXPECT_EQ(ScrollFromThumb(100, 98, 20, 7, 100, 34), 0);
	EXPECT_EQ(ScrollFromThumb(100, 98, 20, 7, 164, 34), 13);
	EXPECT_EQ(ScrollFromThumb(100, 98, 20, 7, 200, 34), 13);   // past the end
	EXPECT_EQ(ScrollFromThumb(100, 98, 20, 7, 50, 34), 0);     // before the start
	EXPECT_EQ(ScrollFromThumb(100, 98, 5, 7, 130, 98), 0);     // all fit
	for (Int scroll = 0; scroll <= 13; ++scroll)
	{
		Int top = 0;
		Int height = 0;
		ScrollThumb(100, 98, 20, 7, scroll, 6, top, height);
		EXPECT_EQ(ScrollFromThumb(100, 98, 20, 7, top, height), scroll) << "at " << scroll;
	}
}
