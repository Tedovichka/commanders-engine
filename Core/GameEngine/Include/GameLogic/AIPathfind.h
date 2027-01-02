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

// AIPathfind.h
// AI pathfinding system
// Author: Michael S. Booth, October 2001

#pragma once

#include "Common/GameType.h"
#include "Common/Snapshot.h"
//#include "GameLogic/Locomotor.h"	// no, do not include this, unless you like long recompiles
#include "GameLogic/LocomotorSet.h"

#include "Pathfinder/Path.h"
#include "Pathfinder/PathfindCell.h"
#include "Pathfinder/PathfindCellInfo.h"
#include "Pathfinder/PathfindCellList.h"
#include "Pathfinder/PathfindConstants.h"
#include "Pathfinder/PathfindLayer.h"
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include <vector>
#endif

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include <deque>
#include <set>
#endif
#include "Pathfinder/PathfindZoneManager.h"
#include "Pathfinder/PathNode.h"
#include "Pathfinder/ZoneBlock.h"

class Bridge;
class Object;
class Weapon;
class PathfindZoneManager;
class PathfindCell;

// How close is close enough when moving.

#define PATHFIND_CLOSE_ENOUGH 1.0f
#define PATH_MAX_PRIORITY 0x7FFFFFFF

#define INFANTRY_MOVES_THROUGH_INFANTRY

#if !RETAIL_COMPATIBLE_PATHFINDING
#undef RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION
#endif

  typedef UnsignedShort zoneStorageType;


//----------------------------------------------------------------------------------------------------------

// See GameType.h for
// enum {LAYER_INVALID = 0, LAYER_GROUND = 1, LAYER_TOP=2 };



struct TCheckMovementInfo;

/**
 * The pathfinding services interface provides access to the 3 expensive path find calls:
 * findPath, findClosestPath, and findAttackPath.
 * It is only available to units when their ai interface doPathfind method is called.
 * This allows the pathfinder to spread out the pathfinding over a number of frames
 * when a lot of units are trying to pathfind all at the same time.
 */
class PathfindServicesInterface {
public:
	virtual Path *findPath( Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from,
		const Coord3D *to )=0;	///< Find a short, valid path between given locations
	/** Find a short, valid path to a location NEAR the to location.
		This succeeds when the destination is unreachable (like inside a building).
		If the destination is unreachable, it will adjust the to point.  */
	virtual Path *findClosestPath( Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from,
		Coord3D *to, Bool blocked, Real pathCostMultiplier, Bool moveAllies )=0;

	/** Find a short, valid path to a location that obj can attack victim from.  */
	virtual Path *findAttackPath( const Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from,
		const Object *victim, const Coord3D* victimPos, const Weapon *weapon )=0;

	/** Patch to the exiting path from the current position, either because we became blocked,
  or because we had to move off the path to avoid other units. */
	virtual Path *patchPath( const Object *obj, const LocomotorSet& locomotorSet,
		Path *originalPath, Bool blocked ) = 0;

	/** Find a short, valid path to a location that is away from the repulsors.  */
	virtual Path *findSafePath( const Object *obj, const LocomotorSet& locomotorSet,
		const Coord3D *from, const Coord3D* repulsorPos1, const Coord3D* repulsorPos2, Real repulsorRadius ) = 0;

};

/**
 * The Pathfinding engine itself.
 */
class Pathfinder : PathfindServicesInterface, public Snapshot
{
// The following routines are private, but available through the doPathfind callback to aiInterface. jba.
private:
	virtual Path *findPath( Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from, const Coord3D *to) override;	///< Find a short, valid path between given locations
	/** Find a short, valid path to a location NEAR the to location.
		This succeeds when the destination is unreachable (like inside a building).
		If the destination is unreachable, it will adjust the to point.  */
	virtual Path *findClosestPath( Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from,
		Coord3D *to, Bool blocked, Real pathCostMultiplier, Bool moveAllies ) override;

	/** Find a short, valid path to a location that obj can attack victim from.  */
	virtual Path *findAttackPath( const Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from,
		const Object *victim, const Coord3D* victimPos, const Weapon *weapon ) override;

	/** Find a short, valid path to a location that is away from the repulsors.  */
	virtual Path *findSafePath( const Object *obj, const LocomotorSet& locomotorSet,
		const Coord3D *from, const Coord3D* repulsorPos1, const Coord3D* repulsorPos2, Real repulsorRadius ) override;

	/** Patch to the exiting path from the current position, either because we became blocked,
  or because we had to move off the path to avoid other units. */
	virtual Path *patchPath( const Object *obj, const LocomotorSet& locomotorSet,
		Path *originalPath, Bool blocked ) override;

public:
	Pathfinder();
	~Pathfinder() ;

	void reset();														///< Reset system in preparation for new map

	// --------------- inherited from Snapshot interface --------------
	virtual void crc( Xfer *xfer ) override;
	virtual void xfer( Xfer *xfer ) override;
	virtual void loadPostProcess() override;

	Bool clientSafeQuickDoesPathExist( const LocomotorSet& locomotorSet, const Coord3D *from, const Coord3D *to );  ///< Can we build any path at all between the locations	(terrain & buildings check - fast)
	Bool clientSafeQuickDoesPathExistForUI( const LocomotorSet& locomotorSet, const Coord3D *from, const Coord3D *to );  ///< Can we build any path at all between the locations	(terrain only - fast)
	Bool slowDoesPathExist( Object *obj, const Coord3D *from,
		const Coord3D *to, ObjectID ignoreObject=INVALID_ID );  ///< Can we build any path at all between the locations	(terrain, buildings & units check - slower)

