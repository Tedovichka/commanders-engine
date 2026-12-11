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

// The Tedovichka Patch: the Community Patch with more commands, a game of its own (games.json: tedovichka-patch).
// Its archive has Data/TedovichkaPatch.txt (tools/tedovichka-patch/build-overlay.py), which the game server and the
// clients both see: what only this game does asks for it. The archives of a mod load after GameData.ini, so the mark
// cannot be a field of GameData.

#pragma once

#include "Common/FileSystem.h"

/// Whether the game of this match is the Tedovichka Patch. The archives of a process are those of its one game, so the
/// answer is kept once the file system has them; the selection asks it for every object it looks at.
inline Bool IsTedovichkaPatch()
{
	static Int known = -1;
	if (known < 0 && TheFileSystem != nullptr)
		known = TheFileSystem->doesFileExist("Data\\TedovichkaPatch.txt") ? 1 : 0;
	return known == 1;
}
