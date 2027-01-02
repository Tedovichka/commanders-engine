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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: PartitionManager.h //////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//
//                       Westwood Studios Pacific.
//
//                       Confidential Information
//                Copyright (C) 2001 - All Rights Reserved
//
//-----------------------------------------------------------------------------
//
// Project:    RTS3
//
// File name:  PartitionManager.h
//
// Created:    Steven Johnson, September 2001
//
// Desc:       Partition management, this system will allow us to partition the
//						 objects in space, iterate objects in specified volumes,
//						 regions, by types and other properties.
//
//-----------------------------------------------------------------------------

#pragma once

//-----------------------------------------------------------------------------
//           Includes
//-----------------------------------------------------------------------------
#include "Common/GameCommon.h"	// ensure we get DUMP_PERF_STATS, or not
#include "Common/GameRules.h"
#include "GameLogic/ObjectIter.h"
#include "Common/ObjectStatusTypes.h"
#include "Common/KindOf.h"
#include "Common/Snapshot.h"
#include "Common/Geometry.h"
#include "GameClient/Display.h"	// for ShroudLevel

//-----------------------------------------------------------------------------
//           defines
//-----------------------------------------------------------------------------

/*
	Note, this isn't very accurate currently, so use with caution. (srj)
*/
#define PM_CACHE_TERRAIN_HEIGHT

/*
	5% speed improvement, at cost of more memory.
*/
#define FASTER_GCO

const Real HUGE_DIST = 1000000.0f;

//-----------------------------------------------------------------------------
//           Type Definitions
//-----------------------------------------------------------------------------

struct Coord3D;

class CellAndObjectIntersection;
class Object;
class PartitionManager;
class PartitionData;
class PartitionFilter;
class PartitionCell;
class Player;
class PolygonTrigger;
class Squad;
class Bridge;
class Team;
class ThingTemplate;
class GhostObject;
class CommandButton;

enum CommandSourceType CPP_11(: Int);

// ----------------------------------------------------------------------------------------------
enum ValueOrThreat CPP_11(: Int)
{
	VOT_CashValue = 1,
	VOT_ThreatValue,
};

// ----------------------------------------------------------------------------------------------
enum FindPositionFlags CPP_11(: Int)
{
	FPF_NONE															= 0x00000000,		// no options, default behavior
	FPF_IGNORE_WATER											= 0x00000001,		// a position found underwater is ok
	FPF_WATER_ONLY												= 0x00000002,		// find positions in the water only
	FPF_IGNORE_ALL_OBJECTS								= 0x00000004,		// ignore all objects, positions inside objects are ok
	FPF_IGNORE_ALLY_OR_NEUTRAL_UNITS			= 0x00000008,		// ignore friendly units (requires relationshipObject)
	FPF_IGNORE_ALLY_OR_NEUTRAL_STRUCTURES	= 0x00000010,		// ignore friendly structures (requires relationshipObject)
	FPF_IGNORE_ENEMY_UNITS								= 0x00000020,		// ignore enemy units (requires relationshipObject)
	FPF_IGNORE_ENEMY_STRUCTURES						= 0x00000040,		// ignore enemy structures (requires relationshipObject)
	FPF_USE_HIGHEST_LAYER									= 0x00000080,		// examine pos on highest layer at given xy (rather than on ground layer)
	FPF_CLEAR_CELLS_ONLY									= 0x00000100,		// Reject anything that is not PathFindCell::Clear
};
// ----------------------------------------------------------------------------------------------

const Real RANDOM_START_ANGLE = -99999.9f;			///< no start angle (an unlikely number to use for the start angle)

struct FindPositionOptions
{
	FindPositionOptions()
	{
		flags									= FPF_NONE;
		minRadius							= 0.0f;
		maxRadius							= 0.0f;
		startAngle						= RANDOM_START_ANGLE;
		maxZDelta							= 1e10f;	// ie, any z delta.
		ignoreObject					= nullptr;
		sourceToPathToDest    = nullptr;
		relationshipObject		= nullptr;
	};
	FindPositionFlags flags;					///< flags for finding the legal position
	Real minRadius;										///< min radius to search around
	Real maxRadius;										///< max radius to search around
	Real startAngle;									///< use this angle to start the search at
	Real maxZDelta;										///< maximum delta-z we will allow
	const Object *ignoreObject;				///< ignore this object in legal position checks
	const Object *sourceToPathToDest;	///< object that must be able to path to the position chosen
	const Object *relationshipObject;	///< object to use for relationship tests
};

//=====================================
/** */
//=====================================
enum DistanceCalculationType CPP_11(: Int)
{
	FROM_CENTER_2D					= 0,	///< measure from Object center in 2d.
	FROM_CENTER_3D					= 1,	///< measure from Object center in 3d.
	FROM_BOUNDINGSPHERE_2D	= 2,	///< measure from Object bounding sphere in 2d.
	FROM_BOUNDINGSPHERE_3D	= 3,	///< measure from Object bounding sphere in 3d.

	DISTANCE_CALCULATION_TYPE_COUNT
};

//=====================================
/**
	a Plain Old Data structure that is used to get optional results from collidesWith().
*/
struct CollideLocAndNormal
{
	Coord3D loc;
	Coord3D normal;
};

//=====================================
/**
	PartitionContactList is a utility class used by the Partition Manager
	to hold potential collisions as it updates objects in the partition.
	It stores pairs of potentially-colliding objects (eliminating duplicates)
	for processing after all partitions are updated.
*/
//=====================================
class PartitionContactList;


//=====================================
/**
	This class (often called COI for short) is the abstraction
	of the intersection between an Object and a Partition Cell.
	For every Cell that an Object's geometry touches, even partially,
	we allocate a COI. This allows us to maintain an efficient two-way
	list, such that for every Object, we know the Cells that it touches;
	and, for every Cell, we know the Objects that touch it.
*/
//=====================================
class CellAndObjectIntersection	// not MPO: we allocate these in arrays
{
private:
	PartitionCell							*m_cell;									///< the cell being touched
	PartitionData							*m_module;								///< the module (and thus, Object) touching
	CellAndObjectIntersection *m_prevCoi, *m_nextCoi;		///< if in use, next/prev in this cell. if not in use, next/prev free in this module.
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	Int												m_owner;									///< if in use, the player the cell counts the module to, or -1 (see getOwner)
	Bool											m_blocksSight;						///< if in use, whether the cell counts it among what may hide the ground behind it (PartitionManager::countSightBlocker)
#endif

public:

	// Note, we allocate these in arrays, thus we must have a default ctor (and NOT descend from MPO)
	CellAndObjectIntersection();
	~CellAndObjectIntersection();

	/**
		make 'this' refer to the specified cell and module. Normally, this
		involves updated the member variables and adding 'this' to the Cell's
		list of COIs.
	*/
	void addCoverage(PartitionCell *cell, PartitionData *module);

	/**
		make 'this' refer to nothing at all. this involves resetting the member
		variables to null, and removing 'this' from the Cell's list of COI's.
	*/
	void removeAllCoverage();

	/**
		return the Cell for this COI (null if the COI is not in use)
	*/
	PartitionCell *getCell() { return m_cell; }

	/**
		return the Module for this COI (null if the COI is not in use)
	*/
	PartitionData *getModule() { return m_module; }

	/**
		return the previous COI in the Cell's list of COIs.
	*/
	CellAndObjectIntersection *getPrevCoi() { return m_prevCoi; }

	/**
		return the next COI in the Cell's list of COIs.
	*/
	CellAndObjectIntersection *getNextCoi() { return m_nextCoi; }

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @performance tedovichka 01/11/2026 The player whose bit the cell has for the module,
	// as PartitionData::getPresenceOwner, or -1 if none: a search with owners passes over the objects of
	// other players without reading their modules and objects, as it passes over whole cells.
	Int getOwner() const { return m_owner; }
	Bool blocksSight() const { return m_blocksSight; }
	void friend_setOwner(Int owner) { m_owner = (owner >= 0 && owner < MAX_PLAYER_COUNT) ? owner : -1; }
#endif

	// only for use by PartitionCell.
	void friend_addToCellList(CellAndObjectIntersection **pListHead);
	void friend_removeFromCellList(CellAndObjectIntersection **pListHead);
};

/**
	This class encapsulates one area interaction with PartitionCells.  The user decides what to do with it.
*/
class SightingInfo : public MemoryPoolObject, public Snapshot
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE( SightingInfo, "SightingInfo" );

public:

	SightingInfo();
	void reset();
	Bool isInvalid() const;

	Coord3D					m_where;
	Real						m_howFar;
	PlayerMaskType	m_forWhom;	// ask not for whom the sighting is masked; it masks for thee

	UnsignedInt			m_data;			// Threat and value use as the value.  Sighting uses it for a Timestamp

	// TheSuperHackers @feature tedovichka 29/12/2026 With the rule BlockedSight the cells of a look, as SightCellFlags, row by row
	// of the square around m_where: undoing it takes away what it gave, though a building fell since. Empty: a whole circle.
	std::vector<UnsignedByte> m_revealedCells;
	Bool						m_isTimed;	///< doTimedShroudReveal(): the end of a reveal with no looker

protected:

	// snapshot method
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

};

