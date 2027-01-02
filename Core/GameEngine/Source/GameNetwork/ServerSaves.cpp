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

// TheSuperHackers @feature tedovichka 21/12/2026 The saved games of the authoritative server, see ServerSaves.h.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && RTS_ZEROHOUR

#include "GameNetwork/ServerSaves.h"

#include <cstdio>
#include <cstring>
#include <vector>

#include "Common/GameRules.h"
#include "Common/GameState.h"
#include "Common/GlobalData.h"
#include "Common/Radar.h"
#include "Common/RandomValue.h"
#include "Common/Team.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Snapshot.h"
#include "Common/StateMachine.h"
#include "Common/Xfer.h"
#include "Common/XferLoad.h"
#include "Common/XferSave.h"
#include "Compression.h"
#include "GameClient/CampaignManager.h"
#include "GameClient/GameClient.h"
#include "GameClient/TerrainVisual.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/VictoryConditions.h"
#include "GameLogic/Weapon.h"

namespace
{

/// The first bytes of a saved game of the server: these, then the logic frame and the frames of the server (4 bytes each,
/// the lowest first), then the compressed blocks.
const char SAVE_MAGIC[8] = { 'C', 'O', 'S', 'A', 'V', 'E', '0', '1' };
const size_t PREFIX_BYTES = sizeof( SAVE_MAGIC ) + 8;

void putWord( char *out, uint32_t value )
{
	for( Int i = 0; i < 4; ++i )
		out[ i ] = static_cast<char>( ( value >> ( 8 * i ) ) & 0xff );
}

uint32_t getWord( const char *in )
{
	uint32_t value = 0;
	for( Int i = 0; i < 4; ++i )
		value |= static_cast<uint32_t>( static_cast<unsigned char>( in[ i ] ) ) << ( 8 * i );
	return value;
}

/// A string of any length: AsciiString takes 255 bytes at most.
void xferLongString( Xfer *xfer, std::string& text )
{
	UnsignedInt length = static_cast<UnsignedInt>( text.size() );
	xfer->xferUnsignedInt( &length );
	if( xfer->getXferMode() == XFER_LOAD )
	{
		if( length > 256 * 1024 * 1024 )
			throw SC_INVALID_DATA;
		text.assign( length, '\0' );
	}
	if( length > 0 )
		xfer->xferUser( &text[ 0 ], static_cast<Int>( length ) );
}

void xferObjectIDs( Xfer *xfer, std::vector<ObjectID>& ids )
{
	UnsignedInt count = static_cast<UnsignedInt>( ids.size() );
	xfer->xferUnsignedInt( &count );
	if( xfer->getXferMode() == XFER_LOAD )
		ids.assign( count, INVALID_ID );
	for( UnsignedInt i = 0; i < count; ++i )
		xfer->xferObjectID( &ids[ i ] );
}

void xferUnsignedInts( Xfer *xfer, std::vector<UnsignedInt>& values )
{
	UnsignedInt count = static_cast<UnsignedInt>( values.size() );
	xfer->xferUnsignedInt( &count );
	if( xfer->getXferMode() == XFER_LOAD )
		values.assign( count, 0 );
	for( UnsignedInt i = 0; i < count; ++i )
		xfer->xferUnsignedInt( &values[ i ] );
}

void xferInts( Xfer *xfer, std::vector<Int>& values )
{
	UnsignedInt count = static_cast<UnsignedInt>( values.size() );
	xfer->xferUnsignedInt( &count );
	if( xfer->getXferMode() == XFER_LOAD )
		values.assign( count, 0 );
	for( UnsignedInt i = 0; i < count; ++i )
		xfer->xferInt( &values[ i ] );
}

//-------------------------------------------------------------------------------------------------
/** The header of the save: what it is a save of. Read first, so that a load knows it before the world. */
//-------------------------------------------------------------------------------------------------
class HeaderBlock : public Snapshot
{
public:
	ServerSaves::Header m_header;

protected:
	virtual void crc( Xfer *xfer ) override { }
	virtual void loadPostProcess() override { }
	virtual void xfer( Xfer *xfer ) override
	{
		XferVersion currentVersion = 1;
		XferVersion version = currentVersion;
		xfer->xferVersion( &version, currentVersion );
		xfer->xferUnsignedInt( &m_header.logicFrame );
		xfer->xferUnsignedInt( &m_header.elapsedServerFrames );
		xferLongString( xfer, m_header.gameOptions );
		xferLongString( xfer, m_header.settings );
		xferLongString( xfer, m_header.server );
	}
};

//-------------------------------------------------------------------------------------------------
/** The map of the game, as GameStateMap of a save game, but the map itself stays out: the server has it, the game options
	* name it. A load starts the game of the map, as from a save game, which loads what the map holds and does not change. */
//-------------------------------------------------------------------------------------------------
class MapBlock : public Snapshot
{
protected:
	virtual void crc( Xfer *xfer ) override { }
	virtual void loadPostProcess() override { }
	virtual void xfer( Xfer *xfer ) override
	{
		// Version 2: the heights that the buildings lowered under them.
		XferVersion currentVersion = 2;
		XferVersion version = currentVersion;
		xfer->xferVersion( &version, currentVersion );

		AsciiString map = TheGlobalData->m_mapName;
		xfer->xferAsciiString( &map );
		Int gameMode = static_cast<Int>( TheGameLogic->getGameMode() );
		xfer->xferInt( &gameMode );
		// Early in the load, as in GameStateMap: the start of the game makes objects, the bridges, that must not take the
		// numbers of the objects of the file.
		ObjectID highObjectID = TheGameLogic->getObjectIDCounter();
		xfer->xferObjectID( &highObjectID );
		DrawableID highDrawableID = TheGameClient != nullptr ? TheGameClient->getDrawableIDCounter() : INVALID_DRAWABLE_ID;
		xfer->xferDrawableID( &highDrawableID );
		// TheSuperHackers @bugfix tedovichka 28/12/2026 The ground of the logic, which a save game has with the visual terrain
		// of its client: without it the units of a loaded game walk where the ground was before the buildings flattened it.
		std::vector<Int> heights;
		if( xfer->getXferMode() == XFER_SAVE )
			TheTerrainVisual->friend_getLoweredHeights( heights );
		if( version >= 2 )
			xferInts( xfer, heights );

		if( xfer->getXferMode() != XFER_LOAD )
			return;
		if( map.compareNoCase( TheGlobalData->m_mapName ) != 0 )
		{
			DEBUG_CRASH(( "ServerSaves - the save is of the map '%s', the game options of '%s'", map.str(), TheGlobalData->m_mapName.str() ));
			throw SC_INVALID_DATA;
		}
		TheGameLogic->setGameMode( static_cast<GameMode>( gameMode ) );
		TheGameLogic->setObjectIDCounter( highObjectID );
		if( TheGameClient != nullptr )
			TheGameClient->setDrawableIDCounter( highDrawableID );
		TheGameState->setPristineMapName( map );
		TheGameLogic->setLoadingSave( TRUE );
		try
		{
			TheGameLogic->startNewGame( TRUE );
		}
		catch( ... )
		{
			TheGameLogic->setLoadingSave( FALSE );
			throw;
		}
		TheGameLogic->setLoadingSave( FALSE );
		for( size_t i = 0; i + 2 < heights.size(); i += 3 )
		{
			ICoord2D gridPos;
			gridPos.x = heights[ i ];
			gridPos.y = heights[ i + 1 ];
			TheTerrainVisual->setRawMapHeight( &gridPos, heights[ i + 2 ] );
		}
	}
};

//-------------------------------------------------------------------------------------------------
/** What decides the order of the logic, which a save game does not keep. Saved last; a load reads it, and puts it back
	* after the post process of the load (apply()), which rebuilds these lists in the order of the objects. */
//-------------------------------------------------------------------------------------------------
void xferSightings( Xfer *xfer, std::vector<PartitionManager::SavedSighting>& sightings, Bool withRules )
{
	UnsignedInt count = static_cast<UnsignedInt>( sightings.size() );
	xfer->xferUnsignedInt( &count );
	if( xfer->getXferMode() == XFER_LOAD )
		sightings.assign( count, PartitionManager::SavedSighting() );
	for( UnsignedInt i = 0; i < count; ++i )
	{
		xfer->xferCoord3D( &sightings[ i ].where );
		xfer->xferReal( &sightings[ i ].howFar );
		xfer->xferUser( &sightings[ i ].forWhom, sizeof( PlayerMaskType ) );
		xfer->xferUnsignedInt( &sightings[ i ].data );
		if( xfer->getXferMode() == XFER_LOAD )
			sightings[ i ].timed = FALSE;
		if( !withRules )
			continue;
		xfer->xferBool( &sightings[ i ].timed );
		UnsignedInt cells = static_cast<UnsignedInt>( sightings[ i ].cells.size() );
		xfer->xferUnsignedInt( &cells );
		if( xfer->getXferMode() == XFER_LOAD )
			sightings[ i ].cells.assign( cells, 0 );
		if( cells > 0 )
			xfer->xferUser( &sightings[ i ].cells[ 0 ], static_cast<Int>( cells ) );
	}
}

/// The sightings of an object: Object::friend_getPartitionSighting 0 to 4.
const Int SIGHTINGS = 5;

bool s_savePathMap = true;

class OrderBlock : public Snapshot
{
public:
	struct AICell
	{
		ObjectID id;
		ICoord2D cur;
		ICoord2D goal;
		Int destinationLayer;
	};

