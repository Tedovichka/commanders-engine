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

// The hotkey schemes of the control bar (GameClient/HotkeySchemes.h): the table of a scheme by the language of the texts,
// the key of a label, a general's own button with the key of the one it stands for, and the scheme's key in the
// player's texts in the forms the texts have it.

#include <gtest/gtest.h>

#include "GameClient/HotkeySchemes.h"

namespace
{

UnicodeString marked(const WideChar *text, Char key)
{
	return textWithHotkey(UnicodeString(text), key);
}

Char keyOf(const HotkeySchemeTable *table, const char *label)
{
	Char key = '?';
	return hotkeySchemeKey(table, label, &key) ? key : '-';
}

} // namespace

TEST(HotkeySchemesTest, TableByLanguageWithEnglishForOthers)
{
	EXPECT_EQ(hotkeySchemeTable(HOTKEY_SCHEME_STANDARD, "english"), nullptr);
	ASSERT_NE(hotkeySchemeTable(HOTKEY_SCHEME_LEIKEZE_GRID, "german"), nullptr);
	EXPECT_STREQ(hotkeySchemeTable(HOTKEY_SCHEME_LEIKEZE_GRID, "German")->language, "german");
	EXPECT_STREQ(hotkeySchemeTable(HOTKEY_SCHEME_LEIKEZE_GRID, "russian")->language, "russian");
	EXPECT_STREQ(hotkeySchemeTable(HOTKEY_SCHEME_LEIKEZE_GRID, "french")->language, "english");
	EXPECT_STREQ(hotkeySchemeTable(HOTKEY_SCHEME_LEGIONNAIRE, "german")->language, "english");
	EXPECT_EQ(hotkeySchemeTable(HOTKEY_SCHEME_COUNT, "english"), nullptr);
}

TEST(HotkeySchemesTest, KeysOfLabels)
{
	const HotkeySchemeTable *leikeze = hotkeySchemeTable(HOTKEY_SCHEME_LEIKEZE_GRID, "english");
	EXPECT_EQ(keyOf(leikeze, "controlbar:attackmove"), 'A');
	EXPECT_EQ(keyOf(leikeze, "controlbar:a10thunderboltmissilestrike"), 'I');
	// The scheme takes the key of the game's own texts away: none.
	EXPECT_EQ(keyOf(leikeze, "controlbar:setrallypoint"), 0);
	// Not of the control bar, or a label the scheme does not have: left alone.
	EXPECT_EQ(keyOf(leikeze, "gui:attackmove"), '-');
	EXPECT_EQ(keyOf(leikeze, "controlbar:notalabelofthegame"), '-');
	EXPECT_EQ(keyOf(nullptr, "controlbar:attackmove"), '-');
	// A general's own button, with the key of the button it stands for; another prefix is not one of a general.
	EXPECT_EQ(keyOf(leikeze, "controlbar:nuke_constructchinajetmig"), keyOf(leikeze, "controlbar:constructchinajetmig"));
	EXPECT_NE(keyOf(leikeze, "controlbar:constructchinajetmig"), '-');
	EXPECT_EQ(keyOf(leikeze, "controlbar:zzzz_constructchinajetmig"), '-');
}

TEST(HotkeySchemesTest, KeyNamedAtTheEnd)
{
	// The Community Patch's form, and GenPatcher's: the letter in its place.
	EXPECT_EQ(marked(L"Attack Move: &A", 'Q'), UnicodeString(L"Attack Move: &Q"));
	EXPECT_EQ(marked(L"Detonate Now! &N", 'D'), UnicodeString(L"Detonate Now! &D"));
	EXPECT_EQ(marked(L"Sell (&J)", 'S'), UnicodeString(L"Sell (&S)"));
	EXPECT_EQ(marked(L"\x0428\x0442\x044B\x043A [&B]", 'K'), UnicodeString(L"\x0428\x0442\x044B\x043A [&K]"));
	EXPECT_EQ(marked(L"Attack Move: &A ", 'q'), UnicodeString(L"Attack Move: &Q "));
	// None: the key goes with what names it.
	EXPECT_EQ(marked(L"Rally Point: &R", 0), UnicodeString(L"Rally Point"));
	EXPECT_EQ(marked(L"Detonate! &D", 0), UnicodeString(L"Detonate!"));
	EXPECT_EQ(marked(L"Sell (&J)", 0), UnicodeString(L"Sell"));
}

TEST(HotkeySchemesTest, KeyInTheText)
{
	// The game's own form: its mark goes, the scheme's letter is marked at the start of a word first.
	EXPECT_EQ(marked(L"&Attack Move", 'M'), UnicodeString(L"Attack &Move"));
	EXPECT_EQ(marked(L"&Attack Move", 'A'), UnicodeString(L"&Attack Move"));
	EXPECT_EQ(marked(L"Constr&uct Dozer", 'O'), UnicodeString(L"C&onstruct Dozer"));
	EXPECT_EQ(marked(L"Construct Dozer", 'd'), UnicodeString(L"Construct &Dozer"));
	// A letter the text does not have, as in a Cyrillic text, follows it.
	EXPECT_EQ(marked(L"&Build", 'X'), UnicodeString(L"Build (&X)"));
	EXPECT_EQ(marked(L"\x0410\x0442\x0430\x043A\x0430", 'A'), UnicodeString(L"\x0410\x0442\x0430\x043A\x0430 (&A)"));
	// None: only the mark goes.
	EXPECT_EQ(marked(L"&Attack Move", 0), UnicodeString(L"Attack Move"));
	EXPECT_EQ(marked(L"Attack Move", 0), UnicodeString(L"Attack Move"));
	// A '&' before a space is the sign, not a mark.
	EXPECT_EQ(marked(L"Anthrax & Radiation", 0), UnicodeString(L"Anthrax & Radiation"));
}

TEST(HotkeySchemesTest, PlayersOwnKeys)
{
	const HotkeyCustom custom = parseHotkeyCustom("1;CONTROLBAR:ConstructAmericaPowerPlant=q;controlbar:sell=;gui:x=7;bad;=A;controlbar:stop=!!");
	EXPECT_EQ(custom.base, HOTKEY_SCHEME_LEIKEZE_GRID);
	ASSERT_EQ(custom.keys.size(), 3u);
	EXPECT_EQ(custom.keys.at("controlbar:constructamericapowerplant"), 'Q');
	EXPECT_EQ(custom.keys.at("controlbar:sell"), 0);
	EXPECT_EQ(custom.keys.at("gui:x"), '7');
	// A scheme it cannot go over, or none at all: the game's own keys under the player's.
	EXPECT_EQ(parseHotkeyCustom("3;controlbar:sell=S").base, HOTKEY_SCHEME_STANDARD);
	EXPECT_EQ(parseHotkeyCustom("").keys.size(), 0u);
}
