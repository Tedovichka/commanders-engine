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

// TheSuperHackers @feature tedovichka 06/11/2026 The order of what the HUD of a match lists, apart from how it draws it:
// the list of the players of a spectator, in groups by team with their totals and sorted by a column, and the timers of
// the superweapons, the ready ones and the nearest first. InGameUI draws them; the tests check the order alone.
#pragma once

#include "Lib/BaseType.h"

#include <vector>

/// The columns of the list of a spectator, in the order they show.
enum SpectatorColumn
{
	SPECTATOR_COLUMN_NAME,
	SPECTATOR_COLUMN_MONEY,
	SPECTATOR_COLUMN_INCOME,
	SPECTATOR_COLUMN_RANK,
	SPECTATOR_COLUMN_UNITS,
	SPECTATOR_COLUMN_DESTROYED,
	SPECTATOR_COLUMN_LOST,
	SPECTATOR_COLUMN_BUILDINGS,
	SPECTATOR_COLUMN_EARNED,
	SPECTATOR_COLUMN_SCORE,

	SPECTATOR_COLUMN_COUNT
};

/// A player of the list. The name column sorts by nameOrder, the place of the name among the names.
struct SpectatorRow
{
	Int key;                              ///< Whose row it is, for the caller
	Int team;                             ///< The team of the player's slot; -1 for none
	Int slot;                             ///< The player's slot: rows of equal values keep its order
	Int nameOrder;
	Int values[SPECTATOR_COLUMN_COUNT];   ///< -1 where the value is not known yet

	SpectatorRow() : key(-1), team(-1), slot(0), nameOrder(0)
	{
		for (Int i = 0; i < SPECTATOR_COLUMN_COUNT; ++i)
			values[i] = -1;
	}
};

/// The rows of a team in the arranged list, and the totals of its columns that add up.
struct SpectatorGroup
{
	Int team;                             ///< -1: the players without a team
	size_t first;
	size_t count;
	Int totals[SPECTATOR_COLUMN_COUNT];   ///< -1 for the columns that do not add up, and where no row knows the value
};

/// Whether the values of a column add up into the total of a team: the rank and the name do not.
Bool SpectatorColumnAddsUp(Int column);

/// Arranges the rows in groups by team, the teams in the order of their numbers and the players without a team last;
/// within a group by the column, the largest first (the name: from A to Z), or the other way round when reversed, unknown
/// values last either way; rows of equal values keep the order of their slots. Fills the groups with their totals.
void ArrangeSpectatorRows(std::vector<SpectatorRow>& rows, Int column, Bool reversed, std::vector<SpectatorGroup>& groups);

/// The next player of the arranged rows after the given one, for Tab (step 1) and Shift+Tab (step -1), round the end of
/// the list; the first (or the last) when none is given or it is not in the list. -1 for an empty list.
Int NextSpectatorRow(const std::vector<SpectatorRow>& rows, Int currentKey, Int step);

/// TheSuperHackers @feature tedovichka 07/11/2026 How many lines the table of the players in the observer's panel shows at
/// once for the size of its text in the settings (8 small to 16 huge): the larger the text, the fewer and taller the lines,
/// which fill the panel either way. 0 for no table.
Int SpectatorTableLinesShown(Int textSize);

/// A line of the table: the line of a team with its totals (row < 0), or of a player (row: his index in the arranged rows).
struct SpectatorLine
{
	Int group;
	Int row;
};

/// The lines of the arranged rows: with team lines, the line of each group before its players.
void SpectatorTableLines(const std::vector<SpectatorGroup>& groups, Bool teamLines, std::vector<SpectatorLine>& lines);

/// The first line in view of a list of total lines with shown of them in view: kept within the list, 0 while all fit.
Int ClampScroll(Int scroll, Int total, Int shown);

/// The first line in view that shows the given line, moving as little as it can from scroll.
Int ScrollToLine(Int scroll, Int line, Int total, Int shown);

/// The thumb of a scroll bar on its track: its top and its height, at least minHeight. The whole track while all fit.
void ScrollThumb(Int trackTop, Int trackHeight, Int total, Int shown, Int scroll, Int minHeight, Int& thumbTop, Int& thumbHeight);

/// The first line in view for a thumb dragged to thumbTop: the other way round of ScrollThumb.
Int ScrollFromThumb(Int trackTop, Int trackHeight, Int total, Int shown, Int thumbTop, Int thumbHeight);

/// A timer of a superweapon for the order of the HUD.
struct SuperweaponTimerEntry
{
	Int key;        ///< Whose entry it is, for the caller
	Int seconds;    ///< Until it is ready; 0 once it is
	Bool ready;
	Int order;      ///< The order in which the game lists the timers: equal ones keep it
};

/// Orders the timers as the HUD shows them: the ready ones first, then the nearest; equal ones in the game's order.
void SortSuperweaponTimers(std::vector<SuperweaponTimerEntry>& entries);