	UnsignedInt m_random[ RANDOM_STATE_WORDS ];
	ObjectID m_nextObjectID = INVALID_ID;
	DrawableID m_nextDrawableID = INVALID_DRAWABLE_ID;
	std::vector<AI::SavedGroup> m_groups;
	UnsignedInt m_nextGroupID = 0;
	Int m_nextFormationID = 0;
	std::vector<std::pair<ObjectID, Int> > m_sleepy;
	std::vector<ObjectID> m_partitionModules;
	std::vector<Int> m_partitionLastCells;
	std::vector<UnsignedInt> m_partitionCells;
	std::vector<UnsignedInt> m_partitionDirty;
	std::vector<char> m_cellState;
	std::vector<PartitionManager::SavedSighting> m_undoSightings;
	/// For each object: its id, then its five sightings (Object::friend_getPartitionSighting)
	std::vector<ObjectID> m_sightingObjects;
	std::vector<PartitionManager::SavedSighting> m_sightings;
	std::vector<UnsignedInt> m_sightCells;
	std::vector<Int> m_sightPlaces;
	Pathfinder::ServerState m_pathState;
	std::vector<Pathfinder::UnitCell> m_unitCells;
	std::vector<AICell> m_aiCells;
	/// What the victory conditions noted of the players (VictoryConditionsInterface::friend_getState)
	std::vector<UnsignedInt> m_victory;
	/// The cells, bridges and zones of the pathfinder (Pathfinder::friend_getMapState)
	std::vector<UnsignedInt> m_pathMap;
	/// The objects that a container holds, each with the frame since when, from which it counts their healing
	std::vector<std::pair<ObjectID, UnsignedInt> > m_containedSince;
	/// The cells of the pathfinder that have an info (Pathfinder::friend_getInfoCells)
	std::vector<UnsignedInt> m_infoCells;
	/// For each player: whether the units strike back, and the frame of the last attack
	std::vector<UnsignedInt> m_playerState;
	/// The objects, each with what it keeps beside its matrix
	std::vector<std::pair<ObjectID, Thing::SavedCache> > m_caches;

