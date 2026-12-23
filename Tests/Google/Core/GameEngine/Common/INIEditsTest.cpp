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

#include "Common/INIEdits.h"

namespace
{
IniEdits editsOf(const std::string& text)
{
	IniEdits edits;
	std::vector<std::string> errors;
	edits.parse(text, errors);
	EXPECT_TRUE(errors.empty()) << (errors.empty() ? std::string() : errors[0]);
	return edits;
}

std::string applied(const IniEdits& edits, const std::string& path, const std::string& text)
{
	int changed = 0;
	return edits.apply(path, text, changed);
}
}

TEST(INIEdits, ReplacesWholeWordsOnly)
{
	const IniEdits edits = editsOf("[Data\\INI\\Weapon.ini]\nreplace FLESHY_SNIPER => SNIPER\n");
	const std::string text =
		"Weapon CINE_USAPathfinderSniperRifle\r\n"
		"  DamageType = FLESHY_SNIPER   ; FLESHY_SNIPER stays in the comment\r\n"
		"  DeathType = NORMAL_FLESHY_SNIPER\r\n"
		"End\r\n";
	EXPECT_EQ(applied(edits, "Data/INI/Weapon.ini", text),
		"Weapon CINE_USAPathfinderSniperRifle\r\n"
		"  DamageType = SNIPER   ; FLESHY_SNIPER stays in the comment\r\n"
		"  DeathType = NORMAL_FLESHY_SNIPER\r\n"
		"End\r\n");
}

TEST(INIEdits, ReplacesOnlyInLinesWithTheWordsOfWhen)
{
	const IniEdits edits = editsOf("[Data\\INI\\Object\\*]\nreplace AIRFIELD => FS_AIRFIELD when KindOf\n");
	EXPECT_EQ(applied(edits, "Data\\INI\\Object\\FactionBuilding.ini",
		"  DisplayName = OBJECT:Airfield\n  KindOf = STRUCTURE AIRFIELD SCORE\n"),
		"  DisplayName = OBJECT:Airfield\n  KindOf = STRUCTURE FS_AIRFIELD SCORE\n");
}

TEST(INIEdits, OtherFilesStayAsTheyAre)
{
	const IniEdits edits = editsOf("[Data\\INI\\Weapon.ini]\nreplace FLESHY_SNIPER => SNIPER\n");
	EXPECT_FALSE(edits.appliesTo("Data\\INI\\Armor.ini"));
	EXPECT_TRUE(edits.appliesTo("data/ini/WEAPON.INI"));
	EXPECT_EQ(applied(edits, "Data\\INI\\Armor.ini", "Armor = FLESHY_SNIPER 50%\n"), "Armor = FLESHY_SNIPER 50%\n");
}

TEST(INIEdits, DeletesLinesWithEachWord)
{
	const IniEdits edits = editsOf("[Data\\INI\\Armor.ini]\ndelete Armor SNIPER\nreplace FLESHY_SNIPER => SNIPER\n");
	EXPECT_EQ(applied(edits, "Data\\INI\\Armor.ini",
		"Armor HumanArmor\n  Armor = SNIPER 200%\n  Armor = FLESHY_SNIPER 100%\nEnd\n"),
		"Armor HumanArmor\n  Armor = SNIPER 100%\nEnd\n");
}

TEST(INIEdits, AppendsOnceBeforeTheComment)
{
	const IniEdits edits = editsOf("[Data\\INI\\Object\\*.ini]\nappend KindOf AIRFIELD => FS_AIRFIELD\n");
	EXPECT_EQ(applied(edits, "Data\\INI\\Object\\FactionBuilding.ini",
		"  KindOf = STRUCTURE AIRFIELD   ; the airfield\n  KindOf = STRUCTURE AIRFIELD FS_AIRFIELD\n  KindOf = STRUCTURE\n"),
		"  KindOf = STRUCTURE AIRFIELD FS_AIRFIELD ; the airfield\n  KindOf = STRUCTURE AIRFIELD FS_AIRFIELD\n  KindOf = STRUCTURE\n");
}

TEST(INIEdits, ABlockSectionEditsOnlyItsBlocks)
{
	const IniEdits edits = editsOf(
		"[Data\\INI\\Object\\*.ini | Object America*]\n"
		"replace NONE => SOME\n"
		"insert Added = Yes\n");
	EXPECT_EQ(applied(edits, "Data\\INI\\Object\\FactionUnit.ini",
		"Object AmericaTank\n  Draw = W3DModelDraw M1\n    ConditionState = NONE\n    End\n  End\n  Value = NONE\nEnd\n"
		"Object ChinaTank\n  Value = NONE\nEnd\n"),
		"Object AmericaTank\n  Added = Yes\n  Draw = W3DModelDraw M1\n    ConditionState = SOME\n    End\n  End\n  Value = SOME\nEnd\n"
		"Object ChinaTank\n  Value = NONE\nEnd\n");
}

TEST(INIEdits, InsertsAModuleIndentedInTheBlocksItNames)
{
	const IniEdits edits = editsOf(
		"[Data\\INI\\Object\\* | Object AmericaInfantryRanger]\n"
		"insert Behavior = FXListDie ModuleTag_Sound\n"
		"insert   DeathFX = FX_Sound\n"
		"insert End\n");
	EXPECT_EQ(applied(edits, "Data\\INI\\Object\\FactionUnit.ini",
		"Object AmericaInfantryRangerX\r\nEnd\r\nObject AmericaInfantryRanger\r\n  Side = America\r\nEnd\r\n"),
		"Object AmericaInfantryRangerX\r\nEnd\r\nObject AmericaInfantryRanger\r\n  Behavior = FXListDie ModuleTag_Sound\r\n"
		"    DeathFX = FX_Sound\r\n  End\r\n  Side = America\r\nEnd\r\n");
}

TEST(INIEdits, CountsAndListsUnusedEdits)
{
	const IniEdits edits = editsOf("[Data\\INI\\Eva.ini]\nreplace SUPERWEAPONDETECTED_NUKE => SUPERWEAPONDETECTED_ENEMY_NUKE\nreplace NOTHERE => X\n");
	int changed = 0;
	edits.apply("Data\\INI\\Eva.ini", "EvaEvent SUPERWEAPONDETECTED_NUKE\nEnd\n", changed);
	EXPECT_EQ(changed, 1);
	const std::vector<std::string> unused = edits.unused();
	ASSERT_EQ(unused.size(), 1u);
	EXPECT_EQ(unused[0].substr(0, 2), "3 ");
}

TEST(INIEdits, ReportsLinesThatDoNotRead)
{
	IniEdits edits;
	std::vector<std::string> errors;
	edits.parse("replace A => B\n[Data\\INI\\A.ini]\nreplace A B => C\nfrobnicate X\ninsert Y\n[Bad\n", errors);
	ASSERT_EQ(errors.size(), 5u);
	EXPECT_EQ(errors[0].substr(0, 2), "1:");
	EXPECT_EQ(errors[1].substr(0, 2), "3:");
	EXPECT_EQ(errors[2].substr(0, 2), "4:");
	EXPECT_EQ(errors[3].substr(0, 2), "5:");
	EXPECT_EQ(errors[4].substr(0, 2), "6:");
}
