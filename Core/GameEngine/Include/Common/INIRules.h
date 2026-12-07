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

// TheSuperHackers @compat tedovichka 04/11/2026 Rules of reading the INI files of the game. A header of its own,
// without the engine, for the unit tests (Tests/Google/Core/GameEngine/Common/INIRulesTest.cpp).

#pragma once

/// The place of a name in a list that ends with null, compared without case as INI::scanIndexList does (stricmp, the
/// names being ASCII), or -1 when the list has no such name.
inline int iniFindName(const char* const* names, const char* token)
{
	if (names == nullptr || token == nullptr)
		return -1;
	for (int i = 0; names[i] != nullptr; ++i)
	{
		const char* a = names[i];
		const char* b = token;
		while (*a != '\0' && *b != '\0')
		{
			const char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a - 'A' + 'a') : *a;
			const char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b - 'A' + 'a') : *b;
			if (ca != cb)
				break;
			++a;
			++b;
		}
		if (*a == '\0' && *b == '\0')
			return i;
	}
	return -1;
}
