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
#include "GameLogic/Pathfinder/PathfindCell.h"
#include "GameLogic/Pathfinder/PathfindConstants.h"
#include "GameLogic/Pathfinder/PathfindLayer.h"
#include "GameLogic/Pathfinder/PathfindZoneManager.h"
#include "Common/LogicTrace.h"
#include "GameLogic/Pathfinder/ZoneBlock.h"
#include "GameLogic/TerrainLogic.h"

#include <vector>

namespace
{

// TheSuperHackers @performance tedovichka 02/11/2026 A merge of two zones relabels a table of zones: every
// entry that holds one of the two zones then holds the final one (ZoneBlock::resolveZones). Over the whole
// map that rewrote thousands of entries for each of thousands of merges, the long frames of a zone
// recalculation. This keeps the same table as a forest of its values instead: a relabelled value points to
// the value it became, an entry holds the value at the end of its chain. Every read gives what the table
// would hold at that moment, whatever the merges, and finish() writes the same table.
class ZoneRelabeler
{
public:
	ZoneRelabeler() : m_zones(nullptr), m_count(0) {}

	void begin(zoneStorageType* zones, Int count)
	{
		m_zones = zones;
		m_count = count;
		m_next.resize(count > 0 ? count : 1);
		for (Int v = 0; v < count; ++v)
			m_next[v] = (zoneStorageType)v;
	}

	/// zones[index] as the relabelled table holds it now.
	zoneStorageType get(Int index) { return resolve(m_zones[index]); }

	/// As relabelZones over the table: entries that hold first or second now hold to.
	void relabel(zoneStorageType first, zoneStorageType second, zoneStorageType to)
	{
		if (first != to)
			m_next[first] = to;
		if (second != to)
			m_next[second] = to;
	}

	void finish()
	{
		for (Int i = 0; i < m_count; ++i)
			m_zones[i] = resolve(m_zones[i]);
	}

private:
	zoneStorageType resolve(zoneStorageType value)
	{
		zoneStorageType root = value;
		while (m_next[root] != root)
			root = m_next[root];
		while (m_next[value] != root)
		{
			const zoneStorageType next = m_next[value];
			m_next[value] = root;
			value = next;
		}
		return root;
	}

	zoneStorageType* m_zones;
	Int m_count;
	std::vector<zoneStorageType> m_next;
};

// ZoneBlock::resolveZones on a relabelled table.
void resolveZones(Int srcZone, Int targetZone, ZoneRelabeler& zones)
{
	srcZone = zones.get(srcZone);
	targetZone = zones.get(targetZone);
	zoneStorageType finalZone;
	if (targetZone < srcZone)
		finalZone = zones.get(targetZone);
	else
		finalZone = zones.get(srcZone);
	zones.relabel((zoneStorageType)targetZone, (zoneStorageType)srcZone, finalZone);
}

// ZoneBlock::applyZone on a relabelled table.
void applyZone(PathfindCell& targetCell, const PathfindCell& sourceCell, ZoneRelabeler& zones)
{
	DEBUG_ASSERTCRASH(sourceCell.getZone() != 0, ("Unset source zone."));
	const Int srcZone = zones.get(sourceCell.getZone());
	const Int targetZone = zones.get(targetCell.getZone());
	if (targetZone == 0)
	{
		targetCell.setZone(srcZone);
		return;
	}
	if (targetZone == srcZone)
		return; // already match.
	resolveZones(srcZone, targetZone, zones);
}

// ZoneBlock::flattenZones, its second loop on a relabelled table.
void flattenZones(zoneStorageType* zoneArray, const zoneStorageType* zoneHierarchical, Int sizeOfZones, ZoneRelabeler& zones)
{
	Int i;
	for (i = 0; i < sizeOfZones; i++)
	{
		Int zone1 = zoneArray[i];
		Int zone2 = zoneHierarchical[zone1];
		zone1 = zoneArray[zone2];
		zone2 = zoneHierarchical[zone1];
		zoneArray[i] = zone2;
	}
	zones.begin(zoneArray, sizeOfZones);
	for (i = 0; i < sizeOfZones; i++)
	{
		const Int zone1 = zones.get(i);
		const Int zone2 = zoneHierarchical[i];
		if (zone1 != zone2)
			resolveZones(zone1, zone2, zones);
	}
	zones.finish();
}

} // namespace

PathfindZoneManager::PathfindZoneManager() : m_maxZone(0),
m_nextFrameToCalculateZones(0),
m_groundCliffZones(nullptr),
m_groundWaterZones(nullptr),
m_groundRubbleZones(nullptr),
m_terrainZones(nullptr),
m_crusherZones(nullptr),
m_hierarchicalZones(nullptr),
m_blockOfZoneBlocks(nullptr),
m_zoneBlocks(nullptr),
m_zonesAllocated(0)
{
	m_zoneBlockExtent.x = 0;
	m_zoneBlockExtent.y = 0;
}

PathfindZoneManager::~PathfindZoneManager()
{
	freeZones();
	freeBlocks();
}