	Bool queueForPath(ObjectID id);	 ///< The object wants to request a pathfind, so put it on the list to process.
	void processPathfindQueue(); ///< Process some or all of the queued pathfinds.
	void updateLogicalExtent(); ///< Take the extent of the map where the units of people may go.

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @bugfix tedovichka 01/11/2026 With thousands of units the queue stays full: the
	// pathfinder dropped new requests, and their units waited for a path forever, so orders did
	// nothing. On the authoritative server, which needs no lockstep, no request is lost, the requests
	// of human players come first, and more paths are found per frame within a time budget.
	static void setAuthoritativeServer(Bool on);
	/// For tests: the server finds paths up to its count of cells only, not as long as the frame has
	/// time, so that a game runs the same however fast the computer is.
	static void setDeterministic(Bool on) { s_deterministic = on; }
	// TheSuperHackers @feature tedovichka 21/12/2026 Where the time of the server stopped the queue: how far it got in a frame
	// depends on how fast the machine was. The live game that writes its replay notes each such stop (ServerReplay.h), and
	// the playback of the replay stops the queue at the same request instead of by the time, so that it plays the same game.
	/// The queue of a frame stopped by the time: its logic frame, the call of the queue in that frame (from 0) and the
	/// requests it took.
	typedef void (*QueueStopNoted)(UnsignedInt frame, UnsignedInt call, UnsignedInt taken);
	/// The requests the queue takes in that call of that frame before it stops, or -1 to go on as far as the cells let it.
	typedef Int (*QueueStopOf)(UnsignedInt frame, UnsignedInt call);
	/// A live game notes its stops with noted; a playback stops as played says. Null for neither.
	static void setQueueStops(QueueStopNoted noted, QueueStopOf played)
	{
		s_queueStopNoted = noted;
		s_queueStopOf = played;
		s_queueFrame = 0xFFFFFFFFu;
		s_queueCall = 0;
	}
	/// Requests waiting for their path.
	Int getQueuedPathCount() const;
	/// Paths found since the last call.
	static UnsignedInt takePathsFound();
	/// Searches that walked their budget of lines to the goal since the last call.
	static UnsignedInt takeSearchesCut();
	// TheSuperHackers @feature tedovichka 21/12/2026 What a loaded game of the server puts back (ServerSaves.cpp): the
	// requests for paths in the order of the queue and of its overflow, and the units that the cells hold. A load queues the
	// requests and registers the units in the order of the list of objects, which the pathfinder would take otherwise.
	struct UnitCell
	{
		Int layer;
		Int x, y;
		UnsignedByte flags;
		UnsignedByte aircraftGoal;
		ObjectID goalUnit, posUnit, goalAircraft;
	};
	/// What the CRC of the pathfinder reads besides its map (Pathfinder::crc), and the overflow of its queue: all of it as
	/// it was, every slot of the queue and of the walls.
	struct ServerState
	{
		std::vector<ObjectID> queue;
		Int queueHead = 0;
		Int queueTail = 0;
		std::vector<ObjectID> overflow;
		std::vector<ObjectID> wallPieces;
		Int wallPieceCount = 0;
		Real wallHeight = 0.0f;
		Int cellsAllocated = 0;
		ObjectID ignoreObstacle = INVALID_ID;
		Bool tunneling = FALSE;
	};
	void friend_getServerState(ServerState& out) const;
	/// False if the state is not of a pathfinder of this build (other sizes of the queue or the walls).
	Bool friend_setServerState(const ServerState& in);
	void friend_getUnitCells(std::vector<UnitCell>& out);
	// TheSuperHackers @bugfix tedovichka 21/12/2026 The map as the game has it, for a saved game of the server: what the terrain,
	// the obstacles and the zones put into each cell of the ground and the bridges, the bridges, and the zones. A load builds
	// them anew from the objects: the obstacle of a cell that two objects cover is the last that came, and the zones are those
	// of now, while the game calculates them again only some frames after a change.
	void friend_getMapState(std::vector<UnsignedInt>& out);
	/// False if the map is not that of the save.
	Bool friend_setMapState(const std::vector<UnsignedInt>& in);
	/// Puts the units of the cells back; the count of cells that could not take theirs.
	Int friend_setUnitCells(const std::vector<UnitCell>& cells);
	// TheSuperHackers @bugfix tedovichka 28/12/2026 Which cells have an info: a search counts those that it had to give one, and
	// a frame finds paths until the count is full. A cell of an obstacle keeps its info after a search, so the count of a
	// loaded game was another one. The lengths of the runs of cells without and with an info, in turns.
	void friend_getInfoCells(std::vector<UnsignedInt>& out);
	void friend_setInfoCells(const std::vector<UnsignedInt>& in);
	/// What the queue did in its last update, for the reports of slow frames: the paths found, the
	/// cells the searches took, and whether it recalculated the zones of the map instead.
	void getLastQueueWork(Int& paths, Int& cells, Bool& zones) const { paths = m_lastQueuePaths; cells = m_lastQueueCells; zones = m_lastQueueZones; }
	/// The zones of the map at its last recalculation, before they were collapsed.
	Int getZoneCount() const { return m_zoneManager.getZoneCountOfLastCalculation(); }