	/// Puts back what was read; what did not fit into notes.
	void apply( std::string& notes );

protected:
	virtual void crc( Xfer *xfer ) override { }
	virtual void loadPostProcess() override { }
	virtual void xfer( Xfer *xfer ) override;

private:
	void gather();
};

void OrderBlock::gather()
{
	GetRandomStates( m_random );
	m_nextObjectID = TheGameLogic->getObjectIDCounter();
	m_nextDrawableID = TheGameClient != nullptr ? TheGameClient->getDrawableIDCounter() : INVALID_DRAWABLE_ID;
	TheAI->friend_getGroups( m_groups, m_nextGroupID, m_nextFormationID );
	TheGameLogic->friend_getSleepyOrder( m_sleepy );
	ThePartitionManager->friend_getOrder( m_partitionModules, m_partitionLastCells, m_partitionCells, m_partitionDirty );
	ThePartitionManager->friend_getCellState( m_cellState, m_undoSightings );
	m_sightingObjects.clear();
	m_sightings.clear();
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		m_sightingObjects.push_back( obj->getID() );
		for( Int which = 0; which < SIGHTINGS; ++which )
		{
			const SightingInfo *info = obj->friend_getPartitionSighting( which );
			PartitionManager::SavedSighting saved;
			saved.where = info->m_where;
			saved.howFar = info->m_howFar;
			saved.forWhom = info->m_forWhom;
			saved.data = info->m_data;
			saved.cells = info->m_revealedCells;
			saved.timed = info->m_isTimed;
			m_sightings.push_back( saved );
		}
	}
	m_containedSince.clear();
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		if( obj->getContainedByFrame() != 0 )
			m_containedSince.push_back( std::make_pair( obj->getID(), obj->getContainedByFrame() ) );
	}
	m_caches.clear();
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		Thing::SavedCache cache;
		obj->friend_getCache( cache );
		m_caches.push_back( std::make_pair( obj->getID(), cache ) );
	}
	m_playerState.clear();
	for( Int i = 0; i < ThePlayerList->getPlayerCount(); ++i )
	{
		Player *player = ThePlayerList->getNthPlayer( i );
		m_playerState.push_back( player->isLogicalRetaliationModeEnabled() ? 1 : 0 );
		m_playerState.push_back( player->getAttackedFrame() );
	}
	TheAI->pathfinder()->friend_getInfoCells( m_infoCells );
	Object::friend_getSightGrid( m_sightCells, m_sightPlaces );
	TheAI->pathfinder()->friend_getServerState( m_pathState );
	TheVictoryConditions->friend_getState( m_victory );
	if( s_savePathMap )
		TheAI->pathfinder()->friend_getMapState( m_pathMap );
	else
		m_pathMap.clear();
	TheAI->pathfinder()->friend_getUnitCells( m_unitCells );
	m_aiCells.clear();
	for( Object *obj = TheGameLogic->getFirstObject(); obj; obj = obj->getNextObject() )
	{
		const AIUpdateInterface *ai = obj->getAIUpdateInterface();
		if( ai == nullptr )
			continue;
		AICell cell;
		cell.id = obj->getID();
		cell.cur = *ai->getCurPathfindCell();
		cell.goal = *ai->getPathfindGoalCell();
		cell.destinationLayer = static_cast<Int>( obj->getDestinationLayer() );
		m_aiCells.push_back( cell );
	}
}

