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

// Made by tools/commanders-text/make_texts.py from its texts.json: edit those, not this.
// The texts that Commanders Online shows in a match by itself. The game's own texts come from its compiled string file
// (TheGameText), which has none of these: commandersText() gives each in the language of the game (GetRegistryLanguage),
// as a format where the English has placeholders, and in English for a language that has none.
#pragma once

#include "Lib/BaseType.h"

enum CommandersTextId
{
	CT_WATCH_REFUSED, // This game cannot be watched any more.
	CT_BROADCAST_STARTS, // The broadcast starts in %u seconds.
	CT_RECONNECTED, // Connected to the server again.
	CT_RECONNECTING, // Connecting to the server again.
	CT_SERVER_GONE, // The server stopped answering. The game is over.
	CT_SERVER_SILENT, // No answer from the server. The game ends if it does not answer soon.
	CT_SERVER_BACK, // The server answers again.
	CT_GAME_GOES_ON, // The game goes on.
	CT_PAUSED, // The game is paused, %u s left.
	CT_PAUSED_SOLO, // The game is paused until it goes on.
	CT_PAUSED_WAITING, // Game paused: waiting for %ls to reconnect, %u s left. Orders wait until the game goes on.
	CT_PAUSE_ASKED, // %ls asks for a pause. Esc to agree.
	CT_SOMEONE, // A player
	CT_PAUSE_MINE, // You asked for a pause | %d/%d | %d s
	CT_PAUSE_THEIRS, // %ls asks for a pause | %d/%d | %d s
	CT_PAUSE_AGREE, // AGREE
	CT_BENCH_LOADING, // BENCHMARK | LOADING...
	CT_BENCH_LEFT, // BENCHMARK | %ls LEFT | %d FPS
	CT_BENCH_FINISHING, // BENCHMARK | FINISHING...
	CT_BENCH_STOPPING, // STOPPING THE BENCHMARK...
	CT_BENCH_STOP, // STOP
	CT_CHAT_SPECTATORS, // [spectators]
	CT_CHAT_ALLIES, // [to allies]
	CT_CHAT_TO_EVERYONE, // Everyone:
	CT_CHAT_TO_ALLIES, // Allies:
	CT_CHAT_TO_SPECTATORS, // Spectators:
	CT_STATS_INCOME, // $/min
	CT_STATS_KILLS, // Kills
	CT_STATS_LOST, // Lost
	CT_STATS_SUPPLIES, // Supplies
	CT_OBSERVER_TAB_HINT, // Tab: watch the next player.
	CT_SUPERWEAPON_READY, // Ready
	CT_SUPERWEAPONS_TITLE, // SUPERWEAPONS  %d
	CT_SAVE_EXIT_ASKED, // %ls asks to save and exit. Esc to agree.
	CT_PLAYBACK_VICTORY, // Victory
	CT_PLAYBACK_DEFEAT, // Defeat
	CT_PLAYBACK_LOADING, // Loading
	CT_COUNT
};

/** The text in the language of the game; its placeholders are those of the English, in the same order. */
const WideChar* commandersText(CommandersTextId id);
