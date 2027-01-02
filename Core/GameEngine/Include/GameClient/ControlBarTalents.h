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

// TheSuperHackers @feature tedovichka 29/12/2026 The talents of a general (Science.h) in the window of the sciences: a
// strip on its right side with a row for each of the ranks 6 to 10 and two cards in a row, one of which can be picked.
// Only a mod gives its generals talents; without them the window is left as it is.
//
// The strip, its places and its pictures are those of Zero Hour Reforged (github.com/olcayseygan/CnCGeneralsZH-Reforged,
// GPL-3.0): the mapped images AmericaPro..., ChinaPro... and GlaPro..., and for a card the one with the name of its science.

#pragma once

#include "Common/Science.h"

class DisplayString;
class GameWindow;
class Image;
class Player;
struct IRegion2D;

class ControlBarTalents
{
public:
	enum { ROW_COUNT = 5, CARD_COUNT = 2 * ROW_COUNT, FIRST_RANK = 6 };

	ControlBarTalents();
	~ControlBarTalents();

	void show( GameWindow *window, Player *player );	///< Makes the strip that of the player's general; no strip without talents.
	void update( Player *player );										///< The state of the cards, while the window is shown.
	Bool purchase( const GameWindow *control );				///< Picks the card of that button. FALSE: it is not one of the cards.
	Bool isShown() const { return m_shown; }

	void draw( GameWindow *window );									///< The window with the strip.

private:
	enum State { LOCKED, WAITING, PICKED, REJECTED };
	enum { PIECE_WINDOW, PIECE_SPINE, PIECE_TICK, PIECE_FRAME, PIECE_NODE = PIECE_FRAME + ROW_COUNT,
				 PIECE_LOST = PIECE_NODE + 3 * ROW_COUNT, PIECE_COUNT = PIECE_LOST + CARD_COUNT };

	void hide( GameWindow *window );
	void freeStrings();									///< Their fonts are made for the size of the window
	void findImages( Player *player );
	State getState( const Player *player, Int card ) const;
	void drawText( DisplayString *&string, const UnicodeString &text, const IRegion2D &well, Color color ) const;

	Bool m_shown;
	Int m_powersWidth;									///< Of the window without the strip
	Int m_wideWidth;										///< With it
	Int m_shift;												///< The window went so far to the left for it
	GameWindow *m_buttons[ CARD_COUNT ];
	void ( *m_windowDraw )( GameWindow *, class WinInstanceData * );	///< The window's own

	ScienceVec m_talents;								///< Of the shown general
	const Image *m_pieces[ PIECE_COUNT ];
	const Image *m_pictures[ CARD_COUNT ];

	Int m_pendingRow;										///< A card of it was picked and the logic did not answer yet; -1: none
	UnsignedInt m_pendingFrame;

	DisplayString *m_captionString;
	DisplayString *m_rankStrings[ ROW_COUNT ];
};