	// TheSuperHackers @performance tedovichka 08/11/2026 How the server finds the path of a unit (pathSearch of
	// server.cfg). Classic as the game did: a unit sent where others already hold the goal searched from itself
	// through the whole crowd there for the nearest free cell, up to 40,000 cells, and each of the thousand units sent
	// to the same place did it again. Fast first picks the cell to go to, from the goal back toward the unit: the first
	// cell on that line that the unit can stand on and nobody holds, so that a crowd grows from its edge on each side;
	// then one search to it, whose estimate of the rest of the way counts half again: it opens far fewer cells, for a
	// path a little longer at most. Fast-local also looks at units only near the start of the path.
	enum PathSearchMode { PATH_SEARCH_CLASSIC, PATH_SEARCH_FAST, PATH_SEARCH_FAST_LOCAL };
	static void setPathSearchMode(PathSearchMode mode) { s_pathSearchMode = mode; }
	static Bool isFastPathSearch() { return s_authoritativeServer && s_pathSearchMode != PATH_SEARCH_CLASSIC; }
	/// pathFollow of server.cfg: cell keeps the verdicts of the lines a unit's path checks while they start and end in
	/// the same cells (Path::isLinePassableFrom), exact walks them every frame as the game did.
	static void setCellPathFollow(Bool on) { s_cellPathFollow = on; }
	static Bool isCellPathFollow() { return s_authoritativeServer && s_cellPathFollow; }
	/// blockedCount of server.cfg: steady keeps the count of the frames a unit stands stopped by another that blocks it,
	/// so that the game's ways out of a block come (AIUpdateInterface::blockedBy lets units that cross go through after a
	/// second, the move states path again after two); classic lets the locomotor set it back each frame, as the game did.
	static void setSteadyBlockedCount(Bool on) { s_steadyBlockedCount = on; }
	static Bool isSteadyBlockedCount() { return s_authoritativeServer && s_steadyBlockedCount; }
	/// blockedCount=detour of server.cfg, with the steady count: a unit stopped for half a second by another that has an
	/// order but does not make way counts as stuck, as the game counts one stopped by a unit with no order, and its path
	/// is patched around the units near it (patchPath, which takes the moving ones as obstacles when stuck); at most
	/// once in two seconds, so that the crossing of the steady count is still there when no way around is found.
	static void setBlockedDetour(Bool on) { s_blockedDetour = on; }
	static Bool isBlockedDetour() { return s_authoritativeServer && s_blockedDetour; }
	struct PathSearchStats
	{
		UnsignedInt kept;				///< Destinations the unit could take as they were
		UnsignedInt byLine;				///< found on the line from the goal toward the unit
		UnsignedInt bySpiral;			///< found around the goal
		UnsignedInt unresolved;			///< none found: the classic search
		UnsignedInt closestSearches;	///< findClosestPath after all in the fast mode: findPath found no path
		UnsignedInt64 queueCells;		///< The cells the searches of the queue took
	};
	static PathSearchStats takePathSearchStats();
	/// The fast mode's cell for a unit to go to near dest (see PathSearchMode); false leaves dest as it was.
	Bool resolveDestination(Object *obj, const LocomotorSet& locomotorSet, Coord3D *dest);
	static void countClosestSearch() { ++s_pathSearchStats.closestSearches; }

	// TheSuperHackers @performance tedovichka 01/11/2026 While a search or the smoothing of a path
	// runs, nothing in the world moves: checkForMovement answers the same for a cell every time, and
	// keeps its answers until the outermost session ends. Lines to the goal from neighbouring cells,
	// and the lines that smoothing tries from one node, cross the same cells over and over.
	void beginMoveChecks();
	void endMoveChecks();
	class MoveCheckSession
	{
	public:
		explicit MoveCheckSession(Pathfinder* pathfinder) : m_pathfinder(pathfinder) { m_pathfinder->beginMoveChecks(); }
		~MoveCheckSession() { m_pathfinder->endMoveChecks(); }
	private:
		Pathfinder* m_pathfinder;
	};
	/// Searches that found their goal enclosed since the last call.
	static UnsignedInt takeEnclosedGoals();
	/// Searches answered from a failure of the same unit a moment ago, since the last call.
	static UnsignedInt takeRepeatedFailures();
#endif
	void forceMapRecalculation();	///< Force pathfind map recomputation. If region is given, only that area is recomputed

	/** Returns an aircraft path to the goal.  */
	Path *getAircraftPath( const Object *obj, const Coord3D *to);
	Path *findGroundPath( const Coord3D *from, const Coord3D *to, Int pathRadius,
		Bool crusher);	///< Find a short, valid path of the desired width on the ground.

	void addObjectToPathfindMap( class Object *obj );				///< Classify the given object's cells in the map
	void removeObjectFromPathfindMap( class Object *obj );	///< De-classify the given object's cells in the map

	void removeUnitFromPathfindMap( Object *obj );	///< De-classify the given mobile unit's cells in the map
	void updateGoal( Object *obj, const Coord3D *newGoalPos, PathfindLayerEnum layer);		///< Update the given mobile unit's cells in the map
	void updateAircraftGoal( Object *obj, const Coord3D *newGoalPos);		///< Update the given aircraft unit's cells in the map
	void removeGoal( Object *obj);		///< Removes the given mobile unit's goal cells in the map
	void updatePos( Object *obj, const Coord3D *newPos);		///< Update the given mobile unit's cells in the map
	void removePos( Object *obj);		///< Removes the unit's position cells from the map

