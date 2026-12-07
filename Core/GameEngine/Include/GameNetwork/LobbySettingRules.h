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

// TheSuperHackers @feature tedovichka 04/11/2026 Which settings of the lobby (LobbyFrontend, message 6) change the game
// at once, as its options menu would. A header of its own, without the engine, for the unit tests
// (Tests/Google/Core/GameEngine/GameNetwork/LobbySettingRulesTest.cpp).

#pragma once

/// Whether a setting of the lobby changes the game now: the detail level always, a detail of the picture only at the
/// custom level (the other levels set the details themselves), and neither while the engine runs at a detail level of
/// its own, as a benchmark the player started at Low: the run keeps it, and Options.ini keeps the player's.
inline bool lobbySettingApplies(bool isDetailLevel, bool isDetail, bool customDetail, bool detailOfRun)
{
	if (detailOfRun && (isDetailLevel || isDetail))
		return false;
	return !isDetail || customDetail;
}
