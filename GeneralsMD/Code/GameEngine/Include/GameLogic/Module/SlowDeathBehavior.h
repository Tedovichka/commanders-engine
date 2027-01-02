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

// FILE: SlowDeathBehavior.h /////////////////////////////////////////////////////////////////////////
// Author: Colin Day, December 2001
// Desc:   Update that will count down a lifetime and destroy object when it reaches zero
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "GameLogic/Module/BehaviorModule.h"
#include "GameLogic/Module/DieModule.h"
#include "GameLogic/Module/UpdateModule.h"

class FXList;
class ObjectCreationList;
class WeaponTemplate;
class DamageInfo;

//-------------------------------------------------------------------------------------------------
typedef std::vector<const FXList*> FXListVec;
typedef std::vector<const ObjectCreationList*> OCLVec;
typedef std::vector<const WeaponTemplate*> WeaponTemplateVec;

//-------------------------------------------------------------------------------------------------
enum SlowDeathPhaseType CPP_11(: Int)
{
	SDPHASE_INITIAL = 0,
	SDPHASE_MIDPOINT,
	SDPHASE_FINAL,

	SD_PHASE_COUNT
};

#ifdef DEFINE_SLOWDEATHPHASE_NAMES
static const char *const TheSlowDeathPhaseNames[] =
{
	"INITIAL",
	"MIDPOINT",
	"FINAL",

	nullptr
};
static_assert(ARRAY_SIZE(TheSlowDeathPhaseNames) == SD_PHASE_COUNT + 1, "Incorrect array size");
#endif


//-------------------------------------------------------------------------------------------------
class SlowDeathBehaviorModuleData : public UpdateModuleData
{
public:
	DieMuxData				m_dieMuxData;
	Real							m_sinkRate;
	Int								m_probabilityModifier;
	Real							m_modifierBonusPerOverkillPercent;
	UnsignedInt				m_sinkDelay;
	UnsignedInt				m_sinkDelayVariance;
	Real							m_destructionAltitude;
	UnsignedInt				m_destructionDelay;
	UnsignedInt				m_destructionDelayVariance;
	FXListVec					m_fx[SD_PHASE_COUNT];
	OCLVec						m_ocls[SD_PHASE_COUNT];
	WeaponTemplateVec	m_weapons[SD_PHASE_COUNT];
	Real							m_flingForce;
	Real							m_flingForceVariance;
	Real							m_flingPitch;
	Real							m_flingPitchVariance;

	enum
	{
		//flags used by m_maskOfLoadedEffects
		HAS_FX							= 1,
		HAS_OCL							= 2,
		HAS_WEAPON					= 4,
		HAS_NON_LOD_EFFECTS = (HAS_OCL | HAS_WEAPON)
	};
	Byte							m_maskOfLoadedEffects;	///<used to keep track of whether m_fx,m_ocls,m_weapons actually contain anything.

