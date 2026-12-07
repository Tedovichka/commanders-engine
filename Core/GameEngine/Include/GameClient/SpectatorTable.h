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

// TheSuperHackers @feature tedovichka 07/11/2026 The table of the players of a spectator in the observer's panel of the
// control bar, in the place of the panel's eight buttons and of the info of the watched player (the "list of the players"
// of the settings, Zero Hour): every player with what he has now and what the score screen shows after the game, in
// groups by team with their totals. A click on a player watches him, a click on a column sorts by it and BACK stops
// watching; the wheel, the arrows and the bar scroll it, and Tab goes through its players in its order.
#pragma once

#include "Common/AsciiString.h"
#include "Common/GameCommon.h"
#include "GameClient/SpectatorHud.h"
#include "Lib/BaseType.h"

#include <vector>

class DisplayString;
class GameFont;
class Player;

class SpectatorTable
{
public:
	SpectatorTable();
	~SpectatorTable();

	/// Draws the table into the panel, a rectangle of the screen.
	void draw(const IRegion2D &panel);
	/// A message of the mouse (GWM_...) at a point of the screen: TRUE when the table took it.
	Bool input(UnsignedInt msg, Int x, Int y);
	/// The player after the watched one in the order of the table (step 1), or the one before (-1); null for none.
	Player *nextPlayer(const Player *watched, Int step);
	/// Scrolls the table so that it shows the player.
	void showPlayer(const Player *player);
	/// The size of the text changed in the settings: the next draw picks the font again.
	void refresh();
	/// A new game: sorted by the score, from the top.
	void reset();

private:
	enum { GROUP_SLOTS = MAX_PLAYER_COUNT + 1 };   ///< By the team + 1: 0 for the players without a team

	void arrange();
	void pickFont(Int lineHeight);
	DisplayString *stringOf(DisplayString *&slot);
	void freeStrings();
	Int lineAt(Int y) const;
	void scrollTo(Int scroll);

	GameFont *m_font;
	Bool m_fontPicked;
	Int m_fontLineHeight;       ///< The pitch of the lines the font was picked for
	Int m_fontStepDown;         ///< Pixels the font went down to fit the width of the panel
	Int m_referenceWidth[SPECTATOR_COLUMN_COUNT];   ///< The widest number each column is laid out for, in the font
	DisplayString *m_headers[SPECTATOR_COLUMN_COUNT];
	DisplayString *m_cells[SPECTATOR_COLUMN_COUNT][MAX_PLAYER_COUNT];   ///< By the index of the player
	Int m_cellValues[SPECTATOR_COLUMN_COUNT][MAX_PLAYER_COUNT];         ///< What each shows, to set it on a change
	DisplayString *m_groupCells[SPECTATOR_COLUMN_COUNT][GROUP_SLOTS];   ///< The name and the totals of each team
	Int m_groupValues[SPECTATOR_COLUMN_COUNT][GROUP_SLOTS];
	DisplayString *m_back;
	DisplayString *m_measure;
	Int m_sortColumn;
	Bool m_sortReversed;
	Int m_scroll;               ///< The first line in view
	std::vector<SpectatorRow> m_rows;
	std::vector<SpectatorGroup> m_groups;
	std::vector<SpectatorLine> m_lines;
	Bool m_teamLines;

	// Where the last draw put its parts, for the clicks.
	Bool m_shown;
	IRegion2D m_area;
	IRegion2D m_header;
	IRegion2D m_up;
	IRegion2D m_down;
	IRegion2D m_backButton;
	Bool m_backShown;
	IRegion2D m_track;          ///< Where a click takes the bar: a little wider than it shows
	Int m_trackTop;
	Int m_trackHeight;
	Int m_thumbTop;
	Int m_thumbHeight;
	Int m_columnLeft[SPECTATOR_COLUMN_COUNT + 1];
	Int m_linesTop;
	Int m_lineHeight;
	Int m_linesShown;
	Int m_rowsLeft;
	Int m_rowsRight;
	Bool m_dragging;            ///< The thumb of the bar is being dragged
	Int m_dragOffset;
};

/// The largest size of the font that is at most maxHeight pixels high, or its smallest size when none is: the texts of the
/// HUD that scale with the screen pick their font by the height they have.
GameFont *FindFontForHeight(const AsciiString &name, Bool bold, Int maxHeight);
