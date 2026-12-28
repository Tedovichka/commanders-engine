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

#include "PathfindCellInfo.h"

class Object;
class PathfindCellList;

typedef UnsignedShort zoneStorageType;

#if !RETAIL_COMPATIBLE_PATHFINDING
#undef RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
#endif

// TheSuperHackers @performance tedovichka 07/11/2026 The sweep bytes of the cells of the ground
// (PathfindCell::getSweepByte), for the line sweep of the authoritative server. Not with the retail allocation, which
// keeps the fence of an obstacle in the info of the cell, where it changes without the cell.
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
#define PATHFIND_GROUND_SWEEP 1
/// The first line of every method of the cell that changes its flags, type, pinched or fence: keeps its sweep byte.
#define PATHFIND_KEEP_SWEEP_BYTE const SweepByteKeeper keepSweepByte(this)
#else
#define PATHFIND_GROUND_SWEEP 0
#define PATHFIND_KEEP_SWEEP_BYTE ((void)0)
#endif

/**
 * This represents one cell in the pathfinding grid.
 * These cells categorize the world into idealized cellular states,
 * and are also used for efficient A* pathfinding.
 * @todo Optimize memory usage of pathfind grid.
 */
class PathfindCell
{
public:

	enum CellType
	{
		CELL_CLEAR		= 0x00,									///< clear, unobstructed ground
		CELL_WATER		= 0x01,									///< water area
		CELL_CLIFF		= 0x02,									///< steep altitude change
		CELL_RUBBLE		= 0x03,									///< Cell is occupied by rubble.
		CELL_OBSTACLE	= 0x04,									///< Occupied by a structure
		CELL_BRIDGE_IMPASSABLE = 0x05,				///< Piece of a bridge that is impassable.
		CELL_IMPASSABLE = 0x06								///< Just plain impassable except for aircraft.
	};

	enum CellFlags
	{
		NO_UNITS		= 0x00,						///< No units in this cell.
		UNIT_GOAL		= 0x01,						///< A unit is heading to this cell.
		UNIT_PRESENT_MOVING	= 0x02,		///< A unit is moving through this cell.
		UNIT_PRESENT_FIXED	= 0x03,		///< A unit is stationary in this cell.
		UNIT_GOAL_OTHER_MOVING	= 0x05		///< A unit is moving through this cell, and another unit has this as it's goal.
	};

	/// reset the cell
	void reset();

	PathfindCell();
	~PathfindCell();

	Bool setTypeAsObstacle( Object *obstacle, Bool isFence, const ICoord2D &pos );				///< flag this cell as an obstacle, from the given one
	Bool removeObstacle( Object *obstacle );				///< unflag this cell as an obstacle, from the given one
	void setType( CellType type );	///< set the cell type
	CellType getType() const { return (CellType)m_type; }				///< get the cell type
	CellFlags getFlags() const { return (CellFlags)m_flags; }				///< get the cell type
	Bool isAircraftGoal() const {return m_aircraftGoal != 0;}

#if RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
	Bool isObstaclePresent( ObjectID objID ) const;					///< return true if the given object ID is registered as an obstacle in this cell
#else
	// TheSuperHackers @performance tedovichka 01/11/2026 The getters of the cell, which the line walks
	// and the expansion of a search ask for every cell, inline.
	Bool isObstaclePresent( ObjectID objID ) const { return objID != INVALID_ID && getType() == CELL_OBSTACLE && m_obstacleID == objID; }	///< return true if the given object ID is registered as an obstacle in this cell
#endif
#if RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
	// TheSuperHackers @info isObstructionInvalid() and clearObstruction() only used during retail compatible pathfinding failover cleanup
	Bool isObstructionInvalid() const { return m_obstacleID != INVALID_ID && m_info == nullptr && (m_type == CELL_OBSTACLE || m_type == CELL_IMPASSABLE); }
	void clearObstruction() { PATHFIND_KEEP_SWEEP_BYTE; m_type = CELL_CLEAR; m_obstacleID = INVALID_ID; m_obstacleIsFence = false; m_obstacleIsTransparent = false; }
#endif

#if RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
	Bool isObstacleTransparent() const;
	Bool isObstacleFence() const;
#else
	Bool isObstacleTransparent() const { return m_obstacleIsTransparent; }
	Bool isObstacleFence() const { return m_obstacleIsFence; }
#endif

	/// Return estimated cost from given cell to reach goal cell
	UnsignedInt costToGoal( PathfindCell *goal );

	UnsignedInt costToHierGoal( PathfindCell *goal );

