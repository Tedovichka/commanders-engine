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

// TheSuperHackers @bugfix tedovichka 29/12/2026 What a player knows of the map, as the server sends it to his client in rows
// of cells (ENGINE_EVENT_EXPLORED), and how the client takes it: on its own, so that a test can run both against a model of
// the shroud (Tests/Google/Core/Libraries/NetAuthority/NetAuthorityExploredTest.cpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ByteStream.h"

namespace NetAuthority
{

enum ExploredCell : uint8_t
{
	EXPLORED_CELL_NOT = 0,   ///< The player never saw it: the black shroud
	EXPLORED_CELL_SEEN = 1,  ///< He saw it, or something showed it to him: the fog of war, but where his units look
	EXPLORED_CELL_SHOWN = 2  ///< He sees it for good, with nobody there, like the whole map that a script reveals permanently
};

/// The most cells of one event: a cell takes a byte at worst, and an event 4096 bytes with what comes before the cells.
const size_t MAX_EXPLORED_CELLS = 4000;

/// Some rows of the cells of the partition of the map, all cells of each.
struct ExploredRows
{
	uint32_t boundary = 0;   ///< The border of the map in use, whose cells these are
	uint32_t width = 0;      ///< The cells of a row
	uint32_t firstRow = 0;
	std::vector<uint8_t> cells; ///< ExploredCell of each cell, row by row
};

/// The cells go as runs: how many cells, and what each of them is.
inline void writeExploredRows(ByteWriter& writer, const ExploredRows& rows)
{
	writer.writeVarU64(rows.boundary);
	writer.writeVarU64(rows.width);
	writer.writeVarU64(rows.firstRow);
	writer.writeVarU64(rows.cells.size());
	for (size_t i = 0; i < rows.cells.size();)
	{
		size_t end = i + 1;
		while (end < rows.cells.size() && rows.cells[end] == rows.cells[i])
			++end;
		writer.writeVarU64((static_cast<uint64_t>(end - i) << 2) | rows.cells[i]);
		i = end;
	}
}

/// False for what no writer makes: rows cut short, more cells than an event has, a run past the end.
inline bool readExploredRows(ByteReader& reader, ExploredRows& out)
{
	ExploredRows result;
	uint32_t count;
	if (!reader.readVarU32(result.boundary) || !reader.readVarU32(result.width) || !reader.readVarU32(result.firstRow) || !reader.readVarU32(count))
		return false;
	if (result.width == 0 || count == 0 || count > MAX_EXPLORED_CELLS || count % result.width != 0)
		return false;
	result.cells.reserve(count);
	while (result.cells.size() < count)
	{
		uint32_t run;
		if (!reader.readVarU32(run))
			return false;
		const uint32_t length = run >> 2;
		const uint8_t cell = static_cast<uint8_t>(run & 3);
		if (length == 0 || length > count - result.cells.size() || cell > EXPLORED_CELL_SHOWN)
			return false;
		result.cells.insert(result.cells.end(), length, cell);
	}
	out.boundary = result.boundary;
	out.width = result.width;
	out.firstRow = result.firstRow;
	out.cells.swap(result.cells);
	return true;
}

/// Brings the shroud of the client to what the rows say. known is what the server said of each cell of the map before, row by
/// row: only a cell that changed is touched, so what the units of the client see for themselves stays theirs. World is the
/// shroud of the client's own player, with
///   explore(cell)   the shroud goes from it, the fog stays, unless a unit looks at it
///   show(cell)      it is seen from now on, until hide()
///   hide(cell)      it is not seen any more for what show() did
///   cover(cell)     the shroud is back over it, unless a unit looks at it
///   isExplored(cell) it is not in the shroud
/// Returns how many cells changed. Rows that are not on the map change nothing.
template <class World>
size_t applyExploredRows(World& world, std::vector<uint8_t>& known, const ExploredRows& rows)
{
	const size_t first = static_cast<size_t>(rows.firstRow) * rows.width;
	if (first > known.size() || rows.cells.size() > known.size() - first)
		return 0;
	size_t changed = 0;
	for (size_t i = 0; i < rows.cells.size(); ++i)
	{
		const size_t cell = first + i;
		const uint8_t was = known[cell];
		const uint8_t now = rows.cells[i];
		if (now == was)
			continue;
		if (now == EXPLORED_CELL_SHOWN)
			world.show(cell);
		else
		{
			if (was == EXPLORED_CELL_SHOWN)
				world.hide(cell);
			if (now == EXPLORED_CELL_NOT)
				world.cover(cell);
			else if (was == EXPLORED_CELL_NOT)
				world.explore(cell);
		}
		known[cell] = now;
		++changed;
	}
	return changed;
}

/// What to take as known before the first rows: the map as the start of the game left it to the client. The start explores
/// the whole map for a player where the game's data say so, and the server's may be in the shroud since.
template <class World>
void startExplored(const World& world, size_t cells, std::vector<uint8_t>& known)
{
	known.resize(cells);
	for (size_t cell = 0; cell < cells; ++cell)
		known[cell] = world.isExplored(cell) ? EXPLORED_CELL_SEEN : EXPLORED_CELL_NOT;
}

} // namespace NetAuthority