/// What a look with the rule BlockedSight gives of a cell (SightingInfo::m_revealedCells).
enum SightCellFlags CPP_11(: UnsignedByte)
{
	SIGHT_CELL_GROUND = 0x01,	///< the cell is looked at
	SIGHT_CELL_AIR = 0x02			///< the aircraft over it are, whatever hides the ground
};

//=====================================
/**
	We sometimes need to save whether or not an area was fogged or permanently revealed through a
	script. This helps us do so.
*/
//=====================================
enum
{
	STORE_DONTTOUCH = 0,
	STORE_FOG = 1,
	STORE_PERMANENTLY_REVEALED = 2
};

struct ShroudStatusStoreRestore
{
	std::vector<UnsignedByte> m_foggedOrRevealed[MAX_PLAYER_COUNT];
	Int m_cellsWide;	// m_cellsHigh is computed by m_foggedOrRevealed[0].size() / m_cellsWide
};

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
//=====================================
// TheSuperHackers @performance tedovichka 01/11/2026 What the searches over rings of cells read of a
// cell. A cell is almost 1 KB, with the shroud, threat and value of every player, and the cells of a
// large map are many times the cache: a search took a cache miss for every cell of its rings only to
// find most of them without an object it wants. The heads of all cells lie together in the
// PartitionManager, 16 bytes each, row by row like the cells.
struct PartitionCellOthers;
struct PartitionCellHead
{
	UnsignedInt64									m_ownerMask;			///< See PartitionCell::getOwnerMask
	CellAndObjectIntersection*		m_firstCoi;				///< See PartitionCell::getFirstCoiInCell
	PartitionCellOthers*				m_others;				///< See PartitionCell::getOthersOfFriendTeam, or null
};
#endif

//=====================================
/**
	The world's terrain is partitioned into a large grid of Partition Cells.
	The Cell is the fundamental unit of space in the Partition Manager.
*/
//=====================================
class PartitionCell : public Snapshot	// not MPO: allocated in an array
{
private:
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	UnsignedShort									m_ownerCount[MAX_PLAYER_COUNT];	///< How many objects of each player
#else
	CellAndObjectIntersection*		m_firstCoiInCell;	///< list of COIs in this cell (may be null).
#endif
	ShroudLevel										m_shroudLevel[MAX_PLAYER_COUNT];
#ifdef PM_CACHE_TERRAIN_HEIGHT
	Real													m_loTerrainZ;			///< lowest terrain-pt in this cell
	Real													m_hiTerrainZ;			///< highest terrain-pt in this cell
#endif
	Int														m_threatValue[MAX_PLAYER_COUNT];
	Int														m_cashValue[MAX_PLAYER_COUNT];
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	PartitionCellHead*						m_head;							///< The list of COIs in this cell and the players with objects in it; beside m_coiCount, which collisions read with the list
#endif
	Short													m_coiCount;					///< number of COIs in this cell.
	Short													m_cellX;						///< x-coord of this cell within the Partition Mgr coords (NOT in world coords)
	Short													m_cellY;						///< y-coord of this cell within the Partition Mgr coords (NOT in world coords)

public:

	// Note, we allocate these in arrays, thus we must have a default ctor (and NOT descend from MPO)
	PartitionCell();
#ifdef PM_CACHE_TERRAIN_HEIGHT
	void init(Int x, Int y, Real loZ, Real hiZ) { m_cellX = x; m_cellY = y; m_loTerrainZ = loZ; m_hiTerrainZ = hiZ; }
#else
	void init(Int x, Int y) { m_cellX = x; m_cellY = y; }
#endif
	~PartitionCell();

	// --------------- inherited from Snapshot interface --------------
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

	Int getCoiCount() const { return m_coiCount; }		///< return number of COIs touching this cell.
	Int getCellX() const { return m_cellX; }
	Int getCellY() const { return m_cellY; }

	void addLooker( Int playerIndex );
	void removeLooker( Int playerIndex );
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// addLooker and removeLooker for each of these players in turn.
	void addLookers( const Int *playerIndices, Int count );
	void removeLookers( const Int *playerIndices, Int count );
#endif
	void addShrouder( Int playerIndex );
	void removeShrouder( Int playerIndex );
	CellShroudStatus getShroudStatusForPlayer( Int playerIndex ) const;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// Bit per player index below count: whether getShroudStatusForPlayer() is CELLSHROUD_CLEAR for it.
	UnsignedInt64 getClearPlayers( Int count ) const
	{
		UnsignedInt64 players = 0;
		for (Int i = 0; i < count; ++i)
		{
			if (m_shroudLevel[i].m_currentShroud != 1 && m_shroudLevel[i].m_currentShroud != 0)
				players |= static_cast<UnsignedInt64>(1) << i;
		}
		return players;
	}
#endif

	// @todo: All of these are inline candidates
	UnsignedInt getThreatValue( Int playerIndex );
	void addThreatValue( Int playerIndex, UnsignedInt threatValue );
	void removeThreatValue( Int playerIndex, UnsignedInt threatValue );

	UnsignedInt getCashValue( Int playerIndex );
	void addCashValue( Int playerIndex, UnsignedInt cashValue );
	void removeCashValue( Int playerIndex, UnsignedInt cashValue );

	void invalidateShroudedStatusForAllCois(Int playerIndex);
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	void updateSeenStructures( Int playerIndex, Bool wentOutOfSight );
#endif

#ifdef PM_CACHE_TERRAIN_HEIGHT
	Real getLoTerrain() const { return m_loTerrainZ; }
	Real getHiTerrain() const { return m_hiTerrainZ; }
#endif

	void getCellCenterPos(Real& x, Real& y);

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	CellAndObjectIntersection *getFirstCoiInCell() { return m_head->m_firstCoi; }
	/// The players with objects in this cell, one bit a player index. Objects without a player,
	/// who are nobody's enemy, are not in it.
	UnsignedInt64 getOwnerMask() const { return m_head->m_ownerMask; }
	void friend_addOwner( Int owner );
	void friend_removeOwner( Int owner );
	/// Only for the PartitionManager, before the first COI: where the head of this cell lies.
	void friend_setHead( PartitionCellHead *head ) { m_head = head; }
	// TheSuperHackers @performance tedovichka 04/12/2026 The objects of the cell in the order of its list, except the projectiles
	// noted with that friend team in that update of the manager (PartitionData::isFriendProjectileOf): those that one of
	// the projectiles pairs with (PartitionData::addPossibleCollisions). Kept until an object that is not one of them comes
	// into the cell or leaves it (friend_noteCoverageChange), so thousands of projectiles in a cell are not read by each.
	const std::vector<PartitionData*>& getOthersOfFriendTeam( const Team* team, UnsignedInt update );
	void friend_noteCoverageChange( const PartitionData* module );
	// TheSuperHackers @feature tedovichka 21/12/2026 The shroud, threat and value of the cell for every player in bytes, for a
	// saved game of the server (PartitionManager::friend_getCellState).
	static size_t friend_getStateBytes() { return sizeof(ShroudLevel) * MAX_PLAYER_COUNT + 2 * sizeof(Int) * MAX_PLAYER_COUNT; }
	const ShroudLevel& friend_getShroudLevel( Int playerIndex ) const { return m_shroudLevel[playerIndex]; }
	void friend_getState( char *out ) const;
	void friend_setState( const char *in );
#else
	CellAndObjectIntersection *getFirstCoiInCell() { return m_firstCoiInCell; }
#endif

	#ifdef RTS_DEBUG
	void validateCoiList();
	#endif

	// intended only for CellAndObjectIntersection.
	void friend_addToCellList(CellAndObjectIntersection *coi);

	// intended only for CellAndObjectIntersection.
	void friend_removeFromCellList(CellAndObjectIntersection *coi);
};

//=====================================
/**
	A PartitionData is the part of an Object that understands
	how to maintain the Object in the space partitioning system.
*/
//=====================================
class PartitionData : public MemoryPoolObject
{
	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE(PartitionData, "PartitionDataPool" )

private:

	enum DirtyStatus
	{
		NOT_DIRTY,
		NEED_COLLISION_CHECK,
		NEED_CELL_UPDATE_AND_COLLISION_CHECK
	};

	Object											*m_object;								///< Object this module is for
	GhostObject										*m_ghostObject;							///< Temporary object used when real object is gone but player thinks it's there because of fog.
	PartitionData								*m_next;									///< next module in master list
	PartitionData								*m_prev;									///< prev module in master list
	PartitionData								*m_nextDirty;
	PartitionData								*m_prevDirty;

	Int													m_coiArrayCount;					///< number of COIs allocated (may be more than are in use)
	Int													m_coiInUseCount;					///< number of COIs that are actually in use
	CellAndObjectIntersection		*m_coiArray;							///< The array of COIs
	Int64												m_doneFlag;								///< TheSuperHackers @tweak tedovichka 01/11/2026 64 bits: the counts of the searches never wrap nor meet
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	Int													m_presenceOwner;			///< See getPresenceOwner
#endif
	DirtyStatus									m_dirtyStatus;
	ObjectShroudStatus					m_shroudedness[MAX_PLAYER_COUNT];
	ObjectShroudStatus					m_shroudednessPrevious[MAX_PLAYER_COUNT];	///<previous frames value of m_shroudedness
	Bool												m_everSeenByPlayer[MAX_PLAYER_COUNT];		///<whether this object has ever been seen by a given player.
	const PartitionCell					*m_lastCell;							///< The last cell I thought my center was in.
	// TheSuperHackers @performance tedovichka 04/12/2026 The team of a projectile that ignores the projectiles of its friends,
	// or null, as of update m_friendTeamUpdate of the manager.
	const Team									*m_friendTeam = nullptr;
	UnsignedInt									m_friendTeamUpdate = 0;
	Int64												m_contactPass = 0;				///< The last addPossibleCollisions that met this one, see there
	Int64												m_formerContactPass = 0;	///< The last one of an object that shared a cell with this one before its cells were updated
	Int64												m_ownContactPass = 0;			///< The last one of this object