	UnsignedInt costSoFar( PathfindCell *parent );

#if RETAIL_COMPATIBLE_PATHFINDING
	// Forward insertion sort that is 100% retail compatible
	void forwardInsertionSortRetailCompatible(PathfindCellList& list);
#endif

	// Forward insertion sort, in ascending cost order
	void forwardInsertionSort(PathfindCellList& list);

	// Reverse insertion sort, in ascending cost order
	void reverseInsertionSort(PathfindCellList& list);

	/// put self on "open" list in ascending cost order
	void putOnSortedOpenList( PathfindCellList &list );

	/// remove self from "open" list
	void removeFromOpenList( PathfindCellList &list );

	/// put self on "closed" list, return new list
	void putOnClosedList( PathfindCellList &list );

	/// remove self from "closed" list
	void removeFromClosedList( PathfindCellList &list );

	/// remove all cells from closed list.
	static Int releaseClosedList( PathfindCellList &list );

	/// remove all cells from closed list.
	static Int releaseOpenList( PathfindCellList &list );

	PathfindCell *getNextOpen() {return m_info->m_nextOpen?m_info->m_nextOpen->m_cell: nullptr;}
	PathfindCell *getPrevOpen() {return m_info->m_prevOpen?m_info->m_prevOpen->m_cell: nullptr;}

	UnsignedShort getXIndex() const {return m_info->m_pos.x;}
	UnsignedShort getYIndex() const {return m_info->m_pos.y;}

#if RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
	Bool isBlockedByAlly() const;
	void setBlockedByAlly(Bool blocked);
#else
	Bool isBlockedByAlly() const { return m_blockedByAlly; }
	void setBlockedByAlly(Bool blocked) { m_blockedByAlly = (blocked != 0); }
#endif

	Bool getOpen() const {return m_info->m_open;}
	Bool getClosed() const {return m_info->m_closed;}
	UnsignedInt getCostSoFar() const {return m_info->m_costSoFar;}
	UnsignedInt getTotalCost() const {return m_info->m_totalCost;}

	UnsignedInt getTotalCostDifference(PathfindCell& other) const;

	void setCostSoFar(UnsignedInt cost) { if( m_info ) m_info->m_costSoFar = cost;}
	void setTotalCost(UnsignedInt cost) { if( m_info ) m_info->m_totalCost = cost;}

	void setParentCell(PathfindCell* parent);
	void clearParentCell();
	void setParentCellHierarchical(PathfindCell* parent);
	PathfindCell* getParentCell() const {return m_info ? m_info->m_pathParent ? m_info->m_pathParent->m_cell : nullptr : nullptr;}

	Bool startPathfind( PathfindCell *goalCell );
	Bool getPinched() const {return m_pinched;}
	void setPinched(Bool pinch) { PATHFIND_KEEP_SWEEP_BYTE; m_pinched = pinch; }

	Bool allocateInfo(const ICoord2D &pos)
	{
		if (!m_info) {
			m_info = PathfindCellInfo::getACellInfo(this, pos);
			return (m_info != nullptr);
		}
		return true;
	}
	void releaseInfo();
	Bool hasInfo() const {return m_info!=nullptr;}
	/// The bits of the zone of a cell: setZone keeps the zone modulo 1 << ZONE_BITS.
#if RETAIL_COMPATIBLE_PATHFINDING
	enum { ZONE_BITS = 14 };
#else
	// TheSuperHackers @bugfix tedovichka 02/11/2026 A map for 32 players has some 17000 zones, more than 14
	// bits hold: the cells of its last blocks took the zones of its first ones, and pathfinding there went by
	// the connections of other places of the map. A cell holds 16 bits, as many as the zone tables.
	enum { ZONE_BITS = 16 };
#endif
	zoneStorageType getZone() const {return m_zone;}
	void setZone(zoneStorageType zone) {m_zone = zone;}
	void setGoalUnit(ObjectID unit, const ICoord2D &pos );
	void setGoalAircraft(ObjectID unit, const ICoord2D &pos );
	void setPosUnit(ObjectID unit, const ICoord2D &pos );
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @feature tedovichka 21/12/2026 The units of the cell as they were, for a loaded game of the server
	// (Pathfinder::friend_setUnitCells): a cell holds one unit and one goal, the last that came, which the order of a load
	// changes.
	void friend_clearUnits();
	Bool friend_setUnits(UnsignedByte flags, Bool aircraftGoal, ObjectID goalUnit, ObjectID posUnit, ObjectID goalAircraft, const ICoord2D &pos);
	/// Gives the cell an info or takes it away, unless units are in it.
	void friend_setHasInfo(Bool has, const ICoord2D &pos);
	/// For a saved game of the server (Pathfinder::friend_getMapState): what the map, its obstacles and its zones put into the
	/// cell, as two words, without its units.
	void friend_getMapState(UnsignedInt &obstacle, UnsignedInt &bits) const;
	void friend_setMapState(UnsignedInt obstacle, UnsignedInt bits);
#endif
	ObjectID getGoalUnit() const {ObjectID id = m_info?m_info->m_goalUnitID:INVALID_ID; return id;}
	ObjectID getGoalAircraft() const {ObjectID id = m_info?m_info->m_goalAircraftID:INVALID_ID; return id;}
	ObjectID getPosUnit() const {ObjectID id = m_info?m_info->m_posUnitID:INVALID_ID; return id;}

#if RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
	ObjectID getObstacleID() const;
#else
	ObjectID getObstacleID() const { return m_obstacleID; }
#endif

