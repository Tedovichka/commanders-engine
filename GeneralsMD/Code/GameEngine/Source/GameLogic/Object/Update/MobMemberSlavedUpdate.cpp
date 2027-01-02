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

///////////////////////////////////////////////////////////////////////////////////////////////////
// MobMemberSlavedUpdate.cpp ///////////////////////////////////////////////////////////////////////////
// Will obey spawner... or die trying
// Author: Mark Lorenzen, August 2002
// Desc:  Slaved unit(s) remain close to their master. Used by angry Mob members (various)
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/InGameUI.h"// selection logic
#include "GameClient/Drawable.h"
#include "Common/RandomValue.h"
#include "Common/Xfer.h"
#include "GameClient/ParticleSys.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/Damage.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Object.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/AIStateMachine.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/MobMemberSlavedUpdate.h"
#include "GameLogic/Module/SpawnBehavior.h"
#include "Common/GameRules.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"





#define STRAY_MULTIPLIER 2.0f // Multiplier from stating diestance from tunnel, to max distance from

const Real CLOSE_ENOUGH = 15;				// Our moveTo commands and pathfinding can't handle people in the way, so quit trying to hump someone on your spot
const Real CLOSE_ENOUGH_SQR = (CLOSE_ENOUGH * CLOSE_ENOUGH);

//-------------------------------------------------------------------------------------------------
MobMemberSlavedUpdate::MobMemberSlavedUpdate( Thing *thing, const ModuleData* moduleData ) : UpdateModule( thing, moduleData )
{

	m_slaver = INVALID_ID;
	m_framesToWait = GameLogicRandomValue(0,20);

	// MDC: moving to GameLogicRandomValue.  This does not need to be synced, but having it so makes searches *so* much nicer.
	m_personalColor.red = GameLogicRandomValueReal( 0.2f, 0.4f );
	m_personalColor.green = GameLogicRandomValueReal( 0.2f, 0.4f );
	m_personalColor.blue = GameLogicRandomValueReal( 0.2f, 0.4f );

//	Drawable *myDraw = getObject()->getDrawable();
//	if ( myDraw )
//		myDraw->colorTint( &m_personalColor );

	m_mobState = MOB_STATE_NONE;
	m_primaryVictimID = INVALID_ID;
	m_squirrellinessRatio = 0;
	m_isSelfTasking = FALSE;
	m_catchUpCrisisTimer = 0;
	m_followOrder = FALSE;

	// MDC: moving to GameLogicRandomValue.  This does not need to be synced, but having it so makes searches *so* much nicer.
	//getObject()->getDrawable()->setInstanceScale(GameLogicRandomValueReal( 5.0f, 1.5f ));

}

//-------------------------------------------------------------------------------------------------
MobMemberSlavedUpdate::~MobMemberSlavedUpdate()
{
}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::onObjectCreated()
{

	const MobMemberSlavedUpdateModuleData* data = getMobMemberSlavedUpdateModuleData();
	m_squirrellinessRatio = MIN(MAX_SQUIRRELLINESS, MAX(0, data->m_squirrellinessRatio));

}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::onEnslave( const Object *slaver )
{
	startSlavedEffects( slaver );
}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::onSlaverDie( const DamageInfo *info )
{
	stopSlavedEffects();
}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::onSlaverDamage( const DamageInfo *info )
{
	// Only slaves with a ProneUpdate will even care.
	AIUpdateInterface *ai = getObject()->getAIUpdateInterface();
	if( ai )
		ai->aiGoProne( info, CMD_FROM_AI );
}


