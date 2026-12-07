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

// The texts that Commanders Online shows in a match by itself, in the language of the game: the table of
// CommandersText.inl, which tools/commanders-text/make_texts.py writes from its texts.json.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/CommandersText.h"

#include "Common/Registry.h"

#include "CommandersText.inl"

namespace
{
	/** The column of the game's language in the table, as GetRegistryLanguage() names it; English for one it has not. */
	Int languageColumn()
	{
		static Int column = -1;
		if (column < 0)
		{
			column = 0;
			const AsciiString language = GetRegistryLanguage();
			const Int count = Int(sizeof(COMMANDERS_TEXT_LANGUAGES) / sizeof(COMMANDERS_TEXT_LANGUAGES[0]));
			for (Int i = 0; i < count; ++i)
			{
				if (language.compareNoCase(COMMANDERS_TEXT_LANGUAGES[i]) == 0)
				{
					column = i;
					break;
				}
			}
		}
		return column;
	}
}

const WideChar* commandersText(CommandersTextId id)
{
	if (id < 0 || id >= CT_COUNT)
		return L"";
	return COMMANDERS_TEXTS[id][languageColumn()];
}