	template <class Meet> void visitNeighbours(Meet meet);

	/**
		Given a shape's geometry and size parameters, calculate the maximum number of COIs
		that the object could possibly occupy.
	*/
	Int calcMaxCoiForShape(GeometryType geom, Real majorRadius, Real minorRadius, Bool isSmall);

	/**
		Given an object's geometry and size parameters, calculate the maximum number of COIs
		that the object could possibly occupy. (This simply extracts the information from the object
		and calls calcMaxCoiForShape.)
	*/
	Int calcMaxCoiForObject();

	/**
		allocate the array of COIs (m_coiArray) for this module.
	*/
	void allocCoiArray();

	/**
		free the array of COIs (m_coiArray) for this module (if any).
	*/
	void freeCoiArray();

	/**
			marks self as touching no cells. (and any previous cells as not touching self!)
	*/
	void removeAllTouchedCells();

	/**
		this discards all current 'touch' information (via removeAllTouchedCells) and recalculates
		the cells touched by this module, based on the object's geometry. this will be called frequently and so
		needs to be as efficient as possible.
	*/
	void updateCellsTouched();

	/**
		If you imagine the array of Partition Cells as pixels, then this method
		'sets' the pixel [cell] at cell coordinate (x, y).
	*/
	void addSubPixToCoverage(PartitionCell *cell);

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// With the rule BlockedSight: each cell that the shape overlaps, for the client of the mod sees and hides by those.
	void doExactFill(GeometryType geom, Real centerX, Real centerY, Real majorRadius, Real minorRadius, Real angle);
#endif

	/**
		fill in the pixels covered by the given 'small' shape with the given
		center and radius. 'small' shapes are special in that they
		are always assumed to cover at most 4 Cells, and so we can use
		a more efficient special-purpose filler, rather than a general
		rasterizer.
	*/
	void doSmallFill(
		Real centerX,
		Real centerY,
		Real radius
	);

	/// helper function for doCircleFill.
	void hLineCircle(Int x1, Int x2, Int y);

	/**
		fill in the pixels covered by the given circular shape with the given
		center and radius. Note that this is used for both spheres and cylinders.
	*/
	void doCircleFill(
		Real centerX,
		Real centerY,
		Real radius
	);

	/**
		A more advanced implementation of doCircleFill that is 100% accurate.
	*/
	void doCircleFillPrecise(Real centerX, Real centerY, Real radius);

	/**
		fill in the pixels covered by the given rectangular shape with the given
		center, dimensions, and rotation.
	*/
	void doRectFill(
		Real centerX,
		Real centerY,
		Real halfsizeX,
		Real halfsizeY,
		Real angle
	);

	/**
		do a careful test of the geometries of 'this' and 'that', and return
		true iff the geometries touch (or intersect). if true is returned,
		loc will be filled in to the collision location, and normal will be
		filled in to the normal to the surface of 'this' at the collide location.
	*/
	Bool collidesWith(const PartitionData *that, CollideLocAndNormal *cinfo) const;

public:

	PartitionData();

	void attachToObject( Object* object );
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// The player that the cells of this object count it to: the index of its controlling player, or
	/// -1. Follows the object to another player, with the counts of its cells.
	Int getPresenceOwner() const { return m_presenceOwner; }
	void friend_setPresenceOwner( Int owner );
#endif
	void detachFromObject();
	void attachToGhostObject(GhostObject* object);
	void detachFromGhostObject();

	void setNext( PartitionData *next ) { m_next = next; }			///< set next pointer
	PartitionData *getNext() { return m_next; }						///< get the next pointer
	void setPrev( PartitionData *prev ) { m_prev = prev; }			///< set the prev pointer
	PartitionData *getPrev() { return m_prev; }						///< get the prev pointer

	/// mark the given module as being "dirty", needing recalcing during next update phase.
	// if needToUpdateCells is true, we'll recalc the partition cells it touches and do collision testing.
	// if needToUpdateCells is false, we'll just do the collision testing.
	void makeDirty(Bool needToUpdateCells);

	Bool isInNeedOfUpdatingCells() const { return m_dirtyStatus == NEED_CELL_UPDATE_AND_COLLISION_CHECK; }
	Bool isInNeedOfCollisionCheck() const { return m_dirtyStatus != NOT_DIRTY; }

	void invalidateShroudedStatusForPlayer(Int playerIndex);
	void invalidateShroudedStatusForAllPlayers();

	ObjectShroudStatus getShroudedStatus(Int playerIndex);

	/// Whether any of the cells that the object covers is like that for the player.
	Bool hasCell( Int playerIndex, CellShroudStatus status ) const;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// What getShroudedStatus() returns when it would return its last status without doing anything,
	/// else OBJECTSHROUD_INVALID: then getShroudedStatus() must be asked.
	ObjectShroudStatus peekShroudedStatus(Int playerIndex) const;
#endif

	Int wasSeenByAnyPlayers() const	///<check if a player in the game has seen the object but is now looking at fogged version.
	{
		Int i=0;
		for (; i<MAX_PLAYER_COUNT; i++)
			if (m_everSeenByPlayer[i] && m_shroudedness[i] == OBJECTSHROUD_FOGGED)
				return i;
		return i;
	}


	Int getControllingPlayerIndex() const;

	/**
		enumerate the objects that share space with 'this'
		(ie, the objects in the same Partition Cells) and
		add 'em to the given contact list. also, if self
		is intersecting the ground, add it to the list as a possible
		collide-with-ground.
	*/
	void addPossibleCollisions(PartitionContactList *ctList, Bool cellsUpdated);
	void noteFormerNeighbours();		///< to be called before the cells are updated, when addPossibleCollisions follows

	Object *getObject() { return m_object; }				///< return the Object that owns this module
	const Object *getObject() const { return m_object; }				///< return the Object that owns this module
	void friend_setObject(Object *object) { m_object = object;}	///< to be used only by the partition manager.
	GhostObject *getGhostObject() const { return m_ghostObject; }	///< return the ghost object that serves as fogged memory of object.
	void friend_setGhostObject(GhostObject *object) {m_ghostObject=object;}	///<used by ghost object manager to free link to partition data.
	void friend_setShroudednessPrevious(Int playerIndex,ObjectShroudStatus status); ///<only used to restore state after map border resizing and/or xfer!
	ObjectShroudStatus friend_getShroudednessPrevious(Int playerIndex) {return m_shroudednessPrevious[playerIndex];}

	void friend_removeAllTouchedCells() { removeAllTouchedCells(); }	///< this is only for use by PartitionManager
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @feature tedovichka 21/12/2026 For a saved game of the server, only for the PartitionManager: the cell
	// that the module last had its center in, and a cell it covers, as the update of the cells had them.
	const PartitionCell *friend_getLastCell() const { return m_lastCell; }
	void friend_setLastCell( const PartitionCell *cell ) { m_lastCell = cell; }
	void friend_addCoverage( PartitionCell *cell ) { addSubPixToCoverage( cell ); }
#endif
	void friend_updateCellsTouched()	{ updateCellsTouched(); } ///< this is only for use by PartitionManager
	Int friend_getCoiInUseCount() { return m_coiInUseCount; } ///< this is only for use by PartitionManager
	PartitionData* friend_getNextDirty() const { return m_nextDirty; } ///< this is only for use by PartitionManager
	void friend_setFriendTeam(const Team* team, UnsignedInt update) { m_friendTeam = team; m_friendTeamUpdate = update; } ///< this is only for use by PartitionManager
	const Team* friend_getFriendTeam() const { return m_friendTeam; }
	Bool isFriendProjectileOf(const Team* team, UnsignedInt update) const { return team != nullptr && m_friendTeam == team && m_friendTeamUpdate == update; }
	Bool friend_collidesWith(const PartitionData *that, CollideLocAndNormal *cinfo) const { return collidesWith(that, cinfo); }	///< this is only for use by PartitionContactList

	// these are only for use by getClosestObjects.
	// (note, if we ever use other bits in this, smarten this up...)
	Int64 friend_getDoneFlag() { return m_doneFlag; }
	void friend_setDoneFlag(Int64 i) { m_doneFlag = i; }