	void setLayer( PathfindLayerEnum layer ) { m_layer = layer; }	///< set the cell layer
	PathfindLayerEnum getLayer() const { return (PathfindLayerEnum)m_layer; }				///< get the cell layer

	void setConnectLayer( PathfindLayerEnum layer ) { m_connectsToLayer = layer; }	///< set the cell layer	connect id
	PathfindLayerEnum getConnectLayer() const { return (PathfindLayerEnum)m_connectsToLayer; }				///< get the cell layer connect id

	static Bool typesMatch(const PathfindCell& targetCell, const PathfindCell& sourceCell);
	static Bool waterGround(const PathfindCell& targetCell, const PathfindCell& sourceCell);
	static Bool groundRubble(const PathfindCell& targetCell, const PathfindCell& sourceCell);
	static Bool terrain(const PathfindCell& targetCell, const PathfindCell& sourceCell);
	static Bool crusherGround(const PathfindCell& targetCell, const PathfindCell& sourceCell);
	static Bool groundCliff(const PathfindCell& targetCell, const PathfindCell& sourceCell);

#if PATHFIND_GROUND_SWEEP
	/// What the line sweep of a moving unit reads of a cell of the ground at each step of its line
	/// (Pathfinder::lineSweepCallback), in a byte a cell beside their block (Pathfinder::m_groundSweep): a 24th of
	/// their memory. The sweep reads the cell itself only where the byte cannot answer.
	enum
	{
		SWEEP_FLAGS = 0x07,				///< the CellFlags, 0 to 5
		SWEEP_TYPE_SHIFT = 3,
		SWEEP_TYPE = 0x38,				///< the CellType, 0 to 6
		SWEEP_PINCHED = 0x40,
		SWEEP_FENCE = 0x80				///< isObstacleFence
	};
	UnsignedByte getSweepByte() const
	{
		return static_cast<UnsignedByte>((m_flags & SWEEP_FLAGS) | ((m_type << SWEEP_TYPE_SHIFT) & SWEEP_TYPE)
			| (m_pinched ? SWEEP_PINCHED : 0) | (m_obstacleIsFence ? SWEEP_FENCE : 0));
	}
	/// TheSuperHackers @performance tedovichka 08/11/2026 The squares of SWEEP_BLOCK_SIZE cells a side of the ground have
	/// a byte each (Pathfinder::m_sweepBlocks) with the bits below, set while any of their cells has the thing: the
	/// sweep passes the cells of a square without these by its byte, which stays in the nearest cache, where it read
	/// the byte of each cell, scattered over megabytes.
	enum
	{
		SWEEP_BLOCK_SHIFT = 3,
		SWEEP_BLOCK_SIZE = 1 << SWEEP_BLOCK_SHIFT,
		SWEEP_BLOCK_FIXED = 0x01,		///< a cell with UNIT_PRESENT_FIXED
		SWEEP_BLOCK_MOVING = 0x02,		///< a cell with UNIT_PRESENT_MOVING or UNIT_GOAL_OTHER_MOVING
		SWEEP_BLOCK_NOT_PLAIN = 0x04,	///< a cell that is not CELL_CLEAR, or is pinched, or a fence
		SWEEP_BLOCK_ANY_UNIT = 0x08,	///< a cell with any flags but NO_UNITS
		SWEEP_BLOCK_BITS = 4
	};
	static UnsignedByte getSweepBlockBits(UnsignedByte sweepByte)
	{
		const UnsignedByte flags = static_cast<UnsignedByte>(sweepByte & SWEEP_FLAGS);
		return static_cast<UnsignedByte>((flags == UNIT_PRESENT_FIXED ? SWEEP_BLOCK_FIXED : 0)
			| (flags == UNIT_PRESENT_MOVING || flags == UNIT_GOAL_OTHER_MOVING ? SWEEP_BLOCK_MOVING : 0)
			| ((sweepByte & (SWEEP_TYPE | SWEEP_PINCHED | SWEEP_FENCE)) != 0 ? SWEEP_BLOCK_NOT_PLAIN : 0)
			| (flags != NO_UNITS ? SWEEP_BLOCK_ANY_UNIT : 0));
	}
	/// The pathfinder names the block of the ground (columns of columnHeight cells), its sweep bytes and the bytes of
	/// its squares once they are made, which fills them from the cells, and names none before it frees them. Every change
	/// of a cell of the block then keeps its byte and that of its square. blockCounts has SWEEP_BLOCK_BITS bytes a square.
	static void trackGroundCells(const PathfindCell *firstCell, size_t cellCount, Int columnHeight, UnsignedByte *sweep,
		UnsignedByte *blocks, UnsignedByte *blockCounts);
	static Int getSweepBlocksPerColumn(Int columnHeight) { return (columnHeight + SWEEP_BLOCK_SIZE - 1) >> SWEEP_BLOCK_SHIFT; }
	static Int getSweepBlockCount(Int columns, Int columnHeight)
	{
		return ((columns + SWEEP_BLOCK_SIZE - 1) >> SWEEP_BLOCK_SHIFT) * getSweepBlocksPerColumn(columnHeight);
	}
#endif

private:
#if PATHFIND_GROUND_SWEEP
	/// Stores the sweep byte of the cell when the method that made it returns, by whichever return.
	struct SweepByteKeeper
	{
		explicit SweepByteKeeper(PathfindCell *cell) : m_cell(cell) {}
		~SweepByteKeeper() { m_cell->storeSweepByte(); }
		PathfindCell *m_cell;
	};
	void storeSweepByte()
	{
		const uintptr_t offset = reinterpret_cast<uintptr_t>(this) - reinterpret_cast<uintptr_t>(s_groundFirst);
		if (offset < s_groundBytes)
		{
			const size_t index = offset / sizeof(PathfindCell);
			const UnsignedByte sweepByte = getSweepByte();
			if (s_groundSweep[index] != sweepByte)
				changeSweepByte(index, sweepByte);
		}
	}
	static void changeSweepByte(size_t index, UnsignedByte sweepByte);

