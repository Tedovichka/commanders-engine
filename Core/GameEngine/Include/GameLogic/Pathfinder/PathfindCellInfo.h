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

class PathfindCellInfo
{
	friend class PathfindCell;
#if !RETAIL_COMPATIBLE_PATHFINDING
	friend class PathfindOpenListIndex;
#endif
public:
#if RETAIL_COMPATIBLE_PATHFINDING
	static void forceCleanPathFindCellInfos();
#endif
	static void allocateCellInfos();
	static void releaseCellInfos();

	static PathfindCellInfo * getACellInfo(PathfindCell *cell, const ICoord2D &pos);
	static void releaseACellInfo(PathfindCellInfo *theInfo);

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// TheSuperHackers @bugfix tedovichka 01/11/2026 Every ground unit holds the cells it stands on and its goal,
	/// and searches take the rest. With thousands of units the 30000 of the pool ran out, every search failed and no
	/// unit could move, the "too many units" freeze of the game. With a limit above the pool, it grows in steps up to
	/// that many cells whenever it runs out. 0 keeps it fixed. Takes effect at the next allocation.
	static void setGrowthLimit(Int limit) { s_growthLimit = limit; }
	/// The pool used to bound each search too. When it grows, one search may still take at most
	/// this many cells beyond those held at the start of the frame, or it fails, so a hopeless
	/// search cannot walk the whole map. 0 for no bound.
	static void setSearchLimit(Int limit) { s_searchLimit = limit; }
	/// Called once per frame before the searches: the cells in use now are the ones the units hold.
	static void beginFrame() { s_searchBase = s_inUse; }
	/// Searches that ran out of cells since the last call.
	static UnsignedInt takeExhaustedCount();
	/// Cells held now: every ground unit holds the cells it stands on and its goal, searches the rest.
	static Int countInUse();
	static Int getCellInfoCount() { return s_infoCount; }
#endif

protected:
	static PathfindCellInfo *s_infoArray;
	static PathfindCellInfo *s_firstFree;							///<
	static Int s_infoCount;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	static PathfindCellInfo *newInfos(Int count);
	static void deleteInfos(PathfindCellInfo *infos);
	static UnsignedInt s_exhausted;
	static Int s_growthLimit;
	static Int s_searchLimit;
	static Int s_searchBase;
	static Int s_inUse;
	static Bool grow();
#endif


	PathfindCellInfo *m_nextOpen, *m_prevOpen;						///< for A* "open" list, shared by closed list

	PathfindCellInfo *m_pathParent;												///< "parent" cell from pathfinder
	PathfindCell *m_cell;															///< Cell this info belongs to currently.

	UnsignedShort m_totalCost, m_costSoFar;	///< cost estimates for A* search
#if !RETAIL_COMPATIBLE_PATHFINDING
	UnsignedShort m_openCost;	///< m_totalCost when the cell went on the open list, which PathfindOpenListIndex files it under
#endif

	/// have to include cell's coordinates, since cells are often accessed via pointer only
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @performance tedovichka 01/11/2026 The coordinates of a cell fit 16 bits, read as
	// Int or UnsignedShort as before: the info takes 64 bytes, one line of the cache, not two.
	struct CellPos { Short x, y; };
	CellPos m_pos;
#else
	ICoord2D m_pos;
#endif

	ObjectID m_goalUnitID; ///< The objectID of the ground unit whose goal this is.
	ObjectID m_posUnitID;  ///< The objectID of the ground unit that is occupying this cell.
	ObjectID m_goalAircraftID; ///< The objectID of the aircraft whose goal this is.

	ObjectID m_obstacleID;	///< the object ID who overlaps this cell

	UnsignedInt m_isFree:1;
	UnsignedInt m_blockedByAlly:1;///< True if this cell is blocked by an allied unit.
	UnsignedInt m_obstacleIsFence:1;///< True if occupied by a fence.
	UnsignedInt m_obstacleIsTransparent:1;///< True if obstacle is transparent (undefined if obstacleid is invalid)
	/// @todo Do we need both mark values in this cell?  Can't store a single value and compare it?
	UnsignedInt m_open:1;													///< place for marking this cell as on the open list
	UnsignedInt m_closed:1;												///< place for marking this cell as on the closed list
};