	Bool isInListDirtyModules(PartitionData* const* pListHead) const
	{
		Bool result = (*pListHead == this || m_prevDirty || m_nextDirty);
		DEBUG_ASSERTCRASH(result == (m_dirtyStatus != NOT_DIRTY), ("dirty flag mismatch"));
		return result;
	}
	void prependToDirtyModules(PartitionData** pListHead)
	{
		DEBUG_ASSERTCRASH((m_dirtyStatus != NOT_DIRTY), ("dirty flag mismatch"));
		m_nextDirty = *pListHead;
		if (*pListHead)
			(*pListHead)->m_prevDirty = this;
		*pListHead = this;
	}
	void removeFromDirtyModules(PartitionData** pListHead)
	{
		m_dirtyStatus = NOT_DIRTY;
		if (m_nextDirty)
			m_nextDirty->m_prevDirty = m_prevDirty;
		if (m_prevDirty)
			m_prevDirty->m_nextDirty = m_nextDirty;
		else
			*pListHead = m_nextDirty;
		m_prevDirty = 0;
		m_nextDirty = 0;
	}

};

//=====================================
/**
	this is an ABC. PartitionData::iterate allows you to pass multiple filters
	to filter out objects you don't want. it calls this method on the objects
	in question; any that get false returned, are not iterated. Note that
	either modMain or posMain will be null, but not both: the filter must be aware
	of this, and respond appropriately. (ie, the filter may be used for filtering
	against an object, or against a position.)
*/
#ifdef FASTER_GCO
// TheSuperHackers @performance tedovichka 01/11/2026 A search that looks at the objects ring by ring
// of cells outwards and decides itself when the rest is too far to matter. See visitObjectsOutwards.
class PartitionRingVisitor
{
public:
	virtual ~PartitionRingVisitor() { }
	/// An object the filters allow, within the range of the search.
	virtual void visit(Object *obj) = 0;
	/// Whether objects that are at least minDist away (from boundary to boundary in 2D) still matter.
	virtual Bool needsFarther(Real minDist) const = 0;
};
#endif

class PartitionFilter
{
public:
	virtual Bool allow(Object *objOther) = 0;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() = 0;
#endif
};

//=====================================
/**
	Reject any objects that aren't currently flying.
*/
class PartitionFilterIsFlying : public PartitionFilter
{
public:
	PartitionFilterIsFlying() { }
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterIsFlying"; }
#endif
};

//=====================================
class PartitionFilterWouldCollide : public PartitionFilter
{
private:
	Coord3D m_position;
	GeometryInfo m_geom;
	Real m_angle;
  Bool m_desiredCollisionResult;  // collision must match this for allow to return true
public:
	PartitionFilterWouldCollide(const Coord3D& pos, const GeometryInfo& geom, Real angle, Bool desired);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterWouldCollide"; }
#endif
};

//=====================================
/**
	Reject any objects that aren't controlled by the same player.
*/
class PartitionFilterSamePlayer : public PartitionFilter
{
private:
	const Player *m_player;
public:
	PartitionFilterSamePlayer(const Player *player) : m_player(player) { }
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterSamePlayer"; }
#endif
};

//=====================================
/**
	Reject any objects that don't match the alliance
	affiliations compared with 'm_obj'. You
	may reject objects that are allied, neutral,
	or enemy with respect to it.
*/
class PartitionFilterRelationship : public PartitionFilter
{
private:
	const Object *m_obj;
	Int m_flags;
public:
	enum RelationshipAllowTypes
	{
		ALLOW_ALLIES					= (1<<ALLIES),		///< allow objects that m_obj considers allies
		ALLOW_ENEMIES					= (1<<ENEMIES),		///< allow objects that m_obj considers enemy
		ALLOW_NEUTRAL					= (1<<NEUTRAL)		///< allow objects that m_obj considers neutral
	};
	PartitionFilterRelationship(const Object *obj, Int flags) : m_obj(obj), m_flags(flags) { }
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterRelationship"; }
#endif
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	/// The players whose objects the filter of obj with these flags may let through, one bit a
	/// player index, for the owners of a search (see PartitionCell::getOwnerMask). The relationship
	/// of obj to an object depends on the player of the object alone, unless the team or the player
	/// of obj has a relationship to a particular team, when it is every player.
	static UnsignedInt64 possibleOwners(const Object *obj, Int flags);
	UnsignedInt64 possibleOwners() const { return possibleOwners(m_obj, m_flags); }
#endif
};

//=====================================
/**
	Reject any objects that aren't on the specific
	team.
*/
class PartitionFilterAcceptOnTeam : public PartitionFilter
{
private:
	const Team *m_team;
public:
	PartitionFilterAcceptOnTeam(const Team *team);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterAcceptOnTeam"; }
#endif
};

//=====================================
/**
	Reject any objects that aren't on the specific
	squad.
*/
class PartitionFilterAcceptOnSquad : public PartitionFilter
{
private:
	const Squad *m_squad;
public:
	PartitionFilterAcceptOnSquad(const Squad *squad);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterAcceptOnSquad"; }
#endif
};

//=====================================
/**
	Reject any objects that are not within clear line-of-sight
	of a given object. "Line of sight" takes into account
	terrain (ie, no hills between 'em) but does not
	yet take into account structures. Note that this
	requires more computation that other filters, so
	this should generally put toward the end of the filter
	list so that simpler filters can reject other (simpler)
	cases earlier.
*/
class PartitionFilterLineOfSight : public PartitionFilter
{
private:
	const Object *m_obj;
public:
	PartitionFilterLineOfSight(const Object *obj);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterLineOfSight"; }
#endif
};

//=====================================
/**
	Only objects that Can Possibly be attacked by the given object
*/
class PartitionFilterPossibleToAttack : public PartitionFilter
{
private:
	const Object *m_obj;
	CommandSourceType m_commandSource;
	AbleToAttackType m_attackType;
public:
	PartitionFilterPossibleToAttack(AbleToAttackType t, const Object *obj, CommandSourceType commandSource);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterPossibleToAttack"; }
#endif
};

//=====================================
/**
	Only objects that Can Possibly be entered by the given object
*/
class PartitionFilterPossibleToEnter : public PartitionFilter
{
private:
	const Object *m_obj;
	CommandSourceType m_commandSource;

public:
	PartitionFilterPossibleToEnter(const Object *obj, CommandSourceType commandSource);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterPossibleToEnter"; }
#endif
};

//=====================================
/**
	Only objects that Can Possibly be hijacked by the given object
*/
class PartitionFilterPossibleToHijack : public PartitionFilter
{
private:
	const Object *m_obj;
	CommandSourceType m_commandSource;

public:
	PartitionFilterPossibleToHijack(const Object *obj, CommandSourceType commandSource);
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterPossibleToHijack"; }
#endif
};

//=====================================
/**
 * Accept only the last object who attacked me. Very fast.
 */
class PartitionFilterLastAttackedBy : public PartitionFilter
{
private:
	ObjectID m_lastAttackedBy;
public:
	PartitionFilterLastAttackedBy(Object *obj);
	virtual Bool allow(Object *other) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterLastAttackedBy"; }
#endif
};

//=====================================
/**
	Only objects that match the given masks are accepted.
*/
class PartitionFilterAcceptByObjectStatus : public PartitionFilter
{
private:
	ObjectStatusMaskType m_mustBeSet, m_mustBeClear;
public:
	PartitionFilterAcceptByObjectStatus( ObjectStatusMaskType mustBeSet, ObjectStatusMaskType mustBeClear) : m_mustBeSet(mustBeSet), m_mustBeClear(mustBeClear) { }
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterAcceptByObjectStatus"; }
#endif
};

//=====================================
/**
	Just like PartitionFilterAcceptByObjectStatus, except that objects
	that match the given masks are REJECTED.
*/
class PartitionFilterRejectByObjectStatus : public PartitionFilter
{
private:
	ObjectStatusMaskType m_mustBeSet, m_mustBeClear;
public:
	PartitionFilterRejectByObjectStatus( ObjectStatusMaskType mustBeSet, ObjectStatusMaskType mustBeClear )
		: m_mustBeSet(mustBeSet), m_mustBeClear(mustBeClear)
	{
	}
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterRejectByObjectStatus"; }
#endif
};

//=====================================
/**
	Objects that are stealthed and not detected or disguised are accepted or rejected based on allow bool.
*/
class PartitionFilterStealthedAndUndetected : public PartitionFilter
{
private:
	const Object *m_obj;
	Bool m_allow;
public:
	PartitionFilterStealthedAndUndetected( const Object *obj, Bool allow ) { m_obj = obj; m_allow = allow; }
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterStealthedAndUndetected"; }
#endif
};

//=====================================
/**
	Only objects that match the given masks are accepted.
*/
class PartitionFilterAcceptByKindOf : public PartitionFilter
{
private:
	KindOfMaskType m_mustBeSet, m_mustBeClear;
public:
	PartitionFilterAcceptByKindOf(const KindOfMaskType& mustBeSet, const KindOfMaskType& mustBeClear) : m_mustBeSet(mustBeSet), m_mustBeClear(mustBeClear) { }
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterAcceptByKindOf"; }
#endif
};

//=====================================
/**
	Just like PartitionFilterAcceptByKindOf, except that objects
	that match the given masks are REJECTED.
*/
class PartitionFilterRejectByKindOf : public PartitionFilter
{
private:
	KindOfMaskType m_mustBeSet, m_mustBeClear;
public:
	PartitionFilterRejectByKindOf(const KindOfMaskType& mustBeSet, const KindOfMaskType& mustBeClear)
		: m_mustBeSet(mustBeSet), m_mustBeClear(mustBeClear)
	{
	}
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterRejectByKindOf"; }
#endif
};