//-------------------------------------------------------------------------------------------------
UpdateSleepTime MobMemberSlavedUpdate::update()
{
/// @todo srj use SLEEPY_UPDATE here

	const MobMemberSlavedUpdateModuleData* data = getMobMemberSlavedUpdateModuleData();
	Object *me = getObject();
	if( !me )
	{
		return UPDATE_SLEEP_NONE;
	}

	Object *master = TheGameLogic->findObjectByID( m_slaver );
	if( master == nullptr )
	{
		stopSlavedEffects();

		//TheGameLogic->destroyObject( me );
		me->kill();
		return UPDATE_SLEEP_NONE;	// you cannot return SLEEP_FOREVER unless you make yourself sleepy...
	}

	AIUpdateInterface *myAI = me->getAIUpdateInterface();
	AIUpdateInterface *masterAI = master->getAIUpdateInterface();
	if( ! myAI || ! masterAI)
	{
		return UPDATE_SLEEP_NONE;
	}

	Drawable *myDraw = me->getDrawable();
	Drawable *masterDraw = master->getDrawable();
	if ( ! myDraw || ! masterDraw)
	{
		return UPDATE_SLEEP_NONE;
	}

//	myDraw->colorTint( &m_personalColor );


	const ModelConditionFlags flags = myDraw->getModelConditionFlags();
	const Bool inFormation = GameRules::has(GameRules::MOB_FORMATION);
	if (flags.anyIntersectionWith(MAKE_MODELCONDITION_MASK(MODELCONDITION_WEAPONSET_PLAYER_UPGRADE))
			&& !( inFormation && me->testStatus( OBJECT_STATUS_IS_ATTACKING ) ))
	{
		ModelConditionFlags clearFlags;
		clearFlags.clear();
		clearFlags.set( MODELCONDITION_RELOADING_A );
		clearFlags.set( MODELCONDITION_BETWEEN_FIRING_SHOTS_A );
		clearFlags.set( MODELCONDITION_PREATTACK_A );
		clearFlags.set( MODELCONDITION_FIRING_A );
		clearFlags.set( MODELCONDITION_USING_WEAPON_A );
		myDraw->clearModelConditionFlags( clearFlags );
	}



	if ( ++m_framesToWait < 16 && !m_followOrder )
		return UPDATE_SLEEP_NONE;

	m_framesToWait = 0;


	Locomotor *locomotor = myAI->getCurLocomotor();
	if( !locomotor )
	{
		return UPDATE_SLEEP_NONE;
	}

	if( inFormation )
	{
		updateInFormation( master );
		return UPDATE_SLEEP_NONE;
	}

	Object *victim = getObject()->getAIUpdateInterface()->getCurrentVictim();
	Object *masterVictim = master->getAIUpdateInterface()->getCurrentVictim();

	if (masterVictim)
	{
		m_primaryVictimID = masterVictim->getID();
	}

	Object *primaryVictim = TheGameLogic->findObjectByID(m_primaryVictimID);


	//now, we don't know if master is standing still or going somewhere, so
	Real masterPathDistToGoal = masterAI->getLocomotorDistanceToGoal();
	Real myPathDistToGoal = myAI->getLocomotorDistanceToGoal();


	Real catchUpRadiusSquared = ThePartitionManager->getDistanceSquared( me, master, FROM_CENTER_3D );
	// I'm too far from the nexus... I need to catch up now!
	if( catchUpRadiusSquared > sqr( data->m_mustCatchUpRadius ) )
	{

		if ( masterAI->isMoving() )// master is on the move
		{
			if ( masterPathDistToGoal > myPathDistToGoal ) // I'm getting ahead of master, need to slow down
				myAI->chooseLocomotorSet(LOCOMOTORSET_WANDER);
			else
				myAI->chooseLocomotorSet(LOCOMOTORSET_PANIC); // I'm lagging, so I need to snap to it!

			Coord3D nuPos = *masterAI->getGoalPosition();

			if ( nuPos.length() < 1.0f ) //if a nasty error has sent me to map origin
			{
				myAI->aiMoveToPosition( master->getPosition(), CMD_FROM_AI ); // NASTY BEEHIVE EFFECT
			}
			else
			{
				Coord3D goalDelta = *myAI->getGoalPosition();
				goalDelta.sub( nuPos );

				if ( goalDelta.length() > 5.0f * PATHFIND_CELL_SIZE_F )// only if I am not headed there already
				{
					myAI->aiMoveToPosition( &nuPos, CMD_FROM_AI ); // Whither thou goest... THis causes the mob to reconverge
				}
			}

																															// on the fly, instead of doubling back to reconverge
		}
		else // master is still, so let's re group in a hurry
		{
			myAI->chooseLocomotorSet(LOCOMOTORSET_PANIC);
			myAI->aiMoveToPosition( master->getPosition(), CMD_FROM_AI );

		}



		if (catchUpRadiusSquared > sqr( data->m_mustCatchUpRadius * 3))// I am critically far, now!
		{
			++ m_catchUpCrisisTimer; // I'm way too far from the nexus this frame

			if ( m_catchUpCrisisTimer > data->m_catchUpCrisisBailTime)
			{
				me->kill();
				return UPDATE_SLEEP_NONE;

				// Here is the rethink:
				// If the nexus has outrun me to the target by so much, //
				// lets make the nexus come to me, and try to return to where I find it
//				Coord3D masterPosition = *master->getPosition();
//				master->setPosition( me->getPosition() );
//				if ( ! masterAI->isMoving() )
//				{
//					masterAI->aiMoveToPosition( &masterPosition, CMD_FROM_AI );
//				}
//				m_catchUpCrisisTimer = 0;
			}
			else if ( m_catchUpCrisisTimer > data->m_catchUpCrisisBailTime/3 )
			{
				myAI->aiMoveToPosition( master->getPosition(), CMD_FROM_AI ); // NASTY BEEHIVE EFFECT
			}
		}


	}
	else if ( myAI->isMoving() ) // we're all on a trip, together
	{

		m_catchUpCrisisTimer = 0; // I'm not too far from the nexus this frame

		Int seed = GameLogicRandomValue( 0, 10 );
		if ( seed == 1 )
			myAI->chooseLocomotorSet(LOCOMOTORSET_WANDER);
		else if ( seed == 2 )
			myAI->chooseLocomotorSet(LOCOMOTORSET_PANIC);
		else if ( seed == 3 )
			myAI->chooseLocomotorSet(LOCOMOTORSET_NORMAL);
	//	else if ( seed >= 5 ) // go towards mommy's goal
	//	{
	//		Coord3D destination = *me->getPosition();
	//		TheAI->pathfinder()->adjustToPossibleDestination(me, myAI->getLocomotorSet(), &destination);
	//		myAI->aiMoveToPosition( &destination, CMD_FROM_AI ); // reconverge
	//	}

	}
	else // give me something to do while I'm standing here...
	{
		m_catchUpCrisisTimer = 0; // I'm not too far from the nexus this frame

		keepBusy( master, victim, primaryVictim );
	}

	return UPDATE_SLEEP_NONE;
}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::keepBusy( Object *master, Object *victim, Object *primaryVictim )
{
	AIUpdateInterface *myAI = getObject()->getAIUpdateInterface();
	AIUpdateInterface *masterAI = master->getAIUpdateInterface();
	SpawnBehaviorInterface *spawnerBehavior = master->getSpawnBehaviorInterface();

	if ( spawnerBehavior ) // if I have a mommy
	{

		if ( masterAI->isIdle() ) // if controlling player has pressed stop, we stop! That's it!
		{
			myAI->aiIdle(CMD_FROM_AI);
			m_primaryVictimID = INVALID_ID;
			return;
		}

		if ( spawnerBehavior->maySpawnSelfTaskAI( m_squirrellinessRatio ) ) // if mommy says it is okay
		{
			if ( myAI->getLastCommandSource() != CMD_FROM_AI ) // I may have been told to attack directly more recently
			{
				Object *newTarget = myAI->getNextMoodTarget( FALSE, FALSE );
				if ( newTarget && ( newTarget != victim) ) // if there is someone else around to attack
				{
					victim = newTarget;
					myAI->aiAttackObject( newTarget, 999, CMD_FROM_AI ); // go ahead and do it
					m_isSelfTasking = TRUE;
				}
			}

		}

		if ( ! victim ) // If I still don't have anyone to shoot at
		{
			if ( primaryVictim ) // I remember the last target
			{
				myAI->aiAttackObject( primaryVictim, 999, CMD_FROM_AI );
			}
			else if( ! masterAI->isAttacking())// there Is no previous target and master isn't attacking
			{
		///		myAI->aiIdle( CMD_FROM_AI );// auto acquire mode
			}
			m_isSelfTasking = FALSE;
		}
	}
	else
	{
		DEBUG_ASSERTCRASH(( spawnerBehavior != nullptr ),("Hey!, why for this mob member got no spawner? MLorenzen"));
	}
}