	SlowDeathBehaviorModuleData();
	static void buildFieldParse(MultiIniFieldParse& p);
	Bool hasNonLodEffects() const
	{
		return (m_maskOfLoadedEffects & SlowDeathBehaviorModuleData::HAS_NON_LOD_EFFECTS) != 0;
	}

private:

};

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
class SlowDeathBehaviorInterface
{
public:
	virtual void beginSlowDeath( const DamageInfo *damageInfo ) = 0;
	virtual Int getProbabilityModifier( const DamageInfo *damageInfo ) const = 0;
	virtual Bool isDieApplicable(const DamageInfo *damageInfo) const = 0;
	// For a client that draws the end of a body itself (the rule BodiesKeepMomentum, see GameRules.h).
	/// The body starts to sink into the ground, or it is gone within so many frames.
	virtual Bool isBodyGoing( UnsignedInt withinFrames ) const = 0;
	/// It lies where it came down, and nothing takes its place when it goes.
	virtual Bool isDownWithoutHulk() const = 0;
};

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
class SlowDeathBehavior : public UpdateModule,
													public DieModuleInterface,
													public SlowDeathBehaviorInterface
{

	MEMORY_POOL_GLUE_WITH_USERLOOKUP_CREATE( SlowDeathBehavior, "SlowDeathBehavior" )
	MAKE_STANDARD_MODULE_MACRO_WITH_MODULE_DATA( SlowDeathBehavior, SlowDeathBehaviorModuleData )

public:

	SlowDeathBehavior( Thing *thing, const ModuleData* moduleData );
	// virtual destructor prototype provided by memory pool declaration

	static Int getInterfaceMask() { return UpdateModule::getInterfaceMask() | (MODULEINTERFACE_DIE); }

	// BehaviorModule
	virtual DieModuleInterface* getDie() override { return this; }

	// UpdateModuleInterface
	virtual UpdateSleepTime update() override;
	virtual SlowDeathBehaviorInterface* getSlowDeathBehaviorInterface() override { return this; }
	// Disabled conditions to process -- all
	virtual DisabledMaskType getDisabledTypesToProcess() const override { return DISABLEDMASK_ALL; }

	// DieModuleInterface
	virtual void onDie( const DamageInfo *damageInfo ) override;

	// SlowDeathBehaviorInterface
	virtual void beginSlowDeath( const DamageInfo *damageInfo ) override;
	virtual Int getProbabilityModifier( const DamageInfo *damageInfo ) const override;
	virtual Bool isDieApplicable(const DamageInfo *damageInfo) const override { return getSlowDeathBehaviorModuleData()->m_dieMuxData.isDieApplicable(getObject(), damageInfo); }
	virtual Bool isBodyGoing( UnsignedInt withinFrames ) const override;
	virtual Bool isDownWithoutHulk() const override { return FALSE; }

	// With the rule BodiesKeepMomentum (GameRules.h).
	/// The structure that the body would stand on or in at pos, and the height of its roof. Null when there is none.
	static Object* findStructureUnder(const Object* obj, const Coord3D& pos, Real& roofZ);
	/// Whether a body at pos is on that roof and not at the side of the building.
	static Bool isOverRoof(const Object* obj, const Coord3D& pos, Real roofZ);

protected:

	/// what: the lists of the phase to run, HAS_FX, HAS_OCL and HAS_WEAPON of SlowDeathBehaviorModuleData.
	void doPhaseStuff(SlowDeathPhaseType sdphase, Int what = SlowDeathBehaviorModuleData::HAS_FX | SlowDeathBehaviorModuleData::HAS_NON_LOD_EFFECTS);
	Bool isSlowDeathActivated() const { return (m_flags & (1<<SLOW_DEATH_ACTIVATED)) != 0; }
	UnsignedInt getDestructionFrame() const { return m_destructionFrame; }

	// The rest is for the rule BodiesKeepMomentum (GameRules.h).
	/// The damage and the fire of a vehicle that falls onto a building, without the end of the vehicle.
	static void crashIntoStructure(Object* obj, Object* structure);
	/// The level direction that the killing shot pushes the body. False for damage that pushes nothing.
	static Bool calcHitDirection(const Object* obj, const DamageInfo* damageInfo, Real& dirX, Real& dirY);
	/// The dust and the shake of a wreck that hits the ground, by its speed in units per frame.
	static void doImpactFX(const Object* obj, Real impactSpeed);
	void setDestructionFrame(UnsignedInt frame) { m_destructionFrame = frame; }

private:

	Bool beginMomentum(const DamageInfo* damageInfo);	///< True if the death carries on from the speed of the body and the push of the shot.
	Bool updateMomentum();								///< True while the destruction has to wait for it.
	void endMomentum(Bool stopSpin = TRUE);				///< The body rests, or something else took it over.

	enum
	{
		SLOW_DEATH_ACTIVATED,
		MIDPOINT_EXECUTED,
		FLUNG_INTO_AIR,
		BOUNCED,
		MOMENTUM_ACTIVE,		///< It carries on from the speed it died at and holds the destruction back.
		MOMENTUM_SLIDING,		///< Its speed on the ground is run down evenly.
		MOMENTUM_TUMBLING,		///< A wheeled one in the air.
		MOMENTUM_LEFT_GROUND,	///< The toss got it off the ground.
		MOMENTUM_CHECKED		///< The first frame after the death was checked for a throw from elsewhere.
	};

	UnsignedInt m_sinkFrame;							///< Frame to be sunken into the ground on
	UnsignedInt m_midpointFrame;					///< The midpoint is between .25 through life and .75 through life (eg)
	UnsignedInt m_destructionFrame;
	Real				m_acceleratedTimeScale;		///<used to speedup deaths when needed to improve game performance.
	UnsignedInt	m_flags;

	// Saved only with the rule BodiesKeepMomentum.
	Real				m_momentumVelX;				///< The ground velocity that it died at, the push of the shot included
	Real				m_momentumVelY;
	Real				m_momentumHopSpeed;			///< The speed upward that the toss gave it
	UnsignedInt			m_momentumStartFrame;
	UnsignedInt			m_momentumEndFrame;			///< When the slide comes to a stand, later for each frame in the air
	UnsignedInt			m_momentumDeadlineFrame;	///< The latest that the momentum holds the destruction back to
	Int					m_deferredOCL;				///< The INITIAL list, a burnt hull, that waits for where the wreck stops, or -1
};