	Bool moveAllies(Object *obj, Path *path);

	// NOTE - The object MUST NOT MOVE between the call to createAWall... and removeWall...
	// or BAD THINGS will happen.  jba.
	void createAWallFromMyFootprint( Object *obj ) {internal_classifyObjectFootprint(obj, true);}  // Temporarily treat this object as an obstacle.
	void removeWallFromMyFootprint( Object *obj ){internal_classifyObjectFootprint(obj, false);}   // Undo createAWallFromMyFootprint.

	Path *getMoveAwayFromPath(Object *obj, Object *otherObj, Path *pathToAvoid, Object *otherObj2, Path *pathToAvoid2);

	void changeBridgeState( PathfindLayerEnum layer, Bool repaired );

	Bool findBrokenBridge(const LocomotorSet &locomotorSet, const Coord3D *from, const Coord3D *to, ObjectID *bridgeID);

	void newMap();

	PathfindCell *getCell( PathfindLayerEnum layer, Int x, Int y );							///< Return the cell at grid coords (x,y)
	PathfindCell *getCell( PathfindLayerEnum layer, const Coord3D *pos );				///< Given a position, return associated grid cell
	PathfindCell *getClippedCell( PathfindLayerEnum layer, const Coord3D *pos );				///< Given a position, return associated grid cell
	void clip(Coord3D *from, Coord3D *to);
	Bool worldToCell( const Coord3D *pos, ICoord2D *cell );	///< Given a world position, return grid cell coordinate

	const ICoord2D *getExtent() const {return &m_extent.hi;}

	void setIgnoreObstacleID( ObjectID objID );					///< if non-zero, the pathfinder will ignore the given obstacle

	Bool validMovementPosition( Bool isCrusher, LocomotorSurfaceTypeMask acceptableSurfaces, PathfindCell *toCell, PathfindCell *fromCell = nullptr );		///< Return true if given position is a valid movement location
	Bool validMovementPosition( Bool isCrusher, PathfindLayerEnum layer, const LocomotorSet& locomotorSet, Int x, Int y );					///< Return true if given position is a valid movement location
	Bool validMovementPosition( Bool isCrusher, PathfindLayerEnum layer, const LocomotorSet& locomotorSet, const Coord3D *pos );		///< Return true if given position is a valid movement location
	Bool validMovementTerrain( PathfindLayerEnum layer, const Locomotor* locomotor, const Coord3D *pos );		///< Return true if given position is a valid movement location

	Locomotor* chooseBestLocomotorForPosition(PathfindLayerEnum layer,  LocomotorSet* locomotorSet, const Coord3D* pos );

	Bool isViewBlockedByObstacle(const Object* obj, const Object* objOther);	///< Return true if the straight line between the given points contains any obstacle, and thus blocks vision

	Bool isAttackViewBlockedByObstacle(const Object* obj, const Coord3D& attackerPos,  const Object* victim, const Coord3D& victimPos);	///< Return true if the straight line between the given points contains any obstacle, and thus blocks vision
	Bool isGroundViewBlockedByObstacle(const Coord3D& attackerPos, const Coord3D& victimPos, ObjectID shooterID);	///< The same for a shell on the ground's layer: a building between, other than the shooter's own and the target's

	Bool isLinePassable( const Object *obj, LocomotorSurfaceTypeMask acceptableSurfaces,
		PathfindLayerEnum layer, const Coord3D& startWorld, const Coord3D& endWorld,
		Bool blocked, Bool allowPinched
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		, Bool startPassable = false	///< A line on the ground from the same point, for the same object and arguments, was found passable a moment ago
#endif
		);	///< Return true if the straight line between the given points is passable

	void moveAlliesAwayFromDestination( Object *obj,const Coord3D& destination);

	Bool isGroundPathPassable( Bool isCrusher, const Coord3D& startWorld, PathfindLayerEnum startLayer,
		const Coord3D& endWorld, Int pathDiameter);	///< Return true if the straight line between the given points is passable

	// for debugging
	const Coord3D *getDebugPathPosition();
	void setDebugPathPosition( const Coord3D *pos );
	Path *getDebugPath();
	void setDebugPath( Path *debugpath );

#if RETAIL_COMPATIBLE_PATHFINDING
	void forceCleanCells();
#endif
	void cleanOpenAndClosedLists();

	// Adjusts the destination to a spot near dest that is not occupied by other units.
	Bool adjustDestination(Object *obj, const LocomotorSet& locomotorSet,
		Coord3D *dest, const Coord3D *groupDest=nullptr);

	// Adjusts the destination to a spot near dest for landing that is not occupied by other units.
	Bool adjustToLandingDestination(Object *obj, Coord3D *dest);

	// Adjusts the destination to a spot that can attack target that is not occupied by other units.
	Bool adjustTargetDestination(const Object *obj, const Object *target, const Coord3D *targetPos,
		const Weapon *weapon, Coord3D *dest);

	// Adjusts destination to a spot near dest that is possible to path to. limit: the cells of the spiral around dest,
	// 0 for MAX_ADJUSTMENT_CELL_COUNT.
	Bool adjustToPossibleDestination(Object *obj, const LocomotorSet& locomotorSet, Coord3D *dest, Int limit = 0);

	void snapPosition(Object *obj, Coord3D *pos); // Snaps the current position to it's grid location.
	void snapClosestGoalPosition(Object *obj, Coord3D *pos); // Snaps the current position to a good goal position.
	Bool goalPosition(Object *obj, Coord3D *pos); // Returns the goal position on the grid.

