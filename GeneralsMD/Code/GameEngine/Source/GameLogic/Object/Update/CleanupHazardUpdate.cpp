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

// FILE: CleanupHazardUpdate.cpp //////////////////////////////////////////////////////////////////////////
// Author: Kris Morness, August 2002
// Desc:   Update module to handle independent targeting of hazards to cleanup.
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#define DEFINE_WEAPONSLOTTYPE_NAMES

#include "Common/GameRules.h"
#include "Common/Player.h"
#include "Common/RandomValue.h"
#include "Common/ThingTemplate.h"
#include "Common/Xfer.h"
#include "GameClient/Drawable.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Object.h"
#include "GameLogic/ObjectIter.h"
#include "GameLogic/Module/CleanupHazardUpdate.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/WeaponSet.h"
#include "GameLogic/Module/AIUpdate.h"


//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
CleanupHazardUpdateModuleData::CleanupHazardUpdateModuleData()
{
	m_weaponSlot				= PRIMARY_WEAPON;
	m_scanFrames				= 0;
	m_scanRange					= 0.0f;
}

//-------------------------------------------------------------------------------------------------
/*static*/ void CleanupHazardUpdateModuleData::buildFieldParse(MultiIniFieldParse& p)
{
	ModuleData::buildFieldParse(p);

	static const FieldParse dataFieldParse[] =
	{
		{ "WeaponSlot",						INI::parseLookupList,						TheWeaponSlotTypeNamesLookupList, offsetof( CleanupHazardUpdateModuleData, m_weaponSlot ) },
		{ "ScanRate",							INI::parseDurationUnsignedInt,	nullptr, offsetof( CleanupHazardUpdateModuleData, m_scanFrames ) },
		{ "ScanRange",						INI::parseReal,									nullptr, offsetof( CleanupHazardUpdateModuleData, m_scanRange ) },
		{ nullptr, nullptr, nullptr, 0 }
	};
	p.add(dataFieldParse);
}

//-------------------------------------------------------------------------------------------------
CleanupHazardUpdate::CleanupHazardUpdate( Thing *thing, const ModuleData* moduleData ) : UpdateModule( thing, moduleData )
{
	m_bestTargetID							= INVALID_ID;
	m_nextScanFrames						= 0;
	m_nextShotAvailableInFrames = 0;
	m_inRange  									= false;
	m_weaponTemplate						= nullptr;
	m_moveRange									= 0.0f;
	m_pos.zero();

	m_returning = FALSE;
	m_resumesGuard = FALSE;
	m_resumedGuardMode = GUARDMODE_NORMAL;
	m_resumedGuardObject = INVALID_ID;
	m_hasGivenUp = FALSE;
	m_givenUpPos.zero();
	forgetProgress();
}