//-------------------------------------------------------------------------------------------------
// TheSuperHackers @feature tedovichka 30/12/2026 The rule MobFormation, as in Zero Hour Reforged: the members of an
// Angry Mob walk to places of their own around the nexus instead of all to the one point where it goes. The places lie
// on a sunflower spiral, flat along the way and wide across it, so that all come into range at once. The formation is
// for the way only: who stands or shoots leaves it.
//-------------------------------------------------------------------------------------------------
namespace
{
const Real FORMATION_SPACING = 1.1f;				///< between two places, in radii of a member
const Real FORMATION_GOLDEN_ANGLE = 2.39996f;
const Real FORMATION_DEPTH = 0.35f;
const Real FORMATION_WIDTH = 1.25f;
const Real FORMATION_ARRIVED = PATHFIND_CELL_SIZE_F * 1.2f;	///< this near to its place a member stops to walk there
const Real FORMATION_REPATH = PATHFIND_CELL_SIZE_F * 5.0f;	///< the place moved this far: it is worth a new path
const Real FORMATION_LOOKAHEAD = FORMATION_REPATH * 2.0f;	///< the formation is this far ahead of the walking nexus
const Real PACE_GAIN = 0.2f;						///< speed for each unit behind the nexus
const Real PACE_SLOWEST = 0.95f;					///< of the speed of the nexus, for who is ahead of it
const Real LOST_THE_MOB = 3.0f;						///< in catch-up radii

/// The point that far down the path from the place nearest to `from`, and the directions of the path at both.
Bool walkAheadOnPath( Path *path, const Coord3D& from, Real ahead, Coord3D *point, Coord2D *directionHere, Coord2D *directionThere )
{
	const PathNode *nearest = nullptr;
	Real nearestPart = 0.0f;
	Real nearestDistanceSqr = FLT_MAX;
	for( const PathNode *node = path != nullptr ? path->getFirstNode() : nullptr; node != nullptr && node->getNextOptimized() != nullptr; node = node->getNextOptimized() )
	{
		const Coord3D *a = node->getPosition();
		const Coord3D *b = node->getNextOptimized()->getPosition();
		const Real dx = b->x - a->x;
		const Real dy = b->y - a->y;
		const Real lengthSqr = dx * dx + dy * dy;
		const Real part = lengthSqr > 0.0f ? clamp<Real>( 0.0f, ( ( from.x - a->x ) * dx + ( from.y - a->y ) * dy ) / lengthSqr, 1.0f ) : 0.0f;
		const Real distanceSqr = sqr( a->x + part * dx - from.x ) + sqr( a->y + part * dy - from.y );
		if( distanceSqr < nearestDistanceSqr )
		{
			nearestDistanceSqr = distanceSqr;
			nearest = node;
			nearestPart = part;
		}
	}
	if( nearest == nullptr )
		return FALSE;

	directionHere->x = directionHere->y = 0.0f;
	directionThere->x = directionThere->y = 0.0f;
	Real part = nearestPart;
	for( const PathNode *node = nearest; ; node = node->getNextOptimized(), part = 0.0f )
	{
		const PathNode *next = node->getNextOptimized();
		const Coord3D *a = node->getPosition();
		const Coord3D *b = next->getPosition();
		const Real dx = b->x - a->x;
		const Real dy = b->y - a->y;
		const Real length = WWMath::Sqrt( dx * dx + dy * dy );
		if( length > 0.001f )
		{
			directionThere->x = dx / length;
			directionThere->y = dy / length;
			if( directionHere->x == 0.0f && directionHere->y == 0.0f )
				*directionHere = *directionThere;
		}
		const Real remaining = length * ( 1.0f - part );
		if( ahead <= remaining || next->getNextOptimized() == nullptr )
		{
			const Real at = length > 0.001f ? min<Real>( 1.0f, part + ahead / length ) : 1.0f;
			point->x = a->x + at * dx;
			point->y = a->y + at * dy;
			return directionThere->x != 0.0f || directionThere->y != 0.0f;
		}
		ahead -= remaining;
	}
}
}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::updateInFormation( Object *master )
{
	const MobMemberSlavedUpdateModuleData *data = getMobMemberSlavedUpdateModuleData();
	Object *me = getObject();
	AIUpdateInterface *myAI = me->getAIUpdateInterface();
	AIUpdateInterface *masterAI = master->getAIUpdateInterface();

	Object *victim = myAI->getCurrentVictim();
	if( const Object *masterVictim = masterAI->getCurrentVictim() )
		m_primaryVictimID = masterVictim->getID();
	Object *primaryVictim = TheGameLogic->findObjectByID( m_primaryVictimID );

	Coord3D place;
	Real ahead = 0.0f;
	Coord2D marchDirection;
	findPlaceInFormation( master, &place, &ahead, &marchDirection );

	// A new order of the nexus: as soon as it walks, whatever I am doing. A nexus that stands found no way there.
	const Bool followNow = m_followOrder && masterAI->isMoving();
	if( followNow || masterAI->isIdle() )
		m_followOrder = FALSE;
	if( followNow )
	{
		m_primaryVictimID = INVALID_ID;
		primaryVictim = nullptr;
	}

	Coord3D toPlace = place;
	toPlace.sub( *me->getPosition() );
	const Real distanceToMaster = WWMath::Sqrt( ThePartitionManager->getDistanceSquared( me, master, FROM_CENTER_3D ) );

	// On the way, how far I am behind the nexus is measured along its way: a place at the side is no delay.
	const Bool marching = masterAI->isMoving() && myAI->isMoving() && !myAI->isAttacking() && ( marchDirection.x != 0.0f || marchDirection.y != 0.0f );
	Real behind = 0.0f;
	if( marching )
	{
		behind = ( master->getPosition()->x - me->getPosition()->x ) * marchDirection.x
			+ ( master->getPosition()->y - me->getPosition()->y ) * marchDirection.y;
	}
	const Bool lostTheMob = ( marching ? behind : distanceToMaster ) > data->m_mustCatchUpRadius;

	// All walk at the speed of the nexus, and who is behind his place a little faster.
	myAI->chooseLocomotorSet( LOCOMOTORSET_NORMAL );
	if( marching && !lostTheMob && masterAI->getCurLocomotor() != nullptr )
	{
		const Real speed = masterAI->getCurLocomotor()->getMaxSpeedForCondition( master->getBodyModule()->getDamageState() );
		myAI->setDesiredSpeed( max<Real>( speed + ( behind + ahead ) * PACE_GAIN, speed * PACE_SLOWEST ) );
	}
	else
	{
		myAI->setDesiredSpeed( FAST_AS_POSSIBLE );
	}

	Bool steered = FALSE;
	const Bool inFormation = ( masterAI->isMoving() && !myAI->isAttacking() ) || lostTheMob || followNow;
	if( inFormation && ( followNow || toPlace.length() > FORMATION_ARRIVED ) )
	{
		Coord3D fromGoal = *myAI->getGoalPosition();
		fromGoal.sub( place );
		if( followNow || fromGoal.length() > FORMATION_REPATH )
		{
			if( myAI->getCurrentStateID() == AI_ATTACK_MOVE_TO || masterAI->getCurrentStateID() == AI_ATTACK_MOVE_TO )
				myAI->aiAttackMoveToPosition( &place, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
			else
				myAI->aiMoveToPosition( &place, CMD_FROM_AI );
			steered = TRUE;
		}
	}

	// Who lost the mob for long gives his place up and walks to the nexus itself. In Zero Hour he dies.
	if( distanceToMaster > data->m_mustCatchUpRadius * LOST_THE_MOB )
	{
		if( ++m_catchUpCrisisTimer > data->m_catchUpCrisisBailTime / 3 )
			myAI->aiMoveToPosition( master->getPosition(), CMD_FROM_AI );
	}
	else
	{
		m_catchUpCrisisTimer = 0;
	}

	// Who was sent to his place just now has no path yet, and is not idle either.
	if( !myAI->isMoving() && !steered )
		keepBusy( master, victim, primaryVictim );
}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::findPlaceInFormation( Object *master, Coord3D *place, Real *ahead, Coord2D *marchDirection )
{
	Object *me = getObject();
	AIUpdateInterface *masterAI = master->getAIUpdateInterface();

	Coord2D forward;
	forward.x = Cos( master->getOrientation() );
	forward.y = Sin( master->getOrientation() );
	marchDirection->x = marchDirection->y = 0.0f;
	*place = *master->getPosition();

	const Coord3D goal = *masterAI->getGoalPosition();
	if( masterAI->isMoving() && goal.x * goal.x + goal.y * goal.y >= 1.0f )	// not the corner of the map, the goal of an error
	{
		const Real dx = goal.x - master->getPosition()->x;
		const Real dy = goal.y - master->getPosition()->y;
		const Real distance = WWMath::Sqrt( dx * dx + dy * dy );
		Coord2D directionThere;
		if( walkAheadOnPath( masterAI->getPath(), *master->getPosition(), FORMATION_LOOKAHEAD, place, marchDirection, &directionThere ) )
		{
			forward = directionThere;
		}
		else
		{
			if( distance > 1.0f )
			{
				forward.x = dx / distance;
				forward.y = dy / distance;
				*marchDirection = forward;
			}
			if( distance > FORMATION_LOOKAHEAD )
			{
				place->x += forward.x * FORMATION_LOOKAHEAD;
				place->y += forward.y * FORMATION_LOOKAHEAD;
			}
			else
			{
				*place = goal;
			}
		}
	}

	const SpawnBehaviorInterface *spawner = master->getSpawnBehaviorInterface();
	const Int index = spawner != nullptr ? spawner->getSlaveIndex( me->getID() ) : 0;
	const Real angle = index * FORMATION_GOLDEN_ANGLE;
	const Real radius = me->getGeometryInfo().getBoundingCircleRadius() * FORMATION_SPACING * WWMath::Sqrt( index + 0.5f );
	const Real across = radius * Sin( angle ) * FORMATION_WIDTH;
	*ahead = radius * Cos( angle ) * FORMATION_DEPTH;

	place->x += *ahead * forward.x - across * forward.y;
	place->y += *ahead * forward.y + across * forward.x;
	place->z = TheTerrainLogic->getGroundHeight( place->x, place->y );
	TheAI->pathfinder()->adjustToPossibleDestination( me, me->getAIUpdateInterface()->getLocomotorSet(), place );
}


//-------------------------------------------------------------------------------------------------
// We are too far from nexus, so we need to catch-up
//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::doCatchUpLogic( Coord3D *pos )
{
	Coord3D nuPos;
	const MobMemberSlavedUpdateModuleData* data = getMobMemberSlavedUpdateModuleData();
	// recalc where we want to be if we wander around
	Real randomDirection = GameLogicRandomValue( 0, 2*PI );
	Real randomRadius = GameLogicRandomValue( 0, data->m_noNeedToCatchUpRadius );
	nuPos.set(*pos);
	nuPos.x += randomRadius * Cos( randomDirection );
	nuPos.y += randomRadius * Sin( randomDirection );
	nuPos.z = TheTerrainLogic->getGroundHeight( nuPos.x, nuPos.y );

	AIUpdateInterface *ai = getObject()->getAIUpdateInterface();
	if( ai )
	{
		ai->aiMoveToPosition( &nuPos, CMD_FROM_AI );
	}

	setMobState(MOB_STATE_CATCHING_UP);

}




//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::startSlavedEffects( const Object *slaver )
{
	if( slaver == nullptr )
		return;

	m_slaver = slaver->getID();

	// mark selves as not selectable
	//getObject()->setStatus( OBJECT_STATUS_UNSELECTABLE );

}

//-------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::stopSlavedEffects()
{
	m_slaver = INVALID_ID;

	/// @todo Just a thought.  Our Status bits on objects really need to be reference counts so you don't clear someone else's flag
	getObject()->clearStatus( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_UNSELECTABLE ) );
	getObject()->clearDisabled( DISABLED_HELD );
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::crc( Xfer *xfer )
{

	// extend base class
	UpdateModule::crc( xfer );

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// extend base class
	UpdateModule::xfer( xfer );

	// slaves
	xfer->xferObjectID( &m_slaver );

	// frames to wait
	xfer->xferInt( &m_framesToWait );

	// mob state
	xfer->xferUser( &m_mobState, sizeof( MobStates ) );

	// personal color
	xfer->xferRGBColor( &m_personalColor );

	// primary victim
	xfer->xferObjectID( &m_primaryVictimID );

	// squirrelliness ration
	xfer->xferReal( &m_squirrellinessRatio );

	// is self tasking
	xfer->xferBool( &m_isSelfTasking );

	// catch up crisis timer
  xfer->xferUnsignedInt( &m_catchUpCrisisTimer );

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void MobMemberSlavedUpdate::loadPostProcess()
{

	// extend base class
	UpdateModule::loadPostProcess();

}
