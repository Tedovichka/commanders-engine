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

// The hotkey schemes of the control bar (GameClient/HotkeySchemes.h): the tables of HotkeySchemes.inl, and the key of a
// scheme marked in a text of the player.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/HotkeySchemes.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "HotkeySchemes.inl"

namespace
{
	// TheSuperHackers @bugfix tedovichka 14/11/2026 A text as a vector, not std::basic_string<WideChar>: the browser port
	// builds with -fshort-wchar (a wchar_t of 2 bytes, as on Windows), while libc++ has the members of std::wstring
	// compiled in its library for its wchar_t of 4 bytes. The inline parts made a buffer for 2-byte characters, the
	// library's insert and erase wrote 4-byte ones past it, over the header of the next block of the memory pool, and
	// the engine stopped at the next change of the hotkey scheme ("Out of bounds memory access" at the gate of an iPad,
	// 10 and 14 Nov 2026). A vector has no members compiled in the library.
	typedef std::vector<WideChar> Text;
	const size_t NPOS = static_cast<size_t>(-1);

	UnicodeString toUnicode(const Text &text)
	{
		return text.empty() ? UnicodeString() : UnicodeString(&text[0], static_cast<int>(text.size()));
	}

	/** The prefixes of the labels of a general's own buttons: controlbar:<prefix>_<the button they stand for>. */
	const char *const GENERAL_PREFIXES[] = { "airf_", "boss_", "chem_", "demo_", "infa_", "lazr_", "nuke_", "slth_", "supw_", "tank_" };

	const char CONTROL_BAR[] = "controlbar:";

	int compareKey(const void *label, const void *entry)
	{
		return std::strcmp(static_cast<const char *>(label), static_cast<const HotkeySchemeKey *>(entry)->label);
	}

	const HotkeySchemeKey *find(const HotkeySchemeTable *table, const char *label)
	{
		return static_cast<const HotkeySchemeKey *>(std::bsearch(label, table->keys, table->count, sizeof(HotkeySchemeKey), compareKey));
	}

	Bool isLatinLetter(WideChar c)
	{
		return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
	}

	WideChar upper(WideChar c)
	{
		return c >= L'a' && c <= L'z' ? WideChar(c - L'a' + L'A') : c;
	}

	/** The '&' that marks the key of a text, or npos: one before a space or another '&' is the sign itself. */
	size_t markOf(const Text &text)
	{
		for (size_t i = 0; i + 1 < text.size(); ++i)
		{
			if (text[i] == L'&' && text[i + 1] != L' ' && text[i + 1] != L'&')
				return i;
		}
		return NPOS;
	}

	/** Where the text has the letter: at the start of a word first, else anywhere; npos when nowhere. */
	size_t letterIn(const Text &text, WideChar key)
	{
		size_t anywhere = NPOS;
		for (size_t i = 0; i < text.size(); ++i)
		{
			if (upper(text[i]) != key)
				continue;
			if (i == 0 || !isLatinLetter(text[i - 1]))
				return i;
			if (anywhere == NPOS)
				anywhere = i;
		}
		return anywhere;
	}
}

const HotkeySchemeTable *hotkeySchemeTable(Int scheme, const char *language)
{
	const HotkeySchemeTable *first = nullptr;
	for (size_t i = 0; i < ARRAY_SIZE(HOTKEY_SCHEME_TABLES); ++i)
	{
		const HotkeySchemeTable &table = HOTKEY_SCHEME_TABLES[i];
		if (table.scheme != scheme)
			continue;
		if (first == nullptr)
			first = &table;
		if (language != nullptr && stricmp(table.language, language) == 0)
			return &table;
	}
	return first;
}

Bool hotkeySchemeKey(const HotkeySchemeTable *table, const char *label, Char *key)
{
	if (table == nullptr || std::strncmp(label, CONTROL_BAR, sizeof(CONTROL_BAR) - 1) != 0)
		return FALSE;
	const HotkeySchemeKey *found = find(table, label);
	if (found == nullptr)
	{
		const char *button = label + sizeof(CONTROL_BAR) - 1;
		for (size_t i = 0; i < ARRAY_SIZE(GENERAL_PREFIXES) && found == nullptr; ++i)
		{
			const size_t length = std::strlen(GENERAL_PREFIXES[i]);
			if (std::strncmp(button, GENERAL_PREFIXES[i], length) == 0)
			{
				std::string plain(CONTROL_BAR);
				plain += button + length;
				found = find(table, plain.c_str());
			}
		}
	}
	if (found == nullptr)
		return FALSE;
	*key = found->key;
	return TRUE;
}

UnicodeString textWithHotkey(const UnicodeString &original, Char key)
{
	const WideChar *source = original.str();
	Text text(source, source + original.getLength());
	const WideChar letter = upper(WideChar(key));
	const size_t mark = markOf(text);
	if (mark != NPOS)
	{
		// The end of the text, past any spaces after it.
		size_t end = text.size();
		while (end > 0 && text[end - 1] == L' ')
			--end;
		// The key named apart at the end: " &X", " (&X)" or " [&X]".
		size_t apart = NPOS;
		if (mark + 2 == end && mark >= 1 && text[mark - 1] == L' ')
			apart = mark - 1;
		else if (mark + 3 == end && mark >= 2 && text[mark - 2] == L' '
			&& ((text[mark - 1] == L'(' && text[mark + 2] == L')') || (text[mark - 1] == L'[' && text[mark + 2] == L']')))
			apart = mark - 2;
		if (apart != NPOS)
		{
			if (key != 0)
			{
				text[mark + 1] = letter;
			}
			else
			{
				// "Rally Point: &R" without its key is "Rally Point", "Detonate! &D" is "Detonate!".
				text.erase(text.begin() + apart, text.end());
				if (!text.empty() && text.back() == L':')
					text.pop_back();
			}
			return toUnicode(text);
		}
		text.erase(text.begin() + mark);
	}
	if (key != 0)
	{
		const size_t at = letterIn(text, letter);
		if (at != NPOS)
		{
			text.insert(text.begin() + at, L'&');
		}
		else
		{
			const WideChar named[] = { L' ', L'(', L'&', letter, L')' };
			text.insert(text.end(), named, named + ARRAY_SIZE(named));
		}
	}
	return toUnicode(text);
}

HotkeyCustom parseHotkeyCustom(const char *text)
{
	HotkeyCustom custom;
	custom.base = HOTKEY_SCHEME_STANDARD;
	const std::string all(text != nullptr ? text : "");
	size_t start = 0;
	for (Bool first = TRUE; start <= all.size(); first = FALSE)
	{
		size_t end = all.find(';', start);
		if (end == std::string::npos)
			end = all.size();
		const std::string part = all.substr(start, end - start);
		start = end + 1;
		if (first)
		{
			const Int base = std::atoi(part.c_str());
			custom.base = base > HOTKEY_SCHEME_STANDARD && base < HOTKEY_SCHEME_CUSTOM ? base : HOTKEY_SCHEME_STANDARD;
			continue;
		}
		const size_t equals = part.find('=');
		if (equals == std::string::npos || equals == 0)
			continue;
		std::string label = part.substr(0, equals);
		for (size_t i = 0; i < label.size(); ++i)
			label[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(label[i])));
		const std::string key = part.substr(equals + 1);
		if (key.empty())
			custom.keys[label] = 0;
		else if (key.size() == 1 && std::isalnum(static_cast<unsigned char>(key[0])))
			custom.keys[label] = static_cast<Char>(std::toupper(static_cast<unsigned char>(key[0])));
	}
	return custom;
}