void OrderBlock::xfer( Xfer *xfer )
{
	// Version 3: the victory conditions. Version 4: the map of the pathfinder. Version 5: since when containers hold their objects.
	// Version 6: the cells with an info; of the players whether their units strike back and when they were last attacked; the
	// angles and heights that the objects keep beside their matrices.
	// Version 7: the cells of the looks and which of them have an end, only with the rules that make them.
	XferVersion currentVersion = GameRules::has( GameRules::BLOCKED_SIGHT ) || GameRules::has( GameRules::REVEAL_ATTACKERS ) ? 7 : 6;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	if( xfer->getXferMode() == XFER_SAVE )
		gather();

	for( Int i = 0; i < RANDOM_STATE_WORDS; ++i )
		xfer->xferUnsignedInt( &m_random[ i ] );
	xfer->xferObjectID( &m_nextObjectID );
	xfer->xferDrawableID( &m_nextDrawableID );

	// the groups of the units
	xfer->xferUnsignedInt( &m_nextGroupID );
	xfer->xferInt( &m_nextFormationID );
	UnsignedInt groupCount = static_cast<UnsignedInt>( m_groups.size() );
	xfer->xferUnsignedInt( &groupCount );
	if( xfer->getXferMode() == XFER_LOAD )
		m_groups.assign( groupCount, AI::SavedGroup() );
	for( UnsignedInt i = 0; i < groupCount; ++i )
	{
		AI::SavedGroup& group = m_groups[ i ];
		xfer->xferUnsignedInt( &group.id );
		xfer->xferReal( &group.speed );
		xfer->xferBool( &group.dirty );
		xferObjectIDs( xfer, group.members );
	}

	// the sleepy updates in the order of their heap
	UnsignedInt sleepyCount = static_cast<UnsignedInt>( m_sleepy.size() );
	xfer->xferUnsignedInt( &sleepyCount );
	if( xfer->getXferMode() == XFER_LOAD )
		m_sleepy.assign( sleepyCount, std::make_pair( INVALID_ID, 0 ) );
	for( UnsignedInt i = 0; i < sleepyCount; ++i )
	{
		xfer->xferObjectID( &m_sleepy[ i ].first );
		xfer->xferInt( &m_sleepy[ i ].second );
	}

	// the partition
	xferObjectIDs( xfer, m_partitionModules );
	xferInts( xfer, m_partitionLastCells );
	xferUnsignedInts( xfer, m_partitionCells );
	xferUnsignedInts( xfer, m_partitionDirty );
	UnsignedInt cellBytes = static_cast<UnsignedInt>( m_cellState.size() );
	xfer->xferUnsignedInt( &cellBytes );
	if( xfer->getXferMode() == XFER_LOAD )
		m_cellState.assign( cellBytes, 0 );
	if( cellBytes > 0 )
		xfer->xferUser( &m_cellState[ 0 ], static_cast<Int>( cellBytes ) );
	xferSightings( xfer, m_undoSightings, version >= 7 );
	xferObjectIDs( xfer, m_sightingObjects );
	xferSightings( xfer, m_sightings, version >= 7 );
	xferUnsignedInts( xfer, m_sightCells );
	xferInts( xfer, m_sightPlaces );

	// the pathfinder
	xferObjectIDs( xfer, m_pathState.queue );
	xfer->xferInt( &m_pathState.queueHead );
	xfer->xferInt( &m_pathState.queueTail );
	xferObjectIDs( xfer, m_pathState.overflow );
	xferObjectIDs( xfer, m_pathState.wallPieces );
	xfer->xferInt( &m_pathState.wallPieceCount );
	xfer->xferReal( &m_pathState.wallHeight );
	xfer->xferInt( &m_pathState.cellsAllocated );
	xfer->xferObjectID( &m_pathState.ignoreObstacle );
	xfer->xferBool( &m_pathState.tunneling );
	UnsignedInt unitCellCount = static_cast<UnsignedInt>( m_unitCells.size() );
	xfer->xferUnsignedInt( &unitCellCount );
	if( xfer->getXferMode() == XFER_LOAD )
		m_unitCells.assign( unitCellCount, Pathfinder::UnitCell() );
	for( UnsignedInt i = 0; i < unitCellCount; ++i )
	{
		Pathfinder::UnitCell& cell = m_unitCells[ i ];
		xfer->xferInt( &cell.layer );
		xfer->xferInt( &cell.x );
		xfer->xferInt( &cell.y );
		xfer->xferUnsignedByte( &cell.flags );
		xfer->xferUnsignedByte( &cell.aircraftGoal );
		xfer->xferObjectID( &cell.goalUnit );
		xfer->xferObjectID( &cell.posUnit );
		xfer->xferObjectID( &cell.goalAircraft );
	}
	UnsignedInt aiCellCount = static_cast<UnsignedInt>( m_aiCells.size() );
	xfer->xferUnsignedInt( &aiCellCount );
	if( xfer->getXferMode() == XFER_LOAD )
		m_aiCells.assign( aiCellCount, AICell() );
	for( UnsignedInt i = 0; i < aiCellCount; ++i )
	{
		xfer->xferObjectID( &m_aiCells[ i ].id );
		xfer->xferICoord2D( &m_aiCells[ i ].cur );
		xfer->xferICoord2D( &m_aiCells[ i ].goal );
		if( version >= 2 )
			xfer->xferInt( &m_aiCells[ i ].destinationLayer );
		else
			m_aiCells[ i ].destinationLayer = -1;
	}

	// the damage of weapons that comes later
	TheWeaponStore->friend_xferDelayedDamage( xfer );

	// what the victory conditions noted of the players
	if( version >= 3 )
	{
		UnsignedInt victoryCount = static_cast<UnsignedInt>( m_victory.size() );
		xfer->xferUnsignedInt( &victoryCount );
		if( xfer->getXferMode() == XFER_LOAD )
			m_victory.assign( victoryCount, 0 );
		for( UnsignedInt i = 0; i < victoryCount; ++i )
			xfer->xferUnsignedInt( &m_victory[ i ] );
	}
	else
		m_victory.clear();

	// the cells, bridges and zones of the pathfinder
	if( version >= 4 )
	{
		UnsignedInt pathMapCount = static_cast<UnsignedInt>( m_pathMap.size() );
		xfer->xferUnsignedInt( &pathMapCount );
		if( xfer->getXferMode() == XFER_LOAD )
			m_pathMap.assign( pathMapCount, 0 );
		if( pathMapCount > 0 )
			xfer->xferUser( &m_pathMap[ 0 ], static_cast<Int>( pathMapCount * sizeof( UnsignedInt ) ) );
	}
	else
		m_pathMap.clear();

	UnsignedInt containedCount = static_cast<UnsignedInt>( m_containedSince.size() );
	if( version >= 5 )
		xfer->xferUnsignedInt( &containedCount );
	else
		containedCount = 0;
	if( xfer->getXferMode() == XFER_LOAD )
		m_containedSince.assign( containedCount, std::make_pair( INVALID_ID, 0u ) );
	for( UnsignedInt i = 0; i < containedCount; ++i )
	{
		xfer->xferObjectID( &m_containedSince[ i ].first );
		xfer->xferUnsignedInt( &m_containedSince[ i ].second );
	}

	if( version >= 6 )
	{
		xferUnsignedInts( xfer, m_infoCells );
		xferUnsignedInts( xfer, m_playerState );
		UnsignedInt cacheCount = static_cast<UnsignedInt>( m_caches.size() );
		xfer->xferUnsignedInt( &cacheCount );
		if( xfer->getXferMode() == XFER_LOAD )
			m_caches.assign( cacheCount, std::make_pair( INVALID_ID, Thing::SavedCache() ) );
		for( UnsignedInt i = 0; i < cacheCount; ++i )
		{
			Thing::SavedCache& cache = m_caches[ i ].second;
			xfer->xferObjectID( &m_caches[ i ].first );
			xfer->xferReal( &cache.angle );
			xfer->xferReal( &cache.altitudeAboveTerrain );
			xfer->xferReal( &cache.altitudeAboveTerrainOrWater );
			xfer->xferCoord3D( &cache.direction );
			xfer->xferInt( &cache.flags );
		}
	}
	else
	{
		m_infoCells.clear();
		m_playerState.clear();
		m_caches.clear();
	}
}