//=====================================
/**
 * Reject any objects "behind" the given object.
 * This is a 3D check.
 */
class PartitionFilterRejectBehind: public PartitionFilter
{
private:
	Object *m_obj;
public:
	PartitionFilterRejectBehind( Object *obj );
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterRejectBehind"; }
#endif
};

//=====================================
/**
 * Allow only living victims
 */
class PartitionFilterAlive : public PartitionFilter
{
public:
	PartitionFilterAlive() { }
protected:
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterAlive"; }
#endif
};

//=====================================
/**
 * If obj is on the map, reject all off-map objects.
 * If obj is off the map, reject all on-map objects.
 */
class PartitionFilterSameMapStatus : public PartitionFilter
{
private:
	const Object *m_obj;
public:
	PartitionFilterSameMapStatus(const Object *obj) : m_obj(obj) { }
protected:
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterSameMapStatus"; }
#endif
};

//=====================================
/**
 * If obj is on the map, accept it.
 */
class PartitionFilterOnMap : public PartitionFilter
{
public:
	PartitionFilterOnMap() { }
protected:
	virtual Bool allow(Object *objOther) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterOnMap"; }
#endif
};

//=====================================
/**
 * Reject buildings, unless they can attack, or
 * we are the computer-controlled AI and the building
 * is owned by the enemy.
 */
class PartitionFilterRejectBuildings : public PartitionFilter
{
private:
	const Object *m_self;
	Bool m_acquireEnemies;
public:
	PartitionFilterRejectBuildings(const Object *o);
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterRejectBuildings"; }
#endif
};

//=====================================
/**
 * Accept/Reject Insignificant buildings
 * Note: This will allow things that
 */
class PartitionFilterInsignificantBuildings : public PartitionFilter
{
private:
	Bool m_allowNonBuildings;
	Bool m_allowInsignificant;
public:
	PartitionFilterInsignificantBuildings(Bool allowNonBuildings, Bool allowInsignificant) :
			m_allowNonBuildings(allowNonBuildings), m_allowInsignificant(allowInsignificant) {}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterInsignificantBuildings"; }
#endif
};

//=====================================
/**
 * Accept if they are clear, not fogged or shrouded
 */
class PartitionFilterFreeOfFog : public PartitionFilter
{
private:
	Int m_comparisonIndex;
public:
	PartitionFilterFreeOfFog(Int toWhom) :
			m_comparisonIndex(toWhom){}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterFreeOfFog"; }
#endif
};

//=====================================
/**
 * Accept repulsor (enemies, or flagged as repulsor).
 */
class PartitionFilterRepulsor : public PartitionFilter
{
private:
	const Object *m_self;
public:
	PartitionFilterRepulsor(const Object *o) : m_self(o) { }
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterRepulsor"; }
#endif
};

//=====================================
/**
 * Reject all objects outside of the irregularly shaped area defined by the set of points
 * passed in at creation. This is done using the even-odd rule against the points, assuming
 * that the area is closed.
 */
class PartitionFilterIrregularArea : public PartitionFilter
{
private:
	Coord3D *m_area;
	Int m_numPointsInArea;

public:
	PartitionFilterIrregularArea(Coord3D* area, Int numPointsInArea) : m_area(area), m_numPointsInArea(numPointsInArea) {}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterIrregularArea"; }
#endif
};

//=====================================
/**
 * Reject all objects inside the irregularly trigger area
 * passed in at creation. This is done using the even-odd rule against the points, assuming
 * that the area is closed.
 */
class PartitionFilterPolygonTrigger : public PartitionFilter
{
private:
	const PolygonTrigger *m_trigger;

public:
	PartitionFilterPolygonTrigger(const PolygonTrigger *trigger) : m_trigger(trigger) {}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterPolygonTrigger"; }
#endif
};

//=====================================
/**
 * Reject all objects that aren't (or are) the player
 * passed in at creation. .
 */
class PartitionFilterPlayer : public PartitionFilter
{
private:
	const Player *m_player;
	Bool  m_match;

public:
	PartitionFilterPlayer(const Player *player, Bool match) : m_player(player), m_match(match) {}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterPlayer"; }
#endif
};

//=====================================
/**
 * Allow or reject (based on match) all Objects whose affiliation matches one of those
 * specified by
 */
class PartitionFilterPlayerAffiliation : public PartitionFilter
{
private:
	const Player *m_player;
	Bool  m_match;
	UnsignedInt m_affiliation;

public:
	// whichAffiliation should use AllowPlayerRelationship flags specified in PlayerList.h
	PartitionFilterPlayerAffiliation(const Player *player, UnsignedInt whichAffiliation, Bool match)
		: m_player(player), m_affiliation(whichAffiliation), m_match(match)
	{
	}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterPlayerAffiliation"; }
#endif
};

//=====================================
/**
 * Accept all objects that aren't (or are) the thing
 * passed in at creation. .
 */
class PartitionFilterThing : public PartitionFilter
{
private:
	const ThingTemplate *m_tThing;
	Bool  m_match;

public:
	PartitionFilterThing(const ThingTemplate *thing, Bool match) : m_tThing(thing), m_match(match) {
		DEBUG_ASSERTCRASH(m_tThing != nullptr, ("ThingTemplate for PartitionFilterThing is null"));
	}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterThing"; }
#endif
};

//=====================================
/**
 * Accept all objects that can/cannot be garrisoned by anyone.
 */
class PartitionFilterGarrisonable : public PartitionFilter
{
private:
	Player *m_player;
	Bool  m_match;

public:
	PartitionFilterGarrisonable( Bool match ) : m_match(match)
	{
		m_player = nullptr;
	}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterGarrisonable"; }
#endif
};

//=====================================
/**
 * Accept all objects that can/cannot be garrisoned by source *Player*.
 */
class PartitionFilterGarrisonableByPlayer : public PartitionFilter
{
private:
	Player *m_player;
	Bool  m_match;
	CommandSourceType m_commandSource;

public:
	PartitionFilterGarrisonableByPlayer( Player *player, Bool match, CommandSourceType commandSource ):
			m_player(player), m_match(match), m_commandSource(commandSource)
	{
	}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterGarrisonableByPlayer"; }
#endif
};

//=====================================
/**
 * Accept all objects that are/n't unmanned.
 */
class PartitionFilterUnmannedObject : public PartitionFilter
{
private:
	Bool  m_match;

public:
	PartitionFilterUnmannedObject( Bool match ) : m_match(match) {}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterUnmannedObject"; }
#endif
};

//=====================================
/**
 * Accept all objects that can/cannot have object X perform a command ability on them
 */
class PartitionFilterValidCommandButtonTarget : public PartitionFilter
{
private:
	Object *m_source;
	const CommandButton *m_commandButton;
	Bool m_match;
	CommandSourceType m_commandSource;

public:
	PartitionFilterValidCommandButtonTarget( Object *source, const CommandButton *commandButton, Bool match, CommandSourceType commandSource) :
		m_source(source), m_commandButton(commandButton), m_match(match), m_commandSource(commandSource) {}
protected:
	virtual Bool allow( Object *other ) override;
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterValidCommandButtonTarget"; }
#endif
};

//=====================================
/**
	PartitionManager is the singleton class that manages the entire partition/collision
	system. It maintains the set of PartitionCells that correspond to the world system,
	and updates the PartitionDatas as needed during update phase.
*/
class PartitionManager : public SubsystemInterface, public Snapshot
{

private:

#ifdef FASTER_GCO
	typedef std::vector<ICoord2D>		OffsetVec;
	typedef std::vector<OffsetVec>	RadiusVec;
#endif

	PartitionData		*m_moduleList;		///< master partition module list

	Region3D				m_worldExtents;		///< should be same as TheTerrainLogic->getExtents()
	Real						m_cellSize;				///< edge size of each cell, in world coord space
	Real						m_cellSizeInv;		///< 1/cellSize (used for efficiency)
	Int							m_cellCountX;			///< number of cells, x
	Int							m_cellCountY;			///< number of cells, y
	Int							m_totalCellCount;	///< x * y
	PartitionCell*	m_cells;					///< array of cells
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	PartitionCellHead*	m_cellHeads;	///< the heads of m_cells, in the same order (see PartitionCellHead)
	std::vector<UnsignedInt64>	m_exploredRows;	///< noteExplored(): for each row of cells, the players of whom a cell of it changed
	UnsignedInt			m_shownGeneration;	///< noteShownForGood()
	Bool						m_foggedStructuresKnown;	///< setFoggedStructuresKnown()

