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

#include "PreRTS.h"
#include "GameLogic/Pathfinder/PathfindCellInfo.h"

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include <vector>
#endif

constexpr const UnsignedInt CELL_INFOS_TO_ALLOCATE = 30000;

PathfindCellInfo *PathfindCellInfo::s_infoArray = nullptr;
PathfindCellInfo *PathfindCellInfo::s_firstFree = nullptr;
Int PathfindCellInfo::s_infoCount = CELL_INFOS_TO_ALLOCATE;	///< All cells, the first array and the added ones
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
UnsignedInt PathfindCellInfo::s_exhausted = 0;
Int PathfindCellInfo::s_growthLimit = 0;
Int PathfindCellInfo::s_searchLimit = 0;
Int PathfindCellInfo::s_searchBase = 0;
Int PathfindCellInfo::s_inUse = 0;

/// The cells added beyond the first array. Cells never move, so the ones in use stay valid.
static std::vector<PathfindCellInfo *> s_extraArrays;
static std::vector<Int> s_extraCounts;

// TheSuperHackers @performance tedovichka 01/11/2026 Searches take tens of thousands of infos a
// frame from a pool of hundreds of thousands, in an order that the units, which keep taking and
// giving back the infos of the cells they stand on, scramble. Each info taken was a miss of the
// cache, and the next free one was known only from it. The free infos are a stack of pointers now,
// the same infos in the same order as the list was (m_pathParent still links them, so that a free
// info holds the same bytes), and the info a few places down the stack is fetched in advance. The
// infos are 64 bytes, each on a line of its own.
static std::vector<PathfindCellInfo *> s_freeStack;	///< The free infos, the next one to hand out last
static std::vector<char *> s_infoBlocks;							///< The memory of each array of infos, by its first info
enum { CELL_INFO_ALIGNMENT = 64, CELL_INFO_PREFETCH = 6 };
#if defined(_M_X64) || defined(__x86_64__)
static_assert(sizeof(PathfindCellInfo) == CELL_INFO_ALIGNMENT, "One info, one line of the cache");
#endif

PathfindCellInfo *PathfindCellInfo::newInfos(Int count)
{
	char *block = MSGNEW("PathfindCellInfo") char[sizeof(PathfindCellInfo) * count + CELL_INFO_ALIGNMENT - 1];	// pool[]ify
	PathfindCellInfo *infos = reinterpret_cast<PathfindCellInfo *>((reinterpret_cast<uintptr_t>(block) + CELL_INFO_ALIGNMENT - 1)
		& ~static_cast<uintptr_t>(CELL_INFO_ALIGNMENT - 1));
	s_infoBlocks.push_back(block);
	s_infoBlocks.push_back(reinterpret_cast<char *>(infos));
	return infos;
}

void PathfindCellInfo::deleteInfos(PathfindCellInfo *infos)
{
	for (size_t b = 0; b < s_infoBlocks.size(); b += 2) {
		if (s_infoBlocks[b + 1] == reinterpret_cast<char *>(infos)) {
			delete[] s_infoBlocks[b];
			s_infoBlocks.erase(s_infoBlocks.begin() + b, s_infoBlocks.begin() + b + 2);
			return;
		}
	}
	DEBUG_CRASH(("Not an array of infos."));
}

Bool PathfindCellInfo::grow()
{
	if (s_infoArray == nullptr || s_infoCount >= s_growthLimit)
		return FALSE;
	const Int count = MIN((Int)CELL_INFOS_TO_ALLOCATE, s_growthLimit - s_infoCount);
	PathfindCellInfo *cells = newInfos(count);
	PathfindCellInfo *const firstFree = s_freeStack.empty() ? nullptr : s_freeStack.back();
	for (Int i = 0; i < count; ++i) {
		cells[i].m_pathParent = i + 1 < count ? &cells[i + 1] : firstFree;
		cells[i].m_isFree = true;
	}
	// cells[0] on top, as the head of the list it was.
	s_freeStack.reserve(s_infoCount + count);
	for (Int i = count - 1; i >= 0; --i)
		s_freeStack.push_back(&cells[i]);
	s_extraArrays.push_back(cells);
	s_extraCounts.push_back(count);
	s_infoCount += count;
	return TRUE;
}

Int PathfindCellInfo::countInUse()
{
	return s_inUse;
}

UnsignedInt PathfindCellInfo::takeExhaustedCount()
{
	const UnsignedInt count = s_exhausted;
	s_exhausted = 0;
	return count;
}
#endif

#if RETAIL_COMPATIBLE_PATHFINDING
void PathfindCellInfo::forceCleanPathFindCellInfos()
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	for (size_t a = 0; a < s_extraArrays.size(); ++a) {
		for (Int i = 0; i < s_extraCounts[a]; ++i) {
			s_extraArrays[a][i].m_nextOpen = nullptr;
			s_extraArrays[a][i].m_prevOpen = nullptr;
			s_extraArrays[a][i].m_open = FALSE;
			s_extraArrays[a][i].m_closed = FALSE;
		}
	}
	const Int firstCount = (Int)CELL_INFOS_TO_ALLOCATE;
#else
	const Int firstCount = s_infoCount;
#endif
	for (Int i = 0; i < firstCount - 1; i++) {
		s_infoArray[i].m_nextOpen = nullptr;
		s_infoArray[i].m_prevOpen = nullptr;
		s_infoArray[i].m_open = FALSE;
		s_infoArray[i].m_closed = FALSE;
	}
}
#endif