void PathfindZoneManager::freeZones()
{
	delete [] m_groundCliffZones;
	m_groundCliffZones = nullptr;

	delete [] m_groundWaterZones;
	m_groundWaterZones = nullptr;

	delete [] m_groundRubbleZones;
	m_groundRubbleZones = nullptr;

	delete [] m_terrainZones;
	m_terrainZones = nullptr;

	delete [] m_crusherZones;
	m_crusherZones = nullptr;

	delete [] m_hierarchicalZones;
	m_hierarchicalZones = nullptr;

	m_zonesAllocated = 0;
}

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
void PathfindZoneManager::friend_getState(std::vector<UnsignedInt>& out) const
{
	out.push_back(static_cast<UnsignedInt>(m_zoneBlockExtent.x));
	out.push_back(static_cast<UnsignedInt>(m_zoneBlockExtent.y));
	out.push_back(m_maxZone);
	out.push_back(m_nextFrameToCalculateZones);
	out.push_back(static_cast<UnsignedInt>(m_lastZoneCount));
	const Bool tables = m_groundCliffZones != nullptr;
	out.push_back(tables ? static_cast<UnsignedInt>(m_zonesAllocated) : 0);
	if (tables)
	{
		const zoneStorageType *all[6] = { m_groundCliffZones, m_groundWaterZones, m_groundRubbleZones, m_terrainZones, m_crusherZones, m_hierarchicalZones };
		for (Int t = 0; t < 6; ++t)
			for (Int i = 0; i < static_cast<Int>(m_zonesAllocated); ++i)
				out.push_back(all[t][i]);
	}
	out.push_back(static_cast<UnsignedInt>(m_passable.size()));
	for (size_t i = 0; i < m_passable.size(); ++i)
		out.push_back(m_passable[i]);
	const Int blocks = m_blockOfZoneBlocks != nullptr ? m_zoneBlockExtent.x * m_zoneBlockExtent.y : 0;
	out.push_back(static_cast<UnsignedInt>(blocks));
	for (Int b = 0; b < blocks; ++b)
		m_blockOfZoneBlocks[b].friend_getState(out);
}

Bool PathfindZoneManager::friend_setState(const std::vector<UnsignedInt>& in, size_t& at)
{
	if (at + 6 > in.size())
		return false;
	if (static_cast<Int>(in[at]) != m_zoneBlockExtent.x || static_cast<Int>(in[at + 1]) != m_zoneBlockExtent.y)
		return false;
	at += 2;
	m_maxZone = static_cast<UnsignedShort>(in[at++]);
	m_nextFrameToCalculateZones = in[at++];
	m_lastZoneCount = static_cast<Int>(in[at++]);
	const UnsignedInt allocated = in[at++];
	if (at + 6 * static_cast<size_t>(allocated) + 1 > in.size())
		return false;
	freeZones();
	if (allocated > 0)
	{
		m_zonesAllocated = static_cast<decltype(m_zonesAllocated)>(allocated);
		m_groundCliffZones = MSGNEW("PathfindZoneInfo") zoneStorageType[allocated];
		m_groundWaterZones = MSGNEW("PathfindZoneInfo") zoneStorageType[allocated];
		m_groundRubbleZones = MSGNEW("PathfindZoneInfo") zoneStorageType[allocated];
		m_terrainZones = MSGNEW("PathfindZoneInfo") zoneStorageType[allocated];
		m_crusherZones = MSGNEW("PathfindZoneInfo") zoneStorageType[allocated];
		m_hierarchicalZones = MSGNEW("PathfindZoneInfo") zoneStorageType[allocated];
		zoneStorageType *all[6] = { m_groundCliffZones, m_groundWaterZones, m_groundRubbleZones, m_terrainZones, m_crusherZones, m_hierarchicalZones };
		for (Int t = 0; t < 6; ++t)
			for (UnsignedInt i = 0; i < allocated; ++i)
				all[t][i] = static_cast<zoneStorageType>(in[at++]);
	}
	const UnsignedInt passable = in[at++];
	if (passable != m_passable.size() || at + passable + 1 > in.size())
		return false;
	for (size_t i = 0; i < m_passable.size(); ++i)
		m_passable[i] = static_cast<UnsignedByte>(in[at++]);
	const UnsignedInt blocks = in[at++];
	if (blocks != static_cast<UnsignedInt>(m_blockOfZoneBlocks != nullptr ? m_zoneBlockExtent.x * m_zoneBlockExtent.y : 0))
		return false;
	for (UnsignedInt b = 0; b < blocks; ++b)
	{
		if (!m_blockOfZoneBlocks[b].friend_setState(in, at))
			return false;
	}
	return true;
}
#endif

void PathfindZoneManager::freeBlocks()
{
	delete [] m_blockOfZoneBlocks;
	m_blockOfZoneBlocks = nullptr;

	delete [] m_zoneBlocks;
	m_zoneBlocks = nullptr;

	m_zoneBlockExtent.x = 0;
	m_zoneBlockExtent.y = 0;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	m_passable.clear();
#endif
}

/* Allocate zone equivalency arrays large enough to hold m_maxZone entries.  If the arrays are already
large enough, just return. */
void PathfindZoneManager::allocateZones()
{
	if (m_zonesAllocated>m_maxZone && m_groundCliffZones!=nullptr) {
		return;
	}
	freeZones();

	if (m_zonesAllocated == 0) {
		m_zonesAllocated = INITIAL_ZONES;
	}
	while (m_zonesAllocated <= m_maxZone) {
		m_zonesAllocated *= 2;
	}
	DEBUG_LOG(("Allocating zone tables of size %d", m_zonesAllocated));
	// pool[]ify
	m_groundCliffZones = MSGNEW("PathfindZoneInfo") zoneStorageType[m_zonesAllocated];
	m_groundWaterZones = MSGNEW("PathfindZoneInfo") zoneStorageType[m_zonesAllocated];
	m_groundRubbleZones = MSGNEW("PathfindZoneInfo") zoneStorageType[m_zonesAllocated];
	m_terrainZones = MSGNEW("PathfindZoneInfo") zoneStorageType[m_zonesAllocated];
	m_crusherZones = MSGNEW("PathfindZoneInfo") zoneStorageType[m_zonesAllocated];
	m_hierarchicalZones = MSGNEW("PathfindZoneInfo") zoneStorageType[m_zonesAllocated];
}