	PathfindLayerEnum addBridge(Bridge *theBridge); // Adds a bridge layer, and returns the layer id.

	void addWallPiece(Object *wallPiece); // Adds a wall piece.
	void removeWallPiece(Object *wallPiece);  // Removes a wall piece.
	Real getWallHeight() {return m_wallHeight;}
	Bool isPointOnWall(const Coord3D *pos);

	void updateLayer(Object *obj, PathfindLayerEnum layer); ///< Updates object's layer.

	static void classifyMapCell( Int x, Int y, PathfindCell *cell);					///< Classify the given map cell
	Bool isOnRoad( const Coord3D *pos ) const;	///< Whether a road of the map runs under the point. Known with the rule UnitMotion only (GameRules.h)
	Int clearCellForDiameter( Bool crusher, Int cellX, Int cellY, PathfindLayerEnum layer, Int pathDiameter );		///< Return true if given position is a valid movement location

protected:
	virtual Path *internalFindPath( Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from, const Coord3D *to);	///< Find a short, valid path between given locations
	Path *findHierarchicalPath( Bool isHuman, const LocomotorSet& locomotorSet, const Coord3D *from, const Coord3D *to, Bool crusher);
	Path *findClosestHierarchicalPath( Bool isHuman, const LocomotorSet& locomotorSet, const Coord3D *from, const Coord3D *to, Bool crusher);
	Path *internal_findHierarchicalPath( Bool isHuman, const LocomotorSurfaceTypeMask locomotorSurface, const Coord3D *from, const Coord3D *to, Bool crusher, Bool closestOK);
	void processHierarchicalCell( const ICoord2D &scanCell, const ICoord2D &deltaPathfindCell,
																PathfindCell *parentCell,
																PathfindCell *goalCell, zoneStorageType parentZone,
																zoneStorageType *examinedZones, Int &numExZones,
																Bool crusher, Int &cellCount);
	Bool checkForAdjust(Object *, const LocomotorSet& locomotorSet, Bool isHuman, Int cellX, Int cellY,
		PathfindLayerEnum layer, Int iRadius, Bool center,Coord3D *dest, const Coord3D *groupDest) ;
	Bool checkForLanding(Int cellX, Int cellY,
		PathfindLayerEnum layer, Int iRadius, Bool center,Coord3D *dest) ;
	Bool checkForTarget(const Object *obj, 	Int cellX, Int cellY, const Weapon *weapon,
																const Object *victim, const Coord3D *victimPos,
																Int iRadius, Bool center,Coord3D *dest) ;
	Bool checkForPossible(Bool isCrusher, Int fromZone,  Bool center, const LocomotorSet& locomotorSet,
		Int cellX, Int cellY, PathfindLayerEnum layer, Coord3D *dest, Bool startingInObstacle) ;
	void getRadiusAndCenter(const Object *obj, Int &iRadius, Bool &center);
	void adjustCoordToCell(Int cellX, Int cellY, Bool centerInCell, Coord3D &pos, PathfindLayerEnum layer);
	Bool checkDestination(const Object *obj, Int cellX, Int cellY, PathfindLayerEnum layer, Int iRadius, Bool centerInCell);
	Bool checkForMovement(const Object *obj, TCheckMovementInfo &info);
	Bool segmentIntersectsTallBuilding(const PathNode *curNode, PathNode *nextNode,
		ObjectID ignoreBuilding, Coord3D *insertPos1, Coord3D *insertPos2, Coord3D *insertPos3);	///< Return true if the straight line between the given points intersects a tall building.
	Bool circleClipsTallBuilding(const Coord3D *from, const Coord3D *to, Real radius, ObjectID ignoreBuilding, Coord3D *adjustTo);	///< Return true if the circle at the end of the line between the given points intersects a tall building.

	enum {NO_ATTACK=0};
	Int examineNeighboringCells(PathfindCell *parentCell, PathfindCell *goalCell,
										const LocomotorSet& locomotorSet, Bool isHumanPlayer,
										Bool centerInCell, Int radius, const ICoord2D &startCellNdx,
										const Object *obj, Int attackDistance);

	Int checkPathCost(Object *obj, const LocomotorSet& locomotorSet, const Coord3D *from,
		const Coord3D *to);

	void tightenPath(Object *obj, const LocomotorSet& locomotorSet, Coord3D *from,
		const Coord3D *to);

