/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

#pragma once

class PathfindCell;
class PathfindCellInfo;

#if !RETAIL_COMPATIBLE_PATHFINDING
// TheSuperHackers @performance tedovichka 01/11/2026 The open list of A* is sorted by cost, a new cell
// after every cell of the same cost, and finding its place walked the list: on the long searches of
// big games, thousands of cells for every cell put on it. The costs are 16 bit, so the index keeps the
// last cell of each cost, and three levels of bits the costs that have cells: the place of a new cell,
// after the last cell of the highest cost not above its own, takes a few bit operations. The list
// itself stays as it was, cell for cell.
class PathfindOpenListIndex
{
public:
	PathfindOpenListIndex();

	/// The last cell of the list whose cost is not above this one; null if there is none.
	PathfindCellInfo* findLastNotAbove(UnsignedShort cost) const;
	/// The cell went on the list after every cell of its cost.
	void add(PathfindCellInfo* info, UnsignedShort cost);
	/// The cell leaves the list. Its m_prevOpen is still the cell before it.
	void remove(PathfindCellInfo* info, UnsignedShort cost);
	void clear();

private:
	enum { COSTS = 65536, WORDS = COSTS / 32, SUMMARY_WORDS = WORDS / 32, TOP_WORDS = SUMMARY_WORDS / 32 };

	PathfindCellInfo* m_last[COSTS];
	UnsignedInt m_bits[WORDS];               ///< costs with cells
	UnsignedInt m_summary[SUMMARY_WORDS];    ///< words of m_bits that are not zero
	UnsignedInt m_top[TOP_WORDS];            ///< words of m_summary that are not zero
};
#endif

// TheSuperHackers @info The PathfindCellList class acts as a new management class for the pathfindcell open and closed lists
class PathfindCellList
{
	friend class PathfindCell;

public:
#if RETAIL_COMPATIBLE_PATHFINDING
	PathfindCellList() : m_head(nullptr), m_tail(nullptr) {}
	void reset(PathfindCell* newHead = nullptr) { m_head = newHead; m_tail = nullptr; }
#else
	PathfindCellList() : m_head(nullptr), m_tail(nullptr), m_index(nullptr) {}
	~PathfindCellList();
	void reset() { m_head = nullptr; m_tail = nullptr; if (m_index) m_index->clear(); }
	/// The open list sorts its cells with an index.
	void useIndex();
#endif

	PathfindCell* getHead() const { return m_head; }

	Bool empty() const { return m_head == nullptr; }

	Bool canReverseSort(PathfindCell& currentCell) const;

private:
	PathfindCell* m_head;
	PathfindCell* m_tail;
#if !RETAIL_COMPATIBLE_PATHFINDING
	PathfindOpenListIndex* m_index;

	PathfindCellList(const PathfindCellList&);
	PathfindCellList& operator=(const PathfindCellList&);
#endif
};