/* Allocate zone blocks for hierarchical pathfinding.   */
void PathfindZoneManager::allocateBlocks(const IRegion2D &globalBounds)
{
	freeBlocks();

	m_zoneBlockExtent.x = (globalBounds.hi.x-globalBounds.lo.x+1+ZONE_BLOCK_SIZE-1)/ZONE_BLOCK_SIZE;
	m_zoneBlockExtent.y = (globalBounds.hi.y-globalBounds.lo.y+1+ZONE_BLOCK_SIZE-1)/ZONE_BLOCK_SIZE;

	m_blockOfZoneBlocks = MSGNEW("PathfindZoneBlocks") ZoneBlock[(m_zoneBlockExtent.x)*(m_zoneBlockExtent.y)];
	m_zoneBlocks = MSGNEW("PathfindZoneBlocks") ZoneBlockP[m_zoneBlockExtent.x];
	Int i;
	for (i=0; i<m_zoneBlockExtent.x; i++) {
		m_zoneBlocks[i] = &m_blockOfZoneBlocks[i*(m_zoneBlockExtent.y)];
	}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	m_passable.assign(static_cast<size_t>(m_zoneBlockExtent.x)*static_cast<size_t>(m_zoneBlockExtent.y), 1);	// As a new ZoneBlock
#endif
}

void PathfindZoneManager::reset()  ///< Called when the map is reset.
{
	freeZones();
	freeBlocks();
}


void PathfindZoneManager::markZonesDirty()  ///< Called when the zones need to be recalculated.
{
	LOGIC_TRACE(("zones dirty, calculated next at %u", static_cast<unsigned>(m_nextFrameToCalculateZones)));
#if RTS_GENERALS && RETAIL_COMPATIBLE_PATHFINDING
	m_nextFrameToCalculateZones = TheGameLogic->getFrame();
#else
	if (TheGameLogic->getFrame()<2) {
		m_nextFrameToCalculateZones = 2;
		return;
	}
	m_nextFrameToCalculateZones = MIN( m_nextFrameToCalculateZones, TheGameLogic->getFrame() + ZONE_UPDATE_FREQUENCY );
#endif
}

/**
 * Calculate zones.  A zone is an area of the same terrain - clear, water or cliff.
 * The utility of zones is that if current location and destination are in the same zone,
 * you can successfully pathfind.
 * If you are a multiple terrain vehicle, like amphibious transport, the lookup is a little more
 * complicated.
 */