	// TheSuperHackers @feature tedovichka 29/12/2026 The rule BlockedSight, see doBlockedShroudReveal(). Beside the cells rather
	// than in them, and empty without the rule.
	struct QueuedLook
	{
		SightingInfo*	sighting;
		const Object*	looker;
		Real					flatRange;
	};
	std::vector<UnsignedShort>	m_sightBlockers;	///< for each cell, the structures and shrubs in it
	std::vector<Short>					m_airLookers;			///< for each cell and player, the looks that take in the air over it
	std::vector<Real>						m_sightGround;		///< for each cell, its highest ground or standing bridge deck
	std::vector<Real>						m_sightLowest;		///< the lowest of m_sightGround in each block of cells
	std::vector<std::pair<const Bridge*, Bool> >	m_sightBridges;	///< the bridges as m_sightGround has them, and whether each stood
	std::vector<QueuedLook>			m_queuedLooks;
	Bool												m_queueingLooks;	///< update() moves the objects: they look once all stand in their cells
	std::vector<UnsignedByte>		m_timedReveals;		///< for each cell and player, the reveals of doTimedShroudReveal; empty without the rule RevealAttackers
	UnsignedInt64								m_timedRevealsChanged;	///< the players of whom one of them began or ended (takeTimedRevealsChanged())
#endif
	PartitionData*	m_dirtyModules;
	Bool						m_updatedSinceLastReset;	///< Used to force a return of OBJECTSHROUD_INVALID before update has been called.
	Bool						m_collisionsEnabled;	///< setCollisionsEnabled()
	static Bool				s_skipFriendProjectilePairs;	///< setSkipFriendProjectilePairs()
	static UnsignedInt	s_friendTeamUpdate;			///< counts the updates that noted the teams of the dirty projectiles

	std::deque<SightingInfo *> m_pendingUndoShroudReveals;	///< Anything can queue up an Undo to happen later. This is a queue, because "later" is a constant

#ifdef FASTER_GCO
	Int							m_maxGcoRadius;
	RadiusVec				m_radiusVec;
	Real						m_largestObjectRadius;	///< for visitObjectsOutwards
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @performance tedovichka 01/11/2026 The rings of m_radiusVec as runs of cells next
	// to each other in a row, in the same order: a search clips a run to the map at once, where it
	// asked for every offset whether its cell is on the map, and skips the rows and rings off the map.
	struct RingRun
	{
		Short dy;						///< the row, from the row of the center
		Short dx0, dx1;			///< the first and the last cell of the run, from the column of the center
	};
	typedef std::vector<RingRun> RingRunVec;
	static Bool isRunAboveRow(const RingRun& run, Int dy) { return run.dy < dy; }
	std::vector<RingRunVec>	m_ringRuns;					///< by ring, sorted by row and in a row by column, as m_radiusVec
	std::vector<Int>				m_ringMinSpanFrom;	///< the least max(|dx|, |dy|) of the cells of this ring and the rings after it
#endif
#endif

protected:

	/**
		This is an internal function that is used to implement the public
		getClosestObject and iterateObjects calls.
	*/
	Object *getClosestObjects(
		const Object *obj,
		const Coord3D *pos,
		Real maxDist,
		DistanceCalculationType dc,
		PartitionFilter **filters,
		SimpleObjectIterator *iter,	// if nonnull, append ALL satisfactory objects to the iterator (not just the single closest)
		Real *closestDistArg,
		Coord3D *closestVecArg,
		UnsignedInt64 owners = ~(UnsignedInt64)0	// leaves out the cells without an object of these players
	);

	void shutdown();

	/// used to validate the positions for findPositionAround family of methods
	Bool tryPosition( const Coord3D *center, Real dist, Real angle,
										const FindPositionOptions *options, Coord3D *result );

	typedef Int (*CellAlongLineProc)(PartitionCell* cell, void* userData);

	Int iterateCellsAlongLine(const Coord3D& pos, const Coord3D& posOther, CellAlongLineProc proc, void* userData);

	// note iterateCellsBreadthFirst returns the cell index that made the CellBreadthFirstProc return
	// non-Zero.
	typedef Int (*CellBreadthFirstProc)(PartitionCell* cell, void* userData);
	Int iterateCellsBreadthFirst(const Coord3D *pos, CellBreadthFirstProc proc, void *userData);

#ifdef FASTER_GCO
	Int calcMinRadius(const ICoord2D& cur);
	void calcRadiusVec();
#endif

	// These are all friend functions now. They will continue to function as before, but can be passed into
	// the DiscreteCircle::drawCircle function.
	friend void hLineAddLooker(Int x1, Int x2, Int y, void *playerIndex);
	friend void hLineRemoveLooker(Int x1, Int x2, Int y, void *playerIndex);
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	friend void hLineAddLookers(Int x1, Int x2, Int y, void *lookerPlayers);
	friend void hLineRemoveLookers(Int x1, Int x2, Int y, void *lookerPlayers);
#endif
	friend void hLineAddShrouder(Int x1, Int x2, Int y, void *playerIndex);
	friend void hLineRemoveShrouder(Int x1, Int x2, Int y, void *playerIndex);

	friend void hLineAddThreat(Int x1, Int x2, Int y, void *threatValueParms);
	friend void hLineRemoveThreat(Int x1, Int x2, Int y, void *threatValueParms);
	friend void hLineAddValue(Int x1, Int x2, Int y, void *threatValueParms);
	friend void hLineRemoveValue(Int x1, Int x2, Int y, void *threatValueParms);

	void processPendingUndoShroudRevealQueue(Bool considerTimestamp = TRUE);				///< keep popping and processing until you get to one that is in the future
	void resetPendingUndoShroudRevealQueue();					///< Just delete everything in the queue without doing anything with them
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	Int sightCellRadius( Real radius ) { const Int cells = worldToCellDist( radius ); return cells < 1 ? 1 : cells; }
	void updateSightGround();
	Real sightBlockingHeight( Int cellIndex, const Object *looker, const Object *lookerContainer );
	void findRevealedCells( const QueuedLook& look );
	void runQueuedLooks();
	void applyRevealedCells( const SightingInfo& sighting, Bool reveal );
	void insertUndoShroudReveal( SightingInfo *sighting );
	void countTimedReveal( const SightingInfo& sighting, Bool reveal );
	template <class Visit> void visitRevealedCells( const SightingInfo& sighting, Visit visit ) const;
#endif

public:

	PartitionManager();
	virtual ~PartitionManager() override;

	// --------------- inherited from Subsystem interface -------------
	virtual void init() override;			///< initialize
	virtual void reset() override;			///< system reset
	virtual void update() override;		///< system update
	// ----------------------------------------------------------------

	/// TheSuperHackers @performance tedovichka 05/11/2026 Whether update() looks for collisions: the client of the
	/// authoritative server lets nothing collide (its objects have OBJECT_STATUS_NO_COLLISIONS), and the pairs of
	/// a big battle cost it every frame. On again with reset().
	void setCollisionsEnabled(Bool enabled) { m_collisionsEnabled = enabled; }
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @bugfix tedovichka 29/12/2026 What the server tells the client of the shroud of its player
	// (ENGINE_EVENT_EXPLORED): what he explored, which a client that joins or loads a game never saw, and what a script or the
	// setting of the room shows him. A row of cells is noted for a player when one of them goes into or out of the shroud.
	void noteExplored(Int row, Int playerIndex) { m_exploredRows[static_cast<size_t>(row)] |= static_cast<UnsignedInt64>(1) << playerIndex; }
	void noteAllExplored(Int playerIndex);
	Bool isExploredNoted(Int row, Int playerIndex) const { return (m_exploredRows[static_cast<size_t>(row)] >> playerIndex & 1) != 0; }
	void clearExploredNote(Int row, Int playerIndex) { m_exploredRows[static_cast<size_t>(row)] &= ~(static_cast<UnsignedInt64>(1) << playerIndex); }
	/// The cells that a player sees with nobody there to look at them, one byte a cell, row by row: all who look at a cell less
	/// the objects, as each looked last, and the looks that are about to end. It goes over all of them: only when the generation,
	/// which goes up with each change of what is shown for good, is another one.
	void getShownForGood(Int playerIndex, std::vector<UnsignedByte>& shown) const;
	Bool isWholeMapShown(Int playerIndex) const;
	void noteShownForGood() { ++m_shownGeneration; }
	UnsignedInt getShownGeneration() const { return m_shownGeneration; }
	/// On the client of the server: an enemy structure in the fog is one that the player saw, or the server would not send it. The
	/// client that joins later never saw it itself. Off again with reset().
	void setFoggedStructuresKnown(Bool known) { m_foggedStructuresKnown = known; }
	Bool areFoggedStructuresKnown() const { return m_foggedStructuresKnown; }

	// TheSuperHackers @feature tedovichka 29/12/2026 The rule BlockedSight, of the fog of Zero Hour Reforged, whose client works
	// out the same cells from the objects it gets: a hill, a building or a tree hides the ground behind it, but not the
	// aircraft over it, and the eye is at the top of the looker. High ground sees further, up to half its range more.
	/// Looks for sighting.m_forWhom from the top of the looker, over flatRange on level ground, and notes the rest in the sighting.
	void doBlockedShroudReveal( SightingInfo *sighting, const Object *looker, Real flatRange );
	/// Queues the undo of a look with its cells, which it takes out of the sighting.
	void queueUndoShroudReveal( SightingInfo *sighting );
	void countSightBlocker( const PartitionCell *cell, Int change );
	Bool isAirSeenByPlayer( const PartitionCell *cell, Int playerIndex ) const { return m_airLookers[static_cast<size_t>(cell - m_cells) * MAX_PLAYER_COUNT + static_cast<size_t>(playerIndex)] > 0; }
	/// After a load put the sightings of the objects and of the queue back.
	void friend_recountLookers();