//-------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::forgetProgress()
{
	m_returning = FALSE;
	m_approaching = FALSE;
	m_approachedPos.zero();
	m_lastScanPos.zero();
	m_closestApproach = 0.0f;
	m_stalls = 0;
	m_progressFrame = 0;
	m_lastTargetID = INVALID_ID;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
CleanupHazardUpdate::~CleanupHazardUpdate()
{

}


//-------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::onObjectCreated()
{
	const CleanupHazardUpdateModuleData *data = getCleanupHazardUpdateModuleData();
	Object *self = getObject();

	//Make sure we have a weapon template
	self->setWeaponSetFlag( WEAPONSET_VETERAN );
	Weapon *weapon = self->getWeaponInWeaponSlot( data->m_weaponSlot );
	if( !weapon )
	{
		DEBUG_CRASH( ("CleanupHazardUpdate for %s doesn't have a valid weapon template",
			getObject()->getTemplate()->getName().str() ) );
		return;
	}
	m_weaponTemplate = weapon->getTemplate();

	//Make sure our firing range is smaller than the scan range.
	WeaponBonus bonus;
	bonus.clear();
	Real attackRange = m_weaponTemplate->getAttackRange( bonus );
	if( data->m_scanRange <= attackRange )
	{
		DEBUG_CRASH( ("CleanupHazardUpdate for %s requires the scan range (%.1f) being larger than the firing range (%.1f)",
			getObject()->getTemplate()->getName().str(), data->m_scanRange, attackRange ) );
	}
}

//-------------------------------------------------------------------------------------------------
/** The update callback. */
//-------------------------------------------------------------------------------------------------
UpdateSleepTime CleanupHazardUpdate::update()
{
/// @todo srj use SLEEPY_UPDATE here
	const CleanupHazardUpdateModuleData *data = getCleanupHazardUpdateModuleData();
	Object *obj = getObject();

	//Make sure we are "busy" for scripting purposes if the unit is cleaning up an area.
	if( m_moveRange > 0.0f )
	{
		//Means we are cleaning up an AREA, not just things immediately in range.
		AIUpdateInterface *ai = obj->getAI();
		if( ai )
		{
			if( ai->isIdle() )
			{
				//Keep him busy even though he's not moving -- he might be cleaning up.
				ai->aiBusy( CMD_FROM_AI );
			}
			else if( ai->getLastCommandSource() != CMD_FROM_AI )
			{
				//Either the player or a script gave a NEW order so abandon the cleanup area cause.
				m_moveRange = 0.0f;
				m_resumesGuard = FALSE;
				forgetProgress();
				return UPDATE_SLEEP_NONE;
			}
		}
	}

	//Optimized firing at acquired target
	if( m_nextScanFrames > 0 )
	{
		m_nextScanFrames--;
		fireWhenReady(); //Only happens if something is tracked.
		return UPDATE_SLEEP_NONE;
	}
	m_nextScanFrames = data->m_scanFrames;

	const Bool byItself = GameRules::has(GameRules::HAZARD_CLEANERS);
	if( byItself && m_moveRange == 0.0f )
		startByItself();

	//Periodic scanning (expensive)
	if( const Object *hazard = scanClosestTarget() )
	{
		m_returning = FALSE;
		if( byItself && m_moveRange > 0.0f && givesUp( hazard ) )
		{
			finishArea( TRUE );
			return UPDATE_SLEEP_NONE;
		}

		//1 frame can make a big difference so fire ASAP!
		fireWhenReady();
	}
	else if( m_moveRange )
	{
		//There's nothing nearby, so if we are cleaning up an area versus hazards
		//immediately in range, set the AI to idle so it can advance to the next script!
		AIUpdateInterface *ai = obj->getAI();
		if( ai && (ai->isIdle() || ai->isBusy()) )
		{
			Real fDist = WWMath::Sqrt( ThePartitionManager->getDistanceSquared( obj, &m_pos, FROM_CENTER_2D ) );
			if( byItself && ( fDist < 25.0f || m_returning ) )
			{
				// A walk back that ended is over, wherever that was: something may stand on the place.
				finishArea( FALSE );
			}
			else if( fDist < 25.0f )
			{
				//Abort clean area because there's nothing left to clean!
				m_moveRange = 0.0f;
			}
			else
			{
				//Abort clean area AFTER we move back to our initial position!
				ai->aiMoveToPosition( &m_pos, CMD_FROM_AI );
				m_returning = TRUE;
			}
		}
	}
	return UPDATE_SLEEP_NONE;
}

//-------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::fireWhenReady()
{
	const CleanupHazardUpdateModuleData *data = getCleanupHazardUpdateModuleData();
	Object *self = getObject();

	//Track our target (this code prevents the object from moving beyond range)
	//If we are ordered to clean an area, then range doesn't matter because
	//we allow the unit to move to the area.
	Object *target = TheGameLogic->findObjectByID( m_bestTargetID );
	if( target && m_moveRange == 0.0f )
	{
		WeaponBonus bonus;
		bonus.clear();
		Real fireRange = m_weaponTemplate->getAttackRange( bonus );
		Object *me = getObject();
		Real fDist = WWMath::Sqrt( ThePartitionManager->getDistanceSquared( me, target, FROM_CENTER_2D ) );
		if( fDist < fireRange )
		{
			//We are currently in range!
			m_inRange = true;
		}
		else
		{
			if( m_inRange )
			{
				//We were in range last frame, but the target has moved out of firing range, so
				//re-evaluate by forcing a new scan.
				m_nextScanFrames = GameLogicRandomValue( 0, 3 );
				m_bestTargetID = INVALID_ID;
				if( !m_nextScanFrames )
				{
					scanClosestTarget();
					m_nextScanFrames = data->m_scanFrames;
					target = nullptr; //Set target to nullptr so we don't shoot at it (might be out of range)
				}
			}
			else
			{
				//Not in range
				m_inRange = false;
			}
		}
	}

	if( m_nextShotAvailableInFrames > 0 )
	{
		//We can't fire this frame.
		m_nextShotAvailableInFrames--;
		return;
	}

	//Fire control!
	if( target )
	{
		AIUpdateInterface *ai = self->getAI();
		if( ai )
		{
			WeaponBonus bonus;
			bonus.clear();
			if( GameRules::has(GameRules::HAZARD_CLEANERS) && m_moveRange > 0.0f && ( ai->isIdle() || ai->isBusy() )
					&& ThePartitionManager->getDistanceSquared( self, target, FROM_CENTER_2D ) > sqr( m_weaponTemplate->getAttackRange( bonus ) ) )
			{
				// The attack does not drive up to a hazard out of reach. Idle first: a move of a busy unit is a state on
				// top of that one, given anew each frame, and the unit creeps.
				ai->aiIdle( CMD_FROM_AI );
				ai->aiMoveToPosition( target->getPosition(), CMD_FROM_AI );
			}
			else if( ai->isIdle() || ai->isBusy() )
			{
				// lock it just till the weapon is empty or the attack is "done"
				self->setWeaponLock( data->m_weaponSlot, LOCKED_TEMPORARILY );
				ai->aiAttackObject( target, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI );
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
Object* CleanupHazardUpdate::scanClosestTarget()
{
	const CleanupHazardUpdateModuleData *data = getCleanupHazardUpdateModuleData();
	Object *me = getObject();
	Object *bestTargetInRange = nullptr;
	m_bestTargetID = INVALID_ID;

	if( m_moveRange > 0.0f )
	{
		//Look for targets around the target position only (but add scan range and move range).
		//This case only happens when we are performing a cleanup area command.
		bestTargetInRange = findClosestHazard( &m_pos, data->m_scanRange + m_moveRange );
	}
	else
	{
		//Look for targets near me -- passive default.
		bestTargetInRange = findClosestHazard( me->getPosition(), data->m_scanRange );
	}

	if( bestTargetInRange )
	{
		m_bestTargetID = bestTargetInRange->getID();
	}
	return bestTargetInRange;
}

//-------------------------------------------------------------------------------------------------
// The rule HazardCleaners
//-------------------------------------------------------------------------------------------------
namespace
{
const Real OWN_CLEANUP_RANGE = 200.0f;	///< past its scan range an idle cleaner goes for a hazard by itself
const Real GIVEN_UP_RANGE = 150.0f;		///< hazards this near to each other are one ground: a toxin field is many hazards
const Real PROGRESS = 10.0f;			///< this much nearer counts as getting there
const Real DRIVEN = 20.0f;				///< and this much driven since the last scan as on its way around something
const Int MAX_STALLS = 8;

/// All hazards but those on the ground that was given up.
class PartitionFilterOffGround : public PartitionFilter
{
public:
	PartitionFilterOffGround( Bool any, const Coord3D& ground ) : m_any( any ), m_ground( ground ) { }
	virtual Bool allow( Object *objOther ) override
	{
		return !m_any || sqr( objOther->getPosition()->x - m_ground.x ) + sqr( objOther->getPosition()->y - m_ground.y ) > sqr( GIVEN_UP_RANGE );
	}
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterOffGround"; }
#endif
private:
	Bool m_any;
	Coord3D m_ground;
};
}

//-------------------------------------------------------------------------------------------------
Object* CleanupHazardUpdate::findClosestHazard( const Coord3D *from, Real range ) const
{
	PartitionFilterAcceptByKindOf kindFilter(MAKE_KINDOF_MASK(KINDOF_CLEANUP_HAZARD), KINDOFMASK_NONE);
	PartitionFilterSameMapStatus filterMapStatus(getObject());
	PartitionFilterOffGround filterGround( m_hasGivenUp, m_givenUpPos );
	PartitionFilter* filters[] = { &kindFilter, &filterMapStatus, &filterGround, nullptr };
	return ThePartitionManager->getClosestObject( from, range, FROM_CENTER_2D, filters );
}

//-------------------------------------------------------------------------------------------------
/** Idle or on guard with a hazard near: cleans the area around where it stands, like the ability of the Ambulance, and is
	* back on guard after that. The computer sends its own units. */
//-------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::startByItself()
{
	const Object *obj = getObject();
	AIUpdateInterface *ai = getObject()->getAI();
	const Player *owner = obj->getControllingPlayer();
	if( ai == nullptr || obj->isContained() || owner == nullptr || owner->getPlayerType() != PLAYER_HUMAN )
		return;
	const Bool guarding = ai->getCurrentStateID() == AI_GUARD;
	if( !guarding && !ai->isIdle() )
		return;
	if( findClosestHazard( obj->getPosition(), getCleanupHazardUpdateModuleData()->m_scanRange + OWN_CLEANUP_RANGE ) == nullptr )
		return;

	m_pos = *obj->getPosition();
	m_moveRange = OWN_CLEANUP_RANGE;
	forgetProgress();
	m_resumesGuard = guarding;
	m_resumedGuardMode = ai->getGuardMode();
	m_resumedGuardObject = guarding && ai->getGuardTargetType() == GUARDTARGET_OBJECT ? ai->getGuardObject() : INVALID_ID;
	ai->aiBusy( CMD_FROM_AI );	// this leaves the guard state, which forgets what it guarded
}

//-------------------------------------------------------------------------------------------------
/** Out of reach scan after scan and no nearer, or twenty seconds without any progress: it cannot get there. Progress is a
	* hazard that was hit or is gone, or the same one nearer. */
//-------------------------------------------------------------------------------------------------
Bool CleanupHazardUpdate::givesUp( const Object *hazard )
{
	Object *obj = getObject();
	const Coord3D *here = obj->getPosition();
	const Coord3D *there = hazard->getPosition();
	const UnsignedInt now = TheGameLogic->getFrame();
	WeaponBonus bonus;
	bonus.clear();
	const Real reach = m_weaponTemplate->getAttackRange( bonus );
	const Real distance = WWMath::Sqrt( ThePartitionManager->getDistanceSquared( obj, hazard, FROM_CENTER_2D ) );
	if( !m_approaching )
		m_progressFrame = now;

	if( !m_approaching || sqr( there->x - m_approachedPos.x ) + sqr( there->y - m_approachedPos.y ) > sqr( GIVEN_UP_RANGE ) )
	{
		// Another ground, nearer than the one it drives to: that one first.
		if( m_approaching && distance > reach && distance <= m_closestApproach - PROGRESS )
		{
			obj->getAI()->aiIdle( CMD_FROM_AI );
			obj->getAI()->aiMoveToPosition( there, CMD_FROM_AI );
		}
		m_approaching = TRUE;
		m_approachedPos = *there;
		m_closestApproach = distance;
		m_stalls = 0;
	}
	else
	{
		if( hazard->getID() != m_lastTargetID )
			m_closestApproach = min( m_closestApproach, distance );
		const Bool nearer = distance <= m_closestApproach - PROGRESS;
		const UnsignedInt *hitFrame = hazard->getBodyModule()->getLastDamageTimestamp();
		const Bool wasHit = hitFrame != nullptr && *hitFrame + getCleanupHazardUpdateModuleData()->m_scanFrames >= now;
		if( nearer || wasHit || ( m_lastTargetID != INVALID_ID && TheGameLogic->findObjectByID( m_lastTargetID ) == nullptr ) )
			m_progressFrame = now;
		if( nearer )
			m_closestApproach = distance;

		const Bool drove = sqr( here->x - m_lastScanPos.x ) + sqr( here->y - m_lastScanPos.y ) >= sqr( DRIVEN );
		m_stalls = distance > reach && !nearer && !drove ? m_stalls + 1 : 0;
	}
	m_lastScanPos = *here;
	m_lastTargetID = hazard->getID();

	const UnsignedInt STUCK_FRAMES = 20 * LOGICFRAMES_PER_SECOND;
	if( m_stalls < MAX_STALLS && now - m_progressFrame <= STUCK_FRAMES )
		return FALSE;
	m_hasGivenUp = TRUE;
	m_givenUpPos = m_approachedPos;
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::finishArea( Bool goHome )
{
	AIUpdateInterface *ai = getObject()->getAI();
	m_moveRange = 0.0f;
	forgetProgress();
	if( m_resumesGuard )
	{
		m_resumesGuard = FALSE;
		Object *guarded = TheGameLogic->findObjectByID( m_resumedGuardObject );
		if( guarded != nullptr && !guarded->isEffectivelyDead() )
			ai->aiGuardObject( guarded, static_cast<GuardMode>( m_resumedGuardMode ), CMD_FROM_AI );
		else
			ai->aiGuardPosition( &m_pos, static_cast<GuardMode>( m_resumedGuardMode ), CMD_FROM_AI );
	}
	else if( goHome )
	{
		ai->aiMoveToPosition( &m_pos, CMD_FROM_AI );
	}
	else
	{
		ai->aiIdle( CMD_FROM_AI );	// else it is busy for good
	}
}

//-------------------------------------------------------------------------------------------------
//This allows the unit to cleanup an area until clean, then the AI goes idle.
//-------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::setCleanupAreaParameters( const Coord3D *pos, Real range )
{
	Object *obj = getObject();
	AIUpdateInterface *ai = obj->getAI();

	//Setting the move range triggers that passive conditions for it to be allowed to move
	//from the specified position.
	m_moveRange = range;
	m_pos = *pos;
	m_resumesGuard = FALSE;
	m_hasGivenUp = FALSE;
	forgetProgress();

	if( ai )
	{
		//CMD_FROM_AI important because it'll abort when other types are used -- like if a player
		//or script orders the unit to do something else, we need a way to cancel this passive
		//situation.
		ai->aiMoveToPosition( pos, CMD_FROM_AI );
	}
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::crc( Xfer *xfer )
{

	// extend base class
	UpdateModule::crc( xfer );

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version
	* 2: The rule HazardCleaners */
// ------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::xfer( Xfer *xfer )
{

	// version
#if RETAIL_COMPATIBLE_XFER_SAVE
	XferVersion currentVersion = 1;
#else
	XferVersion currentVersion = 2;
#endif
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// extend base class
	UpdateModule::xfer( xfer );

	// best target id
	xfer->xferObjectID( &m_bestTargetID );

	// in range
	xfer->xferBool( &m_inRange );

	// next scan frames
	xfer->xferInt( &m_nextScanFrames );

	// next shot available in frames
	xfer->xferInt( &m_nextShotAvailableInFrames );

	// don't need to save weapon template, it's retrieved onObjectCreated
	// const WeaponTemplate *m_weaponTemplate;

	// pos
	xfer->xferCoord3D( &m_pos );

	// move range
	xfer->xferReal( &m_moveRange );

	if( version >= 2 )
	{
		xfer->xferBool( &m_returning );
		xfer->xferBool( &m_resumesGuard );
		xfer->xferInt( &m_resumedGuardMode );
		xfer->xferObjectID( &m_resumedGuardObject );
		xfer->xferBool( &m_approaching );
		xfer->xferCoord3D( &m_approachedPos );
		xfer->xferCoord3D( &m_lastScanPos );
		xfer->xferReal( &m_closestApproach );
		xfer->xferInt( &m_stalls );
		xfer->xferUnsignedInt( &m_progressFrame );
		xfer->xferObjectID( &m_lastTargetID );
		xfer->xferBool( &m_hasGivenUp );
		xfer->xferCoord3D( &m_givenUpPos );
	}

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void CleanupHazardUpdate::loadPostProcess()
{

	// extend base class
	UpdateModule::loadPostProcess();

}