void PathfindZoneManager::calculateZones( PathfindCell **map, PathfindLayer layers[], const IRegion2D &globalBounds )
{
#ifdef DEBUG_QPF
#if defined(DEBUG_LOGGING)
	__int64 startTime64;
	static double timeToUpdate = 0.0f;
	static double averageTimeToUpdate = 0.0f;
	static Int updateSamples = 0;
	__int64 endTime64,freq64;
	QueryPerformanceFrequency((LARGE_INTEGER *)&freq64);
	QueryPerformanceCounter((LARGE_INTEGER *)&startTime64);
#endif
#endif

	m_maxZone = 1;	// we start using zone 0 as a flag.
#if RETAIL_COMPATIBLE_PATHFINDING
	const Int maxZones=24000;
	zoneStorageType zoneEquivalency[maxZones];
#else
	// TheSuperHackers @bugfix tedovichka 02/11/2026 As many zones as a cell holds, with no check before:
	// beyond 24000 the tables on the stack overflowed. On the heap, kept from one recalculation to the next.
	const Int maxZones = 1 << PathfindCell::ZONE_BITS;
	static std::vector<zoneStorageType> zoneEquivalencyTable(maxZones);
	static std::vector<Int> collapsedZonesTable(maxZones);
	zoneStorageType *zoneEquivalency = zoneEquivalencyTable.data();
#endif
	Int i, j;
	for (i=0; i<maxZones; i++) {
		zoneEquivalency[i] = i;
	}
	for (i=0; i<=LAYER_LAST; i++) {
		layers[i].setZone(0);
	}

	Int xCount = (globalBounds.hi.x-globalBounds.lo.x+1+ZONE_BLOCK_SIZE-1)/ZONE_BLOCK_SIZE;
	Int yCount = (globalBounds.hi.y-globalBounds.lo.y+1+ZONE_BLOCK_SIZE-1)/ZONE_BLOCK_SIZE;

	Int xBlock, yBlock;
	for (xBlock = 0; xBlock<xCount; xBlock++) {
		for (yBlock=0; yBlock<yCount; yBlock++) {
			IRegion2D bounds;
			bounds.lo.x = globalBounds.lo.x + xBlock*ZONE_BLOCK_SIZE;
			bounds.lo.y = globalBounds.lo.y + yBlock*ZONE_BLOCK_SIZE;
			bounds.hi.x = bounds.lo.x + ZONE_BLOCK_SIZE - 1; // bounds are inclusive.
			bounds.hi.y = bounds.lo.y + ZONE_BLOCK_SIZE - 1; // bounds are inclusive.
			bounds.hi.updateMin(globalBounds.hi);
#if RTS_GENERALS && RETAIL_COMPATIBLE_PATHFINDING
			if (bounds.lo.x>bounds.hi.x || bounds.lo.y>bounds.hi.y) {
				DEBUG_CRASH(("Incorrect bounds calculation. Logic error, fix me. jba."));
				continue;
			}
#endif
			m_zoneBlocks[xBlock][yBlock].setInteractsWithBridge(false);
			// The zones of this block start here; its merges relabel those only (ZoneBlock::applyZoneFrom). That
			// holds while the cells keep their zones whole: beyond 1 << ZONE_BITS zones, which a map for 32
			// players reaches, a cell keeps the low bits of its zone only, the zone of an earlier block, and the
			// merges relabel the whole table as before.
			const Int blockFirstZone = m_maxZone;
			for( j=bounds.lo.y; j<=bounds.hi.y; j++ )	{
				for( i=bounds.lo.x; i<=bounds.hi.x; i++ )	{
					PathfindCell *cell = &map[i][j];
					cell->setZone(0);

					if (i>bounds.lo.x) {
						if (map[i][j].getType() == map[i-1][j].getType()) {
							if (m_maxZone <= (1 << PathfindCell::ZONE_BITS))
								ZoneBlock::applyZoneFrom(map[i][j], map[i-1][j], zoneEquivalency, blockFirstZone, m_maxZone);
							else
								ZoneBlock::applyZone(map[i][j], map[i-1][j], zoneEquivalency, m_maxZone);
						}
					}
					if (j>bounds.lo.y) {
						if (map[i][j].getType() == map[i][j-1].getType()) {
							if (m_maxZone <= (1 << PathfindCell::ZONE_BITS))
								ZoneBlock::applyZoneFrom(map[i][j], map[i][j - 1], zoneEquivalency, blockFirstZone, m_maxZone);
							else
								ZoneBlock::applyZone(map[i][j], map[i][j - 1], zoneEquivalency, m_maxZone);
						}
					}
					if (cell->getZone()==0) {
#if RETAIL_COMPATIBLE_PATHFINDING
						cell->setZone(m_maxZone);
						m_maxZone++;
#if RTS_GENERALS
						if (m_maxZone>= maxZones) {
							DEBUG_CRASH(("Ran out of pathfind zones.  SERIOUS ERROR! jba."));
							break;
						}
#endif
#else
						// A map of more zones than a cell holds shares the last one among the rest; m_maxZone
						// has 16 bits too, and would wrap to 0, the zone of no cell.
						if (m_maxZone < maxZones - 1) {
							cell->setZone(m_maxZone);
							m_maxZone++;
						} else {
							DEBUG_CRASH(("Ran out of pathfind zones."));
							cell->setZone(m_maxZone - 1);
						}
#endif
					}
					if (cell->getConnectLayer() > LAYER_GROUND) {
 						m_zoneBlocks[xBlock][yBlock].setInteractsWithBridge(true);
					}

				}
			}
 		}
	}

	Int totalZones = m_maxZone;
	m_lastZoneCount = totalZones;

	// Collapse the zones into a 1,2,3... sequence, removing collapsed zones.
	m_maxZone = 1;
#if RETAIL_COMPATIBLE_PATHFINDING
	Int collapsedZones[maxZones];
#else
	Int *collapsedZones = collapsedZonesTable.data();
#endif
	collapsedZones[0] = 0;
	for (i=1; i<totalZones; i++) {
		Int zone = zoneEquivalency[i];
		if (zone == i) {
			collapsedZones[i] = m_maxZone;
			++m_maxZone;
		} else {
			collapsedZones[i] = collapsedZones[zone];
		}
	}

	// Now map the zones in the map back into the collapsed zones.
	// TheSuperHackers @performance tedovichka 02/11/2026 Column by column, as the cells lie in memory: each
	// cell on its own, in any order.
	for( i=globalBounds.lo.x; i<=globalBounds.hi.x; i++ ) {
		for( j=globalBounds.lo.y; j<=globalBounds.hi.y; j++ ) {
			PathfindCell &cell = map[i][j];
			cell.setZone(collapsedZones[cell.getZone()]);
		}
	}
	
	for (i=0; i<=LAYER_LAST; i++) {
		PathfindLayer &r_thisLayer = layers[i];

		Int zone = collapsedZones[r_thisLayer.getZone()];
		if (zone == 0) {
			zone = m_maxZone;
			m_maxZone++;
		}

		r_thisLayer.setZone( zone );
		r_thisLayer.applyZone();

		if (!r_thisLayer.isUnused() && !r_thisLayer.isDestroyed()) {
			ICoord2D ndx;
			r_thisLayer.getStartCellIndex(&ndx);
			setBridge(ndx.x, ndx.y, true);
			r_thisLayer.getEndCellIndex(&ndx);
			setBridge(ndx.x, ndx.y, true);
		}
	}

	allocateZones();

	for (xBlock=0; xBlock<xCount; xBlock++) {
		for (yBlock=0; yBlock<yCount; yBlock++) {
			IRegion2D bounds;
			bounds.lo.x = globalBounds.lo.x + xBlock*ZONE_BLOCK_SIZE;
			bounds.lo.y = globalBounds.lo.y + yBlock*ZONE_BLOCK_SIZE;
			bounds.hi.x = bounds.lo.x + ZONE_BLOCK_SIZE - 1; // bounds are inclusive.
			bounds.hi.y = bounds.lo.y + ZONE_BLOCK_SIZE - 1; // bounds are inclusive.

			bounds.hi.updateMin(globalBounds.hi);
#if RTS_GENERALS && RETAIL_COMPATIBLE_PATHFINDING
			if (bounds.lo.x>bounds.hi.x || bounds.lo.y>bounds.hi.y) {
				DEBUG_CRASH(("Incorrect bounds calculation. Logic error, fix me. jba."));
				continue;
			}
#endif
			m_zoneBlocks[xBlock][yBlock].blockCalculateZones(map, layers, bounds);
		}
	}

	// Determine water/ground equivalent zones, and ground/cliff equivalent zones.
	for (i=0; i<m_zonesAllocated; i++) {
		m_groundCliffZones[i] = i;
		m_groundWaterZones[i] = i;
		m_groundRubbleZones[i] = i;
		m_terrainZones[i] = i;
		m_crusherZones[i] = i;
		m_hierarchicalZones[i] = i;
	}

	// TheSuperHackers @performance tedovichka 02/11/2026 The merges of this pass relabel through ZoneRelabeler.
	ZoneRelabeler hierarchical, groundWater, groundRubble, groundCliff, terrain, crusher;
	hierarchical.begin(m_hierarchicalZones, m_maxZone);
	groundWater.begin(m_groundWaterZones, m_maxZone);
	groundRubble.begin(m_groundRubbleZones, m_maxZone);
	groundCliff.begin(m_groundCliffZones, m_maxZone);
	terrain.begin(m_terrainZones, m_maxZone);
	crusher.begin(m_crusherZones, m_maxZone);

	// TheSuperHackers @performance tedovichka 02/11/2026 Column by column, as the cells lie in memory. The order
	// of the merges does not matter here: each table starts as the identity, and a merge relabels both zones
	// to the lower of the two, so every zone ends up as the lowest zone it is merged with, in any order. The
	// cells are only read.
	for( i=globalBounds.lo.x; i<=globalBounds.hi.x; i++ ) {
		for( j=globalBounds.lo.y; j<=globalBounds.hi.y; j++ ) {
			PathfindCell &r_thisCell = map[i][j];

			if ( (r_thisCell.getConnectLayer() > LAYER_GROUND) &&
				(r_thisCell.getType() == PathfindCell::CELL_CLEAR) ) {
				PathfindLayer *layer = layers + r_thisCell.getConnectLayer();
				resolveZones(r_thisCell.getZone(), layer->getZone(), hierarchical);
			}

			if ( i > globalBounds.lo.x && r_thisCell.getZone() != map[i-1][j].getZone() ) {
				const PathfindCell &r_leftCell = map[i-1][j];

#if RTS_GENERALS && RETAIL_COMPATIBLE_PATHFINDING
				if (r_thisCell.getType() == r_leftCell.getType()) {
					applyZone(r_thisCell, r_leftCell, hierarchical);
				}
				if (PathfindCell::waterGround(r_thisCell, r_leftCell)) {
					applyZone(r_thisCell, r_leftCell, groundWater);
				}
				if (PathfindCell::groundRubble(r_thisCell, r_leftCell)) {
					applyZone(r_thisCell, r_leftCell, groundRubble);
				}
				if (PathfindCell::groundCliff(r_thisCell, r_leftCell)) {
					applyZone(r_thisCell, r_leftCell, groundCliff);
				}
				if (PathfindCell::terrain(r_thisCell, r_leftCell)) {
					applyZone(r_thisCell, r_leftCell, terrain);
				}
				if (PathfindCell::crusherGround(r_thisCell, r_leftCell)) {
					applyZone(r_thisCell, r_leftCell, crusher);
				}
#else
				//if this is true, skip all the ones below
				if (r_thisCell.getType() == r_leftCell.getType())
					applyZone(r_thisCell, r_leftCell, hierarchical);
				else {
					Bool notTerrainOrCrusher = TRUE; // if this is false, skip the if-else-ladder below

					if (PathfindCell::terrain(r_thisCell, r_leftCell)) {
						applyZone(r_thisCell, r_leftCell, terrain);
						notTerrainOrCrusher = FALSE;
					}

					if (PathfindCell::crusherGround(r_thisCell, r_leftCell)) {
						applyZone(r_thisCell, r_leftCell, crusher);
						notTerrainOrCrusher = FALSE;
					}

					if ( notTerrainOrCrusher ) {
						if (PathfindCell::waterGround(r_thisCell, r_leftCell))
							applyZone(r_thisCell, r_leftCell, groundWater);
						else if (PathfindCell::groundRubble(r_thisCell, r_leftCell))
							applyZone(r_thisCell, r_leftCell, groundRubble);
						else if (PathfindCell::groundCliff(r_thisCell, r_leftCell))
							applyZone(r_thisCell, r_leftCell, groundCliff);
					}

				}
#endif

			}

			if (j>globalBounds.lo.y && r_thisCell.getZone()!=map[i][j-1].getZone()) {
				const PathfindCell &r_topCell = map[i][j-1];

#if RTS_GENERALS && RETAIL_COMPATIBLE_PATHFINDING
				if (r_thisCell.getType() == r_topCell.getType()) {
					applyZone(r_thisCell, r_topCell, hierarchical);
				}
				if (PathfindCell::waterGround(r_thisCell, r_topCell)) {
					applyZone(r_thisCell, r_topCell, groundWater);
				}
				if (PathfindCell::groundRubble(r_thisCell, r_topCell)) {
					applyZone(r_thisCell, r_topCell, groundRubble);
				}
				if (PathfindCell::groundCliff(r_thisCell, r_topCell)) {
					applyZone(r_thisCell, r_topCell, groundCliff);
				}
				if (PathfindCell::terrain(r_thisCell, r_topCell)) {
					applyZone(r_thisCell, r_topCell, terrain);
				}
				if (PathfindCell::crusherGround(r_thisCell, r_topCell)) {
					applyZone(r_thisCell, r_topCell, crusher);
				}
#else
				//if this is true, skip all the ones below
				if (r_thisCell.getType() == r_topCell.getType())
					applyZone(r_thisCell, r_topCell, hierarchical);
				else {
					Bool notTerrainOrCrusher = TRUE; // if this is false, skip the if-else-ladder below

					if (PathfindCell::terrain(r_thisCell, r_topCell)) {
						applyZone(r_thisCell, r_topCell, terrain);
						notTerrainOrCrusher = FALSE;
					}

					if (PathfindCell::crusherGround(r_thisCell, r_topCell)) {
						applyZone(r_thisCell, r_topCell, crusher);
						notTerrainOrCrusher = FALSE;
					}

					if (notTerrainOrCrusher) {
						if (PathfindCell::waterGround(r_thisCell, r_topCell))
							applyZone(r_thisCell, r_topCell, groundWater);
						else if (PathfindCell::groundRubble(r_thisCell, r_topCell))
							applyZone(r_thisCell, r_topCell, groundRubble);
						else if (PathfindCell::groundCliff(r_thisCell, r_topCell))
							applyZone(r_thisCell, r_topCell, groundCliff);
					}

				}
#endif

			}

		}
	}

	hierarchical.finish();
	groundWater.finish();
	groundRubble.finish();
	groundCliff.finish();
	terrain.finish();
	crusher.finish();

	//FLATTEN HIERARCHICAL ZONES
	for (i=1; i<m_maxZone; i++) {
		Int zone = m_hierarchicalZones[i];
		m_hierarchicalZones[i] = m_hierarchicalZones[zone];
	}

	//THIS BLOCK IS 20%
	flattenZones(m_groundCliffZones, m_hierarchicalZones, m_maxZone, groundCliff);
	flattenZones(m_groundWaterZones, m_hierarchicalZones, m_maxZone, groundWater);
	flattenZones(m_groundRubbleZones, m_hierarchicalZones, m_maxZone, groundRubble);
	flattenZones(m_terrainZones, m_hierarchicalZones, m_maxZone, terrain);
	flattenZones(m_crusherZones, m_hierarchicalZones, m_maxZone, crusher);

#ifdef DEBUG_QPF
#if defined(DEBUG_LOGGING)
	QueryPerformanceCounter((LARGE_INTEGER *)&endTime64);
	timeToUpdate = ((double)(endTime64-startTime64) / (double)(freq64));

	if ( updateSamples < 400 ) {
		averageTimeToUpdate = ((averageTimeToUpdate * updateSamples) + timeToUpdate) / (updateSamples + 1.0f);
		updateSamples++;
		DEBUG_LOG(("computing...: %f", averageTimeToUpdate));
	}
	else if ( updateSamples == 400 ) {
		DEBUG_LOG((" =============DONE============= Average time to calculate zones: %f", averageTimeToUpdate));
		DEBUG_LOG(("                                           Percent of baseline : %f", averageTimeToUpdate/0.003335f));
		updateSamples = 777;
	}

#endif
#endif
#if defined(RTS_DEBUG)
	if (TheGlobalData->m_debugAI == AI_DEBUG_ZONES)
	{
		extern void addIcon(const Coord3D *pos, Real width, Int numFramesDuration, RGBColor color);
		RGBColor color;
		memset(&color, 0, sizeof(Color));
		addIcon(nullptr, 0, 0, color);
		for( j=0; j<globalBounds.hi.y; j++ )	{
			for( i=0; i<globalBounds.hi.x; i++ )	{
				Int zone = map[i][j].getZone();
				zone = m_hierarchicalZones[zone];

				color.blue = (zone%3) * 0.5f;
				zone = zone/3;
				color.green = (zone%3) * 0.5f;
				zone = zone/3;
				color.red = (zone%3) * 0.5;
				Coord3D pos;
				pos.x = ((Real)i + 0.5f) * PATHFIND_CELL_SIZE_F;
				pos.y = ((Real)j + 0.5f) * PATHFIND_CELL_SIZE_F;
				pos.z = TheTerrainLogic->getLayerHeight( pos.x, pos.y, map[i][j].getLayer() ) + 0.5f;
				addIcon(&pos, PATHFIND_CELL_SIZE_F*0.8f, 500, color);
			}
		}
	}
#endif
	m_nextFrameToCalculateZones = 0xffffffff;
}