	// TheSuperHackers @feature tedovichka 29/12/2026 The rule RevealAttackers. No object of the player looks there, so his
	// client gets the cells from the server, with those that are shown for good (AuthoritativeServer, sendExplored).
	/// Looks for the players of the mask at a circle for that many frames.
	void doTimedShroudReveal( const Coord3D *center, Real radius, PlayerMaskType playerMask, UnsignedInt frames );
	Bool isRevealedForNow( Int x, Int y, Int playerIndex ) const { return !m_timedReveals.empty() && m_timedReveals[static_cast<size_t>( y * m_cellCountX + x ) * MAX_PLAYER_COUNT + static_cast<size_t>( playerIndex )] != 0; }
	Bool haveTimedRevealsChanged( Int playerIndex ) const { return ( m_timedRevealsChanged >> playerIndex & 1 ) != 0; }
	void clearTimedRevealsChanged( Int playerIndex ) { m_timedRevealsChanged &= ~( static_cast<UnsignedInt64>( 1 ) << playerIndex ); }
#endif
	// TheSuperHackers @performance tedovichka 04/12/2026 A pair of projectiles of one team (not its own enemy) that both ignore
	// the projectiles of their friends is not noted as a contact: their collision did nothing but mark them dirty again,
	// which orders the dirty list, so the game can go otherwise than the original from there. Off by default; the
	// server turns it on with projectilePairs=friends-pass. Thousands of shots at one target were millions of pairs.
	static void setSkipFriendProjectilePairs(Bool skip) { s_skipFriendProjectilePairs = skip; }
	static Bool isSkippingFriendProjectilePairs() { return s_skipFriendProjectilePairs; }
	static UnsignedInt getFriendTeamUpdate() { return s_friendTeamUpdate; }

	// TheSuperHackers @feature tedovichka 21/12/2026 The orders of the lists of the partition, which a loaded game of the server
	// puts back (ServerSaves.cpp): the searches of the partition find the objects of a cell in the order of its list, and the
	// update takes the dirty modules in the order of theirs. A load registers the objects in the order of the list of
	// objects, which puts them otherwise. modules: the objects of the modules in the order of the list; cells: for each cell
	// with objects, its index, the count and the objects in the order of its list; dirty: the objects of the dirty list in its
	// order, each followed by 1 if it needs its cells updated. Modules without an object (ghost objects) count as INVALID_ID.
	/// lastCells: the cell of friend_getLastCell of each module of modules, -1 for none.
	void friend_getOrder(std::vector<ObjectID>& modules, std::vector<Int>& lastCells, std::vector<UnsignedInt>& cells,
		std::vector<UnsignedInt>& dirty);
	/// Puts the orders back, and the cells of the modules that needed their cells updated as they were: the update after the
	/// load gave them new ones. The count of lists that could not be put back goes to mismatched.
	Bool friend_setOrder(const std::vector<ObjectID>& modules, const std::vector<Int>& lastCells, const std::vector<UnsignedInt>& cells,
		const std::vector<UnsignedInt>& dirty, Int& mismatched);
	/// A sighting waiting to be undone, as the queue of the partition holds it.
	struct SavedSighting
	{
		Coord3D where;
		Real howFar;
		PlayerMaskType forWhom;
		UnsignedInt data;
		std::vector<UnsignedByte> cells;
		Bool timed;
	};
	/// The shroud, threat and value of every cell (PartitionCell::friend_getState) and the queue of sightings to undo: a load
	/// lets every object look again where it is, which changes both after the save put them back.
	void friend_getCellState(std::vector<char>& cells, std::vector<SavedSighting>& undo) const;
	/// For the trace of the logic: for each player index a hash of the shroud of all cells, the cells it looks at, and those it
	/// has fogged.
	void friend_getShroudSums(std::vector<UnsignedInt>& out) const;
	Bool friend_setCellState(const std::vector<char>& cells, const std::vector<SavedSighting>& undo);
	Bool areCollisionsEnabled() const { return m_collisionsEnabled; }

	// --------------- inherited from Snapshot interface --------------
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

	Bool getUpdatedSinceLastReset() const { return m_updatedSinceLastReset; }

	void registerObject( Object *object );				///< add thing to system
	void unRegisterObject( Object *object );			///< remove thing from system
	void registerGhostObject( GhostObject* object);	///<recreate partition data needed to hold object (only used to restore after PM reset).
	void unRegisterGhostObject (GhostObject *object);	///< release partition data held for ghost object.

	void processEntirePendingUndoShroudRevealQueue(); ///< process every pending one regardless of timestamp

	/// return the number of PartitionCells in the x-dimension.
	Int getCellCountX() { DEBUG_ASSERTCRASH(m_cellCountX != 0, ("partition not inited")); return m_cellCountX; }

	/// return the number of PartitionCells in the y-dimension.
	Int getCellCountY() { DEBUG_ASSERTCRASH(m_cellCountY != 0, ("partition not inited")); return m_cellCountY; }

	/// return the PartitionCell located at cell coordinates (x,y).
	PartitionCell *getCellAt(Int x, Int y);
	const PartitionCell *getCellAt(Int x, Int y) const;

	/// A convenience function to reveal shroud at some location
	// Queuing does not give you control of the timestamp to enforce the queue.  I own the delay, you don't.
	void doShroudReveal( Real centerX, Real centerY, Real radius, PlayerMaskType playerMask);
	void undoShroudReveal( Real centerX, Real centerY, Real radius, PlayerMaskType playerMask);
	void queueUndoShroudReveal( Real centerX, Real centerY, Real radius, PlayerMaskType playerMask );

	void doShroudCover( Real centerX, Real centerY, Real radius, PlayerMaskType playerMask);
	void undoShroudCover( Real centerX, Real centerY, Real radius, PlayerMaskType playerMask);

	/// Perform threat map and value map updates.
	void doThreatAffect( Real centerX, Real centerY, Real radius, UnsignedInt threatVal, PlayerMaskType playerMask);
	void undoThreatAffect( Real centerX, Real centerY, Real radius, UnsignedInt threatVal, PlayerMaskType playerMask);
	void doValueAffect( Real centerX, Real centerY, Real radius, UnsignedInt valueVal, PlayerMaskType playerMask);
	void undoValueAffect( Real centerX, Real centerY, Real radius, UnsignedInt valueVal, PlayerMaskType playerMask);

	void getCellCenterPos(Int x, Int y, Real& xx, Real& yy);

	// find the cell that covers the world coords (wx,wy) and return its coords.
	void worldToCell(Real wx, Real wy, Int *cx, Int *cy) const;

	// given a distance in world coords, return the number of cells needed to cover that distance (rounding up)
	Int worldToCellDist(Real w);
	static Int wholeCells(Real cells);

	Object *getClosestObject(
		const Object *obj,
		Real maxDist,
		DistanceCalculationType dc,
		PartitionFilter **filters = nullptr,
		Real *closestDist = nullptr,
		Coord3D *closestDistVec = nullptr,
		UnsignedInt64 owners = ~(UnsignedInt64)0	///< only cells with an object of these players can hold what the filters let through
	);
	Object *getClosestObject(
		const Coord3D *pos,
		Real maxDist,
		DistanceCalculationType dc,
		PartitionFilter **filters = nullptr,
		Real *closestDist = nullptr,
		Coord3D *closestDistVec = nullptr,
		UnsignedInt64 owners = ~(UnsignedInt64)0	///< only cells with an object of these players can hold what the filters let through
	);

	Real getRelativeAngle2D( const Object *obj, const Object *otherObj );
	Real getRelativeAngle2D( const Object *obj, const Coord3D *pos );

	void getVectorTo(const Object *obj, const Object *otherObj, DistanceCalculationType dc, Coord3D& vec);
	void getVectorTo(const Object *obj, const Coord3D *pos, DistanceCalculationType dc, Coord3D& vec);

	// just like 'getDistance', but return the dist-sqr, meaning we save a sqrt() call if you don't need it.
	Real getDistanceSquared(const Object *obj, const Object *otherObj, DistanceCalculationType dc, Coord3D *vec = nullptr);
	Real getDistanceSquared(const Object *obj, const Coord3D *pos, DistanceCalculationType dc, Coord3D *vec = nullptr);

	// just like 'getDistanceSquared', but return the dist-sqr where the obj is at goalPos.
	Real getGoalDistanceSquared(const Object *obj, const Coord3D *goalPos, const Object *otherObj, DistanceCalculationType dc, Coord3D *vec = nullptr);
	Real getGoalDistanceSquared(const Object *obj, const Coord3D *goalPos, const Coord3D *otherPos, DistanceCalculationType dc, Coord3D *vec = nullptr);

#ifdef PM_CACHE_TERRAIN_HEIGHT
	// note that the 2d positions aren't guaranteed to be the actual spot within the cell where the terrain
	// is lowest or highest.... just the center of the relevant cell. this function is used for rough-n-quick
	// estimates only.
	Bool estimateTerrainExtremesAlongLine(const Coord3D& startWorld, const Coord3D& endWorld, Real* minZ, Real* maxZ, Coord2D* minZPos, Coord2D* maxZPos);
#endif

#ifdef DUMP_PERF_STATS
	void getPMStats(double& gcoTimeThisFrameTotal, double& gcoTimeThisFrameAvg);
#endif

#ifdef FASTER_GCO
	/**
		Gives the visitor the objects within maxDist of obj that the filters allow, ring of cells by
		ring of cells outwards from obj, and stops once the visitor needs nothing as far as the next
		ring. Unlike iterateObjectsInRange it makes no list and sorts nothing, and a search that
		knows when to stop looks at a part of the map, not all of it. The distance is
		FROM_BOUNDINGSPHERE_2D.
	*/
	/// owners leaves out the cells without an object of these players (see PartitionCell::getOwnerMask).
	void visitObjectsOutwards(const Object *obj, Real maxDist, PartitionFilter **filters, PartitionRingVisitor& visitor,
		UnsignedInt64 owners = ~(UnsignedInt64)0);

