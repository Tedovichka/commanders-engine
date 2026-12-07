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

#include <gtest/gtest.h>

#include "Common/INIRules.h"

namespace
{
// The start of DamageTypeFlags' names, with the one a typo of The Power of the West misses.
const char* const s_damageNames[] = { "EXPLOSION", "CRUSH", "ARMOR_PIERCING", "INFANTRY_MISSILE", "AURORA_BOMB", nullptr };
}

TEST(INIRules, FindsANameWithoutCase)
{
	EXPECT_EQ(iniFindName(s_damageNames, "EXPLOSION"), 0);
	EXPECT_EQ(iniFindName(s_damageNames, "INFANTRY_MISSILE"), 3);
	EXPECT_EQ(iniFindName(s_damageNames, "infantry_missile"), 3);
	EXPECT_EQ(iniFindName(s_damageNames, "Aurora_Bomb"), 4);
}

TEST(INIRules, ATypoIsNoName)
{
	// The Power of the West 1.7: "Armor = INFANTRY_MISSIL 100%" in Armor.ini, which retail skipped.
	EXPECT_EQ(iniFindName(s_damageNames, "INFANTRY_MISSIL"), -1);
	EXPECT_EQ(iniFindName(s_damageNames, "INFANTRY_MISSILES"), -1);
	EXPECT_EQ(iniFindName(s_damageNames, ""), -1);
	EXPECT_EQ(iniFindName(s_damageNames, nullptr), -1);
	EXPECT_EQ(iniFindName(nullptr, "EXPLOSION"), -1);
}