/**
 * Allocates a pool of pathfind cell infos.
 */
void PathfindCellInfo::allocateCellInfos()
{
	releaseCellInfos();
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	s_infoArray = newInfos(s_infoCount);
	s_inUse = 0;
	s_searchBase = 0;
#else
	s_infoArray = MSGNEW("PathfindCellInfo") PathfindCellInfo[s_infoCount];	// pool[]ify
#endif
	s_infoArray[s_infoCount-1].m_pathParent = nullptr;
	s_infoArray[s_infoCount-1].m_isFree = true;
	s_firstFree = s_infoArray;
	for (Int i=0; i<s_infoCount-1; i++) {
		s_infoArray[i].m_pathParent = &s_infoArray[i+1];
		s_infoArray[i].m_isFree = true;
	}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	s_firstFree = nullptr;	// s_freeStack instead
	s_freeStack.clear();
	s_freeStack.reserve(s_infoCount);
	for (Int i = s_infoCount - 1; i >= 0; --i)
		s_freeStack.push_back(&s_infoArray[i]);
#endif
}

/**
 * Releases a pool of pathfind cell infos.
 */
void PathfindCellInfo::releaseCellInfos()
{
	if (s_infoArray==nullptr) {
		return; // haven't allocated any yet.
	}
	Int count=0;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	count = (Int)s_freeStack.size();
	s_freeStack.clear();
#endif
	while (s_firstFree) {
		count++;
		DEBUG_ASSERTCRASH(s_firstFree->m_isFree, ("Should be freed."));
		s_firstFree = s_firstFree->m_pathParent;
	}
	DEBUG_ASSERTCRASH(count==s_infoCount, ("Error - Allocated cellinfos."));
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	deleteInfos(s_infoArray);
#else
	delete[] s_infoArray;
#endif
	s_infoArray = nullptr;
	s_firstFree = nullptr;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	for (size_t a = 0; a < s_extraArrays.size(); ++a)
		deleteInfos(s_extraArrays[a]);
	s_extraArrays.clear();
	s_extraCounts.clear();
	s_infoCount = CELL_INFOS_TO_ALLOCATE;
#endif
}

/**
 * Gets a pathfindcellinfo.
 */
PathfindCellInfo *PathfindCellInfo::getACellInfo(PathfindCell *cell,const ICoord2D &pos)
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (s_searchLimit > 0 && s_inUse - s_searchBase >= s_searchLimit)
	{
		++s_exhausted;
		return nullptr;
	}
	if (s_freeStack.empty() && !grow())
		++s_exhausted;
	if (s_freeStack.empty())
		return nullptr;
	++s_inUse;
	PathfindCellInfo *info = s_freeStack.back();
	s_freeStack.pop_back();
#if defined(__GNUC__) || defined(__clang__)
	const size_t freeCount = s_freeStack.size();
	if (freeCount >= CELL_INFO_PREFETCH)
		__builtin_prefetch(s_freeStack[freeCount - CELL_INFO_PREFETCH], 1, 3);
#endif
	{
		DEBUG_ASSERTCRASH(info->m_isFree, ("Should be freed."));
		DEBUG_ASSERTCRASH(pos.x == (Short)pos.x && pos.y == (Short)pos.y, ("Cell coordinates beyond 16 bits."));
		info->m_isFree = false;  // Just allocated it.
		info->m_cell = cell;
		info->m_pos.x = (Short)pos.x;
		info->m_pos.y = (Short)pos.y;
#else
	PathfindCellInfo *info = s_firstFree;
	if (s_firstFree) {
		DEBUG_ASSERTCRASH(s_firstFree->m_isFree, ("Should be freed."));
		s_firstFree = s_firstFree->m_pathParent;
		info->m_isFree = false;  // Just allocated it.
		info->m_cell = cell;
		info->m_pos = pos;
#endif

		info->m_nextOpen = nullptr;
		info->m_prevOpen = nullptr;
		info->m_pathParent = nullptr;
		info->m_costSoFar = 0;
		info->m_totalCost = 0;
#if !RETAIL_COMPATIBLE_PATHFINDING
		info->m_openCost = 0;
#endif
		info->m_open = 0;
		info->m_closed = 0;
		info->m_obstacleID = INVALID_ID;
		info->m_goalUnitID = INVALID_ID;
		info->m_posUnitID = INVALID_ID;
		info->m_goalAircraftID = INVALID_ID;
		info->m_obstacleIsFence = false;
		info->m_obstacleIsTransparent = false;
		info->m_blockedByAlly = false;
	}
	return info;
}

/**
 * Returns a pathfindcellinfo.
 */
void PathfindCellInfo::releaseACellInfo(PathfindCellInfo *theInfo)
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	--s_inUse;
#endif
	DEBUG_ASSERTCRASH(!theInfo->m_isFree, ("Shouldn't be free."));
	//@ todo -fix this assert on usa04.  jba.
	//DEBUG_ASSERTCRASH(theInfo->m_obstacleID==0, ("Shouldn't be obstacle."));
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	theInfo->m_pathParent = s_freeStack.empty() ? nullptr : s_freeStack.back();
	theInfo->m_isFree = true;
	s_freeStack.push_back(theInfo);
#else
	theInfo->m_pathParent = s_firstFree;
	s_firstFree = theInfo;
	s_firstFree->m_isFree = true;
#endif
}