	/// The largest bounding circle of an object of this game so far.
	void noteObjectRadius(Real radius) { if (radius > m_largestObjectRadius) m_largestObjectRadius = radius; }
#endif

	SimpleObjectIterator *iterateObjectsInRange(
		const Object *obj,
		Real maxDist,
		DistanceCalculationType dc,
		PartitionFilter **filters = nullptr,
		IterOrderType order = ITER_FASTEST,
		UnsignedInt64 owners = ~(UnsignedInt64)0	///< only cells with an object of these players can hold what the filters let through
	);

	SimpleObjectIterator *iterateObjectsInRange(
		const Coord3D *pos,
		Real maxDist,
		DistanceCalculationType dc,
		PartitionFilter **filters = nullptr,
		IterOrderType order = ITER_FASTEST,
		UnsignedInt64 owners = ~(UnsignedInt64)0	///< only cells with an object of these players can hold what the filters let through
	);

	SimpleObjectIterator *iterateAllObjects(PartitionFilter **filters = nullptr);

	/**
		return the Objects that would (or would not) collide with the given
		geometry.
	*/
	SimpleObjectIterator* iteratePotentialCollisions(
		const Coord3D* pos,
		const GeometryInfo& geom,
		Real angle,
		Bool use2D = false
	);

	Bool isColliding( const Object *a, const Object *b ) const;

	/// Checks a geometry against an arbitrary geometry.
	Bool geomCollidesWithGeom( const Coord3D* pos1,
							const GeometryInfo& geom1,
							Real angle1,
							const Coord3D* pos2,
							const GeometryInfo& geom2,
							Real angle2
  ) const;

	/// finding legal positions in the world
	Bool findPositionAround( const Coord3D *center,
													 const FindPositionOptions *options,
													 Coord3D *result );

	/// return the size of a PartitionCell, in world coords.
	Real getCellSize() { return m_cellSize; }				// only for the use of PartitionData!

	/// return (1.0 / getCellSize); this is used frequently, so we cache it for efficiency
	Real getCellSizeInv() { return m_cellSizeInv; }

	/**
		return true iff there is clear line-of-sight between the two positions.
		this only takes terrain into account; it does not consider objects, units,
		trees, buildings, etc.
	*/
	Bool isClearLineOfSightTerrain(const Object* obj, const Coord3D& objPos, const Object* other, const Coord3D& otherPos);

	Bool isInListDirtyModules(PartitionData* o) const
	{
		return o->isInListDirtyModules(&m_dirtyModules);
	}
	void prependToDirtyModules(PartitionData* o)
	{
		o->prependToDirtyModules(&m_dirtyModules);
	}
	void removeFromDirtyModules(PartitionData* o)
	{
		o->removeFromDirtyModules(&m_dirtyModules);
	}
	void removeAllDirtyModules()
	{
		while (m_dirtyModules)
		{
			PartitionData *tmp = m_dirtyModules;
			removeFromDirtyModules(tmp);
		}
	}

	/**
		virtual Reveals the map for the given player, but does not override Shroud generation.  (Script)
		*/
	void revealMapForPlayer( Int playerIndex );

	/**
		Reveals the map for the given player, AND permanently disables all Shroud generation (Observer Mode).
		*/
	void revealMapForPlayerPermanently( Int playerIndex );

	/**
		Adds a layer of permanent blindness.  Used solely to undo the permanent reveal for debugging
		*/
	void undoRevealMapForPlayerPermanently( Int playerIndex );

	/**
		Resets the shroud for the given player with passive shroud (can re-explore).
		*/
	void shroudMapForPlayer( Int playerIndex );

	/** this doesn't change the actual shroud values in logic, just pushes them
		back out to the display... this should generally only be used when the local
		player changes.
		*/
	void refreshShroudForLocalPlayer();

	/**
		Shrouded has no absolute meaning.  It only makes sense to say "Shrouded for him".
	*/
	CellShroudStatus getShroudStatusForPlayer( Int playerIndex, Int x, Int y ) const;
	CellShroudStatus getShroudStatusForPlayer( Int playerIndex, const Coord3D *loc ) const;

	ObjectShroudStatus getPropShroudStatusForPlayer(Int playerIndex, const Coord3D *loc ) const;

	Real getGroundOrStructureHeight(Real posx, Real posy);

	void getMostValuableLocation( Int playerIndex, UnsignedInt whichPlayerTypes, ValueOrThreat valType, Coord3D *outLocation );
	void getNearestGroupWithValue( Int playerIndex, UnsignedInt whichPlayerTypes, ValueOrThreat valType, const Coord3D *sourceLocation,
																 Int valueRequired, Bool greaterThan, Coord3D *outLocation );

	// If saveToFog is true, then we are writing STORE_FOG.
	// If saveToFog is false, then we are writing STORE_PERMENANT_REVEAL
	void storeFoggedCells(ShroudStatusStoreRestore &outPartitionStore, Bool storeToFog) const;
	void restoreFoggedCells(const ShroudStatusStoreRestore &inPartitionStore, Bool restoreToFog);
};

// -----------------------------------------------------------------------------
inline void PartitionManager::worldToCell(Real wx, Real wy, Int *cx, Int *cy) const
{
	*cx = REAL_TO_INT_FLOOR((wx - m_worldExtents.lo.x) * m_cellSizeInv);
	*cy = REAL_TO_INT_FLOOR((wy - m_worldExtents.lo.y) * m_cellSizeInv);
}

//-----------------------------------------------------------------------------
inline Int PartitionManager::worldToCellDist(Real w)
{
	return wholeCells(w  * m_cellSizeInv);
}

//-----------------------------------------------------------------------------
/// TheSuperHackers @feature tedovichka 29/12/2026 The macro makes 6 of 5.0, so a circle whose radius is a multiple of the cells is
/// one cell wider, and so is such a map. The client of the rule BlockedSight has that mended, and must get the same cells.
inline Int PartitionManager::wholeCells(Real cells)
{
	return GameRules::has(GameRules::BLOCKED_SIGHT) ? static_cast<Int>(ceilf(cells)) : REAL_TO_INT_CEIL(cells);
}

//-----------------------------------------------------------------------------
inline PartitionCell *PartitionManager::getCellAt(Int x, Int y)
{
	return (x < 0 || y < 0 || x >= m_cellCountX || y >= m_cellCountY) ? nullptr : &m_cells[y * m_cellCountX + x];
}

//-----------------------------------------------------------------------------
inline const PartitionCell *PartitionManager::getCellAt(Int x, Int y) const
{
	return (x < 0 || y < 0 || x >= m_cellCountX || y >= m_cellCountY) ? nullptr : &m_cells[y * m_cellCountX + x];
}

//-----------------------------------------------------------------------------

#ifdef FASTER_GCO
// nothing
#else
class CellOutwardIterator
{
private:
	PartitionManager	*m_mgr;
	Int								m_cellCenterX, m_cellCenterY;
	Int								m_maxRadius;
	Int								m_cellRadius;
	Int								m_delta[2];
	Int								m_inc;
	Int								m_cnt;
	Int								m_axis;
	Int								m_iter;
	PartitionCell *nextCell(Bool skipEmpties);
public:
	CellOutwardIterator(PartitionManager *mgr, Int x, Int y);
	~CellOutwardIterator();
	PartitionCell *next() { return nextCell(false); }
	PartitionCell *nextNonEmpty() { return nextCell(true); }
	Int getCurCellRadius() const { return m_cellRadius; }
	Int getMaxRadius() const { return m_maxRadius; }
	void setMaxRadius(Int max) { m_maxRadius = max; }
};
#endif

//-----------------------------------------------------------------------------
//           Inlining
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
//           Externals
//-----------------------------------------------------------------------------
extern PartitionManager *ThePartitionManager;  ///< object manager singleton

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
// TheSuperHackers @performance tedovichka 01/11/2026 The views of the players of the server ask for the
// status of every object they do not own, for every player, every frame: mostly a status that is still valid.
inline ObjectShroudStatus PartitionData::peekShroudedStatus(Int playerIndex) const
{
	// The same tests as getShroudedStatus(), which with and without DISABLE_INVALID_PREVENTION
	// returns m_shroudedness as it is when the manager has updated and the status is neither invalid.
	const ObjectShroudStatus status = m_shroudedness[playerIndex];
	if (status == OBJECTSHROUD_INVALID || status == OBJECTSHROUD_INVALID_BUT_PREVIOUS_VALID || !ThePartitionManager->getUpdatedSinceLastReset())
		return OBJECTSHROUD_INVALID;
	return status;
}
#endif