	/**
		return 0 to continue iterating the line, nonzero to terminate the iteration.
		the nonzero result will be returned as the result of iterateCellsAlongLine().
		iterateCellsAlongLine will return zero if it completes.
	*/
	typedef Int (*CellAlongLineProc)(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
	Int iterateCellsAlongLine(const Coord3D& startWorld, const Coord3D& endWorld,
		PathfindLayerEnum layer, CellAlongLineProc proc, void* userData);

	Int iterateCellsAlongLine(const ICoord2D &start, const ICoord2D &end,
		PathfindLayerEnum layer, CellAlongLineProc proc, void* userData);

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @performance tedovichka 01/11/2026 The walk of a line calls its callback for each
	// cell. The walks that searches and moving units make all the time name their callback at compile
	// time, as Proc, a function object, so that it is called directly and can be put into the walk.
	template <class Proc>
	Int walkCellsAlongLine(const ICoord2D &start, const ICoord2D &end,
		PathfindLayerEnum layer, Proc proc, void* userData);
	template <class Proc>
	Int walkCellsAlongLine(const Coord3D& startWorld, const Coord3D& endWorld,
		PathfindLayerEnum layer, Proc proc, void* userData);
#endif

	static Int linePassableCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	static Int lineSweepCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
#endif
	static Int groundPathPassableCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
	static Int lineBlockedByObstacleCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
	static Int tightenPathCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
	static Int attackBlockedByObstacleCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
 	static Int examineCellsCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
 	static Int groundCellsCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);
 	static Int moveAlliesDestinationCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);

	static Int segmentIntersectsBuildingCallback(Pathfinder* pathfinder, PathfindCell* from, PathfindCell* to, Int to_x, Int to_y, void* userData);

	void classifyMap();					///< Classify all cells in grid as obstacles, etc
	void classifyObjectFootprint( Object *obj, Bool insert );	/** Classify the cells under the given object
																																If 'insert' is true, object is being added
																																If 'insert' is false, object is being removed */
	void internal_classifyObjectFootprint( Object *obj, Bool insert );	/** Classify the cells under the given object
																																If 'insert' is true, object is being added
																																If 'insert' is false, object is being removed */
	void classifyFence( Object *obj, Bool insert );	/** Classify the cells under the given fence object. */
	void classifyUnitFootprint( Object *obj, Bool insert, Bool remove, Bool update );	/** Classify the cells under the given object If 'insert' is true, object is being added */
	/// Convert world coordinate to array index
	void worldToGrid( const Coord3D *pos, ICoord2D *cellIndex );

	Bool evaluateCell(PathfindCell* newCell, PathfindCell *parentCell,
									const LocomotorSet& locomotorSet,
									 Bool centerInCell, Int radius,
									 const Object *obj, Int attackDistance);

	Path *buildActualPath( const Object *obj, LocomotorSurfaceTypeMask acceptableSurfaces,
		const Coord3D *fromPos, PathfindCell *goalCell, Bool center, Bool blocked );	///< Work backwards from goal cell to construct final path
	Path *buildGroundPath( Bool isCrusher,const Coord3D *fromPos, PathfindCell *goalCell,
		Bool center, Int pathDiameter );	///< Work backwards from goal cell to construct final path
	Path *buildHierarchicalPath( const Coord3D *fromPos, PathfindCell *goalCell);	///< Work backwards from goal cell to construct final path

	void  prependCells( Path *path, const Coord3D *fromPos,
																	PathfindCell *goalCell, Bool center ); ///< Add pathfind cells to a path.

	void debugShowSearch( Bool pathFound );				///< Show all cells touched in the last search
	static LocomotorSurfaceTypeMask validLocomotorSurfacesForCellType(PathfindCell::CellType t);

	void checkChangeLayers(PathfindCell *parentCell);

	bool checkCellOutsideExtents(ICoord2D& cell);

	void markRoads();	///< Finds the cells that the roads of the map cover, for isOnRoad

#if defined(RTS_DEBUG)
	void doDebugIcons() ;
#endif

private:
	/// This uses WAY too much memory.  Should at least be array of pointers to cells w/ many fewer cells
	PathfindCell *m_blockOfMapCells;		///< Pathfinding map - contains iconic representation of the map
#if PATHFIND_GROUND_SWEEP
	UnsignedByte *m_groundSweep;			///< The sweep byte of each cell of m_blockOfMapCells (PathfindCell::getSweepByte)
	size_t m_groundCellCount;				///< The cells of m_blockOfMapCells
	UnsignedByte *m_sweepBlocks;			///< The bits of each square of cells of the ground (PathfindCell::SWEEP_BLOCK_FIXED...)
	UnsignedByte *m_sweepBlockCounts;		///< How many cells of each square have each bit
	Int m_sweepBlocksPerColumn;				///< The squares of a column of squares, which run along the columns of cells
	Bool sweepBlocksHave(Int loX, Int hiX, Int loY, Int hiY, UnsignedByte bits) const;
	/// Only in a build with PATHFIND_SWEEP_CHECK (AIPathfind.cpp), which counts what they find wrong.
	void checkPlainSquare(Int loX, Int hiX, Int loY, Int hiY, Bool clear, const char *where) const;
	void checkSweepBlocks() const;
#endif
	PathfindCell **m_map;		///< Pathfinding map indexes - contains matrix indexing into the map.
	std::vector<UnsignedByte> m_roadCells;	///< 1 for each cell of the ground on a road, column by column like m_blockOfMapCells
	IRegion2D m_extent;														///< Grid extent limits
	IRegion2D m_logicalExtent;										///< Logical grid extent limits

	PathfindCellList m_openList;									///< Cells ready to be explored
	PathfindCellList m_closedList;								///< Cells already explored

	Bool m_isMapReady;														///< True if all cells of map have been classified
	Bool m_isTunneling;														///< True if path started in an obstacle

	Int m_frameToShowObstacles;										///< Time to redraw obstacles.  For debug output.

	Coord3D debugPathPos;													///< Used for visual debugging
	Path *debugPath;															///< Used for visual debugging

	ObjectID m_ignoreObstacleID;									///< Ignore the given obstacle

	PathfindZoneManager m_zoneManager;						///< Handles the pathfind zones.

	PathfindLayer m_layers[LAYER_LAST+1];

	ObjectID			m_wallPieces[MAX_WALL_PIECES];
	Int						m_numWallPieces;
	Real					m_wallHeight;

	Int						m_moveAlliesDepth;
