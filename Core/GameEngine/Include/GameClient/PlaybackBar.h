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


// TheSuperHackers @feature tedovichka 22/12/2026 The bar of the playback of a replay that a game server plays for its
// spectator (ServerReplay.h), above the control bar: pause and play, the speed (1x, 2x, 4x, 8x), the time and the length,
// and the line of the replay, where a click goes to that moment; one that goes back only where the server can. It shows
// what the broadcast says of the playback, and the spectator's last order until the broadcast says it too.
// TheSuperHackers @feature tedovichka 22/12/2026 A playback that goes back stays in the game at its end, where the bar stands
// at the end of its line: above it the bar shows the end of the game as it ended, each player who won and each who lost,
// for as long as the world shown is over.
// TheSuperHackers @feature tedovichka 28/12/2026 From the click on another moment until the world of that moment shows, a
// panel in the middle of the screen says that it loads, the moment, and how far the server is with it.
#pragma once

#include "Lib/BaseType.h"

class DisplayString;
class GameFont;
class GameMessage;

class PlaybackBar
{
public:
	PlaybackBar();
	~PlaybackBar();

	/// Draws it, when the game is the playback of a replay. After the windows, over the world.
	void draw();
	/// A message of the mouse: TRUE when the bar took it, and the world does not get it.
	Bool translate(const GameMessage *msg);

private:
	struct Shown
	{
		UnsignedInt frame;
		UnsignedInt length;
		UnsignedInt speed;
		Bool paused;
		Bool ended;
		Bool seeking;
		Bool canGoBack;
		UnsignedInt viewFrame;      ///< The frame of the world shown, while frame is where a seek goes
		UnsignedInt seekAt;         ///< How far the server is with the seek, 0 while it did not say
	};

	enum { MAX_RESULTS = 16 };

	Bool shown(Shown &out) const;
	void layout();
	Bool inside(Int x, Int y) const;
	UnsignedInt frameAt(Int x, const Shown &state) const;
	void setText(DisplayString *&string, const UnicodeString &text, GameFont *font = nullptr);
	void drawResult(const Shown &state);
	void beginSeek(UnsignedInt frame);
	void followSeek(const Shown &state);
	void drawSeek(const Shown &state);

	Int m_left, m_top, m_width, m_height;
	Int m_playRight, m_speedRight, m_timeRight;     ///< The right edges of the button, the speed and the time
	Int m_trackLeft, m_trackRight;
	GameFont *m_font;
	Int m_fontHeight;
	DisplayString *m_speedText;
	DisplayString *m_timeText;
	DisplayString *m_hoverText;
	GameFont *m_resultFont;
	Int m_resultFontHeight;
	DisplayString *m_resultNames[MAX_RESULTS];
	DisplayString *m_resultWords[MAX_RESULTS];
	Int m_mouseX, m_mouseY;
	Bool m_dragging;
	/// The last order, shown until the broadcast says the same or a while went by.
	Bool m_orderPaused;
	UnsignedInt m_orderSpeed;
	UnsignedInt m_orderedMs;
	Int m_orderSeek;            ///< -1 for none
	/// The seek whose world did not come yet: from the click, or from the broadcast that says of one.
	Bool m_loading;
	Bool m_loadingHeard;        ///< The server said that it seeks
	UnsignedInt m_loadingTarget;
	UnsignedInt m_loadingFrom;  ///< The frame where the server began, for the part done
	UnsignedInt m_loadingAt;
	UnsignedInt m_loadingMs;    ///< Since when it loads, or since when the server says that it is there
	DisplayString *m_loadingText;
	GameFont *m_loadingFont;
	Int m_loadingFontHeight;
};

extern PlaybackBar *ThePlaybackBar;