void OrderBlock::apply( std::string& notes )
{
	char line[ 160 ];

	for( size_t i = 0; i < m_containedSince.size(); ++i )
	{
		if( Object *obj = TheGameLogic->findObjectByID( m_containedSince[ i ].first ) )
			obj->friend_setContainedByFrame( m_containedSince[ i ].second );
	}

	for( size_t i = 0; i < m_caches.size(); ++i )
	{
		if( Object *obj = TheGameLogic->findObjectByID( m_caches[ i ].first ) )
			obj->friend_setCache( m_caches[ i ].second );
	}
	for( Int i = 0; i < ThePlayerList->getPlayerCount() && static_cast<size_t>( 2 * i + 1 ) < m_playerState.size(); ++i )
	{
		Player *player = ThePlayerList->getNthPlayer( i );
		player->setLogicalRetaliationModeEnabled( m_playerState[ 2 * i ] != 0 );
		player->friend_setAttackedFrame( m_playerState[ 2 * i + 1 ] );
	}

	if( !m_victory.empty() && !TheVictoryConditions->friend_setState( m_victory ) )
		notes += "the victory conditions of another build not put back; ";

	const Int missingMembers = TheAI->friend_setGroups( m_groups, m_nextGroupID, m_nextFormationID );
	if( missingMembers > 0 )
	{
		std::snprintf( line, sizeof( line ), "%d members of groups not found; ", missingMembers );
		notes += line;
	}

	if( !TheGameLogic->friend_setSleepyOrder( m_sleepy ) )
		notes += "the update modules are not those of the save, their order is that of the load; ";

	Int mismatched = 0;
	if( !ThePartitionManager->friend_setOrder( m_partitionModules, m_partitionLastCells, m_partitionCells, m_partitionDirty, mismatched ) )
		notes += "the orders of the partition are broken; ";
	else if( mismatched > 0 )
	{
		std::snprintf( line, sizeof( line ), "%d lists of the partition not as saved; ", mismatched );
		notes += line;
	}
	// The update after the load let every object look, shroud and weigh again where it is.
	if( !ThePartitionManager->friend_setCellState( m_cellState, m_undoSightings ) )
		notes += "the shroud of the partition is of another map; ";
	Int missingSightings = 0;
	for( size_t i = 0; i < m_sightingObjects.size() && ( i + 1 ) * SIGHTINGS <= m_sightings.size(); ++i )
	{
		Object *obj = TheGameLogic->findObjectByID( m_sightingObjects[ i ] );
		if( obj == nullptr )
		{
			++missingSightings;
			continue;
		}
		for( Int which = 0; which < SIGHTINGS; ++which )
		{
			SightingInfo *info = obj->friend_getPartitionSighting( which );
			const PartitionManager::SavedSighting& saved = m_sightings[ i * SIGHTINGS + which ];
			info->m_where = saved.where;
			info->m_howFar = saved.howFar;
			info->m_forWhom = saved.forWhom;
			info->m_data = saved.data;
			info->m_revealedCells = saved.cells;
		}
	}
	ThePartitionManager->friend_recountLookers();
	if( missingSightings > 0 )
	{
		std::snprintf( line, sizeof( line ), "%d objects of the sightings not found; ", missingSightings );
		notes += line;
	}
	Object::friend_setSightGrid( m_sightCells, m_sightPlaces );

	if( !m_pathMap.empty() && !TheAI->pathfinder()->friend_setMapState( m_pathMap ) )
		notes += "the map of the pathfinder of another map not put back; ";
	const Int failedCells = TheAI->pathfinder()->friend_setUnitCells( m_unitCells );
	if( failedCells > 0 )
	{
		std::snprintf( line, sizeof( line ), "%d cells of the pathfinder without their units; ", failedCells );
		notes += line;
	}
	TheAI->pathfinder()->friend_setInfoCells( m_infoCells );
	Int missingUnits = 0;
	for( size_t i = 0; i < m_aiCells.size(); ++i )
	{
		Object *obj = TheGameLogic->findObjectByID( m_aiCells[ i ].id );
		AIUpdateInterface *ai = obj != nullptr ? obj->getAIUpdateInterface() : nullptr;
		if( ai == nullptr )
		{
			++missingUnits;
			continue;
		}
		ai->setCurPathfindCell( m_aiCells[ i ].cur );
		ai->setPathfindGoalCell( m_aiCells[ i ].goal );
		// The post process of an idle unit registers its goal anew, which sets the layer of its goal.
		if( m_aiCells[ i ].destinationLayer >= 0 )
			obj->setDestinationLayer( static_cast<PathfindLayerEnum>( m_aiCells[ i ].destinationLayer ) );
	}
	if( missingUnits > 0 )
	{
		std::snprintf( line, sizeof( line ), "%d units of the pathfinder not found; ", missingUnits );
		notes += line;
	}
	if( !TheAI->pathfinder()->friend_setServerState( m_pathState ) )
		notes += "the queue of the pathfinder is of another build; ";

	// The post process gives the counters the numbers after the highest objects that are left; the game had its own.
	TheGameLogic->setObjectIDCounter( m_nextObjectID );
	if( TheGameClient != nullptr )
		TheGameClient->setDrawableIDCounter( m_nextDrawableID );
	// Last: the load and the post process drew numbers too.
	SetRandomStates( m_random );
}