	static const PathfindCell *s_groundFirst;
	static uintptr_t s_groundBytes;
	static UnsignedByte *s_groundSweep;
	static size_t s_groundColumnHeight;
	static size_t s_sweepBlocksPerColumn;
	static UnsignedByte *s_sweepBlocks;
	static UnsignedByte *s_sweepBlockCounts;	///< The cells of each square with each of its bits
#endif

	PathfindCellInfo *m_info;
	ObjectID m_obstacleID;	                  ///< the object ID who overlaps this cell
	UnsignedInt m_blockedByAlly : 1;          ///< True if this cell is blocked by an allied unit.
	UnsignedInt m_obstacleIsFence : 1;        ///< True if occupied by a fence.
	UnsignedInt m_obstacleIsTransparent : 1;  ///< True if obstacle is transparent (undefined if obstacleid is invalid)

	zoneStorageType m_zone : ZONE_BITS;              ///< Zone. Each zone is a set of adjacent terrain type.  If from & to in the same zone, you can successfully pathfind.  If not,
	                                          /// you still may be able to if you can cross multiple terrain types.
	UnsignedShort m_aircraftGoal : 1;         ///< This is an aircraft goal cell.
	UnsignedShort m_pinched : 1;              ///< This cell is surrounded by obstacle cells.
	UnsignedByte m_type : 4;                  ///< what type of cell terrain this is.
	UnsignedByte m_flags : 4;                 ///< what type of units are in or moving through this cell.
	UnsignedByte m_connectsToLayer : 4;       ///< This cell can pathfind onto this layer, if > LAYER_TOP.
	UnsignedByte m_layer : 4;                 ///< Layer of this cell.
};

typedef PathfindCell *PathfindCellP;
#if !RETAIL_COMPATIBLE_PATHFINDING && defined(__x86_64__)
static_assert(sizeof(PathfindCell) == 24, "The 16 bits of the zone fit in the padding of a cell");
#endif