/**
 * Update zones where a structure has been added or removed.
 * This can be done by just updating the equivalency arrays, without rezoning the map..
 */
void PathfindZoneManager::updateZonesForModify(PathfindCell **map, PathfindLayer layers[], const IRegion2D &structureBounds, const IRegion2D &globalBounds )
{

#ifdef DEBUG_QPF
#if defined(DEBUG_LOGGING)
	__int64 startTime64;
	double timeToUpdate=0.0f;
	__int64 endTime64,freq64;
	QueryPerformanceFrequency((LARGE_INTEGER *)&freq64);
	QueryPerformanceCounter((LARGE_INTEGER *)&startTime64);
#endif
#endif
	IRegion2D bounds = structureBounds;
	bounds.hi.x++;
	bounds.hi.y++;
	bounds.hi.updateMin(globalBounds.hi);

	Int xBlock, yBlock;
	for (xBlock = 0; xBlock<m_zoneBlockExtent.x; xBlock++) {
		for (yBlock=0; yBlock<m_zoneBlockExtent.y; yBlock++) {
			IRegion2D blockBounds;
			blockBounds.lo.x = globalBounds.lo.x + xBlock*ZONE_BLOCK_SIZE;
			blockBounds.lo.y = globalBounds.lo.y + yBlock*ZONE_BLOCK_SIZE;
			blockBounds.hi.x = blockBounds.lo.x + ZONE_BLOCK_SIZE - 1; // blockBounds are inclusive.
			blockBounds.hi.y = blockBounds.lo.y + ZONE_BLOCK_SIZE - 1; // blockBounds are inclusive.
			blockBounds.intersectWith(bounds);
			if (blockBounds.lo.x>blockBounds.hi.x || blockBounds.lo.y>blockBounds.hi.y) {
				continue;
			}
			m_zoneBlocks[xBlock][yBlock].setInteractsWithBridge(false);
			Int i, j;
			for( j=blockBounds.lo.y; j<=blockBounds.hi.y; j++ )	{
				for( i=blockBounds.lo.x; i<=blockBounds.hi.x; i++ )	{
					PathfindCell *cell = &map[i][j];
					if (cell->getZone()!=UNINITIALIZED_ZONE) continue;

					if (i>blockBounds.lo.x) {
						if (map[i][j].getType() == map[i-1][j].getType()) {
							cell->setZone(map[i-1][j].getZone());
							if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
						}
					}
					if (j>blockBounds.lo.y) {
						if (cell->getType() == map[i][j-1].getType()) {
							cell->setZone(map[i][j-1].getZone());
							if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
						}
						if (i<blockBounds.hi.x) {
							if (PathfindCell::typesMatch(*cell, map[i+1][j-1]) &&
									PathfindCell::typesMatch(*cell, map[i+1][j])) {
								cell->setZone(map[i+1][j-1].getZone());
								if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
							}
						}
					}
				}
			}
			for( j=blockBounds.hi.y; j>=blockBounds.lo.y; j-- )	{
				for( i=blockBounds.hi.x; i>=blockBounds.lo.x; i-- )	{
					PathfindCell *cell = &map[i][j];
					if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
					if (i<blockBounds.hi.x) {
						if (map[i][j].getType() == map[i+1][j].getType()) {
							cell->setZone(map[i+1][j].getZone());
							if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
						}
					}
					if (j<blockBounds.hi.y) {
						if (cell->getType() == map[i][j+1].getType()) {
							cell->setZone(map[i][j+1].getZone());
							if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
						}
						if (i<blockBounds.hi.x) {
							if (PathfindCell::typesMatch(*cell, map[i+1][j+1]) &&
									PathfindCell::typesMatch(*cell, map[i+1][j])) {
								cell->setZone(map[i+1][j+1].getZone());
								if (cell->getZone()!=UNINITIALIZED_ZONE) continue;
							}
						}
					}
				}
			}
		}
	}
#ifdef DEBUG_QPF
#if defined(DEBUG_LOGGING)
	QueryPerformanceCounter((LARGE_INTEGER *)&endTime64);
	timeToUpdate = ((double)(endTime64-startTime64) / (double)(freq64));
#endif
#endif
#if defined(RTS_DEBUG)
	if (TheGlobalData->m_debugAI==AI_DEBUG_ZONES)
	{
		extern void addIcon(const Coord3D *pos, Real width, Int numFramesDuration, RGBColor color);
		RGBColor color;
		memset(&color, 0, sizeof(Color));
		addIcon(nullptr, 0, 0, color);
		Int i, j;
		for( j=0; j<globalBounds.hi.y; j++ )	{
			for( i=0; i<globalBounds.hi.x; i++ )	{
				Int zone = map[i][j].getZone();
				//zone = m_terrainZones[zone];
				zone = m_hierarchicalZones[zone];

				color.blue = (zone%3) * 0.5f;
				zone = zone/3;
				color.green = (zone%3) * 0.5f;
				zone = zone/3;
				color.red = (zone%3) * 0.5;
				Coord3D pos;
				pos.x = ((Real)i + 0.5f) * PATHFIND_CELL_SIZE_F;
				pos.y = ((Real)j + 0.5f) * PATHFIND_CELL_SIZE_F;
				pos.z = TheTerrainLogic->getLayerHeight( pos.x, pos.y, map[i][j].getLayer() ) + 0.5f;
				addIcon(&pos, PATHFIND_CELL_SIZE_F*0.8f, 200, color);
			}
		}
	}
#endif

}