HeaderBlock s_headerBlock;
MapBlock s_mapBlock;
OrderBlock s_orderBlock;

/// The blocks, in the order of GameState::init for a save game, without those of the client that the server does not need.
void registerBlocks()
{
	if( TheGameState->hasServerSnapshotBlocks() )
		return;
	TheGameState->addServerSnapshotBlock( "CHUNK_GameState", TheGameState );
	TheGameState->addServerSnapshotBlock( "CHUNK_CommandersHeader", &s_headerBlock );
	TheGameState->addServerSnapshotBlock( "CHUNK_Campaign", TheCampaignManager );
	TheGameState->addServerSnapshotBlock( "CHUNK_CommandersMap", &s_mapBlock );
	TheGameState->addServerSnapshotBlock( "CHUNK_TerrainLogic", TheTerrainLogic );
	TheGameState->addServerSnapshotBlock( "CHUNK_TeamFactory", TheTeamFactory );
	TheGameState->addServerSnapshotBlock( "CHUNK_Players", ThePlayerList );
	TheGameState->addServerSnapshotBlock( "CHUNK_GameLogic", TheGameLogic );
	if( TheRadar != nullptr )
		TheGameState->addServerSnapshotBlock( "CHUNK_Radar", TheRadar );
	TheGameState->addServerSnapshotBlock( "CHUNK_ScriptEngine", TheScriptEngine );
	TheGameState->addServerSnapshotBlock( "CHUNK_SidesList", TheSidesList );
	if( TheGameClient != nullptr )
		TheGameState->addServerSnapshotBlock( "CHUNK_GameClient", TheGameClient );
	TheGameState->addServerSnapshotBlock( "CHUNK_Partition", ThePartitionManager );
	TheGameState->addServerSnapshotBlock( "CHUNK_CommandersOrder", &s_orderBlock );
}