#if !RETAIL_COMPATIBLE_PATHFINDING
	ObjectID			m_moveAlliesObjects[MOVE_ALLIES_MAX_DEPTH];	///< Object of each active moveAllies call, by depth.
#endif


	// Pathfind queue
	ObjectID			m_queuedPathfindRequests[PATHFIND_QUEUE_LEN];
	Int						m_queuePRHead;
	Int						m_queuePRTail;
	Int						m_cumulativeCellsAllocated;

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	Bool queueForPathOnServer(ObjectID id);
	void refillQueueFromOverflow();

	Int m_lastQueuePaths = 0;
	Int m_lastQueueCells = 0;
	Bool m_lastQueueZones = FALSE;

	static Bool s_authoritativeServer;
	static Bool s_deterministic;
	static QueueStopNoted s_queueStopNoted;
	static QueueStopOf s_queueStopOf;
	static UnsignedInt s_queueFrame;
	static UnsignedInt s_queueCall;
	static UnsignedInt s_pathsFound;
	static UnsignedInt s_searchesCut;
	static PathSearchMode s_pathSearchMode;
	static PathSearchStats s_pathSearchStats;
	static Bool s_cellPathFollow;
	static Bool s_steadyBlockedCount;
	static Bool s_blockedDetour;

	// TheSuperHackers @performance tedovichka 01/11/2026 For every cell it opens, a search also walks
	// the line from it to the goal, so a search that runs out of its cells on a big map takes
	// seconds, and every player waits. On the server a search that walked a budget of cells along
	// such lines walks no more of them: it goes on as plain A*. The budget counts work, not time,
	// so a busy computer cuts nothing. Not in the deterministic test mode.
	void startSearch(const char* search, const Object* obj, const Coord3D* from, const Coord3D* to);
	Bool mayWalkLineToGoal();
	void logSearchCut();

	Bool checkForMovementUncached(const Object *obj, TCheckMovementInfo &info);
	struct MoveCheck
	{
		UnsignedInt stamp[2];		///< The session of the answer, without and with transient units
		UnsignedShort result[2];	///< The answer, the three flags and the count of allies
	};
	std::vector<MoveCheck> m_moveChecks;	///< By ground cell
	UnsignedInt m_moveCheckStamp;
	Int m_moveCheckDepth;
	const Object* m_moveCheckObj;					///< The searching object, its radius and centering: the answers are its own
	Int m_moveCheckRadius;
	Bool m_moveCheckCenter;
	Bool m_moveCheckParamsSet;

	// TheSuperHackers @performance tedovichka 01/11/2026 A search from both ends, as route planners do.
	// A search that opened PROBE_AFTER_CELLS cells without reaching its goal looks at the goal from
	// the other side: a wave from the goal over every cell the unit could stand on, by rules no
	// stricter than the search's own. A wave that runs out before it meets the start shows the goal
	// enclosed, by units or buildings, so that the search cannot reach it either, however many cells
	// it opens; it ends then. Where the rules are not the same both ways (bridges, a start inside a
	// building, downhill only) the wave does not tell.
	enum GoalProbe
	{
		GOAL_PROBE_UNKNOWN,
		GOAL_PROBE_OPEN,
		GOAL_PROBE_ENCLOSED
	};
	GoalProbe probeGoal(const Object* obj, const LocomotorSet& locomotorSet, const PathfindCell* startCell, PathfindCell* goalCell,
		Bool isHuman, Bool centerInCell, Int radius);
	void noteEnclosedGoal(const PathfindCell* goalCell, Int waveCells);
	std::vector<UnsignedInt> m_probeStamp;   ///< The wave that last saw each cell
	UnsignedInt m_probeGeneration;
	// TheSuperHackers @performance tedovichka 09/11/2026 findGroundPath (the path of a group, as the computer players'
	// teams take to their approach paths) asks clearCellForDiameter of a cell for each neighbour it is of and for each
	// line to the goal through it, each time over a square of 36 cells and the fixed units in them. The answer of each
	// cell of the ground is kept for the search: the cells do not change during it, so the answers are the same.
	std::vector<UnsignedInt> m_clearStamp;    ///< The ground search that last kept the answer of each cell
	std::vector<Int> m_clearAnswer;
	UnsignedInt m_clearGeneration;
	Bool m_clearKept;                         ///< A ground search keeps the answers now
	Bool m_clearKeptCrusher;
	Int m_clearKeptDiameter;
	void beginKeepingClearCells(Bool crusher, Int pathDiameter);
	Int clearCellForDiameterUncached( Bool crusher, Int cellX, Int cellY, PathfindLayerEnum layer, Int pathDiameter );
	std::vector<ICoord2D> m_probeQueue;
	Int m_probeCells;                        ///< Cells the last wave reached
	Bool m_goalEnclosed;                     ///< The current search knows its goal enclosed
	static UnsignedInt s_enclosedGoals;

	// TheSuperHackers @performance tedovichka 01/11/2026 A unit whose search failed asks again at
	// once, again and again, each time with a search of thousands of cells. On the server the same
	// unit asking from the same place for the same cell within a moment gets the failure again
	// without a search.
	struct FailedSearch
	{
		ICoord2D from;
		ICoord2D to;
		UnsignedInt frame;
	};
	Bool failedMomentAgo(const Object* obj, const Coord3D* from, const Coord3D* to);
	void rememberFailure(const Object* obj, const Coord3D* from, const Coord3D* to);
	std::map<ObjectID, FailedSearch> m_failedSearches;
	static UnsignedInt s_repeatedFailures;
	Bool m_searchBounded;
	Int m_searchLineCells;
	const char* m_searchName;
	ObjectID m_searchObject;
	Coord3D m_searchFrom;
	Coord3D m_searchTo;
	Int m_searchCellsAtStart;
	Bool m_searchCut;
	std::deque<ObjectID> m_overflow;      ///< Requests that did not fit into the queue, in order
	std::set<ObjectID> m_overflowIds;