//
// Clear the passable flags.
//
void PathfindZoneManager::clearPassableFlags()
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	std::fill(m_passable.begin(), m_passable.end(), 0);
#else
	Int blockX;
	Int blockY;
	for (blockX = 0; blockX<m_zoneBlockExtent.x; blockX++) {
		for (blockY = 0; blockY<m_zoneBlockExtent.y; blockY++) {
			m_zoneBlocks[blockX][blockY].setPassable(false);
		}
	}
#endif
}

//
// Set the passable flags.
//
void PathfindZoneManager::setAllPassable()
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	std::fill(m_passable.begin(), m_passable.end(), 1);
#else
	Int blockX;
	Int blockY;
	for (blockX = 0; blockX<m_zoneBlockExtent.x; blockX++) {
		for (blockY = 0; blockY<m_zoneBlockExtent.y; blockY++) {
			m_zoneBlocks[blockX][blockY].setPassable(true);
		}
	}
#endif
}

//
// Set the passable flag for the block at this location.
//
void PathfindZoneManager::setPassable(Int cellX, Int cellY, Bool passable)
{
	Int blockX = cellX/ZONE_BLOCK_SIZE;
	Int blockY = cellY/ZONE_BLOCK_SIZE;

	if (blockX<0 || blockX>=m_zoneBlockExtent.x) {
		DEBUG_CRASH(("Invalid block."));
		return;
	}
	if (blockY<0 || blockY>=m_zoneBlockExtent.y) {
		DEBUG_CRASH(("Invalid block."));
		return;
	}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	m_passable[blockX*m_zoneBlockExtent.y + blockY] = passable ? 1 : 0;
#else
	m_zoneBlocks[blockX][blockY].setPassable(passable);
#endif
}

