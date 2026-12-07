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

// The settings of the lobby that change the game at once (GameNetwork/LobbySettingRules.h): what was the engine's half of
// the suite's case settings-audit, a benchmark at a detail level of its own keeping it against the lobby's.

#include <gtest/gtest.h>

#include "GameNetwork/LobbySettingRules.h"

TEST(LobbySettingRules, TheDetailLevelAndTheOtherSettingsApplyAtOnce)
{
	EXPECT_TRUE(lobbySettingApplies(true, false, false, false));
	EXPECT_TRUE(lobbySettingApplies(false, false, false, false));
	EXPECT_TRUE(lobbySettingApplies(false, false, true, false));
}

TEST(LobbySettingRules, ADetailAppliesOnlyAtTheCustomLevel)
{
	EXPECT_FALSE(lobbySettingApplies(false, true, false, false));
	EXPECT_TRUE(lobbySettingApplies(false, true, true, false));
}

TEST(LobbySettingRules, ARunAtItsOwnDetailLevelKeepsItAndItsDetails)
{
	EXPECT_FALSE(lobbySettingApplies(true, false, false, true));
	EXPECT_FALSE(lobbySettingApplies(false, true, true, true));
	EXPECT_FALSE(lobbySettingApplies(false, true, false, true));
	EXPECT_TRUE(lobbySettingApplies(false, false, false, true));
}
