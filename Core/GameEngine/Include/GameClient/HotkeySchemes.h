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

// TheSuperHackers @feature tedovichka 09/11/2026 The hotkey schemes of the control bar, which a player chooses in the
// settings of the lobby (Options.ini HotkeyScheme): the keys of the buttons as the game has them, or as the Leikeze Grid
// of Leikeze or the scheme of Legionnaire give them, both as GenPatcher ships them. The schemes hold the letters only
// (HotkeySchemes.inl, made by tools/hotkey-schemes/make_schemes.py); the texts stay the player's own, and TheGameText
// marks the scheme's key in each label of the control bar (textWithHotkey). Only what the player sees and presses
// changes: no logic, nothing of the CRC.
#pragma once

#include "Lib/BaseType.h"
#include "Common/UnicodeString.h"

#include <map>
#include <string>

enum HotkeyScheme CPP_11(: Int)
{
	HOTKEY_SCHEME_STANDARD,      ///< the keys of the game's own texts
	HOTKEY_SCHEME_LEIKEZE_GRID,  ///< Leikeze Grid, by Leikeze: a table for English, German and Russian texts
	HOTKEY_SCHEME_LEGIONNAIRE,   ///< by Legionnaire
	HOTKEY_SCHEME_CUSTOM,        ///< the player's own keys over one of the schemes above (the lobby's HotkeyCustom)
	HOTKEY_SCHEME_COUNT
};

/** A label of the control bar and its key in a scheme: a letter or a digit, 0 for none. */
struct HotkeySchemeKey
{
	const char *label;
	Char key;
};

/** The keys of a scheme for the texts of a language, as the game names it (GetRegistryLanguage), by label in the order of strcmp. */
struct HotkeySchemeTable
{
	Int scheme;
	const char *language;
	const HotkeySchemeKey *keys;
	Int count;
};

/** The table of a scheme for the texts of a language: the scheme's first, its English, for a language it has none for. Null for the standard keys. */
const HotkeySchemeTable *hotkeySchemeTable(Int scheme, const char *language);

/**
 * The key the table gives a label (in lower case): TRUE with the key, 0 for none, or FALSE when the table leaves the
 * label alone, as one not of the control bar. A label of a general's own button that the table does not have, like
 * controlbar:nuke_constructchinajetmig, takes the key of the button it stands for (controlbar:constructchinajetmig).
 */
Bool hotkeySchemeKey(const HotkeySchemeTable *table, const char *label, Char *key);

/**
 * A text of the control bar with the key of a scheme, 0 for none. A key the text names at its end, as the Community Patch
 * does ("Attack Move: &A") or GenPatcher ("Sell (&J)", "Sell [&J]"), takes the scheme's letter, or goes for none. Else
 * the text loses its own mark ("&Attack Move"), and the scheme's letter is marked where the text has it, at the start of
 * a word first ("Attack &Move"), or follows it: "Ataka (&M)". A '&' before a space is the sign itself and stays.
 */
UnicodeString textWithHotkey(const UnicodeString &text, Char key);

/** The player's own keys: the scheme they go over, and a key (0 for none) by label in lower case. */
struct HotkeyCustom
{
	Int base;
	std::map<std::string, Char> keys;
};

/**
 * The player's own keys as the lobby sends them (the setting HotkeyCustom): "<scheme>;<label>=<key>;...", the scheme
 * they go over (0, 1 or 2), then each label in lower case with its key, a letter or a digit, or nothing for none.
 * Anything else in it is left out.
 */
HotkeyCustom parseHotkeyCustom(const char *text);