#ifndef RTS_HAS_AUTHORITATIVE_SERVER
//
// Get the passable flag for the block at this location.
//
Bool PathfindZoneManager::isPassable(Int cellX, Int cellY) const
{
	Int blockX = cellX/ZONE_BLOCK_SIZE;
	Int blockY = cellY/ZONE_BLOCK_SIZE;

	if (blockX<0 || blockX>=m_zoneBlockExtent.x) {
		DEBUG_CRASH(("Invalid block."));
		return false;
	}
	if (blockY<0 || blockY>=m_zoneBlockExtent.y) {
		DEBUG_CRASH(("Invalid block."));
		return false;
	}
	return m_zoneBlocks[blockX][blockY].isPassable();
}
#endif

//
// Get the passable flag for the block at this location.
//
Bool PathfindZoneManager::clipIsPassable(Int cellX, Int cellY) const
{
	Int blockX = cellX/ZONE_BLOCK_SIZE;
	Int blockY = cellY/ZONE_BLOCK_SIZE;

	if (blockX<0 || blockX>=m_zoneBlockExtent.x) {
		return false;
	}
	if (blockY<0 || blockY>=m_zoneBlockExtent.y) {
		return false;
	}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	return m_passable[blockX*m_zoneBlockExtent.y + blockY] != 0;
#else
	return m_zoneBlocks[blockX][blockY].isPassable();
#endif
}

