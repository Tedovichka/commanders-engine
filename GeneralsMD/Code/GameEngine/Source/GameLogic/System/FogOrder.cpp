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

// Orders at a building that the player only remembers (FogOrder.h).

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameLogic/FogOrder.h"

#include "Common/GameRules.h"
#include "Common/MessageStream.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIStateMachine.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/SpecialPowerUpdateModule.h"
#include "GameLogic/Module/SupplyTruckAIUpdate.h"

enum FogOrderKind CPP_11(: Int)
{
	FOG_ORDER_NONE,
	FOG_ORDER_GATHER,
	FOG_ORDER_ATTACK,
	FOG_ORDER_CAPTURE,

	FOG_ORDER_KIND_COUNT
};

//-------------------------------------------------------------------------------------------------
static FogOrderKind kindOf( GameMessage::Type type )
{
	switch( type )
	{
		case GameMessage::MSG_DOCK:												return FOG_ORDER_GATHER;
		case GameMessage::MSG_DO_ATTACK_OBJECT:						return FOG_ORDER_ATTACK;
		case GameMessage::MSG_DO_SPECIAL_POWER_AT_OBJECT:	return FOG_ORDER_CAPTURE;
		default:																					return FOG_ORDER_NONE;
	}
}

//-------------------------------------------------------------------------------------------------
static Bool canCarryOut( FogOrderKind kind, const Object *unit )
{
	switch( kind )
	{
		case FOG_ORDER_GATHER:
			return unit->getAI()->getSupplyTruckAIInterface() != nullptr;

		case FOG_ORDER_ATTACK:
			return !unit->isKindOf( KINDOF_IMMOBILE ) && unit->hasAnyWeapon();

		case FOG_ORDER_CAPTURE:
			return unit->hasSpecialPower( SPECIAL_INFANTRY_CAPTURE_BUILDING ) || unit->hasSpecialPower( SPECIAL_BLACKLOTUS_CAPTURE_BUILDING );

		default:
			return FALSE;
	}
}

//-------------------------------------------------------------------------------------------------
static void sendToSpot( FogOrderKind kind, const VecObjectID &units, const Coord3D &spot )
{
	if( units.empty() )
		return;

	if( kind == FOG_ORDER_ATTACK )
	{
		AIGroupPtr attackers = TheAI->createGroup();
		for( VecObjectID::const_iterator id = units.begin(); id != units.end(); ++id )
			attackers->add( TheGameLogic->findObjectByID( *id ) );
		attackers->releaseWeaponLockForGroup( LOCKED_TEMPORARILY );
		attackers->groupAttackPosition( &spot, 1, CMD_FROM_PLAYER );
#if RETAIL_COMPATIBLE_AIGROUP
		TheAI->destroyGroup( attackers );
#else
		attackers->removeAll();
#endif
		return;
	}

	for( VecObjectID::const_iterator id = units.begin(); id != units.end(); ++id )
		TheGameLogic->findObjectByID( *id )->getAI()->aiMoveToPosition( &spot, CMD_FROM_PLAYER );
}

//-------------------------------------------------------------------------------------------------
Bool FogOrder_goToEmptySpot( const GameMessage *msg, const Object *target, const AIGroupPtr &group )
{
	const FogOrderKind kind = kindOf( msg->getType() );
	const Int last = msg->getArgumentCount() - 1;
	if( !GameRules::has( GameRules::ORDERS_IN_FOG ) || kind == FOG_ORDER_NONE || group == nullptr || last < 2
			|| msg->getArgumentDataType( last ) != ARGUMENTDATATYPE_LOCATION )
		return FALSE;

	// At a building that is being sold or that is nobody's enemy any more the units would stand still, which tells the player.
	if( target != nullptr && !target->isDestroyed() && !target->isEffectivelyDead() && !target->testStatus( OBJECT_STATUS_SOLD )
			&& ( kind != FOG_ORDER_ATTACK || ThePlayerList->getNthPlayer( msg->getPlayerIndex() )->getRelationship( target->getTeam() ) == ENEMIES ) )
		return FALSE;

	VecObjectID units;
	const VecObjectID &members = group->getAllIDs();
	for( VecObjectID::const_iterator id = members.begin(); id != members.end(); ++id )
	{
		const Object *unit = TheGameLogic->findObjectByID( *id );
		if( unit != nullptr && unit->getAI() != nullptr && !unit->isEffectivelyDead() && canCarryOut( kind, unit ) )
			units.push_back( *id );
	}
	sendToSpot( kind, units, msg->getArgument( last )->location );
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
/// The order of the player that has the unit on its way to the building. One that already shoots at it has done its job.
static FogOrderKind orderAgainst( const Object *structure, Object *unit )
{
	for( BehaviorModule **module = unit->getBehaviorModules(); *module; ++module )
	{
		const SpecialPowerUpdateInterface *power = ( *module )->getSpecialPowerUpdateInterface();
		if( power != nullptr && power->getCaptureTarget() == structure->getID() )
			return FOG_ORDER_CAPTURE;
	}

	AIUpdateInterface *ai = unit->getAIUpdateInterface();
	if( ai->getLastCommandSource() != CMD_FROM_PLAYER || ai->getGoalObject() != structure )
		return FOG_ORDER_NONE;

	switch( ai->getCurrentStateID() )
	{
		case AI_DOCK:
			return FOG_ORDER_GATHER;

		case AI_ATTACK_OBJECT:
		case AI_FORCE_ATTACK_OBJECT:
		{
			const Weapon *weapon = unit->getCurrentWeapon();
			return weapon != nullptr && weapon->isWithinAttackRange( unit, structure ) ? FOG_ORDER_NONE : FOG_ORDER_ATTACK;
		}

		default:
			return FOG_ORDER_NONE;
	}
}

//-------------------------------------------------------------------------------------------------
struct UnitsUnderOrders
{
	const Object *structure;
	VecObjectID units[ FOG_ORDER_KIND_COUNT ];
};

static void sortByOrder( Object *unit, void *userData )
{
	UnitsUnderOrders *underOrders = static_cast<UnitsUnderOrders *>( userData );
	if( unit->getAIUpdateInterface() != nullptr && !unit->isEffectivelyDead() )
		underOrders->units[ orderAgainst( underOrders->structure, unit ) ].push_back( unit->getID() );
}

//-------------------------------------------------------------------------------------------------
void FogOrder_structureGone( const Object *structure )
{
	if( !GameRules::has( GameRules::ORDERS_IN_FOG ) || !structure->isKindOf( KINDOF_STRUCTURE ) || TheGameLogic->isClearingGameData() )
		return;

	for( Int playerIndex = 0; playerIndex < ThePlayerList->getPlayerCount(); ++playerIndex )
	{
		if( structure->getSeenStateFor( playerIndex ) == nullptr )
			continue;
		UnitsUnderOrders underOrders;
		underOrders.structure = structure;
		ThePlayerList->getNthPlayer( playerIndex )->iterateObjects( sortByOrder, &underOrders );
		for( Int kind = FOG_ORDER_NONE + 1; kind < FOG_ORDER_KIND_COUNT; ++kind )
			sendToSpot( static_cast<FogOrderKind>( kind ), underOrders.units[ kind ], *structure->getPosition() );
	}
}