bool readFile( const std::string& path, std::vector<char>& out )
{
	FILE *file = std::fopen( path.c_str(), "rb" );
	if( file == nullptr )
		return false;
	out.clear();
	char buffer[ 65536 ];
	size_t got;
	while( ( got = std::fread( buffer, 1, sizeof( buffer ), file ) ) > 0 )
		out.insert( out.end(), buffer, buffer + got );
	const bool ok = std::ferror( file ) == 0;
	std::fclose( file );
	return ok;
}

bool writeFile( const std::string& path, const char *first, size_t firstBytes, const char *data, size_t bytes )
{
	FILE *file = std::fopen( path.c_str(), "wb" );
	if( file == nullptr )
		return false;
	bool ok = std::fwrite( first, 1, firstBytes, file ) == firstBytes && std::fwrite( data, 1, bytes, file ) == bytes;
	ok = std::fflush( file ) == 0 && ok;
	ok = std::fclose( file ) == 0 && ok;
	return ok;
}

}

namespace ServerSaves
{

bool canSave( std::string& why )
{
	if( !TheGameLogic->isInGame() || TheGameLogic->isLoadingMap() || TheGameLogic->isInGameLogicUpdate() )
	{
		why = "no game is on";
		return false;
	}
	return true;
}

void setSavePathMap( bool on )
{
	s_savePathMap = on;
}

bool write( const std::string& path, const Header& header, std::string& error, uint64_t& bytes )
{
	registerBlocks();
	s_headerBlock.m_header = header;
	bytes = 0;

	const std::string raw = path + ".raw";
	const std::string part = path + ".part";
	XferSave xferSave;
	try
	{
		xferSave.open( AsciiString( raw.c_str() ) );
	}
	catch( ... )
	{
		error = "cannot write " + raw;
		return false;
	}
	// every state of the machines, which the next entry of a state reads
	StateMachine::setSnapshotAllStates( TRUE );
	try
	{
		TheGameState->xferServerGame( &xferSave );
	}
	catch( ... )
	{
		StateMachine::setSnapshotAllStates( FALSE );
		xferSave.close();
		std::remove( raw.c_str() );
		error = "the world could not be saved";
		return false;
	}
	StateMachine::setSnapshotAllStates( FALSE );
	xferSave.close();

	std::vector<char> data;
	if( !readFile( raw, data ) || data.empty() )
	{
		std::remove( raw.c_str() );
		error = "cannot read " + raw;
		return false;
	}
	std::remove( raw.c_str() );
	const Int maxBytes = CompressionManager::getMaxCompressedSize( static_cast<Int>( data.size() ), COMPRESSION_ZLIB3 );
	std::vector<char> packed( static_cast<size_t>( maxBytes > 0 ? maxBytes : 0 ) );
	const Int packedBytes = maxBytes > 0
		? CompressionManager::compressData( COMPRESSION_ZLIB3, &data[ 0 ], static_cast<Int>( data.size() ), &packed[ 0 ], maxBytes ) : 0;
	if( packedBytes <= 0 )
	{
		error = "the save could not be compressed";
		return false;
	}
	char prefix[ PREFIX_BYTES ];
	std::memcpy( prefix, SAVE_MAGIC, sizeof( SAVE_MAGIC ) );
	putWord( prefix + sizeof( SAVE_MAGIC ), header.logicFrame );
	putWord( prefix + sizeof( SAVE_MAGIC ) + 4, header.elapsedServerFrames );
	if( !writeFile( part, prefix, sizeof( prefix ), &packed[ 0 ], static_cast<size_t>( packedBytes ) ) )
	{
		std::remove( part.c_str() );
		error = "cannot write " + part;
		return false;
	}
	if( std::rename( part.c_str(), path.c_str() ) != 0 )
	{
		std::remove( part.c_str() );
		error = "cannot replace " + path;
		return false;
	}
	bytes = PREFIX_BYTES + static_cast<uint64_t>( packedBytes );
	return true;
}

bool readFrames( const std::string& path, uint32_t& logicFrame, uint32_t& elapsedServerFrames )
{
	FILE *file = std::fopen( path.c_str(), "rb" );
	if( file == nullptr )
		return false;
	char prefix[ PREFIX_BYTES ];
	const bool ok = std::fread( prefix, 1, sizeof( prefix ), file ) == sizeof( prefix ) && std::memcmp( prefix, SAVE_MAGIC, sizeof( SAVE_MAGIC ) ) == 0;
	std::fclose( file );
	if( !ok )
		return false;
	logicFrame = getWord( prefix + sizeof( SAVE_MAGIC ) );
	elapsedServerFrames = getWord( prefix + sizeof( SAVE_MAGIC ) + 4 );
	return true;
}

bool load( const std::string& path, Header& header, std::string& error, std::string& notes )
{
	registerBlocks();
	std::vector<char> file;
	if( !readFile( path, file ) )
	{
		error = "cannot read " + path;
		return false;
	}
	if( file.size() <= PREFIX_BYTES || std::memcmp( &file[ 0 ], SAVE_MAGIC, sizeof( SAVE_MAGIC ) ) != 0 )
	{
		error = path + " is no saved game of the server";
		return false;
	}
	char *packed = &file[ PREFIX_BYTES ];
	const Int packedBytes = static_cast<Int>( file.size() - PREFIX_BYTES );
	const Int rawBytes = CompressionManager::getUncompressedSize( packed, packedBytes );
	if( rawBytes <= 0 )
	{
		error = path + " is broken";
		return false;
	}
	std::vector<char> data( static_cast<size_t>( rawBytes ) );
	if( CompressionManager::decompressData( packed, packedBytes, &data[ 0 ], rawBytes ) != rawBytes )
	{
		error = path + " is broken";
		return false;
	}
	file.clear();
	const std::string raw = path + ".load";
	if( !writeFile( raw, "", 0, &data[ 0 ], data.size() ) )
	{
		std::remove( raw.c_str() );
		error = "cannot write " + raw;
		return false;
	}
	data.clear();

	XferLoad xferLoad;
	try
	{
		xferLoad.open( AsciiString( raw.c_str() ) );
	}
	catch( ... )
	{
		std::remove( raw.c_str() );
		error = "cannot read " + raw;
		return false;
	}
	try
	{
		TheGameState->xferServerGame( &xferLoad );
	}
	catch( ... )
	{
		xferLoad.close();
		std::remove( raw.c_str() );
		error = "the world could not be loaded from " + path;
		return false;
	}
	xferLoad.close();
	std::remove( raw.c_str() );
	header = s_headerBlock.m_header;
	s_orderBlock.apply( notes );
	return true;
}

}

#endif