#endif

#if RTS_ZEROHOUR && RETAIL_COMPATIBLE_CRC
public:
	Bool					m_classifyFenceZeroInit;
#endif
};


inline void Pathfinder::setIgnoreObstacleID( ObjectID objID )
{
	m_ignoreObstacleID = objID;
}

inline void Pathfinder::worldToGrid( const Coord3D *pos, ICoord2D *cellIndex )
{
	cellIndex->x = REAL_TO_INT(pos->x/PATHFIND_CELL_SIZE);
	cellIndex->y = REAL_TO_INT(pos->y/PATHFIND_CELL_SIZE);
}

inline Bool Pathfinder::validMovementPosition( Bool isCrusher, PathfindLayerEnum layer, const LocomotorSet& locomotorSet, Int x, Int y )
{
	return validMovementPosition( isCrusher, locomotorSet.getValidSurfaces(), getCell( layer, x, y ) );
}

inline Bool Pathfinder::validMovementPosition( Bool isCrusher, PathfindLayerEnum layer, const LocomotorSet& locomotorSet, const Coord3D *pos )
{

	Int x = REAL_TO_INT(pos->x/PATHFIND_CELL_SIZE);
	Int y = REAL_TO_INT(pos->y/PATHFIND_CELL_SIZE);

	return validMovementPosition( isCrusher, layer, locomotorSet, x, y );
}

inline const Coord3D *Pathfinder::getDebugPathPosition()
{
	return &debugPathPos;
}

inline void Pathfinder::setDebugPathPosition( const Coord3D *pos )
{
	debugPathPos = *pos;
}

inline Path *Pathfinder::getDebugPath()
{
	return debugPath;
}

inline void Pathfinder::addObjectToPathfindMap( class Object *obj )
{
	classifyObjectFootprint( obj, true );
}

inline void Pathfinder::removeObjectFromPathfindMap( class Object *obj )
{
	classifyObjectFootprint( obj, false );
}

#if PATHFIND_GROUND_SWEEP
/// Whether any square of cells of the ground (m_sweepBlocks) that the cells loX..hiX, loY..hiY lie in has one of these
/// bits. The cells must be on the map.
inline Bool Pathfinder::sweepBlocksHave(Int loX, Int hiX, Int loY, Int hiY, UnsignedByte bits) const
{
	for (Int bi = loX >> PathfindCell::SWEEP_BLOCK_SHIFT; bi <= (hiX >> PathfindCell::SWEEP_BLOCK_SHIFT); bi++) {
		const UnsignedByte *column = m_sweepBlocks + bi * m_sweepBlocksPerColumn;
		for (Int bj = loY >> PathfindCell::SWEEP_BLOCK_SHIFT; bj <= (hiY >> PathfindCell::SWEEP_BLOCK_SHIFT); bj++) {
			if (column[bj] & bits) {
				return true;
			}
		}
	}
	return false;
}
#endif

inline PathfindCell *Pathfinder::getCell( PathfindLayerEnum layer, Int x, Int y )
{
	if (x >= m_extent.lo.x && x <= m_extent.hi.x &&
		y >= m_extent.lo.y && y <= m_extent.hi.y)
	{
		PathfindCell *cell = nullptr;
		if (layer > LAYER_GROUND && layer <= LAYER_LAST)
		{
			cell = m_layers[layer].getCell(x, y);
			if (cell)
				return cell;
		}
		return &m_map[x][y];
	}
	else
	{
		return nullptr;
	}
}

inline PathfindCell *Pathfinder::getCell( PathfindLayerEnum layer, const Coord3D *pos )
{
	ICoord2D cell;
	Bool overflow = worldToCell( pos, &cell );
	if (overflow) return nullptr;
	return getCell( layer, cell.x, cell.y );
}

inline PathfindCell *Pathfinder::getClippedCell( PathfindLayerEnum layer, const Coord3D *pos)
{
	ICoord2D cell;
	worldToCell( pos, &cell );
	return getCell( layer, cell.x, cell.y );
}

inline Bool Pathfinder::worldToCell( const Coord3D *pos, ICoord2D *cell )
{
	cell->x = REAL_TO_INT_FLOOR(pos->x/PATHFIND_CELL_SIZE);
	cell->y = REAL_TO_INT_FLOOR(pos->y/PATHFIND_CELL_SIZE);
	Bool overflow = false;
	if (cell->x < m_extent.lo.x) {overflow = true; cell->x = m_extent.lo.x;}
	if (cell->y < m_extent.lo.y) {overflow = true; cell->y = m_extent.lo.y;}
	if (cell->x > m_extent.hi.x) {overflow = true; cell->x = m_extent.hi.x;}
	if (cell->y > m_extent.hi.y) {overflow = true; cell->y = m_extent.hi.y;}
	return overflow;
}