//
// Set the bridge flag for the block at this location.
//
void PathfindZoneManager::setBridge(Int cellX, Int cellY, Bool bridge)
{
	Int blockX = cellX/ZONE_BLOCK_SIZE;
	Int blockY = cellY/ZONE_BLOCK_SIZE;

	if (blockX<0 || blockX>=m_zoneBlockExtent.x) {
		// DEBUG_CRASH(("Invalid block."));  Bridges can be off the playable grid, so don't crash. jba.
		return;
	}
	if (blockY<0 || blockY>=m_zoneBlockExtent.y) {
		// DEBUG_CRASH(("Invalid block."));  Bridges can be off the playable grid, so don't crash. jba.
		return;
	}
	m_zoneBlocks[blockX][blockY].setInteractsWithBridge(bridge);
}


//
// Set the bridge flag for the block at this location.
//
Bool PathfindZoneManager::interactsWithBridge(Int cellX, Int cellY) const
{
	Int blockX = cellX/ZONE_BLOCK_SIZE;
	Int blockY = cellY/ZONE_BLOCK_SIZE;

	if (blockX<0 || blockX>=m_zoneBlockExtent.x) {
		DEBUG_CRASH(("Invalid block."));
		return false;
	}
	if (blockY<0 || blockY>=m_zoneBlockExtent.y) {
		DEBUG_CRASH(("Invalid block."));
		return false;
	}
	return m_zoneBlocks[blockX][blockY].getInteractsWithBridge();
}


//
// Return the zone at this location.
//
zoneStorageType PathfindZoneManager::getBlockZone(LocomotorSurfaceTypeMask acceptableSurfaces, Bool crusher,Int cellX, Int cellY, PathfindCell **map) const
{
	PathfindCell *cell = &(map[cellX][cellY]);
	Int blockX = cellX/ZONE_BLOCK_SIZE;
	Int blockY = cellY/ZONE_BLOCK_SIZE;

	if (blockX<0 || blockX>=m_zoneBlockExtent.x) {
		DEBUG_CRASH(("Invalid block."));
		return 0;
	}
	if (blockY<0 || blockY>=m_zoneBlockExtent.y) {
		DEBUG_CRASH(("Invalid block."));
		return 0;
	}
	zoneStorageType zone =  m_zoneBlocks[blockX][blockY].getEffectiveZone(acceptableSurfaces, crusher, cell->getZone());
#if RTS_GENERALS && RETAIL_COMPATIBLE_PATHFINDING
	if (zone > m_maxZone) {
#else
	if (zone >= m_maxZone) {
#endif
		DEBUG_CRASH(("Invalid zone."));
		return UNINITIALIZED_ZONE;
	}
	return zone;
}

//
// Return the zone at this location.
//
zoneStorageType PathfindZoneManager::getEffectiveTerrainZone(zoneStorageType zone) const
{
	return m_hierarchicalZones[m_terrainZones[zone]];
}

//
// Return the zone at this location.
//
zoneStorageType PathfindZoneManager::getEffectiveZone( LocomotorSurfaceTypeMask acceptableSurfaces,
																										Bool crusher, zoneStorageType zone) const
{
	//DEBUG_ASSERTCRASH(zone, ("Zone not set"));
	if (zone>m_maxZone) {
		DEBUG_CRASH(("Invalid zone"));
		return (0);
	}
	if (zone>m_maxZone) {
		DEBUG_CRASH(("Invalid zone"));
		return (0);
	}
	if (acceptableSurfaces&LOCOMOTORSURFACE_AIR) return 1; // air is all zone 1.

	if ( (acceptableSurfaces&LOCOMOTORSURFACE_GROUND) &&
			(acceptableSurfaces&LOCOMOTORSURFACE_WATER) &&
			(acceptableSurfaces&LOCOMOTORSURFACE_CLIFF)) {
		// Locomotors can go on ground, water & cliff, so all is zone 1.
		return 1;
	}

	if (crusher) {
		zone = m_crusherZones[zone];
	}

	if ( (acceptableSurfaces&LOCOMOTORSURFACE_GROUND) &&
			(acceptableSurfaces&LOCOMOTORSURFACE_CLIFF)) {
		// Locomotors can go on ground & cliff, so use the ground cliff combiner.
		zone = m_groundCliffZones[zone];
		return zone;
	}

	if ( (acceptableSurfaces&LOCOMOTORSURFACE_GROUND) &&
			(acceptableSurfaces&LOCOMOTORSURFACE_WATER)) {
		// Locomotors can go on ground & water, so use the ground water combiner.
		zone = m_groundWaterZones[zone];
		return zone;
	}

	if ( (acceptableSurfaces&LOCOMOTORSURFACE_GROUND) &&
			(acceptableSurfaces&LOCOMOTORSURFACE_RUBBLE)) {
		// Locomotors can go on ground & rubble, so use the ground rubble combiner.
		zone = m_groundRubbleZones[zone];
		return zone;
	}

	if ( (acceptableSurfaces&LOCOMOTORSURFACE_CLIFF) &&
			(acceptableSurfaces&LOCOMOTORSURFACE_WATER)) {
		// Locomotors can go on ground & cliff, so use the ground cliff combiner.
		DEBUG_CRASH(("Cliff water only locomotor sets not supported yet."));
	}
	zone = m_hierarchicalZones[zone];

	return zone;
}
