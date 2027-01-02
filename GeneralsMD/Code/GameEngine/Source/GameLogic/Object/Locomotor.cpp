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

// FILE: Locomotor.cpp ///////////////////////////////////////////////////////////////////////////////
// Author: Steven Johnson, Feb 2002
// Desc:   Locomotor descriptions
///////////////////////////////////////////////////////////////////////////////////////////////////


// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#define DEFINE_SURFACECATEGORY_NAMES
#define DEFINE_LOCO_Z_NAMES
#define DEFINE_LOCO_APPEARANCE_NAMES

#include "Common/GameRules.h"
#include "Common/INI.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Object.h"
#include "GameLogic/AI.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/AIUpdate.h"


static const Real DONUT_TIME_DELAY_SECONDS=2.5f;
static const Real DONUT_DISTANCE=4.0*PATHFIND_CELL_SIZE_F;


#define MAX_BRAKING_FACTOR 5.0f
///////////////////////////////////////////////////////////////////////////////////////////////////
// PUBLIC DATA ////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
LocomotorStore *TheLocomotorStore = nullptr;					///< the Locomotor store definition

const Real BIGNUM = 99999.0f;

/// A taxiing jet's slide onto its goal in the last cell moves at least this far a frame, see moveTowardsPositionTaxi
static const Real TAXI_MIN_SLIDE = 0.08f;

// The flight of missiles with the rule ShotFlight, see moveTowardsPositionThrust.
static const Real ARC_LOOKAHEAD_FRAMES = 4.0f;
static const Real ARC_ARRIVE_RUN = 0.5f;				///< The curve of a cruise missile ends in a dive of sixty degrees: the cosine
static const Real ARC_ARRIVE_DROP = 0.8660254f;	///< and the sine
static const Real ARC_LEAVE_HANDLE = 0.6f;			///< The handles of the curve as shares of the distance left
static const Real ARC_ARRIVE_HANDLE = 0.3f;
static const Real INTERCEPT_EPSILON = 0.0001f;

static const char *const TheLocomotorPriorityNames[] =
{
	"MOVES_BACK",
	"MOVES_MIDDLE",
	"MOVES_FRONT",

	nullptr
};
static_assert(ARRAY_SIZE(TheLocomotorPriorityNames) == LOCOMOTOR_PRIORITY_COUNT + 1, "Incorrect array size");

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE DATA ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE FUNCTIONS //////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

#if USE_RETAIL_PHYSICS_FORWARD_SPEED_AVERAGE()

// TheSuperHackers @bugfix xezon 30/07/2026 The compensation that equalizes straight and diagonal
// movement speeds at their harmonic mean.
//
// Retail measured forward speed as sqrt(sum of (vi * di)^2) rather than the true projection of the
// velocity onto the heading, sum of (vi * di). For a unit heading d that understates the speed by
// sqrt(sum of di^4), which is 1 on an axis aligned heading and falls to 1/sqrt(2) on a 2d diagonal
// and 1/sqrt(3) on a 3d body diagonal. The 2d movers compare that measurement directly against
// their goal speed, so they kept accelerating until the real speed was between 1x and sqrt(2)x the
// authored speed, decided by nothing but which way the object happened to face.
//
// getForwardSpeed2D and getForwardSpeed3D now report the true projection, so the real speed equals
// the commanded speed on every heading. The speeds commanded by the 2d movers are scaled by a single
// constant, which picks where inside the old range that now uniform speed sits.
//
// The constant is the harmonic mean of the two ends of the old range, 1 and sqrt(2). Axis aligned
// headings become exactly as much faster as diagonal headings become slower, 17.16% each, so no
// heading changes its speed by more than that, whatever mix of headings a map produces.
//
// Averaging the old factor over all headings instead would preserve the average pace of the game,
// but only for an even mix of headings, and the result depends on whether that mix is even over
// distance travelled (harmonic mean, 1.1630) or over time spent (arithmetic mean, 1.1803). The
// constant sits between the two, within 0.75% of both. The midpoint of the old range, 1.2071, lies
// above all of them and would quietly speed the whole game up.
//
// THRUST, the only mover that measures itself with getForwardSpeed3D, is deliberately not scaled.
// Its thrust is damped by the velocity times acceleration over max speed, which cancels the thrust
// at exactly the max speed on every heading, so the understated measurement never raised its speed.
// Scaling it would make missiles faster than retail.

constexpr const Real DiagonalCompensation2D = 1.17157288f; // 2*sqrt(2) / (1 + sqrt(2)) = 4 - 2*sqrt(2)

#endif

//-------------------------------------------------------------------------------------------------
static Real calcSlowDownDist(Real curSpeed, Real desiredSpeed, Real maxBraking)
{
	Real delta = curSpeed - desiredSpeed;
	if (delta <= 0)
		return 0.0f;

	Real dist = (sqr(delta) / WWMath::Fabs(maxBraking)) * 0.5f;

	// use a little fudge so that things can stop "on a dime" more easily...
	const Real FUDGE = 1.05f;
	return dist * FUDGE;
}

//-----------------------------------------------------------------------------
inline Bool isNearlyZero(Real a)
{
	const Real TINY_EPSILON = 0.001f;
	return WWMath::Fabs(a) < TINY_EPSILON;
}

//-----------------------------------------------------------------------------
inline Bool isNearly(Real a, Real val)
{
	const Real TINY_EPSILON = 0.001f;
	return WWMath::Fabs(a - val) < TINY_EPSILON;
}

//-----------------------------------------------------------------------------
// return the angle delta (in 3-space) we turned.
static Real tryToRotateVector3D(
	Real maxAngle,						// if negative, it's a percent (0...1) of the dist to rotate 'em
	const Vector3& inCurDir,
	const Vector3& inGoalDir,
	Vector3& actualDir
)
{
	if (isNearlyZero(maxAngle))
	{
		actualDir = inCurDir;
		return 0.0f;
	}

	Vector3 curDir = inCurDir;
	curDir.Normalize();

	Vector3 goalDir = inGoalDir;
	goalDir.Normalize();

	// dot of two unit vectors is cos of angle between them.
	Real cosine = Vector3::Dot_Product(curDir, goalDir);
	// bound it in case of numerical error
	Real angleBetween = (Real)ACos(clamp(-1.0f, cosine, 1.0f));

	if (maxAngle < 0)
	{
		maxAngle = -maxAngle * angleBetween;
		if (isNearlyZero(maxAngle))
		{
			actualDir = inCurDir;
			return 0.0f;
		}
	}

	if (WWMath::Fabs(angleBetween) <= maxAngle)
	{
		// close enough
		actualDir = goalDir;
	}
	else
	{
		// nah, try as much as we can in the right dir.
		// we need to rotate around the axis perpendicular to these two vecs.
		// but: cross of two vectors is the perpendicular axis!
#ifdef ALLOW_TEMPORARIES
		Vector3 objCrossGoal = Vector3::Cross_Product(curDir, goalDir);
		objCrossGoal.Normalize();
#else
		Vector3 objCrossGoal;
		Vector3::Normalized_Cross_Product(curDir, goalDir, &objCrossGoal);
#endif

		angleBetween = maxAngle;
		Matrix3D rotMtx(objCrossGoal, angleBetween);
		actualDir = rotMtx.Rotate_Vector(curDir);
	}

	return angleBetween;
}

//-------------------------------------------------------------------------------------------------
static Real tryToOrientInThisDirection3D(Object* obj, Real maxTurnRate, const Vector3& desiredDir)
{
	Vector3 actualDir;
	Real relAngle = tryToRotateVector3D(maxTurnRate, obj->getTransformMatrix()->Get_X_Vector(), desiredDir, actualDir);
	if (relAngle != 0.0f)
	{
		Vector3 objPos(obj->getPosition()->x, obj->getPosition()->y, obj->getPosition()->z);

		Matrix3D newXform;
		newXform.buildTransformMatrix( objPos, actualDir );

		obj->setTransformMatrix( &newXform );
	}
	return relAngle;
}

//-------------------------------------------------------------------------------------------------
// TheSuperHackers @feature tedovichka 30/12/2026 The rule ShotFlight (GameRules.h), from Zero Hour Reforged: the turn of this frame
// that keeps a projectile on the circle through its goal that its nose is a tangent of. The circle turns through twice the angle
// between nose and goal over its length, so a step turns 2 * step * sin(angle) / distance, the same each frame while the goal stands.
// Past a right angle, where only the meeting point of a moving victim lies, a loop of that diameter brings the nose round. The step
// that arrives points straight at the goal.
static Real calcArcTurnToGoal(const Vector3& nose, const Vector3& toGoal, Real step)
{
	const Real dist = toGoal.Length();
	if (step >= dist)
		return BIGNUM;

	const Real cosine = Vector3::Dot_Product(nose, toGoal) / (nose.Length() * dist);
	const Real sine = (cosine > 0.0f) ? WWMath::Sqrt(max(0.0f, 1.0f - sqr(cosine))) : 1.0f;
	return 2.0f * step * sine / dist;
}

//-------------------------------------------------------------------------------------------------
// Where a projectile that flies straight at that speed meets a victim that keeps its velocity, from the projectile: the smallest
// time t > 0 with |toVictim + velocity * t| = speed * t. One that it never catches is aimed at directly.
static Coord3D interceptOffset(const Coord3D& toVictim, const Coord3D& velocity, Real speed)
{
	const Real a = sqr(velocity.x) + sqr(velocity.y) + sqr(velocity.z) - sqr(speed);
	const Real b = 2.0f * (toVictim.x * velocity.x + toVictim.y * velocity.y + toVictim.z * velocity.z);
	const Real c = sqr(toVictim.x) + sqr(toVictim.y) + sqr(toVictim.z);
	Real frames = -1.0f;
	if (WWMath::Fabs(a) < INTERCEPT_EPSILON)
	{
		if (b < 0.0f)
			frames = -c / b;
	}
	else if (b * b - 4.0f * a * c >= 0.0f)
	{
		const Real root = WWMath::Sqrt(b * b - 4.0f * a * c);
		const Real one = (-b - root) / (2.0f * a), other = (-b + root) / (2.0f * a);
		frames = min(one, other) > 0.0f ? min(one, other) : max(one, other);
	}
	if (frames <= 0.0f)
		return toVictim;

	Coord3D offset;
	offset.x = toVictim.x + velocity.x * frames;
	offset.y = toVictim.y + velocity.y * frames;
	offset.z = toVictim.z + velocity.z * frames;
	return offset;
}

//-------------------------------------------------------------------------------------------------
// A locked projectile goes straight at what flies, which is nearly as fast and which no arc closes on, and at a goal behind its nose,
// where the arc would pass under the ground.
static Bool projectileChasesStraight(Object* obj, const Vector3& toGoal)
{
	const Object* victim = obj->getAI() != nullptr ? obj->getAI()->getGoalObject() : nullptr;
	if (victim != nullptr && victim->isAboveTerrain())
		return TRUE;
	return Vector3::Dot_Product(obj->getTransformMatrix()->Get_X_Vector(), toGoal) <= 0.0f;
}

//-------------------------------------------------------------------------------------------------
inline Real tryToOrientInThisDirection3D(Object* obj, Real maxTurnRate, const Coord3D* dir)
{
	return tryToOrientInThisDirection3D(obj, maxTurnRate, Vector3(dir->x, dir->y, dir->z));
}

//-----------------------------------------------------------------------------
static void calcDirectionToApplyThrust(
	const Object* obj,
	const PhysicsBehavior* physics,
	const Coord3D& ingoalPos,
	Real maxAccel,
	Vector3& goalDir
)
{
	/*
		our meta-goal here is to calculate the direction we should apply our motive force
		in order to minimize the angle between (our velocity) and (direction towards goalpos).

		this is complicated by the fact that we generally have an intrinsic velocity already,
		that must be accounted for, and by the fact that we can only apply force in our
		forward-x-direction (with a thrust-angle-range), and (due to limited range) might not
		be able to apply the force in the optimal direction!
	*/

	// convert to Vector3, to use all its handy stuff
	Vector3 objPos(obj->getPosition()->x, obj->getPosition()->y, obj->getPosition()->z);
	Vector3 goalPos(ingoalPos.x, ingoalPos.y, ingoalPos.z);

	Vector3 vecToGoal = goalPos - objPos;
	if (isNearlyZero(vecToGoal.Length2()))
	{
		// goal pos is essentially same as current pos, so just stay the same & return
		goalDir = obj->getTransformMatrix()->Get_X_Vector();
		return;
	}

	/*
		get our cur vel into a useful Vector3 form
	*/
	Vector3 curVel(physics->getVelocity()->x, physics->getVelocity()->y, physics->getVelocity()->z);

	// add gravity to our vel so that we account for it in our calcs
	curVel.Z += TheGlobalData->m_gravity;

	Bool foundSolution = false;
	Real distToGoalSqr = vecToGoal.Length2();
	Real distToGoal = WWMath::Sqrt(distToGoalSqr);
	Real curVelMagSqr = curVel.Length2();
	Real curVelMag = WWMath::Sqrt(curVelMagSqr);
	Real maxAccelSqr = sqr(maxAccel);

	Real denom = curVelMagSqr - maxAccelSqr;
	if (!isNearlyZero(denom))
	{
		// solve the (greatly simplified) quadratic...
		Real t = (distToGoal * (curVelMag + maxAccel)) / denom;
		Real t2 = (distToGoal * (curVelMag - maxAccel)) / denom;
		if (t >= 0 || t2 >= 0)
		{
			// choose the smallest positive t.
			if (t < 0 || (t2 >= 0 && t2 < t))
				t = t2;

			// plug it in.
			if (!isNearlyZero(t))
			{
				goalDir.X = (vecToGoal.X / t) - curVel.X;
				goalDir.Y = (vecToGoal.Y / t) - curVel.Y;
				goalDir.Z = (vecToGoal.Z / t) - curVel.Z;
				goalDir.Normalize();
				foundSolution = true;
			}
		}
	}
	if (!foundSolution)
	{
		// Doh... no (useful) solution. revert to dumb.
		goalDir = vecToGoal;
		goalDir.Normalize();
	}

}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PUBLIC FUNCTIONS ///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

//-------------------------------------------------------------------------------------------------
LocomotorTemplate::LocomotorTemplate()
{
	// these values mean "make the same as undamaged if not explicitly specified"
	m_maxSpeedDamaged = -1.0f;
	m_maxTurnRateDamaged = -1.0f;
	m_accelerationDamaged = -1.0f;
	m_liftDamaged = -1.0f;

	m_surfaces = 0;
	m_maxSpeed = 0.0f;
	m_maxTurnRate = 0.0f;
	m_acceleration = 0.0f;
	m_lift = 0.0f;
	m_braking = BIGNUM;
	m_minSpeed = 0.0f;
	m_minTurnSpeed = BIGNUM;
#if USE_RETAIL_PHYSICS_FORWARD_SPEED_AVERAGE()
	m_speedScale = DiagonalCompensation2D;
#endif
	m_behaviorZ = Z_NO_Z_MOTIVE_FORCE;
	m_appearance = LOCO_OTHER;
	m_movePriority = LOCO_MOVES_MIDDLE;
	m_preferredHeight = 0;
	m_preferredHeightDamping = 1.0f;
	m_circlingRadius = 0;

	m_maxThrustAngle = 0;
	m_speedLimitZ = 999999.0f;
	m_extra2DFriction = 0.0f;

	m_accelPitchLimit = 0;
	m_decelPitchLimit = 0;
	m_bounceKick = 0;

//	m_pitchStiffness = 0;
//	m_rollStiffness = 0;
//	m_pitchDamping = 0;
//	m_rollDamping = 0;
// it's highly unlikely you want zero for the defaults for stiffness and damping... (srj)
// for stiffness: stiffness of the "springs" in the suspension 0 = no stiffness, 1 = totally stiff (huh huh, he said "stiff")
// for damping: 0=perfect spring, bounces forever.  1=glued to terrain.
	m_pitchStiffness = 0.1f;
	m_rollStiffness = 0.1f;
	m_pitchDamping = 0.9f;
	m_rollDamping = 0.9f;
	m_forwardVelCoef = 0;
	m_pitchByZVelCoef = 0;
	m_thrustRoll = 0.0f;
	m_wobbleRate = 0.0f;
	m_minWobble = 0.0f;
	m_maxWobble = 0.0f;
	m_lateralVelCoef = 0;
	m_forwardAccelCoef = 0;
	m_lateralAccelCoef = 0;
	m_uniformAxialDamping = 1.0f;
	m_turnPivotOffset = 0;
	m_apply2DFrictionWhenAirborne = false;
	m_downhillOnly = false;
	m_allowMotiveForceWhileAirborne = false;
	m_locomotorWorksWhenDead = false;
	m_airborneTargetingHeight = INT_MAX;
	m_stickToGround = false;
	m_canMoveBackward = false;
	m_hasSuspension = false;
	m_wheelTurnAngle = 0;
	m_maximumWheelExtension = 0;
	m_maximumWheelCompression = 0;
	m_closeEnoughDist = 1.0f;
	m_isCloseEnoughDist3D = FALSE;
	m_ultraAccurateSlideIntoPlaceFactor = 0.0f;

	m_wanderWidthFactor = 0.0f;
	m_wanderLengthFactor = 1.0f;
	m_wanderAboutPointRadius = 0.0f;

	m_rudderCorrectionDegree    = 0.0f;
	m_rudderCorrectionRate      = 0.0f;
	m_elevatorCorrectionDegree  = 0.0f;
	m_elevatorCorrectionRate    = 0.0f;

}

//-------------------------------------------------------------------------------------------------
LocomotorTemplate::~LocomotorTemplate()
{

}

//-------------------------------------------------------------------------------------------------
void LocomotorTemplate::validate()
{
	// this is ok; parachutes need it!
	//DEBUG_ASSERTCRASH(m_lift == 0.0f || m_lift > fabs(TheGlobalData->m_gravity), ("Lift is too low to counteract gravity!"));
	//DEBUG_ASSERTCRASH(m_liftDamaged == 0.0f || m_liftDamaged > fabs(TheGlobalData->m_gravity), ("LiftDamaged is too low to counteract gravity!"));
	//DEBUG_ASSERTCRASH(m_preferredHeight == 0.0f || (m_behaviorZ == Z_SURFACE_RELATIVE_HEIGHT || m_behaviorZ == Z_ABSOLUTE_HEIGHT || m_appearance == LOCO_THRUST),
	//	("You must use Z_SURFACE_RELATIVE_HEIGHT or Z_ABSOLUTE_HEIGHT (or THRUST) to use preferredHeight"));

	// for 'damaged' stuff that was omitted, set 'em to be the same as 'undamaged'...
	if (m_maxSpeedDamaged < 0.0f)
		m_maxSpeedDamaged = m_maxSpeed;

	if (m_maxTurnRateDamaged < 0.0f)
		m_maxTurnRateDamaged = m_maxTurnRate;

	if (m_accelerationDamaged < 0.0f)
		m_accelerationDamaged = m_acceleration;

	if (m_liftDamaged < 0.0f)
		m_liftDamaged = m_lift;

	if (m_appearance == LOCO_WINGS)
	{
		if (m_minSpeed <= 0.0f)
		{
			DEBUG_CRASH(("WINGS should always have positive minSpeeds (otherwise, they hover)"));
			m_minSpeed = 0.01f;
		}
		if (m_minTurnSpeed <= 0.0f)
		{
			DEBUG_CRASH(("WINGS should always have positive minTurnSpeed"));
			m_minTurnSpeed = 0.01f;
		}
	}

	if (m_appearance == LOCO_THRUST)
	{
		if (m_behaviorZ != Z_NO_Z_MOTIVE_FORCE ||
				m_lift != 0.0f ||
				m_liftDamaged != 0.0f)
		{
			DEBUG_CRASH(("THRUST locos may not use ZAxisBehavior or lift!"));
			throw INI_INVALID_DATA;
		}
		if (m_maxSpeed <= 0.0f)
		{
			// if one of these was omitted, it defaults to zero... just quietly heal it here, rather than crashing
			DEBUG_LOG(("THRUST locos may not have zero m_maxSpeed; healing..."));
			m_maxSpeed = 0.01f;
		}
		if (m_maxSpeedDamaged <= 0.0f)
		{
			// if one of these was omitted, it defaults to zero... just quietly heal it here, rather than crashing
			DEBUG_LOG(("THRUST locos may not have zero m_maxSpeedDamaged; healing..."));
			m_maxSpeedDamaged = 0.01f;
		}
		if (m_minSpeed <= 0.0f)
		{
			// if one of these was omitted, it defaults to zero... just quietly heal it here, rather than crashing
			DEBUG_LOG(("THRUST locos may not have zero m_minSpeed; healing..."));
			m_minSpeed = 0.01f;
		}
	}

#if RTS_GENERALS
	// TheSuperHackers @info DecelerationPitchLimit was just added in Zero Hour and is therefore defaulted to
	// AccelerationPitchLimit when zero to preserve the original behavior of Generals.
	if (m_decelPitchLimit == 0.0f)
		m_decelPitchLimit = m_accelPitchLimit;
#endif

#if USE_RETAIL_PHYSICS_FORWARD_SPEED_AVERAGE()
	// TheSuperHackers @info THRUST is not scaled, see DiagonalCompensation2D.
	m_speedScale = (m_appearance == LOCO_THRUST) ? 1.0f : DiagonalCompensation2D;
#endif
}

//-------------------------------------------------------------------------------------------------
Real LocomotorTemplate::getActualMaxSpeed() const
{
	return scaleSpeed(m_maxSpeed);
}

//-------------------------------------------------------------------------------------------------
Real LocomotorTemplate::getActualMaxSpeedDamaged() const
{
	return scaleSpeed(m_maxSpeedDamaged);
}

//-------------------------------------------------------------------------------------------------
Real LocomotorTemplate::getActualMinSpeed() const
{
	return scaleSpeed(m_minSpeed);
}

//-------------------------------------------------------------------------------------------------
Real LocomotorTemplate::getActualMinTurnSpeed() const
{
	return scaleSpeed(m_minTurnSpeed);
}

//-------------------------------------------------------------------------------------------------
Real LocomotorTemplate::scaleSpeed(Real speed) const
{
#if USE_RETAIL_PHYSICS_FORWARD_SPEED_AVERAGE()
	if (!PhysicsBehavior::useLegacyForwardSpeed())
		return speed * m_speedScale;
#endif
	return speed;
}

//-------------------------------------------------------------------------------------------------
static void parseFrictionPerSec( INI* ini, void * /*instance*/, void *store, const void* /*userData*/ )
{
	Real fricPerSec = INI::scanReal(ini->getNextToken());
	Real fricPerFrame = fricPerSec * SECONDS_PER_LOGICFRAME_REAL;
	*(Real *)store = fricPerFrame;
}

//-------------------------------------------------------------------------------------------------
const FieldParse* LocomotorTemplate::getFieldParse() const
{
	static const FieldParse TheFieldParse[] =
	{
		{ "Surfaces", INI::parseBitString32, TheLocomotorSurfaceTypeNames, offsetof(LocomotorTemplate, m_surfaces) },
		{ "Speed", INI::parseVelocityReal, nullptr, offsetof(LocomotorTemplate, m_maxSpeed) },
		{ "SpeedDamaged", INI::parseVelocityReal, nullptr, offsetof( LocomotorTemplate, m_maxSpeedDamaged ) },
		{ "TurnRate", INI::parseAngularVelocityReal, nullptr, offsetof(LocomotorTemplate, m_maxTurnRate) },
		{ "TurnRateDamaged", INI::parseAngularVelocityReal, nullptr, offsetof( LocomotorTemplate, m_maxTurnRateDamaged ) },
		{ "Acceleration", INI::parseAccelerationReal, nullptr, offsetof(LocomotorTemplate, m_acceleration) },
		{ "AccelerationDamaged", INI::parseAccelerationReal, nullptr, offsetof( LocomotorTemplate, m_accelerationDamaged ) },
		{ "Lift", INI::parseAccelerationReal, nullptr, offsetof(LocomotorTemplate, m_lift) },
		{ "LiftDamaged", INI::parseAccelerationReal, nullptr, offsetof( LocomotorTemplate, m_liftDamaged ) },
		{ "Braking", INI::parseAccelerationReal, nullptr, offsetof(LocomotorTemplate, m_braking) },
		{ "MinSpeed", INI::parseVelocityReal, nullptr, offsetof(LocomotorTemplate, m_minSpeed) },
		{ "MinTurnSpeed", INI::parseVelocityReal, nullptr, offsetof(LocomotorTemplate, m_minTurnSpeed) },
		{ "PreferredHeight", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_preferredHeight) },
		{ "PreferredHeightDamping", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_preferredHeightDamping) },
		{ "CirclingRadius", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_circlingRadius) },
		{ "Extra2DFriction", parseFrictionPerSec, nullptr, offsetof(LocomotorTemplate, m_extra2DFriction) },
		{ "SpeedLimitZ", INI::parseVelocityReal, nullptr, offsetof(LocomotorTemplate, m_speedLimitZ) },
		{ "MaxThrustAngle", INI::parseAngleReal, nullptr, offsetof(LocomotorTemplate, m_maxThrustAngle) },		// yes, angle, not angular-vel
		{ "ZAxisBehavior", INI::parseIndexList, TheLocomotorBehaviorZNames, offsetof(LocomotorTemplate, m_behaviorZ) },
		{ "Appearance", INI::parseIndexList, TheLocomotorAppearanceNames, offsetof(LocomotorTemplate, m_appearance) },		\
		{ "GroupMovementPriority", INI::parseIndexList, TheLocomotorPriorityNames, offsetof(LocomotorTemplate, m_movePriority) },		\

		{ "AccelerationPitchLimit", INI::parseAngleReal, nullptr, offsetof(LocomotorTemplate, m_accelPitchLimit) },
		{ "DecelerationPitchLimit", INI::parseAngleReal, nullptr, offsetof(LocomotorTemplate, m_decelPitchLimit) }, // Added in Zero Hour
		{ "BounceAmount", INI::parseAngularVelocityReal, nullptr, offsetof(LocomotorTemplate, m_bounceKick) },
		{ "PitchStiffness", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_pitchStiffness) },
		{ "RollStiffness", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_rollStiffness) },
		{ "PitchDamping", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_pitchDamping) },
		{ "RollDamping", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_rollDamping) },
		{ "ThrustRoll", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_thrustRoll) },
		{ "ThrustWobbleRate",	INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_wobbleRate) },
		{ "ThrustMinWobble",	INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_minWobble) },
		{ "ThrustMaxWobble",	INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_maxWobble) },
		{ "PitchInDirectionOfZVelFactor", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_pitchByZVelCoef) },
		{ "ForwardVelocityPitchFactor", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_forwardVelCoef) },
		{ "LateralVelocityRollFactor", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_lateralVelCoef) },
		{ "ForwardAccelerationPitchFactor", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_forwardAccelCoef) },
		{ "LateralAccelerationRollFactor", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_lateralAccelCoef) },
		{ "UniformAxialDamping", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_uniformAxialDamping) },
		{ "TurnPivotOffset", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_turnPivotOffset) },
		{ "Apply2DFrictionWhenAirborne", INI::parseBool, nullptr, offsetof(LocomotorTemplate, m_apply2DFrictionWhenAirborne) },
		{ "DownhillOnly", INI::parseBool, nullptr, offsetof(LocomotorTemplate, m_downhillOnly) },
		{ "AllowAirborneMotiveForce", INI::parseBool, nullptr, offsetof(LocomotorTemplate, m_allowMotiveForceWhileAirborne) },
		{ "LocomotorWorksWhenDead", INI::parseBool, nullptr, offsetof(LocomotorTemplate, m_locomotorWorksWhenDead) },
		{ "AirborneTargetingHeight", INI::parseInt, nullptr, offsetof( LocomotorTemplate, m_airborneTargetingHeight ) },
		{ "StickToGround",				INI::parseBool,			nullptr,	offsetof(LocomotorTemplate, m_stickToGround) },
		{ "CanMoveBackwards",				INI::parseBool,			nullptr,	offsetof(LocomotorTemplate, m_canMoveBackward) },
		{ "HasSuspension",				INI::parseBool,			nullptr,	offsetof(LocomotorTemplate, m_hasSuspension) },
		{ "FrontWheelTurnAngle", INI::parseAngleReal, nullptr, offsetof(LocomotorTemplate, m_wheelTurnAngle) },
		{ "MaximumWheelExtension", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_maximumWheelExtension) },
		{ "MaximumWheelCompression", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_maximumWheelCompression) },
		{ "CloseEnoughDist",				 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_closeEnoughDist) },
		{ "CloseEnoughDist3D",			 INI::parseBool, nullptr, offsetof(LocomotorTemplate, m_isCloseEnoughDist3D) },
		{ "SlideIntoPlaceTime",		INI::parseDurationReal, nullptr, offsetof(LocomotorTemplate, m_ultraAccurateSlideIntoPlaceFactor) },

		{ "WanderWidthFactor", INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_wanderWidthFactor) },
		{ "WanderLengthFactor",				 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_wanderLengthFactor) },
		{ "WanderAboutPointRadius",				 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_wanderAboutPointRadius) },

		{ "RudderCorrectionDegree",		 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_rudderCorrectionDegree) }, // Added in Zero Hour
		{ "RudderCorrectionRate",			 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_rudderCorrectionRate) }, // Added in Zero Hour
		{ "ElevatorCorrectionDegree",	 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_elevatorCorrectionDegree) }, // Added in Zero Hour
		{ "ElevatorCorrectionRate",		 INI::parseReal, nullptr, offsetof(LocomotorTemplate, m_elevatorCorrectionRate) }, // Added in Zero Hour
		{ nullptr, nullptr, nullptr, 0 }

	};
	return TheFieldParse;
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
LocomotorStore::LocomotorStore()
{
}

//-------------------------------------------------------------------------------------------------
LocomotorStore::~LocomotorStore()
{
	// delete all the templates, then clear out the table.
	LocomotorTemplateMap::iterator it;
	for (it = m_locomotorTemplates.begin(); it != m_locomotorTemplates.end(); ++it) {
		deleteInstance(it->second);
	}

	m_locomotorTemplates.clear();
}

//-------------------------------------------------------------------------------------------------
LocomotorTemplate* LocomotorStore::findLocomotorTemplate(NameKeyType namekey)
{
	if (namekey == NAMEKEY_INVALID)
		return nullptr;

  LocomotorTemplateMap::iterator it = m_locomotorTemplates.find(namekey);
  if (it == m_locomotorTemplates.end())
		return nullptr;
	else
		return (*it).second;
}

//-------------------------------------------------------------------------------------------------
const LocomotorTemplate* LocomotorStore::findLocomotorTemplate(NameKeyType namekey) const
{
	if (namekey == NAMEKEY_INVALID)
		return nullptr;

  LocomotorTemplateMap::const_iterator it = m_locomotorTemplates.find(namekey);
  if (it == m_locomotorTemplates.end())
	{
		return nullptr;
	}
	else
	{
		return (*it).second;
	}
}

//-------------------------------------------------------------------------------------------------
void LocomotorStore::update()
{
}

//-------------------------------------------------------------------------------------------------
void LocomotorStore::reset()
{
	// cleanup overrides.
	LocomotorTemplateMap::iterator it;
	for (it = m_locomotorTemplates.begin(); it != m_locomotorTemplates.end(); ) {
		Overridable *locoTemp = it->second->deleteOverrides();
		if (!locoTemp)
		{
			m_locomotorTemplates.erase(it++);
		}
		else
		{
			++it;
		}
	}
}

//-------------------------------------------------------------------------------------------------
LocomotorTemplate *LocomotorStore::newOverride( LocomotorTemplate *locoTemplate )
{
	if (locoTemplate == nullptr)
		return nullptr;

	// allocate new template
	LocomotorTemplate *newTemplate = newInstance(LocomotorTemplate);

	// copy data from final override to 'newTemplate' as a set of initial default values
	*newTemplate = *locoTemplate;
	locoTemplate->setNextOverride(newTemplate);

	newTemplate->markAsOverride();

	// return the newly created override for us to set values with etc
	return newTemplate;

}

//-------------------------------------------------------------------------------------------------
/*static*/ void LocomotorStore::parseLocomotorTemplateDefinition(INI* ini)
{
	if (!TheLocomotorStore)
		throw INI_INVALID_DATA;

	Bool isOverride = false;
	// read the Locomotor name
	const char* token = ini->getNextToken();
	NameKeyType namekey = NAMEKEY(token);

	LocomotorTemplate *loco = TheLocomotorStore->findLocomotorTemplate(namekey);
	if (loco) {
		if (ini->getLoadType() == INI_LOAD_CREATE_OVERRIDES) {
			loco = TheLocomotorStore->newOverride((LocomotorTemplate*) loco->friend_getFinalOverride());
		}
		isOverride = true;
	} else {
		loco = newInstance(LocomotorTemplate);
		if (ini->getLoadType() == INI_LOAD_CREATE_OVERRIDES) {
			loco->markAsOverride();
		}
	}

	loco->friend_setName(token);
	ini->initFromINI(loco, loco->getFieldParse());
	loco->validate();

	// if this is an override, then we want the pointer on the existing named locomotor to point us
	// to the override, so don't add it to the map.
	if (!isOverride)
		TheLocomotorStore->m_locomotorTemplates[namekey] = loco;
}

//-------------------------------------------------------------------------------------------------
/*static*/ void INI::parseLocomotorTemplateDefinition( INI* ini )
{
	LocomotorStore::parseLocomotorTemplateDefinition(ini);
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------
Locomotor::Locomotor(const LocomotorTemplate* tmpl)
{
	m_template = tmpl;
	m_brakingFactor = 1.0f;
	m_maxLift = BIGNUM;
	m_maxSpeed = BIGNUM;
	m_maxAccel = BIGNUM;
	m_maxBraking = BIGNUM;
	m_maxTurnRate = BIGNUM;
	m_flags = 0;
	m_closeEnoughDist = m_template->m_closeEnoughDist;
	setFlag(IS_CLOSE_ENOUGH_DIST_3D, m_template->m_isCloseEnoughDist3D);
#ifdef CIRCLE_FOR_LANDING
	m_circleThresh = 0.0f;
#endif
	m_preferredHeight = m_template->m_preferredHeight;
	m_preferredHeightDamping = m_template->m_preferredHeightDamping;

	m_angleOffset = GameLogicRandomValueReal(-PI/6, PI/6);
	m_offsetIncrement = (PI/40) * (GameLogicRandomValueReal(0.8f, 1.2f)/m_template->m_wanderLengthFactor);
	setFlag(OFFSET_INCREASING, GameLogicRandomValue(0,1));
	m_donutTimer = TheGameLogic->getFrame()+DONUT_TIME_DELAY_SECONDS*LOGICFRAMES_PER_SECOND;
	m_yawRate = 0.0f;
	m_driveAccelX = 0.0f;
	m_driveAccelY = 0.0f;
	m_driveSpeed = 0.0f;
	m_driveFrame = 0;
	m_diveDistance = 0.0f;
	m_chaseOffset.zero();
}

//-------------------------------------------------------------------------------------------------
Locomotor::Locomotor(const Locomotor& that)
{
	m_angleOffset = 0.0f;
	m_maintainPos.zero();
	m_template = that.m_template;
	m_brakingFactor = that.m_brakingFactor;
	m_maxLift = that.m_maxLift;
	m_maxSpeed = that.m_maxSpeed;
	m_maxAccel = that.m_maxAccel;
	m_maxBraking = that.m_maxBraking;
	m_maxTurnRate = that.m_maxTurnRate;
	m_flags = that.m_flags;
	m_closeEnoughDist = that.m_closeEnoughDist;
#ifdef CIRCLE_FOR_LANDING
	m_circleThresh = that.m_circleThresh;
#endif
	m_preferredHeight = that.m_preferredHeight;
	m_preferredHeightDamping = that.m_preferredHeightDamping;
	m_angleOffset = that.m_angleOffset;
	m_offsetIncrement = that.m_offsetIncrement;
	m_yawRate = that.m_yawRate;
	m_driveAccelX = that.m_driveAccelX;
	m_driveAccelY = that.m_driveAccelY;
	m_driveSpeed = that.m_driveSpeed;
	m_driveFrame = that.m_driveFrame;
	m_diveDistance = that.m_diveDistance;
	m_chaseOffset = that.m_chaseOffset;
}

//-------------------------------------------------------------------------------------------------
Locomotor& Locomotor::operator=(const Locomotor& that)
{
	if (this != &that)
	{
		m_template = that.m_template;
		m_brakingFactor = that.m_brakingFactor;
		m_maxLift = that.m_maxLift;
		m_maxSpeed = that.m_maxSpeed;
		m_maxAccel = that.m_maxAccel;
		m_maxBraking = that.m_maxBraking;
		m_maxTurnRate = that.m_maxTurnRate;
		m_flags = that.m_flags;
		m_closeEnoughDist = that.m_closeEnoughDist;
#ifdef CIRCLE_FOR_LANDING
		m_circleThresh = that.m_circleThresh;
#endif
		m_preferredHeight = that.m_preferredHeight;
		m_preferredHeightDamping = that.m_preferredHeightDamping;
		m_yawRate = that.m_yawRate;
		m_driveAccelX = that.m_driveAccelX;
		m_driveAccelY = that.m_driveAccelY;
		m_driveSpeed = that.m_driveSpeed;
		m_driveFrame = that.m_driveFrame;
	m_diveDistance = that.m_diveDistance;
	m_chaseOffset = that.m_chaseOffset;
	}
	return *this;
}

//-------------------------------------------------------------------------------------------------
Locomotor::~Locomotor()
{
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void Locomotor::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version
	* 3: The eased motion, only with the rule UnitMotion */
// ------------------------------------------------------------------------------------------------
void Locomotor::xfer( Xfer *xfer )
{
	// version
	// Version 3 with the rule UnitMotion: the eased motion. Version 4 with the rule ShotFlight: where a missile dives.
	const XferVersion currentVersion = GameRules::has(GameRules::SHOT_FLIGHT) ? 4 : GameRules::has(GameRules::UNIT_MOTION) ? 3 : 2;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	if (version>=2) {
		xfer->xferUnsignedInt(&m_donutTimer);
	}

	xfer->xferCoord3D(&m_maintainPos);
	xfer->xferReal(&m_brakingFactor);
	xfer->xferReal(&m_maxLift);
	xfer->xferReal(&m_maxSpeed);
	xfer->xferReal(&m_maxAccel);
	xfer->xferReal(&m_maxBraking);
	xfer->xferReal(&m_maxTurnRate);
	xfer->xferReal(&m_closeEnoughDist);
#ifdef CIRCLE_FOR_LANDING
	DEBUG_CRASH(("not supported, must fix me"));
#endif
	xfer->xferUnsignedInt(&m_flags);
	xfer->xferReal(&m_preferredHeight);
	xfer->xferReal(&m_preferredHeightDamping);
	xfer->xferReal(&m_angleOffset);
	xfer->xferReal(&m_offsetIncrement);

	if (version >= 3) {
		xfer->xferReal(&m_yawRate);
		xfer->xferReal(&m_driveAccelX);
		xfer->xferReal(&m_driveAccelY);
		xfer->xferReal(&m_driveSpeed);
		xfer->xferUnsignedInt(&m_driveFrame);
	}

	if (version >= 4) {
		xfer->xferReal(&m_diveDistance);
	}

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void Locomotor::loadPostProcess()
{

}

//-------------------------------------------------------------------------------------------------
void Locomotor::startMove()
{
	// Reset the donut timer.
	m_donutTimer = TheGameLogic->getFrame()+DONUT_TIME_DELAY_SECONDS*LOGICFRAMES_PER_SECOND;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMaxSpeedForCondition(BodyDamageType condition) const
{
	Real speed;

	if( IS_CONDITION_BETTER( condition, TheGlobalData->m_movementPenaltyDamageState ) )
		speed = m_template->getActualMaxSpeed();
	else
		speed = m_template->getActualMaxSpeedDamaged();

	Real maxSpeed = getMaxSpeedOverride();
	if (speed > maxSpeed)
		speed = maxSpeed;

	return speed;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMaxSpeedOverride() const
{
	return m_template->scaleSpeed(m_maxSpeed);
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMinSpeed() const
{
	return m_template->getActualMinSpeed();
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMinTurnSpeed() const
{
	return m_template->getActualMinTurnSpeed();
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMaxTurnRate(BodyDamageType condition) const
{
	Real turn;

	if( IS_CONDITION_BETTER( condition, TheGlobalData->m_movementPenaltyDamageState ) )
		turn = m_template->m_maxTurnRate;
	else
		turn = m_template->m_maxTurnRateDamaged;

	if (turn > m_maxTurnRate)
		turn = m_maxTurnRate;

	const Real TURN_FACTOR = 2;
	if (getFlag(ULTRA_ACCURATE))
		turn *= TURN_FACTOR;	// monster turning ability

	return turn;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMaxTurnRate(BodyDamageType condition, const Object* obj) const
{
	const Real GROUND_TURN_FACTOR = 1.5f;
	const Real GROUND_MIN_TURN_RATE = 100.0f * PI / 180.0f / LOGICFRAMES_PER_SECOND;

	Real turn = getMaxTurnRate(condition);
	if (!isGroundDrive(obj))
		return turn;

	// One factor for the healthy and the damaged vehicle, so that the damaged one still turns slower. Rate 0 cannot turn.
	const Bool healthy = IS_CONDITION_BETTER(condition, TheGlobalData->m_movementPenaltyDamageState);
	const Real rate = healthy ? m_template->m_maxTurnRate : m_template->m_maxTurnRateDamaged;
	Real factor = GROUND_TURN_FACTOR;
	if (m_template->m_maxTurnRate > 0.0f && m_template->m_maxTurnRate * factor < GROUND_MIN_TURN_RATE)
		factor = GROUND_MIN_TURN_RATE / m_template->m_maxTurnRate;
	turn = min(rate * factor, m_maxTurnRate);
	return getFlag(ULTRA_ACCURATE) ? turn * 2 : turn;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMaxAcceleration(BodyDamageType condition) const
{
	Real accel;

	if( IS_CONDITION_BETTER( condition, TheGlobalData->m_movementPenaltyDamageState ) )
		accel = m_template->m_acceleration;
	else
		accel = m_template->m_accelerationDamaged;

	if (accel > m_maxAccel)
		accel = m_maxAccel;

	return accel;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getBraking() const
{
	Real braking = m_template->m_braking;

	if (braking > m_maxBraking)
		braking = m_maxBraking;

	return braking;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getMaxLift(BodyDamageType condition) const
{
	Real lift;

	if( IS_CONDITION_BETTER( condition, TheGlobalData->m_movementPenaltyDamageState ) )
		lift = m_template->m_lift;
	else
		lift = m_template->m_liftDamaged;

	if (lift > m_maxLift)
		lift = m_maxLift;

	return lift;
}

//-------------------------------------------------------------------------------------------------
void Locomotor::locoUpdate_moveTowardsAngle(Object* obj, Real goalAngle)
{
	setFlag(MAINTAIN_POS_IS_VALID, false);

	if (obj == nullptr || m_template == nullptr)
		return;

	PhysicsBehavior *physics = obj->getPhysics();
	if (physics == nullptr)
	{
		DEBUG_CRASH(("you can only apply Locomotors to objects with Physics"));
		return;
	}

	// Skip moveTowardsAngle if physics say you're stunned
	if(physics->getIsStunned())
	{
		return;
	}

#ifdef DEBUG_OBJECT_ID_EXISTS
//	DEBUG_ASSERTLOG(obj->getID() != TheObjectIDToDebug, ("locoUpdate_moveTowardsAngle %f (%f deg), spd %f (%f)",goalAngle,goalAngle*180/PI,physics->getSpeed(),physics->getForwardSpeed2D()));
#endif

	Real minSpeed = getMinSpeed();
	if (minSpeed > 0)
	{
		// can't stay in one place; move in the desired direction at min speed.
		Coord3D desiredPos = *obj->getPosition();
		// A jet flies straight on towards a point within its own turn, so that its point is far away.
		const Real probe = isJet(obj) ? 1000.0f : minSpeed * 2;
		desiredPos.x += Cos(goalAngle) * probe;
		desiredPos.y += Sin(goalAngle) * probe;
		// pass a huge num for "dist to goal", so that we don't think we're nearing
		// our destination and thus slow down...
		const Real onPathDistToGoal = 99999.0f;
		Bool blocked = false;
		locoUpdate_moveTowardsPosition(obj, desiredPos, onPathDistToGoal, minSpeed, &blocked);

		// don't need to call handleBehaviorZ() here, since locoUpdate_moveTowardsPosition() will do so
		return;
	}
	else
	{
		DEBUG_ASSERTCRASH(m_template->m_appearance != LOCO_THRUST, ("THRUST should always have minspeeds!"));
		Coord3D desiredPos = *obj->getPosition();
		desiredPos.x += Cos(goalAngle) * 1000.0f;
		desiredPos.y += Sin(goalAngle) * 1000.0f;
		PhysicsTurningType rotating = isTaxiingJet(obj) ? turnNose(obj, &desiredPos, 1.0f) : rotateTowardsPosition(obj, desiredPos);
		physics->setTurning(rotating);
		if (isHelicopter(obj))
		{
			steerHelicopter(obj, physics, 0.0f, 0.0f);
			m_yawRate = 0.0f;
		}
		if (GameRules::has(GameRules::UNIT_MOTION) && m_template->m_appearance == LOCO_LEGS_TWO)
			brakeLegs(obj, physics);
		handleBehaviorZ(obj, physics, *obj->getPosition());
	}

}

//-------------------------------------------------------------------------------------------------
PhysicsTurningType Locomotor::rotateTowardsPosition(Object* obj, const Coord3D& goalPos, Real *relAngle)
{
	BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	Real turnRate = getMaxTurnRate(bdt, obj);

	PhysicsTurningType rotating = rotateObjAroundLocoPivot(obj, goalPos, turnRate, relAngle);
	return rotating;
}

//-------------------------------------------------------------------------------------------------
void Locomotor::setPhysicsOptions(Object* obj)
{
	PhysicsBehavior *physics = obj->getPhysics();
	if (physics == nullptr)
	{
		DEBUG_CRASH(("you can only apply Locomotors to objects with Physics"));
		return;
	}

	// crank up the friction in ultra-accurate mode to increase movement precision.
	const Real EXTRA_FRIC = 0.5f;
	Real extraExtraFriction = getFlag(ULTRA_ACCURATE) ? EXTRA_FRIC : 0.0f;
	physics->setExtraFriction(m_template->m_extra2DFriction + extraExtraFriction);
	physics->setAllowAirborneFriction(getApply2DFrictionWhenAirborne());	// you'd think we wouldn't want friction in the air, but it's needed for realistic behavior.
	physics->setStickToGround(getStickToGround()); // walking guys aren't allowed to catch huge (or even small) air.

	if (GameRules::has(GameRules::UNIT_MOTION))
	{
		const Bool flies = isHelicopter(obj) || isJet(obj);
		physics->setMotiveSteersSideways(flies);
		if (!flies && !isTaxiingJet(obj) && m_template->m_appearance != LOCO_LEGS_TWO)
		{
			m_yawRate = 0.0f;
			m_driveAccelX = 0.0f;
			m_driveAccelY = 0.0f;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void Locomotor::locoUpdate_moveTowardsPosition(Object* obj, const Coord3D& chasedPos,
																							 Real onPathDistToGoal, Real desiredSpeed, Bool *blocked, const MoveOptions& options)
{
	// The offset is for this move alone, so that a locomotor that the set switches away from carries none into a later one.
	const Bool shotFlight = GameRules::has(GameRules::SHOT_FLIGHT);
	Coord3D goalPos = chasedPos;
	if (shotFlight)
	{
		goalPos.add(m_chaseOffset);
		m_chaseOffset.zero();
	}

	setFlag(MAINTAIN_POS_IS_VALID, false);

	BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	Real maxSpeed = getMaxSpeedForCondition(bdt);

	// sanity, we cannot use desired speed that is greater than our max speed we are capable of moving at
	if( desiredSpeed > maxSpeed )
		desiredSpeed = maxSpeed;

	Real distToStopAtMaxSpeed = (maxSpeed/getBraking()) * (maxSpeed)/2.0f;
	if (onPathDistToGoal>PATHFIND_CELL_SIZE_F && onPathDistToGoal > distToStopAtMaxSpeed)
	{
		setFlag(IS_BRAKING, false);
		m_brakingFactor = 1.0f;
	}
	PhysicsBehavior *physics = obj->getPhysics();
	if (physics == nullptr)
	{
		DEBUG_CRASH(("you can only apply Locomotors to objects with Physics"));
		return;
	}

	// Skip moveTowardsPosition if physics say you're stunned
	if(physics->getIsStunned())
	{
		return;
	}

#ifdef DEBUG_OBJECT_ID_EXISTS
//	DEBUG_ASSERTLOG(obj->getID() != TheObjectIDToDebug, ("locoUpdate_moveTowardsPosition %f %f %f (dtg %f, spd %f), speed %f (%f)",goalPos.x,goalPos.y,goalPos.z,onPathDistToGoal,desiredSpeed,physics->getSpeed(),physics->getForwardSpeed2D()));
#endif

	//
	// do not allow for invalid positions that the pathfinder cannot handle ... for airborne
	// objects we don't need the pathfinder so we'll ignore this
	//
	if( BitIsSet( m_template->m_surfaces, LOCOMOTORSURFACE_AIR ) == false &&
			!TheAI->pathfinder()->validMovementTerrain(obj->getLayer(), this, obj->getPosition()) &&
			!getFlag(ALLOW_INVALID_POSITION))
	{
		// Somehow, we have gotten to an invalid location.
		if (fixInvalidPosition(obj, physics))
		{
			// the we adjusted us toward a legal position, so just return.
			return;
		}
	}

	// If the actual distance is farther, then use the actual distance so we get there.
	Real dx = goalPos.x - obj->getPosition()->x;
	Real dy = goalPos.y - obj->getPosition()->y;
	Real dz = goalPos.z - obj->getPosition()->z;
	Real dist = WWMath::Sqrt(dx*dx+dy*dy);
	if (dist>onPathDistToGoal)
	{
		if (!obj->isKindOf(KINDOF_PROJECTILE) && dist>2*onPathDistToGoal)
		{
			setFlag(IS_BRAKING, true);
		}
		onPathDistToGoal = dist;
	}

	Coord3D nullAccel;

	Bool treatAsAirborne = false;
	Coord3D pos = *obj->getPosition();
	Real heightAboveSurface = pos.z - TheTerrainLogic->getLayerHeight(pos.x, pos.y, obj->getLayer());

	if( obj->getStatusBits().test( OBJECT_STATUS_DECK_HEIGHT_OFFSET ) )
	{
		heightAboveSurface -= obj->getCarrierDeckHeight();
	}

	if (heightAboveSurface > -(3*3)*TheGlobalData->m_gravity)
	{
		// If we get high enough to stay up for 3 frames, then we left the ground.
		treatAsAirborne = true;
	}
	// We apply a zero acceleration to all units, as the call to
	// applyMotiveForce flags an object as being "driven" by a locomotor, rather
	// than being pushed around by objects bumping it.
	nullAccel.x = nullAccel.y = nullAccel.z = 0;
	physics->applyMotiveForce(&nullAccel);

	if (*blocked)
	{
		if (desiredSpeed > physics->getVelocityMagnitude())
		{
			*blocked = false;
		}
		if (treatAsAirborne && BitIsSet( m_template->m_surfaces, LOCOMOTORSURFACE_AIR ) )
		{
			// Airborne flying objects don't collide for now.  jba.
			*blocked = false;
		}
	}

	if (*blocked)
	{
		physics->scrubVelocity2D(desiredSpeed); // stop if we are about to run into the blocking object.
		Real turnRate = getMaxTurnRate(obj->getBodyModule()->getDamageState(), obj);
		if (m_template->m_wanderWidthFactor == 0.0f)
		{
			*blocked = (TURN_NONE != rotateObjAroundLocoPivot(obj, goalPos, turnRate));
		}

		// it is very important to be sure to call this in all situations, even if not moving in 2d space.
		handleBehaviorZ(obj, physics, goalPos);
		return;
	}

	if (
// srj sez: I don't know why we didn't want HOVERs to allow to "brake".
// we actually really want them to, because it allows much more precise destination positioning.
//			m_template->m_appearance == LOCO_HOVER ||
				m_template->m_appearance == LOCO_WINGS)
	{
		setFlag(IS_BRAKING, false);
	}

	Bool wasBraking = obj->getStatusBits().test( OBJECT_STATUS_BRAKING );

	physics->setTurning(TURN_NONE);
	if (getAllowMotiveForceWhileAirborne() || !treatAsAirborne)
	{
		switch (m_template->m_appearance)
		{
			case LOCO_LEGS_TWO:
					if (GameRules::has(GameRules::UNIT_MOTION))
						moveTowardsPositionEasedLegs(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					else
						moveTowardsPositionLegs(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
			case LOCO_CLIMBER:
					moveTowardsPositionClimb(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
			case LOCO_WHEELS_FOUR:
			case LOCO_MOTORCYCLE:
					if (isTaxiingJet(obj))
						moveTowardsPositionTaxi(obj, physics, goalPos, onPathDistToGoal, desiredSpeed, options);
					else
						moveTowardsPositionWheels(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
			case LOCO_TREADS:
					moveTowardsPositionTreads(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
			case LOCO_HOVER:
					moveTowardsPositionHover(obj, physics, goalPos, onPathDistToGoal, desiredSpeed, options);
					break;
			case LOCO_WINGS:
					if (isJet(obj))
						moveTowardsPositionJet(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					else
						moveTowardsPositionWings(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
			case LOCO_THRUST:
					moveTowardsPositionThrust(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
			case LOCO_OTHER:
			default:
					moveTowardsPositionOther(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
					break;
		}
	}

	handleBehaviorZ(obj, physics, goalPos);
	// Objects that are braking don't follow the normal physics, so they end up at their destination exactly.
	obj->setStatus( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_BRAKING ), getFlag(IS_BRAKING) );

	// The slide onto the goal belongs to the frames in which physics leaves the position alone, and that is the flag of this
	// frame. By the last one, a vehicle stood for a frame when it began to brake, and drove and slid in the first of an order.
	const Bool taxiing = isTaxiingJet(obj);
	const Bool groundDrive = isGroundDrive(obj);
	if (groundDrive || taxiing)
		wasBraking = getFlag(IS_BRAKING);

	if (wasBraking)
	{
	#define MIN_VEL (PATHFIND_CELL_SIZE_F/(LOGICFRAMES_PER_SECOND))

		Coord3D pos = *obj->getPosition();
		if (obj->isKindOf(KINDOF_PROJECTILE))
		{
			// Projectiles never stop braking once they start.  jba.
			obj->setStatus( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_BRAKING ) );
			// Projectiles cheat in 3 dimensions.
			dist = WWMath::Sqrt(dx*dx+dy*dy+dz*dz);
			Real vel = physics->getVelocityMagnitude();
			if (vel < MIN_VEL)
				vel = MIN_VEL;
			if (vel > dist)
				vel = dist;	// do not overcompensate!
			if (shotFlight && dist > 0.001f && !holdsHeightToLock() && !projectileChasesStraight(obj, Vector3(dx, dy, dz)))
			{
				// Along the nose, which moveTowardsPositionThrust turns on an arc, so that the path has no kink at the lock.
				Vector3 nose = obj->getTransformMatrix()->Get_X_Vector();
				nose.Normalize();
				pos.x += nose.X * vel;
				pos.y += nose.Y * vel;
				pos.z += nose.Z * vel;
			}
			// Normalize.
			else if (dist > 0.001f)
			{
				dist = 1.0f / dist;
				dx *= dist;
				dy *= dist;
				dz *= dist;
				pos.x += dx * vel;
				pos.y += dy * vel;
				pos.z += dz * vel;
			}
		}
		else
		{
			// not projectiles only cheat in x & y.
			// Normalize.
			if (dist > 0.001f)
			{
				Real vel = WWMath::Fabs(groundDrive ? physics->getRetailForwardSpeed2D() : physics->getForwardSpeed2D());
				if (isHelicopter(obj))
					vel = WWMath::Sqrt(sqr(physics->getVelocity()->x) + sqr(physics->getVelocity()->y));
				const Real minVel = taxiing ? TAXI_MIN_SLIDE : MIN_VEL;
				if (vel < minVel)
					vel = minVel;
				if (vel > dist)
					vel = dist;	// do not overcompensate!
				dist = 1.0f / dist;
				dx *= dist;
				dy *= dist;
				pos.x += dx * vel;
				pos.y += dy * vel;
			}
		}
		obj->setPosition(&pos);
	}

}

//-------------------------------------------------------------------------------------------------
/// How many times faster a ground vehicle drives where it stands: with the rule UnitMotion half as fast again on a road.
static Real getRoadSpeedFactor(const Object *obj)
{
	const Real ROAD_SPEED_FACTOR = 1.5f;
	if (!GameRules::has(GameRules::UNIT_MOTION) || obj->isKindOf(KINDOF_AIRCRAFT) || obj->getLayer() != LAYER_GROUND)
		return 1.0f;
	return TheAI->pathfinder()->isOnRoad(obj->getPosition()) ? ROAD_SPEED_FACTOR : 1.0f;
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionTreads(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{

	// sanity, we cannot use desired speed that is greater than our max speed we are capable of moving at
	BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Real roadSpeedFactor = getRoadSpeedFactor(obj);
	const Bool groundDrive = isGroundDrive(obj);
	Real maxSpeed = getMaxSpeedForCondition(bdt) * roadSpeedFactor;
	desiredSpeed *= roadSpeedFactor;
	if( desiredSpeed > maxSpeed )
		desiredSpeed = maxSpeed;

	Real maxAcceleration = getMaxAcceleration(bdt);

	// Locomotion for treaded vehicles, ie tanks.

	//
	// Orient toward goal position
	//
//	Real angle = obj->getOrientation();
//	Real relAngle = ThePartitionManager->getRelativeAngle2D( obj, &goalPos );
//	Real desiredAngle = angle + relAngle;
	Real relAngle ;
	PhysicsTurningType rotating = rotateTowardsPosition(obj, goalPos, &relAngle);
	physics->setTurning(rotating);

	//
	// Modulate speed according to turning. The more we have to turn, the slower we go
	//
	const Real QUAETERPI = PI / 4.0f;
	Real angleCoeff = (Real)WWMath::Fabs( relAngle ) / QUAETERPI;
	if (angleCoeff > 1.0f)
		angleCoeff = 1.0;


	Real dx = obj->getPosition()->x - goalPos.x;
	Real dy = obj->getPosition()->y - goalPos.y;


	Real goalSpeed = (1.0f - angleCoeff) * desiredSpeed;
	if (groundDrive)
	{
		// It rolls through a turn, slower the tighter it is, and stands to pivot for a hairpin only.
		const Real PIVOT_ANGLE = PI * 0.75f;
		goalSpeed = (1.0f - min(1.0f, (Real)WWMath::Fabs(relAngle) / PIVOT_ANGLE)) * desiredSpeed;
	}


//	if (speed < m_minTurnSpeed)
//		speed = m_minTurnSpeed;

	Real actualSpeed = groundDrive ? physics->getRetailForwardSpeed2D() : physics->getForwardSpeed2D();
	Real slowDownTime = actualSpeed / getBraking();
	Real slowDownDist = (actualSpeed/1.50f) * slowDownTime;

	if (sqr(dx)+sqr(dy)<sqr(2*PATHFIND_CELL_SIZE_F) && angleCoeff > 0.05) {
		goalSpeed = actualSpeed*0.6f;
	}

 	if (onPathDistToGoal < slowDownDist && !getFlag(IS_BRAKING) && !getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		setFlag(IS_BRAKING, true);
		m_brakingFactor = 1.1f;
	}

	if (onPathDistToGoal>PATHFIND_CELL_SIZE_F && onPathDistToGoal > 2.0*slowDownDist)
	{
		setFlag(IS_BRAKING, false);
	}

	if (getFlag(IS_BRAKING))
	{
		m_brakingFactor = slowDownDist/onPathDistToGoal;
		m_brakingFactor *= m_brakingFactor;
		if (m_brakingFactor>MAX_BRAKING_FACTOR || (groundDrive && onPathDistToGoal <= 0.0f)) {
			m_brakingFactor = MAX_BRAKING_FACTOR;
		}
		if (slowDownDist>onPathDistToGoal) {
			goalSpeed = actualSpeed-getBraking();
			if (goalSpeed<0.0f) goalSpeed= 0.0f;
		} else if (slowDownDist>onPathDistToGoal*0.75f) {
			goalSpeed = actualSpeed-getBraking()/2.0f;
			if (goalSpeed<0.0f) goalSpeed = 0.0f;
		} else {
			goalSpeed = actualSpeed;
		}
	}


	//DEBUG_LOG(("Actual speed %f, Braking factor %f, slowDownDist %f, Pathdist %f, goalSpeed %f",
	//	actualSpeed, m_brakingFactor, slowDownDist, onPathDistToGoal, goalSpeed));

	//
	// Maintain goal speed
	//
	Real speedDelta = goalSpeed - actualSpeed;
	if (speedDelta != 0.0f)
	{
		Real mass = physics->getMass();
		Real acceleration = (speedDelta > 0.0f) ? maxAcceleration : -m_brakingFactor*getBraking();
		Real accelForce = mass * acceleration;

		/*
			don't accelerate/brake more than necessary. do a quick calc to
			see how much force we really need to achieve our goal speed...
		*/
		Real maxForceNeeded = mass * speedDelta;
		if (WWMath::Fabs(accelForce) > WWMath::Fabs(maxForceNeeded))
			accelForce = maxForceNeeded;

		const Coord3D *dir = obj->getUnitDirectionVector2D();

		Coord3D force;
		force.x = accelForce * dir->x;
		force.y = accelForce * dir->y;
		force.z = 0.0f;

		// apply forces to object
		physics->applyMotiveForce( &force );
	}
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionWheels(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
	BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Real roadSpeedFactor = getRoadSpeedFactor(obj);
	Real maxSpeed = getMaxSpeedForCondition(bdt) * roadSpeedFactor;
	desiredSpeed *= roadSpeedFactor;
	Real maxTurnRate = getMaxTurnRate(bdt, obj);
	Real maxAcceleration = getMaxAcceleration(bdt);

	// sanity, we cannot use desired speed that is greater than our max speed we are capable of moving at
	if( desiredSpeed > maxSpeed )
		desiredSpeed = maxSpeed;

	// Locomotion for wheeled vehicles, ie trucks.
	//
	// See if we are turning.  If so, use the min turn speed.
	//
	Real turnSpeed = getMinTurnSpeed();
	Real angle = obj->getOrientation();
//	Real relAngle = ThePartitionManager->getRelativeAngle2D( obj, &goalPos );
//	Real desiredAngle = angle + relAngle;
	Real desiredAngle = WWMath::Atan2(goalPos.y - obj->getPosition()->y, goalPos.x - obj->getPosition()->x);
	Real relAngle = stdAngleDiff(desiredAngle, angle);

	Bool moveBackwards = false;

	// Wheeled vehicles can only turn while moving, so make sure the turn speed is reasonable.
	if (turnSpeed < maxSpeed/4.0f)
	{
		turnSpeed = maxSpeed/4.0f;
	}


	Real actualSpeed = isGroundDrive(obj) ? physics->getRetailForwardSpeed2D() : physics->getForwardSpeed2D();
	Bool do3pointTurn = false;
#if 1
	if (actualSpeed==0.0f) {
		setFlag(MOVING_BACKWARDS, false);
		if (m_template->m_canMoveBackward && WWMath::Fabs(relAngle) > PI/2) {
			setFlag(MOVING_BACKWARDS, true );
			setFlag(DOING_THREE_POINT_TURN, onPathDistToGoal>5*obj->getGeometryInfo().getMajorRadius());
		}

	}
	if (getFlag(MOVING_BACKWARDS)) {
		if (WWMath::Fabs(relAngle) < PI/2) {
			moveBackwards = false;
			setFlag(MOVING_BACKWARDS, false);
		} else {
			moveBackwards = true;
			setFlag(DOING_THREE_POINT_TURN, onPathDistToGoal>5*obj->getGeometryInfo().getMajorRadius());
			do3pointTurn = getFlag(DOING_THREE_POINT_TURN);
			if (!do3pointTurn) {
				desiredAngle = stdAngleDiff(desiredAngle, PI);
				relAngle = stdAngleDiff(desiredAngle, angle);
			}
		}
	}
#endif

	const Real SMALL_TURN = PI / 20.0f;
	if ((Real)WWMath::Fabs( relAngle ) > SMALL_TURN)
	{
		if (desiredSpeed>turnSpeed)
		{
			desiredSpeed = turnSpeed;
		}
	}

	Real goalSpeed = desiredSpeed;
	if (moveBackwards) {
		actualSpeed = -actualSpeed;
	}



	Real slowDownTime = actualSpeed / getBraking() + 1.0f;
	Real slowDownDist = (actualSpeed/1.5f) * slowDownTime + actualSpeed;
	Real effectiveSlowDownDist = slowDownDist;
	if (effectiveSlowDownDist < 1*PATHFIND_CELL_SIZE) {
		effectiveSlowDownDist = 1*PATHFIND_CELL_SIZE;
	}


	const Real FIFTEEN_DEGREES = PI / 12.0f;
	const Real PROJECT_FRAMES = LOGICFRAMES_PER_SECOND/2; // Project out 1/2 second.
	if (WWMath::Fabs( relAngle ) > FIFTEEN_DEGREES)
	{
		// If we're turning more than 10 degrees, check & see if we're moving into "impassable territory"
		Real distance = PROJECT_FRAMES * (goalSpeed+actualSpeed)/2.0f;
		Real targetAngle = obj->getOrientation();
		Real turnFactor = ((goalSpeed+actualSpeed)/2.0f)/turnSpeed;
		if (turnFactor > 1.0f)
			turnFactor = 1.0f;
		Real turnAmount = PROJECT_FRAMES*turnFactor*maxTurnRate/4.0f;
		if (relAngle < 0)
		{
			targetAngle -= turnAmount;
		}
		else
		{
			targetAngle += turnAmount;
		}
		Coord3D offset;
		offset.x = Cos(targetAngle)*distance;
		offset.y = Sin(targetAngle)*distance;
		offset.z = 0;

		const Coord3D* pos = obj->getPosition();

		Coord3D nextPos;
		nextPos.x = pos->x+offset.x;
		nextPos.y = pos->y+offset.y;
		nextPos.z = pos->z;

		pos = obj->getPosition();

		Coord3D halfPos;
		halfPos.x = pos->x+offset.x/2;
		halfPos.y = pos->y+offset.y/2;
		halfPos.z = pos->z;

		if (!TheAI->pathfinder()->validMovementTerrain(obj->getLayer(), this, &halfPos) ||
			!TheAI->pathfinder()->validMovementTerrain(obj->getLayer(), this, &nextPos))
		{
			PhysicsTurningType rotating = rotateTowardsPosition(obj, goalPos);
			physics->setTurning(rotating);

			// apply a zero force to object so that it acts "driven"
			Coord3D force;
			force.zero();
			physics->applyMotiveForce( &force );
			return;
		}

	}

	if (onPathDistToGoal < effectiveSlowDownDist && !getFlag(IS_BRAKING) && !getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		setFlag(IS_BRAKING, true);
		m_brakingFactor = 1.1f;
	}


	if (onPathDistToGoal>PATHFIND_CELL_SIZE_F && onPathDistToGoal > 2.0*slowDownDist)
	{
		setFlag(IS_BRAKING, false);
	}

 	if (onPathDistToGoal > DONUT_DISTANCE) {
		m_donutTimer = TheGameLogic->getFrame()+DONUT_TIME_DELAY_SECONDS*LOGICFRAMES_PER_SECOND;
	} else {
		if (m_donutTimer < TheGameLogic->getFrame()) {
			setFlag(IS_BRAKING, true);
		}
	}

	if (getFlag(IS_BRAKING))
	{
		m_brakingFactor = slowDownDist/onPathDistToGoal;
		m_brakingFactor *= m_brakingFactor;
		if (m_brakingFactor>MAX_BRAKING_FACTOR) {
			m_brakingFactor = MAX_BRAKING_FACTOR;
		}
		m_brakingFactor = 1.0f;
		if (slowDownDist>onPathDistToGoal) {
			goalSpeed = actualSpeed-getBraking();
			if (goalSpeed<0.0f) goalSpeed= 0.0f;
		} else if (slowDownDist>onPathDistToGoal*0.75f) {
			goalSpeed = actualSpeed-getBraking()/2.0f;
			if (goalSpeed<0.0f) goalSpeed = 0.0f;
		} else {
			goalSpeed = actualSpeed;
		}
	}


	//DEBUG_LOG(("Actual speed %f, Braking factor %f, slowDownDist %f, Pathdist %f, goalSpeed %f",
	//	actualSpeed, m_brakingFactor, slowDownDist, onPathDistToGoal, goalSpeed));


	// Wheeled can only turn while moving.
	Real turnFactor = actualSpeed/turnSpeed;
	if (turnFactor<0) {
		turnFactor = -turnFactor; // in case we're sliding backwards in a 3 pt turn.
	}
	if (turnFactor > 1.0f)
		turnFactor = 1.0f;
	Real turnAmount = turnFactor*maxTurnRate;

	PhysicsTurningType rotating;
	if (moveBackwards && !do3pointTurn) {
		Coord3D backwardPos = *obj->getPosition();
		backwardPos.x += -(goalPos.x - obj->getPosition()->x);
		backwardPos.y += -(goalPos.y - obj->getPosition()->y);
		rotating = rotateObjAroundLocoPivot(obj, backwardPos, turnAmount);
	} else {
		rotating = rotateObjAroundLocoPivot(obj, goalPos, turnAmount);
	}

	physics->setTurning(rotating);

	//
	// Maintain goal speed
	//
	Real speedDelta = goalSpeed - actualSpeed;
	if (moveBackwards) {
		speedDelta = -goalSpeed+actualSpeed;
	}
	if (speedDelta != 0.0f)
	{
		Real mass = physics->getMass();
		Real acceleration;
		if (moveBackwards) {
			acceleration = (speedDelta < 0.0f) ? -maxAcceleration : m_brakingFactor*getBraking();
		}	else {
			acceleration = (speedDelta > 0.0f) ? maxAcceleration : -m_brakingFactor*getBraking();
		}
		Real accelForce = mass * acceleration;

		/*
			don't accelerate/brake more than necessary. do a quick calc to
			see how much force we really need to achieve our goal speed...
		*/
		Real maxForceNeeded = mass * speedDelta;
		if (WWMath::Fabs(accelForce) > WWMath::Fabs(maxForceNeeded))
			accelForce = maxForceNeeded;

		//DEBUG_LOG(("Braking %d, actualSpeed %f, goalSpeed %f, delta %f, accel %f", getFlag(IS_BRAKING),
			//actualSpeed, goalSpeed, speedDelta, accelForce));

		const Coord3D *dir = obj->getUnitDirectionVector2D();

		Coord3D force;
		force.x = accelForce * dir->x;
		force.y = accelForce * dir->y;
		force.z = 0.0f;

		// apply forces to object
		physics->applyMotiveForce( &force );
	}

}
//-------------------------------------------------------------------------------------------------
Bool Locomotor::fixInvalidPosition(Object* obj, PhysicsBehavior *physics)
{
	if (obj->isKindOf(KINDOF_DOZER)) {
		// don't fix him.
		return false;
	}
#define no_IGNORE_INVALID
#ifdef IGNORE_INVALID
	// Right now we ignore invalid positions, so when units clip the edge of a building or cliff
	// they don't get stuck.  jba. 12SEPT02
	return false;
#else
	Int dx = 0;
	Int dy = 0;
	Int i, j;
	for (j=-1; j<2; j++) {
		for (i=-1; i<2; i++) {
			Coord3D thePos = *obj->getPosition();
			thePos.x += i*PATHFIND_CELL_SIZE_F;
			thePos.y += j*PATHFIND_CELL_SIZE_F;
			if (!TheAI->pathfinder()->validMovementTerrain(obj->getLayer(), this, &thePos)) {
				if (i<0) dx += 1;
				if (i>0) dx -= 1;
				if (j<0) dy += 1;
				if (j>0) dy -= 1;
			}
		}
	}
	if (dx || dy) {

		Coord3D correction;
		correction.x = dx*physics->getMass()/5;
		correction.y = dy*physics->getMass()/5;
		correction.z = 0;

		Coord3D correctionNormalized = correction;
		correctionNormalized.normalize();

		Coord3D velocity;
		// Kill current velocity	in the direction of the correction.
		velocity = *physics->getVelocity();
		Real dot = (velocity.x*correctionNormalized.x) + (velocity.y*correctionNormalized.y);
		if (dot>.25f) {
			// It was already leaving.
			return false;
		}


		// Kill current accel
		//physics->clearAcceleration();

		if (dot<0) {
			dot = WWMath::Sqrt(-dot);
			correctionNormalized.x *= dot*physics->getMass();
			correctionNormalized.y *= dot*physics->getMass();
			physics->applyMotiveForce(&correctionNormalized);
		}

		// apply correction.
		physics->applyMotiveForce(&correction);
		return true;
	}
	return false;
#endif
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::calcMinTurnRadius(BodyDamageType condition, Real* timeToTravelThatDist) const
{
	Real minSpeed = getMinSpeed();								// in dist/frame
	Real maxTurnRate = getMaxTurnRate(condition);	// in rads/frame

	/*
		our minimum circumference will be like so:

		Real minTurnCircum = maxSpeed * (2*PI / maxTurnRate);

		so therefore our minimum turn radius is:

		Real minTurnRadius = minTurnCircum / 2*PI;

		so we just eliminate the middleman:
	*/
	// if we can't turn, return a huge-but-finite radius rather than NAN...
	Real minTurnRadius = (maxTurnRate > 0.0f) ? minSpeed / maxTurnRate : BIGNUM;

	if (timeToTravelThatDist)
		*timeToTravelThatDist = (minSpeed > 0.0f) ? (minTurnRadius / minSpeed) : 0.0f;

	return minTurnRadius;
}


//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionLegs(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
	if (getIsDownhillOnly() && obj->getPosition()->z < goalPos.z)
	{
		return;
	}

	Real maxAcceleration = getMaxAcceleration( obj->getBodyModule()->getDamageState() );

	// sanity, we cannot use desired speed that is greater than our max speed we are capable of moving at
	Real maxSpeed = getMaxSpeedForCondition( obj->getBodyModule()->getDamageState() );
	if( desiredSpeed > maxSpeed )
		desiredSpeed = maxSpeed;

	// Locomotion for infantry.
	//
	// Orient toward goal position
	//
	Real actualSpeed = physics->getForwardSpeed2D();
	Real angle = obj->getOrientation();
//	Real relAngle = ThePartitionManager->getRelativeAngle2D( obj, &goalPos );
//	Real desiredAngle = angle + relAngle;
	Real desiredAngle = WWMath::Atan2(goalPos.y - obj->getPosition()->y, goalPos.x - obj->getPosition()->x);

	if (m_template->m_wanderWidthFactor != 0.0f) {
		Real angleLimit = PI/8 * m_template->m_wanderWidthFactor;
		// This is the wander offline code - it forces the desired angle away from the goal, so we wander back & forth.  jba.
		if (getFlag(OFFSET_INCREASING)) {
			m_angleOffset += m_offsetIncrement*actualSpeed;
			if (m_angleOffset > angleLimit) {
				setFlag(OFFSET_INCREASING, false);
			}
		} else {
			m_angleOffset -= m_offsetIncrement*actualSpeed;
			if (m_angleOffset<-angleLimit) {
				setFlag(OFFSET_INCREASING, true);
			}
		}
		desiredAngle = normalizeAngle(desiredAngle+m_angleOffset);
	}

	Real relAngle = stdAngleDiff(desiredAngle, angle);
	locoUpdate_moveTowardsAngle(obj, desiredAngle);

	//
	// Modulate speed according to turning. The more we have to turn, the slower we go
	//
	const Real QUARTERPI = PI / 4.0f;
	Real angleCoeff = (Real)WWMath::Fabs( relAngle ) / (QUARTERPI);
	if (angleCoeff > 1.0f)
		angleCoeff = 1.0;

	Real goalSpeed = (1.0f - angleCoeff) * desiredSpeed;

	//Real slowDownDist = (actualSpeed - m_template->m_minSpeed) / getBraking();
	Real slowDownDist = calcSlowDownDist(actualSpeed, getMinSpeed(), getBraking());
	if (onPathDistToGoal < slowDownDist && !getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		goalSpeed = getMinSpeed();
	}



	//
	// Maintain goal speed
	//
	Real speedDelta = goalSpeed - actualSpeed;
	if (speedDelta != 0.0f)
	{
		Real mass = physics->getMass();
		Real acceleration = (speedDelta > 0.0f) ? maxAcceleration : -getBraking();
		Real accelForce = mass * acceleration;

		/*
			don't accelerate/brake more than necessary. do a quick calc to
			see how much force we really need to achieve our goal speed...
		*/
		Real maxForceNeeded = mass * speedDelta;
		if (WWMath::Fabs(accelForce) > WWMath::Fabs(maxForceNeeded))
			accelForce = maxForceNeeded;

		const Coord3D *dir = obj->getUnitDirectionVector2D();

		Coord3D force;
		force.x = accelForce * dir->x;
		force.y = accelForce * dir->y;
		force.z = 0.0f;



		// apply forces to object
		physics->applyMotiveForce( &force );
	}
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionClimb(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
	Real maxAcceleration = getMaxAcceleration( obj->getBodyModule()->getDamageState() );

	// sanity, we cannot use desired speed that is greater than our max speed we are capable of moving at
	Real maxSpeed = getMaxSpeedForCondition( obj->getBodyModule()->getDamageState() );
	if( desiredSpeed > maxSpeed )
		desiredSpeed = maxSpeed;

	// Locomotion for climbing infantry.


	Bool moveBackwards = false;

	Real dx, dy, dz;

	Coord3D pos = *obj->getPosition();

	dx = pos.x - goalPos.x;
	dy = pos.y - goalPos.y;
	dz = pos.z - goalPos.z;
	if (dz*dz > sqr(PATHFIND_CELL_SIZE_F)) {
		setFlag(CLIMBING, true);
	}
	if (WWMath::Fabs(dz)<1) {
		setFlag(CLIMBING, false);
	}


	//setFlag(CLIMBING, true);

	if (getFlag(CLIMBING)) {
		Coord3D delta = goalPos;
		delta.x -= pos.x;
		delta.y -= pos.y;
		delta.z = 0;
		delta.normalize();
		delta.x += pos.x;
		delta.y += pos.y;
		delta.z = TheTerrainLogic->getGroundHeight(delta.x, delta.y);
		if (delta.z < pos.z-0.1) {
			moveBackwards = true;
		}

		Real groundSlope = WWMath::Fabs(delta.z - pos.z);
		if (groundSlope<1.0f) groundSlope = 1.0f;

		if (groundSlope>1.0f) {
			desiredSpeed /= groundSlope*4;
		}
	}
	setFlag(MOVING_BACKWARDS, moveBackwards);

	//
	// Orient toward goal position
	//
	Real angle = obj->getOrientation();
//	Real relAngle = ThePartitionManager->getRelativeAngle2D( obj, &goalPos );
//	Real desiredAngle = angle + relAngle;
	Real desiredAngle = WWMath::Atan2(goalPos.y - obj->getPosition()->y, goalPos.x - obj->getPosition()->x);
	Real relAngle = stdAngleDiff(desiredAngle, angle);

	if (moveBackwards) {
		desiredAngle = stdAngleDiff(desiredAngle, PI);
		relAngle = stdAngleDiff(desiredAngle, angle);
	}

	locoUpdate_moveTowardsAngle(obj, desiredAngle);

	//
	// Modulate speed according to turning. The more we have to turn, the slower we go
	//
	const Real QUARTERPI = PI / 4.0f;
	Real angleCoeff = (Real)WWMath::Fabs( relAngle ) / (QUARTERPI);
	if (angleCoeff > 1.0f)
		angleCoeff = 1.0;

	Real goalSpeed = (1.0f - angleCoeff) * desiredSpeed;

	Real actualSpeed = physics->getForwardSpeed2D();

	if (moveBackwards) {
		actualSpeed = -actualSpeed;
	}

	//Real slowDownDist = (actualSpeed - m_template->m_minSpeed) / getBraking();
	Real slowDownDist = calcSlowDownDist(actualSpeed, getMinSpeed(), getBraking());
	if (onPathDistToGoal < slowDownDist && !getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		goalSpeed = getMinSpeed();
	}

	//
	// Maintain goal speed
	//
	Real speedDelta = goalSpeed - actualSpeed;
	if (moveBackwards) {
		speedDelta = -goalSpeed+actualSpeed;
	}
	if (speedDelta != 0.0f)
	{
		Real mass = physics->getMass();
		Real acceleration;
		if (moveBackwards) {
			acceleration = (speedDelta < 0.0f) ? -maxAcceleration : getBraking();
		}	else {
			acceleration = (speedDelta > 0.0f) ? maxAcceleration : -getBraking();
		}
		Real accelForce = mass * acceleration;

		/*
			don't accelerate/brake more than necessary. do a quick calc to
			see how much force we really need to achieve our goal speed...
		*/
		Real maxForceNeeded = mass * speedDelta;
		if (WWMath::Fabs(accelForce) > WWMath::Fabs(maxForceNeeded))
			accelForce = maxForceNeeded;

		const Coord3D *dir = obj->getUnitDirectionVector2D();

		Coord3D force;
		force.x = accelForce * dir->x;
		force.y = accelForce * dir->y;
		force.z = 0.0f;

		// apply forces to object
		physics->applyMotiveForce( &force );
	}
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionWings(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
#ifdef CIRCLE_FOR_LANDING
	if (m_circleThresh > 0.0f)
	{
		// if we are going a mostly-vertical maneuver, circle in order to
		// gain/lose altitude, then resume course...
		const Coord3D* pos = obj->getPosition();
		Real dx = goalPos.x - pos->x;
		Real dy = goalPos.y - pos->y;
		Real dz = goalPos.z - pos->z;
		if (WWMath::Fabs(dz) > m_circleThresh)
		{
			// aim for the spot on the opposite side of the circle.

			// find the direction towards our goal pos
			Real angleTowardPos =
					(isNearlyZero(dx) && isNearlyZero(dy)) ?
					obj->getOrientation() :
					WWMath::Atan2(dy, dx);

			Real aimDir = (PI - PI/8);
			angleTowardPos += aimDir;

			BodyDamageType bdt = obj->getBodyModule()->getDamageState();
			Real turnRadius = calcMinTurnRadius(bdt, nullptr) * 4;

			// project a spot "radius" dist away from it, in that dir
			Coord3D desiredPos = goalPos;
			desiredPos.x += Cos(angleTowardPos) * turnRadius;
			desiredPos.y += Sin(angleTowardPos) * turnRadius;
			moveTowardsPositionOther(obj, physics, desiredPos, 0, desiredSpeed);
			return;
		}
	}
#endif

	// handle the 2D component.
	moveTowardsPositionOther(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionHover(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed, const MoveOptions& options)
{
	// handle the 2D component.
	if (isHelicopter(obj))
		moveTowardsPositionHelicopter(obj, physics, goalPos, onPathDistToGoal, desiredSpeed, options);
	else
		moveTowardsPositionOther(obj, physics, goalPos, onPathDistToGoal, desiredSpeed);

	// Only hover locomotors care about their OverWater special effects.  (OverWater also affects speed, so this is not a client thing)
	Coord3D newPosition = *obj->getPosition();
	if( TheTerrainLogic->isUnderwater( newPosition.x, newPosition.y ) )
	{
		if( ! getFlag( OVER_WATER ) )
		{
			// Change my model condition because I used to not be over water, but now I am
			setFlag( OVER_WATER, TRUE );
			obj->setModelConditionState( MODELCONDITION_OVER_WATER );
		}
	}
	else
	{
		if( getFlag( OVER_WATER ) )
		{
			// Here, I was, but now I'm not
			setFlag( OVER_WATER, FALSE );
			obj->clearModelConditionState( MODELCONDITION_OVER_WATER );
		}
	}
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionThrust(Object* obj, PhysicsBehavior *physics, const Coord3D& chasedPos, Real onPathDistToGoal, Real desiredSpeed)
{
	BodyDamageType bdt = obj->getBodyModule()->getDamageState();

	Real maxForwardSpeed = getMaxSpeedForCondition(bdt);

	// TheSuperHackers @feature tedovichka 30/12/2026 The rule ShotFlight (GameRules.h): a missile that has not locked yet flies to
	// where its victim on the ground will be, so that it comes to the lock in front of what drives across.
	const Bool shotFlight = GameRules::has(GameRules::SHOT_FLIGHT) && obj->isKindOf(KINDOF_PROJECTILE);
	Coord3D goalPos = chasedPos;
	const Object* victim = shotFlight && obj->getAI() != nullptr ? obj->getAI()->getGoalObject() : nullptr;
	if (victim != nullptr && victim->getPhysics() != nullptr && !victim->isAboveTerrain() && !obj->getStatusBits().test(OBJECT_STATUS_BRAKING))
	{
		const Coord3D toVictim = goalPos - *obj->getPosition();
		Coord3D flatVelocity = *victim->getPhysics()->getVelocity();
		flatVelocity.z = 0.0f;
		const Coord3D meeting = interceptOffset(toVictim, flatVelocity, maxForwardSpeed);
		goalPos.x += meeting.x - toVictim.x;
		goalPos.y += meeting.y - toVictim.y;
	}

	desiredSpeed = clamp(getMinSpeed(), desiredSpeed, maxForwardSpeed);
	Real actualForwardSpeed = physics->getForwardSpeed3D();

	if (getBraking() > 0)
	{
		//Real slowDownDist = (actualForwardSpeed - m_template->m_minSpeed) / getBraking();
		Real slowDownDist = calcSlowDownDist(actualForwardSpeed, getMinSpeed(), getBraking());
		if (onPathDistToGoal < slowDownDist && !getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
			desiredSpeed = getMinSpeed();
	}

	Coord3D localGoalPos = goalPos;
#ifdef USE_ZDIR_DAMPING
	Real zDirDamping = 0.0f;
#endif

	//out of the handleBehaviorZ() function
	Coord3D pos = *obj->getPosition();
	const Real distToGoal2D = WWMath::Sqrt(sqr(goalPos.x - pos.x) + sqr(goalPos.y - pos.y));
	if( m_preferredHeight != 0.0f && !getFlag(PRECISE_Z_POS) && shotFlight && !holdsHeightToLock() )
	{
		// A cruise missile flies one smooth curve from where it is, leaving the way it goes and arriving in a dive, and aims a few
		// frames ahead on it. The curve is drawn again each frame, so it never asks for a sudden turn.
		const Real speed = physics->getVelocityMagnitude();
		const Real lookAhead = ARC_LOOKAHEAD_FRAMES * speed;
		const Real dist = WWMath::Sqrt(sqr(goalPos.x - pos.x) + sqr(goalPos.y - pos.y) + sqr(goalPos.z - pos.z));
		if (dist > lookAhead && distToGoal2D > 0.001f && speed > 0.001f)
		{
			const Coord3D* velocity = physics->getVelocity();
			const Real leave = dist * ARC_LEAVE_HANDLE / speed;
			const Real arrive = dist * ARC_ARRIVE_HANDLE;
			const Real arriveRun = arrive * ARC_ARRIVE_RUN / distToGoal2D;
			const Real t = lookAhead / dist, u = 1.0f - t;
			const Real b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
			localGoalPos.x = b0 * pos.x + b1 * (pos.x + velocity->x * leave) + b2 * (goalPos.x - (goalPos.x - pos.x) * arriveRun) + b3 * goalPos.x;
			localGoalPos.y = b0 * pos.y + b1 * (pos.y + velocity->y * leave) + b2 * (goalPos.y - (goalPos.y - pos.y) * arriveRun) + b3 * goalPos.y;
			localGoalPos.z = b0 * pos.z + b1 * (pos.z + velocity->z * leave) + b2 * (goalPos.z + ARC_ARRIVE_DROP * arrive) + b3 * goalPos.z;
		}
	}
	else if( m_preferredHeight != 0.0f && !getFlag(PRECISE_Z_POS) && !(holdsHeightToLock() && distToGoal2D < m_diveDistance) )
	{
		// If we have a preferred flight height, and we haven't been told explicitly to ignore it...
		Real surfaceHt =  getSurfaceHtAtPt(pos.x, pos.y);
		localGoalPos.z = m_preferredHeight + surfaceHt;
//		localGoalPos.z = goalPos.z;
		Real delta = localGoalPos.z - pos.z;
		delta *= getPreferredHeightDamping();
		localGoalPos.z = pos.z + delta;

#ifdef USE_ZDIR_DAMPING
		// closer we get to the preferred height, less we adjust z-thrust,
		// so we tend to "level out" at that height. we don't use this till
		// below, but go ahead and calc it now...
		Real MAX_VERTICAL_DAMP_RANGE = m_preferredHeight * 0.5;
		delta = WWMath::Fabs(delta);
		if (delta > MAX_VERTICAL_DAMP_RANGE)
			delta = MAX_VERTICAL_DAMP_RANGE;
		zDirDamping = 1.0f - (delta / MAX_VERTICAL_DAMP_RANGE);
#endif
	}

	Vector3 forwardDir = obj->getTransformMatrix()->Get_X_Vector();

	// Maintain goal speed
	Real forwardSpeedDelta = desiredSpeed - actualForwardSpeed;
	Real maxAccel = (forwardSpeedDelta > 0.0f || getBraking() == 0) ? getMaxAcceleration(bdt) : -getBraking();
	Real maxTurnRate = getMaxTurnRate(bdt);

	// what direction do we need to thrust in, in order to reach the goalpos?
	Vector3 desiredThrustDir;
	calcDirectionToApplyThrust(obj, physics, localGoalPos, maxAccel, desiredThrustDir);

	// we might not be able to thrust in that dir, so thrust as closely as we can
	Real maxThrustAngle =	(maxTurnRate > 0) ? (m_template->m_maxThrustAngle) : 0;
	Vector3 thrustDir;
	Real thrustAngle = tryToRotateVector3D(maxThrustAngle, forwardDir, desiredThrustDir, thrustDir);

	// note that we are trying to orient in the direction of our vel, not the dir of our thrust.
	if (!isNearlyZero(physics->getVelocityMagnitude()))
	{
		const Coord3D* veltmp = physics->getVelocity();
		Vector3 vel(veltmp->x, veltmp->y, veltmp->z);
		Bool adjust = true;
		if( obj->getStatusBits().test( OBJECT_STATUS_BRAKING ) )
		{
			// align to target, cause that's where we're going anyway.

			vel.Set(goalPos.x - pos.x, goalPos.y-pos.y, goalPos.z-pos.z);
			if (isNearlyZero(sqr(vel.X)+sqr(vel.Y)+sqr(vel.Z))) {
				// we are at target.
				adjust = false;
			}
			else if (shotFlight && !holdsHeightToLock() && !projectileChasesStraight(obj, vel))
			{
				// The locked missile moves along its nose, so this turn is the path that it flies. It bends towards where a moving
				// victim will be. Flat: an aircraft held at its height carries a climb in its velocity.
				const Real step = max(physics->getVelocityMagnitude(), (Real)MIN_VEL);
				if (victim != nullptr && victim->getPhysics() != nullptr && step < vel.Length())
				{
					Coord3D toVictim, flatVelocity = *victim->getPhysics()->getVelocity();
					toVictim.set(vel.X, vel.Y, vel.Z);
					flatVelocity.z = 0.0f;
					const Coord3D meeting = interceptOffset(toVictim, flatVelocity, step);
					vel.Set(meeting.x, meeting.y, meeting.z);
				}
				maxTurnRate = calcArcTurnToGoal(forwardDir, vel, step);
			}
			else
			{
				maxTurnRate = 3*maxTurnRate;
			}
		}
#ifdef USE_ZDIR_DAMPING
		if (zDirDamping != 0.0f)
		{
			Vector3 vel2D(veltmp->x, veltmp->y, 0);
			// no need to normalize -- this call does that internally
			tryToRotateVector3D(-zDirDamping, vel, vel2D, vel);
		}
#endif
		if (adjust) {
			/*Real orient =*/ tryToOrientInThisDirection3D(obj, maxTurnRate, vel);
		}
	}

	if (forwardSpeedDelta != 0.0f || thrustAngle != 0.0f)
	{
		if (maxForwardSpeed <= 0.0f)
		{
			maxForwardSpeed = 0.01f; // In some cases, this is 0, hack for now.  jba.
		}
		Real damping = clamp(0.0f, maxAccel / maxForwardSpeed, 1.0f);
		Vector3 curVel(physics->getVelocity()->x, physics->getVelocity()->y, physics->getVelocity()->z);

		Vector3 accelVec = thrustDir * maxAccel - curVel * damping;
		//DEBUG_LOG(("accel %f (max %f) vel %f (max %f) damping %f",accelVec.Length(),maxAccel,curVel.Length(),maxForwardSpeed,damping));

		// A missile turns without losing speed. The damping that caps its top speed pulled against the whole velocity while the
		// thrust pointed off it, so that each turn braked it.
		const Real curSpeed = curVel.Length();
		if (shotFlight && forwardSpeedDelta >= 0.0f && curSpeed > 0.0f)
		{
			const Vector3 velDir = curVel / curSpeed;
			const Real alongVel = Vector3::Dot_Product(accelVec, velDir);
			if (alongVel < 0.0f)
				accelVec -= velDir * alongVel;
		}

		Real mass = physics->getMass();

		Coord3D force;
		force.x = mass * accelVec.X;
		force.y = mass * accelVec.Y;
		force.z = mass * accelVec.Z;

		// apply forces to object
		physics->applyMotiveForce( &force );
	}
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getSurfaceHtAtPt(Real x, Real y)
{
	Real ht = 0;

	Real z,waterZ;
	if (TheTerrainLogic->isUnderwater(x, y, &waterZ, &z)) {
		ht += waterZ;
	} else {
		ht += z;
	}

	return ht;
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::calcLiftToUseAtPt(Object* obj, PhysicsBehavior *physics, Real curZ, Real surfaceAtPt, Real preferredHeight)
{
	/*
		take the classic equation:

			x = x0 + v*t + 0.5*a*t^2

		and solve for acceleration.
	*/
	BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	Real maxGrossLift = getMaxLift(bdt);
	Real maxNetLift = maxGrossLift + TheGlobalData->m_gravity;	// note that gravity is always negative.
	if (maxNetLift < 0)
		maxNetLift = 0;
	Real curVelZ = physics->getVelocity()->z;
	// going down, braking is limited by net lift; going up, braking is limited by gravity
	Real maxAccel;
	if (getFlag(ULTRA_ACCURATE))
		maxAccel = (curVelZ < 0) ? 2*maxNetLift : -2*maxNetLift;
	else
		maxAccel = (curVelZ < 0) ? maxNetLift : TheGlobalData->m_gravity;
	// see how far we need to slow to dead stop, given max braking
	Real desiredAccel;
	const Real TINY_ACCEL = 0.001f;
	if (WWMath::Fabs(maxAccel) > TINY_ACCEL)
	{
		Real deltaZ = preferredHeight - curZ;
		// calc how far it will take for us to go from cur speed to zero speed, at max accel.
		// Real brakeDist = calcSlowDownDist(curVelZ, 0, maxAccel);
		// in theory, the above is the correct calculation, but in practice,
		// doesn't work in some situations (eg, opening of USA01 map). Why, I dunno.
		// But for now I have gone back to the old, looks-incorrect-to-me-but-works calc. (srj)
		Real brakeDist = (sqr(curVelZ) / WWMath::Fabs(maxAccel));
		if (WWMath::Fabs(brakeDist) > WWMath::Fabs(deltaZ))
		{
			// if the dist-to-accel (or dist-to-brake) is further than the dist-to-go,
			// use the max accel.
			desiredAccel = maxAccel;
		}
		else if (WWMath::Fabs(curVelZ) > m_template->m_speedLimitZ)
		{
			// or, if we're going too fast, limit it here.
			desiredAccel = m_template->m_speedLimitZ - curVelZ;
		}
		else
		{
			// ok, figure out the correct accel to use to get us there at zero.
			//
			// dz = v t + 0.5 a t^2
			//	thus
			// a = 2(dz - v t)/t^2
			//	and
			// t = (-v +- sqrt(v*v + 2*a*dz))/a
			//
			// but if we assume t=1, then
			//	a=2(dz-v)
			// then, plug it back in and see if t is really 1...
			desiredAccel = 2.0f * (deltaZ - curVelZ);
		}
	}
	else
	{
		desiredAccel = 0.0f;
	}
	Real liftToUse = desiredAccel - TheGlobalData->m_gravity;
	if (getFlag(ULTRA_ACCURATE))
	{
		// in ultra-accurate mode, we allow cheating.
		const Real UP_FACTOR = 3.0f;
		if (liftToUse > UP_FACTOR*maxGrossLift)
			liftToUse = UP_FACTOR*maxGrossLift;
		// srj sez: we used to clip lift to zero here (not allowing neg lift).
		// however, I now think that allowing neg lift in ultra-accurate mode is
		// a good and desirable thing; in particular, it enables jets to complete
		// "short" landings more accurately (previously they sometimes would "float"
		// down, which sucked.) if you need to bump this back to zero, check it carefully...
		else if (liftToUse < -maxGrossLift)
			liftToUse = -maxGrossLift;
	}
	else
	{
		if (liftToUse > maxGrossLift)
			liftToUse = maxGrossLift;
		else if (liftToUse < 0.0f)
			liftToUse = 0.0f;
	}

	return liftToUse;
}

//-------------------------------------------------------------------------------------------------
PhysicsTurningType Locomotor::rotateObjAroundLocoPivot(Object* obj, const Coord3D& goalPos,
																											 Real maxTurnRate, Real *relAngle)
{
	Real angle = obj->getOrientation();
	Real offset = getTurnPivotOffset();

	PhysicsTurningType turn = TURN_NONE;

	if (getFlag(IS_BRAKING)) offset = 0.0f; // When braking we do exact movement towards goal, instead of physics.
	//Rotating about pivot moves the object, and can make us miss our goal, so it is disabled.  jba.
	if (offset != 0.0f)
	{
		Real radius = obj->getGeometryInfo().getBoundingCircleRadius();
		Real turnPointOffset = offset * radius;

		Coord3D turnPos = *obj->getPosition();
		const Coord3D* dir = obj->getUnitDirectionVector2D();
		turnPos.x += dir->x * turnPointOffset;
		turnPos.y += dir->y * turnPointOffset;
		Real dx =goalPos.x - turnPos.x;
		Real dy = goalPos.y - turnPos.y;
		// If we are very close to the goal, we twitch due to rounding error.  So just return. jba.
		if (WWMath::Fabs(dx)<0.1f && WWMath::Fabs(dy)<0.1f) return TURN_NONE;
		Real desiredAngle = WWMath::Atan2(dy, dx);
		Real amount = stdAngleDiff(desiredAngle, angle);
		if (relAngle) *relAngle = amount;
		if (amount>maxTurnRate) {
			amount = maxTurnRate;
			turn = TURN_POSITIVE;
		} else if (amount < -maxTurnRate) {
			amount = -maxTurnRate;
			turn = TURN_NEGATIVE;
		} else {
			turn = TURN_NONE;
		}

#if 0
		Coord3D desiredPos = *obj->getPosition();	// well, desired Dir, anyway
		desiredPos.x += Cos(angle + amount) * radius;
		desiredPos.y += Sin(angle + amount) * radius;


		// so, the thing is, we want to rotate ourselves so that our *center* is rotated
		// by the given amount, but the rotation must be around turnPos. so do a little
		// back-calculation.
		Real angleDesiredForTurnPos = WWMath::Atan2(desiredPos.y - turnPos.y, desiredPos.x - turnPos.x);
		amount = angleDesiredForTurnPos - angle;
#endif
		/// @todo srj -- there's probably a more efficient & more direct way to do this. find it.
		Matrix3D mtx;
		Matrix3D tmp(1);
		tmp.Translate(turnPos.x, turnPos.y, 0);
		tmp.In_Place_Pre_Rotate_Z(amount);
		tmp.Translate(-turnPos.x, -turnPos.y, 0);

		mtx.mul(tmp, *obj->getTransformMatrix());

		obj->setTransformMatrix(&mtx);
	}
	else
	{
		Real desiredAngle = WWMath::Atan2(goalPos.y - obj->getPosition()->y, goalPos.x - obj->getPosition()->x);
		Real amount = stdAngleDiff(desiredAngle, angle);
		if (relAngle) *relAngle = amount;
		if (amount>maxTurnRate) {
			amount = maxTurnRate;
			turn = TURN_POSITIVE;
		} else if (amount < -maxTurnRate) {
			amount = -maxTurnRate;
			turn = TURN_NEGATIVE;
		} else {
			turn = TURN_NONE;
		}
		obj->setOrientation( normalizeAngle(angle + amount) );
	}
	return turn;
}

//-------------------------------------------------------------------------------------------------
/*
	return true if we can maintain the position without being called every frame (eg, we are
	resting on the ground), false if not (eg, we are hovering or circling)
*/
Bool Locomotor::handleBehaviorZ(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos)
{
	Bool requiresConstantCalling = TRUE;

	// keep the agent aligned on the terrain
	switch(m_template->m_behaviorZ)
	{
		case Z_NO_Z_MOTIVE_FORCE:
			// nothing to do.
			requiresConstantCalling = FALSE;
			break;

		case Z_SEA_LEVEL:
			requiresConstantCalling = TRUE;
			if( !obj->isDisabledByType( DISABLED_HELD ) )
			{
				Coord3D pos = *obj->getPosition();
				Real waterZ;
				if (TheTerrainLogic->isUnderwater(pos.x, pos.y, &waterZ)) {
					pos.z = waterZ;
				} else {
					pos.z = TheTerrainLogic->getLayerHeight(pos.x, pos.y, obj->getLayer());
				}
				obj->setPosition(&pos);
			}
			break;

		case Z_FIXED_SURFACE_RELATIVE_HEIGHT:
		case Z_FIXED_ABSOLUTE_HEIGHT:
			requiresConstantCalling = TRUE;
			{
				Coord3D pos = *obj->getPosition();
				Bool surfaceRel = (m_template->m_behaviorZ == Z_FIXED_SURFACE_RELATIVE_HEIGHT);
				Real surfaceHt = surfaceRel ? getSurfaceHtAtPt(pos.x, pos.y) : 0.0f;
				pos.z = m_preferredHeight + (surfaceRel ? surfaceHt : 0);
				obj->setPosition(&pos);
			}
			break;

		case Z_RELATIVE_TO_GROUND_AND_BUILDINGS:
			requiresConstantCalling = TRUE;
			{
				// srj sez: use getGroundOrStructureHeight(), because someday it will cache building heights...
				Coord3D pos = *obj->getPosition();
				Real surfaceHt = ThePartitionManager->getGroundOrStructureHeight(pos.x, pos.y);

					pos.z = m_preferredHeight + surfaceHt;

					obj->setPosition(&pos);

			}
			break;
		case Z_SMOOTH_RELATIVE_TO_HIGHEST_LAYER:
			requiresConstantCalling = TRUE;
			{
				if (m_preferredHeight != 0.0f || getFlag(PRECISE_Z_POS))
				{
					Coord3D pos = *obj->getPosition();

					// srj sez: if we aren't on the ground, never find the ground layer
					PathfindLayerEnum layerAtDest = obj->getLayer();
					if (layerAtDest == LAYER_GROUND)
						layerAtDest = TheTerrainLogic->getHighestLayerForDestination( &pos );

					Real surfaceHt;
					Coord3D normal;
					const Bool clip = false;	// return the height, even if off the edge of the bridge proper.
					surfaceHt = TheTerrainLogic->getLayerHeight( pos.x, pos.y, layerAtDest, &normal, clip );

					Real preferredHeight = m_preferredHeight + surfaceHt;
					if (getFlag(PRECISE_Z_POS))
						preferredHeight = goalPos.z;

					Real delta = preferredHeight - pos.z;
					delta *= getPreferredHeightDamping();
					preferredHeight = pos.z + delta;

					Real liftToUse = calcLiftToUseAtPt(obj, physics, pos.z, surfaceHt, preferredHeight);

					//DEBUG_LOG(("HandleBZ %d LiftToUse %f",TheGameLogic->getFrame(),liftToUse));
					if (liftToUse != 0.0f)
					{
						Coord3D force;
						force.x = 0.0f;
						force.y = 0.0f;
						force.z = liftToUse * physics->getMass();
						physics->applyMotiveForce(&force);
					}
				}
			}
			break;

		case Z_SURFACE_RELATIVE_HEIGHT:
		case Z_ABSOLUTE_HEIGHT:
			requiresConstantCalling = TRUE;
			{
				if (m_preferredHeight != 0.0f || getFlag(PRECISE_Z_POS))
				{
					Coord3D pos = *obj->getPosition();

					Bool surfaceRel = (m_template->m_behaviorZ == Z_SURFACE_RELATIVE_HEIGHT);
					Real surfaceHt = surfaceRel ? getSurfaceHtAtPt(pos.x, pos.y) : 0.0f;
					Real preferredHeight = m_preferredHeight + (surfaceRel ? surfaceHt : 0);
					if (surfaceRel && isJet(obj))
						preferredHeight = m_preferredHeight + getJetSurfaceHtAhead(physics, pos, surfaceHt);
					if (getFlag(PRECISE_Z_POS))
						preferredHeight = goalPos.z;

					Real delta = preferredHeight - pos.z;
					delta *= getPreferredHeightDamping();
					preferredHeight = pos.z + delta;

					Real liftToUse = calcLiftToUseAtPt(obj, physics, pos.z, surfaceHt, preferredHeight);

					//DEBUG_LOG(("HandleBZ %d LiftToUse %f",TheGameLogic->getFrame(),liftToUse));
					if (liftToUse != 0.0f)
					{
						Coord3D force;
						force.x = 0.0f;
						force.y = 0.0f;
						force.z = liftToUse * physics->getMass();
						physics->applyMotiveForce(&force);
					}
				}
			}
			break;
	}

	return requiresConstantCalling;
}

//-------------------------------------------------------------------------------------------------
void Locomotor::moveTowardsPositionOther(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
	BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	Real maxAcceleration = getMaxAcceleration(bdt);

	// sanity, we cannot use desired speed that is greater than our max speed we are capable of moving at
	Real maxSpeed = getMaxSpeedForCondition(bdt);
	if( desiredSpeed > maxSpeed )
		desiredSpeed = maxSpeed;

	Real goalSpeed = desiredSpeed;
	Real actualSpeed = physics->getForwardSpeed2D();

	// Locomotion for other things, ie don't know what it is jba :)
	//
	// Orient toward goal position
	// exception: if very close (ie, we could get there in 2 frames or less),\
	// and ULTRA_ACCURATE, just slide into place
	//
	const Coord3D* pos =  obj->getPosition();
	Coord3D dirToApplyForce = *obj->getUnitDirectionVector2D();

//DEBUG_ASSERTLOG(!getFlag(ULTRA_ACCURATE),("thresh %f %f (%f %f)",
//fabs(goalPos.y - pos->y),fabs(goalPos.x - pos->x),
//fabs(goalPos.y - pos->y)/goalSpeed,fabs(goalPos.x - pos->x)/goalSpeed));
	if (getFlag(ULTRA_ACCURATE) &&
				WWMath::Fabs(goalPos.y - pos->y) <= goalSpeed * m_template->m_ultraAccurateSlideIntoPlaceFactor &&
				WWMath::Fabs(goalPos.x - pos->x) <= goalSpeed * m_template->m_ultraAccurateSlideIntoPlaceFactor)
	{
		// don't turn, just slide in the right direction
		physics->setTurning(TURN_NONE);
		dirToApplyForce.x = goalPos.x - pos->x;
		dirToApplyForce.y = goalPos.y - pos->y;
		dirToApplyForce.z = 0.0f;
		dirToApplyForce.normalize();
	}
	else
	{
		PhysicsTurningType rotating = rotateTowardsPosition(obj, goalPos);
		physics->setTurning(rotating);
	}

	if (!getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		Real slowDownDist = calcSlowDownDist(actualSpeed, getMinSpeed(), getBraking());
		if (onPathDistToGoal < slowDownDist)
		{
			goalSpeed = getMinSpeed();
		}
	}

	//
	// Maintain goal speed
	//
	Real speedDelta = goalSpeed - actualSpeed;
	if (speedDelta != 0.0f)
	{
		Real mass = physics->getMass();
		Real acceleration = (speedDelta > 0.0f) ? maxAcceleration : -getBraking();
		Real accelForce = mass * acceleration;

		/*
			don't accelerate/brake more than necessary. do a quick calc to
			see how much force we really need to achieve our goal speed...
		*/
		Real maxForceNeeded = mass * speedDelta;
		if (WWMath::Fabs(accelForce) > WWMath::Fabs(maxForceNeeded))
			accelForce = maxForceNeeded;

		Coord3D force;
		force.x = accelForce * dirToApplyForce.x;
		force.y = accelForce * dirToApplyForce.y;
		force.z = 0.0f;

		// apply forces to object
		physics->applyMotiveForce( &force );
	}

}


//-------------------------------------------------------------------------------------------------
/*
	return true if we can maintain the position without being called every frame (eg, we are
	resting on the ground), false if not (eg, we are hovering or circling)
*/
Bool Locomotor::locoUpdate_maintainCurrentPosition(Object* obj)
{
	if (!getFlag(MAINTAIN_POS_IS_VALID))
	{
		m_maintainPos = *obj->getPosition();
		setFlag(MAINTAIN_POS_IS_VALID, true);
	}

	m_donutTimer = TheGameLogic->getFrame()+DONUT_TIME_DELAY_SECONDS*LOGICFRAMES_PER_SECOND;
	setFlag(IS_BRAKING, false);
	// The status goes with the flag, or the next order begins with a slide on top of the drive. A missile keeps its own.
	if (GameRules::has(GameRules::UNIT_MOTION) && !obj->isKindOf(KINDOF_PROJECTILE))
		obj->clearStatus( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_BRAKING ) );
	PhysicsBehavior *physics = obj->getPhysics();
	if (physics == nullptr)
	{
		DEBUG_CRASH(("you can only apply Locomotors to objects with Physics"));
		return TRUE;
	}

#ifdef DEBUG_OBJECT_ID_EXISTS
//	DEBUG_ASSERTLOG(obj->getID() != TheObjectIDToDebug, ("locoUpdate_maintainCurrentPosition %f %f %f, speed %f (%f)",m_maintainPos.x,m_maintainPos.y,m_maintainPos.z,physics->getSpeed(),physics->getForwardSpeed2D()));
#endif

	Bool requiresConstantCalling = TRUE;	// assume the worst.
	switch (m_template->m_appearance)
	{
		case LOCO_THRUST:
			maintainCurrentPositionThrust(obj, physics);
			requiresConstantCalling = TRUE;
			break;
		case LOCO_LEGS_TWO:
		case LOCO_CLIMBER:
			if (GameRules::has(GameRules::UNIT_MOTION))
			{
				physics->setTurning(TURN_NONE);
				requiresConstantCalling = brakeLegs(obj, physics);
				break;
			}
			maintainCurrentPositionLegs(obj, physics);
			requiresConstantCalling = FALSE;
			break;
		case LOCO_WHEELS_FOUR:
		case LOCO_MOTORCYCLE:
			if (isTaxiingJet(obj))
			{
				requiresConstantCalling = maintainCurrentPositionTaxi(obj, physics);
				break;
			}
			maintainCurrentPositionWheels(obj, physics);
			requiresConstantCalling = FALSE;
			break;
		case LOCO_TREADS:
			maintainCurrentPositionTreads(obj, physics);
			requiresConstantCalling = FALSE;
			break;
		case LOCO_HOVER:
			maintainCurrentPositionHover(obj, physics);
			requiresConstantCalling = TRUE;
			break;
		case LOCO_WINGS:
			maintainCurrentPositionWings(obj, physics);
			requiresConstantCalling = TRUE;
			break;
		case LOCO_OTHER:
		default:
			maintainCurrentPositionOther(obj, physics);
			requiresConstantCalling = TRUE;
			break;
	}

	// but we do need to do this even if not moving, for hovering/Thrusting things.
	if (handleBehaviorZ(obj, physics, m_maintainPos))
		requiresConstantCalling = TRUE;

	return requiresConstantCalling;
}

//-------------------------------------------------------------------------------------------------
void Locomotor::maintainCurrentPositionThrust(Object* obj, PhysicsBehavior *physics)
{
	DEBUG_ASSERTCRASH(getFlag(MAINTAIN_POS_IS_VALID), ("invalid maintain pos"));
	/// @todo srj -- should these also use the "circling radius" stuff, like wings?
	moveTowardsPositionThrust(obj, physics, m_maintainPos, 0, getMinSpeed());
}

//-------------------------------------------------------------------------------------------------
void Locomotor::maintainCurrentPositionWings(Object* obj, PhysicsBehavior *physics)
{
	DEBUG_ASSERTCRASH(getFlag(MAINTAIN_POS_IS_VALID), ("invalid maintain pos"));
	physics->setTurning(TURN_NONE);
	if (physics->isMotive() && obj->isAboveTerrain() && isJet(obj))
	{
		maintainCurrentPositionJet(obj, physics);
	}
	else if (physics->isMotive() && obj->isAboveTerrain())	// no need to stop something that isn't moving (or is just sitting on the ground)
	{

			// aim for the spot on the opposite side of the circle.
		BodyDamageType bdt = obj->getBodyModule()->getDamageState();
		Real turnRadius = m_template->m_circlingRadius;
		if (turnRadius == 0.0f)
			turnRadius = calcMinTurnRadius(bdt, nullptr);

		// find the direction towards our "maintain pos"
		const Coord3D* pos = obj->getPosition();
		Real dx = m_maintainPos.x - pos->x;
		Real dy = m_maintainPos.y - pos->y;
		Real angleTowardMaintainPos =
				(isNearlyZero(dx) && isNearlyZero(dy)) ?
				obj->getOrientation() :
				WWMath::Atan2(dy, dx);

		Real aimDir = (PI - PI/8);
		if (turnRadius < 0)
		{
			turnRadius = -turnRadius;
			aimDir = -aimDir;
		}
		angleTowardMaintainPos += aimDir;

		// project a spot "radius" dist away from it, in that dir
		Coord3D desiredPos = m_maintainPos;
		desiredPos.x += Cos(angleTowardMaintainPos) * turnRadius;
		desiredPos.y += Sin(angleTowardMaintainPos) * turnRadius;
		moveTowardsPositionWings(obj, physics, desiredPos, 0, getMinSpeed());
	}
}

//-------------------------------------------------------------------------------------------------
void Locomotor::maintainCurrentPositionHover(Object* obj, PhysicsBehavior *physics)
{
	physics->setTurning(TURN_NONE);
	if (isHelicopter(obj))
	{
		physics->setTurning(turnNose(obj, nullptr, 1.0f));
		if (physics->isMotive())
			steerHelicopter(obj, physics, 0.0f, 0.0f);
		return;
	}
	if (physics->isMotive())	// no need to stop something that isn't moving.
	{
		DEBUG_ASSERTCRASH(m_template->m_minSpeed == 0.0f, ("HOVER should always have zero minSpeeds (otherwise, they WING)"));

		BodyDamageType bdt = obj->getBodyModule()->getDamageState();
		Real maxAcceleration = getMaxAcceleration(bdt);
		Real actualSpeed = physics->getForwardSpeed2D();
		//
		// Stop
		//
		Real minSpeed = max( 1.0E-10f, getMinSpeed() );
		Real speedDelta = minSpeed - actualSpeed;
		if (WWMath::Fabs(speedDelta) > minSpeed)
		{
			Real mass = physics->getMass();
			Real acceleration = (speedDelta > 0.0f) ? maxAcceleration : -getBraking();
			Real accelForce = mass * acceleration;

			/*
				don't accelerate/brake more than necessary. do a quick calc to
				see how much force we really need to achieve our goal speed...
			*/
			Real maxForceNeeded = mass * speedDelta;
			if (WWMath::Fabs(accelForce) > WWMath::Fabs(maxForceNeeded))
				accelForce = maxForceNeeded;

			const Coord3D *dir = obj->getUnitDirectionVector2D();

			Coord3D force;
			force.x = accelForce * dir->x;
			force.y = accelForce * dir->y;
			force.z = 0.0f;

			// apply forces to object
			physics->applyMotiveForce( &force );
		}
	}

}

//-------------------------------------------------------------------------------------------------
void Locomotor::maintainCurrentPositionOther(Object* obj, PhysicsBehavior *physics)
{

	physics->setTurning(TURN_NONE);
	if (physics->isMotive())	// no need to stop something that isn't moving.
	{
		physics->scrubVelocity2D(0); // stop.
	}

}

//-------------------------------------------------------------------------------------------------
// TheSuperHackers @feature tedovichka 30/12/2026 The motion of Zero Hour Reforged by Olcay Seygan, for the rule UnitMotion
// (GameRules.h): soldiers, helicopters, jets and taxiing jets ease into turns, starts and stops. The rates and times are that
// mod's, so that its units move here as they do there. Tanks, cars and bikes keep the drives above, with its turn rates, its
// roads and its speed through turns. All speeds are per logic frame.
//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------
Bool Locomotor::isGroundDrive(const Object* obj) const
{
	const LocomotorAppearance appearance = m_template->m_appearance;
	return GameRules::has(GameRules::UNIT_MOTION)
		&& (appearance == LOCO_TREADS || appearance == LOCO_WHEELS_FOUR || appearance == LOCO_MOTORCYCLE)
		&& !obj->isKindOf(KINDOF_AIRCRAFT);
}

//-------------------------------------------------------------------------------------------------
Bool Locomotor::isHelicopter(const Object* obj) const
{
	return GameRules::has(GameRules::UNIT_MOTION)
		&& m_template->m_appearance == LOCO_HOVER
		&& BitIsSet(m_template->m_surfaces, LOCOMOTORSURFACE_AIR)
		&& obj->isKindOf(KINDOF_AIRCRAFT)
		&& !obj->isEffectivelyDead();
}

//-------------------------------------------------------------------------------------------------
Bool Locomotor::isJet(const Object* obj) const
{
	if (!GameRules::has(GameRules::UNIT_MOTION) || m_template->m_appearance != LOCO_WINGS)
		return FALSE;
	const AIUpdateInterface *ai = obj->getAI();
	return obj->isKindOf(KINDOF_AIRCRAFT) && !obj->isEffectivelyDead() && ai != nullptr && ai->getJetAIUpdate() != nullptr;
}

//-------------------------------------------------------------------------------------------------
Bool Locomotor::isTaxiingJet(const Object* obj) const
{
	return GameRules::has(GameRules::UNIT_MOTION) && m_template->m_appearance == LOCO_WHEELS_FOUR && obj->isKindOf(KINDOF_AIRCRAFT);
}

//-------------------------------------------------------------------------------------------------
/**
	Moves the turn rate towards the one that closes a heading error, by at most yawAccel a frame: as fast as maxRate allows, and
	still slow enough to wind down onto the heading. The result is the turn of this frame.
*/
Real Locomotor::easeYaw(Real error, Real maxRate, Real yawAccel)
{
	const Real rate = min(min(WWMath::Sqrt(2.0f * yawAccel * WWMath::Fabs(error)), maxRate), WWMath::Fabs(error));
	const Real change = (error < 0.0f ? -rate : rate) - m_yawRate;
	m_yawRate += clamp(-yawAccel, change, yawAccel);
	return m_yawRate;
}

//-------------------------------------------------------------------------------------------------
/// Turns by a given amount about the pivot of rotateObjAroundLocoPivot, and about the middle in a slide onto the goal.
void Locomotor::turnObjAroundLocoPivot(Object* obj, Real amount)
{
	const Real offset = getFlag(IS_BRAKING) ? 0.0f : getTurnPivotOffset();
	if (offset == 0.0f)
	{
		obj->setOrientation(normalizeAngle(obj->getOrientation() + amount));
		return;
	}

	const Real pivotDist = offset * obj->getGeometryInfo().getBoundingCircleRadius();
	const Coord3D *dir = obj->getUnitDirectionVector2D();
	const Real pivotX = obj->getPosition()->x + dir->x * pivotDist;
	const Real pivotY = obj->getPosition()->y + dir->y * pivotDist;

	Matrix3D mtx;
	Matrix3D tmp(1);
	tmp.Translate(pivotX, pivotY, 0);
	tmp.In_Place_Pre_Rotate_Z(amount);
	tmp.Translate(-pivotX, -pivotY, 0);
	mtx.mul(tmp, *obj->getTransformMatrix());
	obj->setTransformMatrix(&mtx);
}

//-------------------------------------------------------------------------------------------------
/**
	Turns by yaw and carries the speed along the nose round with it: feet and tyres grip. The velocity itself is turned, since
	a force would come after the sideways friction and be counted as speed in the next turn.
*/
void Locomotor::turnWithVelocity(Object* obj, PhysicsBehavior *physics, Real yaw)
{
	if (yaw == 0.0f)
	{
		physics->setTurning(TURN_NONE);
		return;
	}
	const Coord3D before = *obj->getUnitDirectionVector2D();
	turnObjAroundLocoPivot(obj, yaw);
	Coord3D change = PhysicsBehavior::calcTurnedVelocity(*physics->getVelocity(), before, *obj->getUnitDirectionVector2D());
	change.sub(*physics->getVelocity());
	physics->addVelocityTo(&change);
	Coord3D none;
	none.zero();
	physics->applyMotiveForce(&none);	// also makes physics forget the speed that it had worked out
	physics->setTurning(yaw > 0.0f ? TURN_POSITIVE : TURN_NEGATIVE);
}

//-------------------------------------------------------------------------------------------------
// Soldiers
//-------------------------------------------------------------------------------------------------
static const Real LEGS_YAW_EASE_FRAMES = 2.0f;	///< Frames for a turn on the move to wind up to the turn rate, or back down
static const Real LEGS_STOP_FRAMES = 3.0f;			///< A soldier stops from top speed in this many frames, whatever his braking

Real Locomotor::getLegsStopDecel(const Object* obj) const
{
	return max(getMaxSpeedForCondition(obj->getBodyModule()->getDamageState()) / LEGS_STOP_FRAMES, getBraking());
}

//-------------------------------------------------------------------------------------------------
/// Takes some of the walk off, along whatever line it is on. TRUE while some is left.
Bool Locomotor::brakeLegs(Object* obj, PhysicsBehavior *physics)
{
	m_yawRate = 0.0f;
	if (!physics->isMotive())
		return FALSE;
	const Coord3D *vel = physics->getVelocity();
	const Real speed = WWMath::Sqrt(sqr(vel->x) + sqr(vel->y)) - getLegsStopDecel(obj);
	physics->scrubVelocity2D(max(speed, 0.0f));
	return speed > 0.0f;
}

//-------------------------------------------------------------------------------------------------
/// The turn winds up and down, the walk goes round with the nose, and the speed follows the cosine of what is left to turn.
void Locomotor::moveTowardsPositionEasedLegs(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
	const Coord3D *pos = obj->getPosition();
	if (getIsDownhillOnly() && pos->z < goalPos.z)
		return;

	const BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Real maxAcceleration = getMaxAcceleration(bdt);
	desiredSpeed = min(desiredSpeed, getMaxSpeedForCondition(bdt));

	const Real dx = goalPos.x - pos->x;
	const Real dy = goalPos.y - pos->y;
	const Real actualSpeed = physics->getForwardSpeed2D();
	Real desiredAngle = WWMath::Atan2(dy, dx);

	if (m_template->m_wanderWidthFactor != 0.0f)
	{
		// The wander of moveTowardsPositionLegs.
		const Real angleLimit = PI/8 * m_template->m_wanderWidthFactor;
		if (getFlag(OFFSET_INCREASING))
		{
			m_angleOffset += m_offsetIncrement*actualSpeed;
			if (m_angleOffset > angleLimit)
				setFlag(OFFSET_INCREASING, false);
		}
		else
		{
			m_angleOffset -= m_offsetIncrement*actualSpeed;
			if (m_angleOffset < -angleLimit)
				setFlag(OFFSET_INCREASING, true);
		}
		desiredAngle = normalizeAngle(desiredAngle+m_angleOffset);
	}

	// Right on the goal its bearing is rounding noise.
	const Bool onGoal = WWMath::Fabs(dx) < 0.1f && WWMath::Fabs(dy) < 0.1f;
	const Real relAngle = onGoal ? 0.0f : stdAngleDiff(desiredAngle, obj->getOrientation());
	const Real turnRate = getMaxTurnRate(bdt);
	turnWithVelocity(obj, physics, easeYaw(relAngle, turnRate, turnRate / LEGS_YAW_EASE_FRAMES));

	Real goalSpeed = max(desiredSpeed * Cos(relAngle), 0.0f);
	const Real stopDecel = getLegsStopDecel(obj);
	if (!getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
		goalSpeed = min(goalSpeed, WWMath::Sqrt(2.0f * stopDecel * onPathDistToGoal));
	goalSpeed = max(goalSpeed, getMinSpeed());

	const Real speedDelta = goalSpeed - actualSpeed;
	if (speedDelta != 0.0f)
	{
		const Real force = physics->getMass() * clamp(-stopDecel, speedDelta, maxAcceleration);
		const Coord3D *dir = obj->getUnitDirectionVector2D();
		Coord3D push;
		push.x = force * dir->x;
		push.y = force * dir->y;
		push.z = 0.0f;
		physics->applyMotiveForce(&push);
	}
}

//-------------------------------------------------------------------------------------------------
// Helicopters
//-------------------------------------------------------------------------------------------------
static const Real HELICOPTER_STOP_EASE_FRAMES = 6.0f;		///< The braking of a planned stop fades out over about this many frames
static const Real HELICOPTER_YAW_EASE_FRAMES = 10.0f;		///< Frames for the nose to wind up to the turn rate, or back down
static const Real HELICOPTER_ACCEL_EASE_FRAMES = 5.0f;	///< Frames for the pull to build up from nothing to all of it
static const Real HELICOPTER_VELOCITY_FRAMES = 4.0f;		///< An error of the velocity is asked back over about this many frames
/// A stop is planned this many frames of travel early, for the braking to build up in
static const Real HELICOPTER_STOP_LEAD_FRAMES = HELICOPTER_ACCEL_EASE_FRAMES * 0.5f + HELICOPTER_VELOCITY_FRAMES;

/**
	Swings the nose towards a point, or lets the swing die away without one: the turn winds up to rateShare of the turn rate and
	winds down onto the heading. A taxiing jet on its parking spot turns this way as well.
*/
PhysicsTurningType Locomotor::turnNose(Object* obj, const Coord3D *toward, Real rateShare)
{
	const Real turnRate = getMaxTurnRate(obj->getBodyModule()->getDamageState());
	const Real angle = obj->getOrientation();
	Real error = 0.0f;
	if (toward != nullptr)
		error = stdAngleDiff(WWMath::Atan2(toward->y - obj->getPosition()->y, toward->x - obj->getPosition()->x), angle);

	if (easeYaw(error, turnRate * rateShare, turnRate / HELICOPTER_YAW_EASE_FRAMES) == 0.0f)
		return TURN_NONE;
	obj->setOrientation(normalizeAngle(angle + m_yawRate));
	return m_yawRate > 0.0f ? TURN_POSITIVE : TURN_NEGATIVE;
}

//-------------------------------------------------------------------------------------------------
/**
	Eases the 2D velocity of a helicopter towards the wanted one. The pull is no harder than its acceleration, or its braking
	while that slows it, and no harder than it can wind down from in the error that is left; and it changes by a share of the
	acceleration a frame, so that a start, a stop or a change of direction builds up and dies away.
*/
void Locomotor::steerHelicopter(Object* obj, PhysicsBehavior *physics, Real wantX, Real wantY)
{
	const Real maxAccel = getMaxAcceleration(obj->getBodyModule()->getDamageState());
	const Real jerk = maxAccel / HELICOPTER_ACCEL_EASE_FRAMES;
	const Coord3D *vel = physics->getVelocity();

	const Real errX = wantX - vel->x;
	const Real errY = wantY - vel->y;
	Real ax = errX / HELICOPTER_VELOCITY_FRAMES;
	Real ay = errY / HELICOPTER_VELOCITY_FRAMES;
	const Real ask = WWMath::Sqrt(ax*ax + ay*ay);
	const Real unwind = WWMath::Sqrt(2.0f * jerk * WWMath::Sqrt(errX*errX + errY*errY));
	const Real limit = min((ax * vel->x + ay * vel->y < 0.0f) ? getBraking() : maxAccel, unwind);
	if (ask > limit)
	{
		ax *= limit / ask;
		ay *= limit / ask;
	}

	Real changeX = ax - m_driveAccelX;
	Real changeY = ay - m_driveAccelY;
	const Real change = WWMath::Sqrt(changeX*changeX + changeY*changeY);
	if (change > jerk)
	{
		changeX *= jerk / change;
		changeY *= jerk / change;
	}
	m_driveAccelX += changeX;
	m_driveAccelY += changeY;
	if (m_driveAccelX == 0.0f && m_driveAccelY == 0.0f)
		return;

	Coord3D force;
	force.x = physics->getMass() * m_driveAccelX;
	force.y = physics->getMass() * m_driveAccelY;
	force.z = 0.0f;
	physics->applyMotiveForce(&force);
}

//-------------------------------------------------------------------------------------------------
/**
	A helicopter flies towards its goal at the speed from which it can still stop there, whichever way it faces. Its nose is on
	the target when its gun shoots along it, and turns into the flight otherwise, except for a short hop, and for a fight with a
	gun that reaches its target anyway unless the goal is far.
*/
void Locomotor::moveTowardsPositionHelicopter(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed, const MoveOptions& options)
{
	const Real HOP_DIST = 40.0f;
	const Real FIGHTING_TURN_SECONDS = 3.0f;
	const Real FIGHTING_TURN_MIN_DIST = 400.0f;
	const Real TOO_CLOSE_TO_AIM = 1.0f;
	const Real TURN_SHARE_FROM_HOVER = 0.5f;	// the turn into the flight gets faster with the flight

	const BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Real maxSpeed = getMaxSpeedForCondition(bdt);
	desiredSpeed = min(desiredSpeed, maxSpeed);

	const Coord3D *pos = obj->getPosition();
	const Coord3D *vel = physics->getVelocity();
	const Real speed = WWMath::Sqrt(sqr(vel->x) + sqr(vel->y));
	const Real dx = goalPos.x - pos->x;
	const Real dy = goalPos.y - pos->y;

	const Coord3D *noseToward = nullptr;
	Real rateShare = 1.0f;
	if (options.faceTarget != nullptr)
	{
		if (WWMath::Fabs(options.faceTarget->x - pos->x) > TOO_CLOSE_TO_AIM || WWMath::Fabs(options.faceTarget->y - pos->y) > TOO_CLOSE_TO_AIM)
			noseToward = options.faceTarget;
	}
	else
	{
		Bool turnsIntoFlight;
		if (options.fighting)
			turnsIntoFlight = onPathDistToGoal > maxSpeed * LOGICFRAMES_PER_SECOND * FIGHTING_TURN_SECONDS && onPathDistToGoal > FIGHTING_TURN_MIN_DIST;
		else	// a turn that has begun goes on until it is over the goal
			turnsIntoFlight = onPathDistToGoal > HOP_DIST
				|| (m_yawRate != 0.0f && (WWMath::Fabs(dx) > TOO_CLOSE_TO_AIM || WWMath::Fabs(dy) > TOO_CLOSE_TO_AIM));
		if (turnsIntoFlight)
		{
			noseToward = &goalPos;
			if (speed < maxSpeed)
				rateShare = TURN_SHARE_FROM_HOVER + (1.0f - TURN_SHARE_FROM_HOVER) * speed / maxSpeed;
		}
	}
	physics->setTurning(turnNose(obj, noseToward, rateShare));

	Real goalSpeed = desiredSpeed;
	if (!getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		const Real distLeft = max(onPathDistToGoal - speed * HELICOPTER_STOP_LEAD_FRAMES, 0.0f);
		const Real decel = min(2.0f * getMaxAcceleration(bdt), getBraking());
		const Real ease = decel * HELICOPTER_STOP_EASE_FRAMES;
		goalSpeed = min(goalSpeed, (Real)WWMath::Sqrt(2.0f * decel * distLeft + ease * ease) - ease);
	}

	const Real dist = WWMath::Sqrt(dx*dx + dy*dy);
	if (dist > 0.001f)
		steerHelicopter(obj, physics, dx * goalSpeed / dist, dy * goalSpeed / dist);
	else
		steerHelicopter(obj, physics, 0.0f, 0.0f);
}

//-------------------------------------------------------------------------------------------------
// Jets in the air
//-------------------------------------------------------------------------------------------------
static const Real JET_BANK_EASE_SECONDS = 0.25f;			///< From level wings to the full bank
static const Real JET_AIRBRAKE_SHARE = 0.25f;					///< A jet slows at this share of its acceleration, or its braking if that is more
static const Real JET_ORBIT_CORRECTION = PI / 3.0f;		///< In a circle, a radius off it heads this far in from the tangent
static const Real JET_TERRAIN_LOOKAHEAD_SECONDS = 2.0f;	///< It climbs for the highest ground on its way for this long
static const Int JET_TERRAIN_SAMPLES = 8;

Real Locomotor::getJetTurnRate(BodyDamageType condition) const
{
	const Bool healthy = IS_CONDITION_BETTER(condition, TheGlobalData->m_movementPenaltyDamageState);
	return min(healthy ? m_template->m_maxTurnRate : m_template->m_maxTurnRateDamaged, m_maxTurnRate);
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getJetCornerSpeed(BodyDamageType condition) const
{
	const Bool healthy = IS_CONDITION_BETTER(condition, TheGlobalData->m_movementPenaltyDamageState);
	return 0.5f * (healthy ? m_template->m_maxSpeed : m_template->m_maxSpeedDamaged);
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getJetBraking(BodyDamageType condition) const
{
	return max(getMaxAcceleration(condition) * JET_AIRBRAKE_SHARE, getBraking());
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getJetSurfaceHtAhead(const PhysicsBehavior *physics, const Coord3D& pos, Real surfaceHtHere)
{
	const Real framesASample = JET_TERRAIN_LOOKAHEAD_SECONDS * LOGICFRAMES_PER_SECOND / JET_TERRAIN_SAMPLES;
	const Coord3D *vel = physics->getVelocity();
	Real highest = surfaceHtHere;
	for (Int sample = 1; sample <= JET_TERRAIN_SAMPLES; ++sample)
		highest = max(highest, getSurfaceHtAtPt(pos.x + vel->x * framesASample * sample, pos.y + vel->y * framesASample * sample));
	return highest;
}

//-------------------------------------------------------------------------------------------------
/// One frame of flight: the nose turns towards a heading, eased, and the whole 2D velocity goes with it at a speed eased towards goalSpeed.
void Locomotor::flyJet(Object* obj, PhysicsBehavior *physics, Real headingError, Real goalSpeed)
{
	const BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Coord3D *vel = physics->getVelocity();
	const Real speed = WWMath::Sqrt(sqr(vel->x) + sqr(vel->y));
	const Real maxRate = getJetTurnRate(bdt);

	const Real rate = easeYaw(headingError, maxRate, maxRate / (JET_BANK_EASE_SECONDS * LOGICFRAMES_PER_SECOND));
	if (rate != 0.0f)
		obj->setOrientation(normalizeAngle(obj->getOrientation() + rate));
	physics->setTurning(rate == 0.0f ? TURN_NONE : rate > 0.0f ? TURN_POSITIVE : TURN_NEGATIVE);

	Real newSpeed;
	if (goalSpeed > speed)
	{
		newSpeed = min(speed + getMaxAcceleration(bdt), goalSpeed);
	}
	else
	{
		// Above the top speed of this locomotor it coasts down from a faster one, like an Aurora after its supersonic run.
		const Bool healthy = IS_CONDITION_BETTER(bdt, TheGlobalData->m_movementPenaltyDamageState);
		const Bool coasts = speed > (healthy ? m_template->getActualMaxSpeed() : m_template->getActualMaxSpeedDamaged());
		Real braking = coasts ? getBraking() : getJetBraking(bdt);
		// Its landing asks for precision: with flaps and airbrakes it slows as fast as it speeds up.
		if (getFlag(ULTRA_ACCURATE))
			braking = max(braking, getMaxAcceleration(bdt));
		newSpeed = max(speed - braking, goalSpeed);
	}

	const Coord3D *dir = obj->getUnitDirectionVector2D();
	Coord3D force;
	force.x = physics->getMass() * (dir->x * newSpeed - vel->x);
	force.y = physics->getMass() * (dir->y * newSpeed - vel->y);
	force.z = 0.0f;
	physics->applyMotiveForce(&force);
}

//-------------------------------------------------------------------------------------------------
/// A goal within the circle of its turn cannot be reached by turning, so that the jet flies on until it is outside and then comes round.
void Locomotor::moveTowardsPositionJet(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed)
{
	const BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Coord3D *pos = obj->getPosition();
	const Real dx = goalPos.x - pos->x;
	const Real dy = goalPos.y - pos->y;
	Real error = 0.0f;
	if (WWMath::Fabs(dx) > 0.1f || WWMath::Fabs(dy) > 0.1f)
		error = stdAngleDiff(WWMath::Atan2(dy, dx), obj->getOrientation());

	const Coord3D *vel = physics->getVelocity();
	const Real speed = WWMath::Sqrt(sqr(vel->x) + sqr(vel->y));
	const Real maxRate = getJetTurnRate(bdt);
	if (error != 0.0f && maxRate > 0.0f)
	{
		const Real radius = speed / maxRate;
		const Real side = error > 0.0f ? radius : -radius;
		const Coord3D *dir = obj->getUnitDirectionVector2D();
		if (sqr(dx + dir->y * side) + sqr(dy - dir->x * side) < sqr(radius))
			error = 0.0f;
	}

	Real goalSpeed = min(desiredSpeed, getMaxSpeedForCondition(bdt));
	// The goal of an attack run is a target and no place to arrive at.
	if (!getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST) && !obj->testStatus(OBJECT_STATUS_IS_ATTACKING)
			&& onPathDistToGoal < calcSlowDownDist(speed, getMinSpeed(), getJetBraking(bdt)))
		goalSpeed = min(goalSpeed, getMinSpeed());

	flyJet(obj, physics, error, goalSpeed);
}

//-------------------------------------------------------------------------------------------------
/// A true circle: it steers for the tangent and some way in or out, so that it banks once and holds the bank.
void Locomotor::maintainCurrentPositionJet(Object* obj, PhysicsBehavior *physics)
{
	Real radius = m_template->m_circlingRadius;
	if (radius == 0.0f)
		radius = calcMinTurnRadius(obj->getBodyModule()->getDamageState(), nullptr);
	const Real side = radius > 0.0f ? -1.0f : 1.0f;	// a positive radius circles clockwise
	radius = WWMath::Fabs(radius);

	const Real dx = obj->getPosition()->x - m_maintainPos.x;
	const Real dy = obj->getPosition()->y - m_maintainPos.y;
	const Real dist = WWMath::Sqrt(dx*dx + dy*dy);
	Real error = 0.0f;
	if (dist > 1.0f && radius > 0.0f)
	{
		const Real off = clamp(-1.0f, (dist - radius) / radius, 1.0f);
		error = stdAngleDiff(WWMath::Atan2(dy, dx) + side * (PI / 2.0f + JET_ORBIT_CORRECTION * off), obj->getOrientation());
	}
	flyJet(obj, physics, error, getMinSpeed());
}

//-------------------------------------------------------------------------------------------------
// Jets on their wheels
//-------------------------------------------------------------------------------------------------
static const Real TAXI_ACCEL_EASE_FRAMES = 6.0f;			///< Frames for the pull along the nose to build up to all of it
static const Real TAXI_BRAKE_EASE_FRAMES = 3.0f;			///< The same for braking
static const Real TAXI_VELOCITY_FRAMES = 4.0f;				///< An error of the speed is asked back over about this many frames
static const Real TAXI_STOP_EASE_FRAMES = 4.0f;				///< The braking of a planned stop fades out over about this many frames
static const Real TAXI_STOP_LEAD_FRAMES = TAXI_BRAKE_EASE_FRAMES + TAXI_VELOCITY_FRAMES;	///< A stop or corner is planned this early
static const Real TAXI_PLAN_DECEL_SHARE = 0.85f;			///< A planned stop brakes this much less hard than the jet can
static const Real TAXI_TRAFFIC_BRAKE = 2.0f;					///< And braking for traffic so many times harder
static const Real TAXI_STOP_SECONDS = 0.8f;						///< It stops from top speed in no more than this, whatever its braking
static const Real TAXI_YAW_EASE_FRAMES = 6.0f;				///< Frames for a turn to wind up to the turn rate, or back down
static const Real TAXI_BEND_COS = 0.985f;							///< A gentler bend than 10 degrees is driven at full speed
static const Real TAXI_CORNER_GRIP = 0.5f;						///< The share of its braking that the tyres hold sideways
static const Real TAXI_RADIUS_BODY_LENGTHS = 0.75f;		///< The circle of its nose wheel
static const Real TAXI_TIGHT_RADIUS_BODY_LENGTHS = 0.3f;	///< And the one of a crawl, for a goal within that circle

Real Locomotor::getTaxiTurnRadius(const Object* obj) const
{
	return TAXI_RADIUS_BODY_LENGTHS * 2.0f * obj->getGeometryInfo().getMajorRadius();
}

//-------------------------------------------------------------------------------------------------
Real Locomotor::getTaxiStopDecel(BodyDamageType condition) const
{
	return max(getMaxSpeedForCondition(condition) / (TAXI_STOP_SECONDS * LOGICFRAMES_PER_SECOND), getBraking());
}

//-------------------------------------------------------------------------------------------------
/// Eases the speed along the nose towards the wanted one. What a bump added since the last frame is taken back out at once.
void Locomotor::driveTaxi(Object* obj, PhysicsBehavior *physics, Real wantSpeed, Real accel, Real decel)
{
	Real speed = physics->getForwardSpeed2D();
	const UnsignedInt now = TheGameLogic->getFrame();
	Real shove = 0.0f;
	if (m_driveFrame + 1 == now)
	{
		shove = speed - m_driveSpeed;
		speed = m_driveSpeed;
	}
	const Real wanted = (wantSpeed - speed) / TAXI_VELOCITY_FRAMES;
	const Bool slowing = (speed > 0.0f && wanted < 0.0f) || (speed < 0.0f && wanted > 0.0f);
	const Real limit = slowing ? decel : accel;
	const Real jerk = slowing ? decel / TAXI_BRAKE_EASE_FRAMES : accel / TAXI_ACCEL_EASE_FRAMES;
	m_driveAccelX += clamp(-jerk, clamp(-limit, wanted, limit) - m_driveAccelX, jerk);

	const Real next = speed + m_driveAccelX;
	if ((speed >= 0.0f && next < 0.0f) || (speed <= 0.0f && wantSpeed <= 0.0f && next > 0.0f))
		m_driveAccelX = -speed;	// it never rolls through a stop
	m_driveSpeed = speed + m_driveAccelX;
	m_driveFrame = now;
	if (m_driveAccelX == shove)
		return;

	const Coord3D *dir = obj->getUnitDirectionVector2D();
	const Real pull = physics->getMass() * (m_driveAccelX - shove);
	Coord3D force;
	force.x = pull * dir->x;
	force.y = pull * dir->y;
	force.z = 0.0f;
	physics->applyMotiveForce(&force);
}

//-------------------------------------------------------------------------------------------------
/**
	The jet rolls along an arc of its nose wheel and slows for the turn it is in, for the next corner and for the end of the
	route. A goal that this arc cannot reach is reached in a crawl round a much tighter one.
*/
void Locomotor::moveTowardsPositionTaxi(Object* obj, PhysicsBehavior *physics, const Coord3D& goalPos, Real onPathDistToGoal, Real desiredSpeed, const MoveOptions& options)
{
	const BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	const Real maxSpeed = getMaxSpeedForCondition(bdt);
	desiredSpeed = min(desiredSpeed, maxSpeed);
	const Real turnRate = getMaxTurnRate(bdt);
	const Real decel = getTaxiStopDecel(bdt);
	const Real planDecel = decel * TAXI_PLAN_DECEL_SHARE;
	const Real absSpeed = WWMath::Fabs(physics->getForwardSpeed2D());

	// The goal against the nose: the cosine ahead, the sine to the left. Right on it the bearing is rounding noise.
	const Coord3D *pos = obj->getPosition();
	const Coord3D *dir = obj->getUnitDirectionVector2D();
	const Real dx = goalPos.x - pos->x;
	const Real dy = goalPos.y - pos->y;
	const Real dist = WWMath::Sqrt(dx*dx + dy*dy);
	const Bool hasBearing = dist > 0.1f;
	const Real goalCos = hasBearing ? (dx * dir->x + dy * dir->y) / dist : 1.0f;
	const Real goalSin = hasBearing ? (dir->x * dy - dir->y * dx) / dist : 0.0f;

	// Out of reach are the points within the circle beside it and those close behind it.
	const Real radius = getTaxiTurnRadius(obj);
	const Real side = goalSin < 0.0f ? -radius : radius;
	const Bool tight = sqr(dx + dir->y * side) + sqr(dy - dir->x * side) < sqr(radius)
		|| (goalCos < 0.0f && onPathDistToGoal < 2.0f * radius);

	const Real arc = tight ? radius * TAXI_TIGHT_RADIUS_BODY_LENGTHS / TAXI_RADIUS_BODY_LENGTHS : radius;
	const Real error = hasBearing ? (Real)WWMath::Atan2(goalSin, goalCos) : 0.0f;
	turnWithVelocity(obj, physics, easeYaw(error, min(absSpeed / arc, turnRate), turnRate / TAXI_YAW_EASE_FRAMES));

	const Real cornerSpeed = WWMath::Sqrt(TAXI_CORNER_GRIP * decel * radius);
	const Real cornerShare = cornerSpeed < maxSpeed ? cornerSpeed / maxSpeed : 1.0f;
	Real speed = desiredSpeed;
	if (tight)
	{
		speed = min(speed, min(max(getMinTurnSpeed(), maxSpeed / 4.0f), maxSpeed));
	}
	else
	{
		speed *= cornerShare + (1.0f - cornerShare) * max(goalCos, 0.0f);
		if (WWMath::Fabs(goalSin) > 0.01f)
			speed = min(speed, turnRate * dist / (2.0f * (Real)WWMath::Fabs(goalSin)));
	}
	if (options.bendDist > 0.0f && options.bendCos < TAXI_BEND_COS)
	{
		const Real bendSpeed = maxSpeed * (cornerShare + (1.0f - cornerShare) * max(options.bendCos, 0.0f));
		const Real left = max(options.bendDist - absSpeed * TAXI_STOP_LEAD_FRAMES, 0.0f);
		speed = min(speed, (Real)WWMath::Sqrt(bendSpeed * bendSpeed + 2.0f * planDecel * left));
	}
	if (!getFlag(NO_SLOW_DOWN_AS_APPROACHING_DEST))
	{
		const Real left = max(onPathDistToGoal - absSpeed * TAXI_STOP_LEAD_FRAMES, 0.0f);
		const Real ease = planDecel * TAXI_STOP_EASE_FRAMES;
		speed = min(speed, (Real)WWMath::Sqrt(2.0f * planDecel * left + ease * ease) - ease);
	}
	driveTaxi(obj, physics, speed, getMaxAcceleration(bdt), desiredSpeed < absSpeed ? decel * TAXI_TRAFFIC_BRAKE : decel);

	// The last cell is a slide onto the goal, and so is the end of a jet that still circles it after a while.
	Bool slides = onPathDistToGoal < PATHFIND_CELL_SIZE_F;
	if (onPathDistToGoal > DONUT_DISTANCE)
		m_donutTimer = TheGameLogic->getFrame()+DONUT_TIME_DELAY_SECONDS*LOGICFRAMES_PER_SECOND;
	else if (m_donutTimer < TheGameLogic->getFrame())
		slides = TRUE;
	setFlag(IS_BRAKING, slides);
}

//-------------------------------------------------------------------------------------------------
/// Brakes to a stop and lets the turn wind down. TRUE while it still moves.
Bool Locomotor::maintainCurrentPositionTaxi(Object* obj, PhysicsBehavior *physics)
{
	const BodyDamageType bdt = obj->getBodyModule()->getDamageState();
	turnWithVelocity(obj, physics, easeYaw(0.0f, 0.0f, getMaxTurnRate(bdt) / TAXI_YAW_EASE_FRAMES));
	if (physics->getForwardSpeed2D() == 0.0f)
	{
		m_driveAccelX = 0.0f;
		return m_yawRate != 0.0f;
	}
	driveTaxi(obj, physics, 0.0f, getMaxAcceleration(bdt), getTaxiStopDecel(bdt));
	return TRUE;
}


//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------

//-------------------------------------------------------------------------------------------------
LocomotorSet::LocomotorSet()
{
	m_locomotors.clear();
	m_validLocomotorSurfaces = 0;
	m_downhillOnly = FALSE;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	rebuildSurfaceTable();
#endif

}

//-------------------------------------------------------------------------------------------------
LocomotorSet::LocomotorSet(const LocomotorSet& that)
{
	DEBUG_CRASH(("unimplemented"));
}

//-------------------------------------------------------------------------------------------------
LocomotorSet& LocomotorSet::operator=(const LocomotorSet& that)
{
	if (this != &that)
	{
		DEBUG_CRASH(("unimplemented"));
	}
	return *this;
}

//-------------------------------------------------------------------------------------------------
LocomotorSet::~LocomotorSet()
{
	clear();
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void LocomotorSet::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void LocomotorSet::xfer( Xfer *xfer )
{
	// version
	const XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// count of vector
	UnsignedShort count = m_locomotors.size();
	xfer->xferUnsignedShort( &count );

	// data
	if (xfer->getXferMode() == XFER_SAVE)
	{
		for (LocomotorVector::iterator it = m_locomotors.begin(); it != m_locomotors.end(); ++it)
		{
			Locomotor* loco = *it;
			AsciiString name = loco->getTemplateName();
			xfer->xferAsciiString(&name);
			xfer->xferSnapshot(loco);
		}
	}
	else if (xfer->getXferMode() == XFER_LOAD)
	{
		// vector should be empty at this point
		if (m_locomotors.empty() == FALSE)
		{
			DEBUG_CRASH(( "LocomotorSet::xfer - vector is not empty, but should be" ));
			throw XFER_LIST_NOT_EMPTY;
		}

		for (UnsignedShort i = 0; i < count; ++i)
		{
			AsciiString name;
			xfer->xferAsciiString(&name);

			const LocomotorTemplate* lt = TheLocomotorStore->findLocomotorTemplate(NAMEKEY(name));
			if (lt == nullptr)
			{
				DEBUG_CRASH(( "LocomotorSet::xfer - template %s not found", name.str() ));
				throw XFER_UNKNOWN_STRING;
			}

			Locomotor* loco = TheLocomotorStore->newLocomotor(lt);
			xfer->xferSnapshot(loco);
			m_locomotors.push_back(loco);
		}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		rebuildSurfaceTable();
#endif
	}

	xfer->xferInt(&m_validLocomotorSurfaces);
	xfer->xferBool(&m_downhillOnly);

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void LocomotorSet::loadPostProcess()
{

}

//-------------------------------------------------------------------------------------------------
void LocomotorSet::xferSelfAndCurLocoPtr(Xfer *xfer, Locomotor** loco)
{
	xfer->xferSnapshot(this);

	if (xfer->getXferMode() == XFER_SAVE)
	{
		AsciiString name;
		if (*loco)
			name = (*loco)->getTemplateName();
		xfer->xferAsciiString(&name);
	}
	else if (xfer->getXferMode() == XFER_LOAD)
	{
		AsciiString name;
		xfer->xferAsciiString(&name);

		if (name.isEmpty())
		{
			*loco = nullptr;
		}
		else
		{
			for (size_t i = 0; i < m_locomotors.size(); ++i)
			{
				if (m_locomotors[i]->getTemplateName() == name)
				{
					*loco = m_locomotors[i];
					return;
				}
			}

			DEBUG_CRASH(( "LocomotorSet::xfer - template %s not found", name.str() ));
			throw XFER_UNKNOWN_STRING;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void LocomotorSet::clear()
{
	for (size_t i = 0; i < m_locomotors.size(); ++i)
	{
		deleteInstance(m_locomotors[i]);
	}
	m_locomotors.clear();
	m_validLocomotorSurfaces = 0;
	m_downhillOnly = FALSE;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	rebuildSurfaceTable();
#endif
}

//-------------------------------------------------------------------------------------------------
void LocomotorSet::addLocomotor(const LocomotorTemplate* lt)
{
	Locomotor* loco = TheLocomotorStore->newLocomotor(lt);
	if (loco)
	{
		m_locomotors.push_back(loco);
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		rebuildSurfaceTable();
#endif
		m_validLocomotorSurfaces |= loco->getLegalSurfaces();
		if (loco->getIsDownhillOnly())
		{
			m_downhillOnly = TRUE;
		}
		else // Previous locos were gravity only, but this one isn't!
		{
			DEBUG_ASSERTCRASH(!m_downhillOnly,("LocomotorSet, YOU CAN NOT MIX DOWNHILL-ONLY LOCOMOTORS WITH NON-DOWNHILL-ONLY ONES."));
		}

	}
}

//-------------------------------------------------------------------------------------------------
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
// TheSuperHackers @performance tedovichka 01/11/2026 Every moving unit asks findLocomotor every frame, which
// went from the vector to each locomotor and on to its template for the surfaces. The answer for each
// mask of the five surfaces is now found in advance, the same first match in the same order, whenever
// the locomotors of the set change: the templates of the locomotors never change.
void LocomotorSet::rebuildSurfaceTable()
{
	for (Int t = 0; t < SURFACE_MASKS; ++t)
	{
		m_firstForSurfaces[t] = 0;
		for (size_t i = 0; i < m_locomotors.size() && i < 255; ++i)
		{
			const Locomotor* curLocomotor = m_locomotors[i];
			if (curLocomotor && (curLocomotor->getLegalSurfaces() & t))
			{
				m_firstForSurfaces[t] = static_cast<UnsignedByte>(i + 1);
				break;
			}
		}
	}
}
#endif

//-------------------------------------------------------------------------------------------------
Locomotor* LocomotorSet::findLocomotor(LocomotorSurfaceTypeMask t)
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// Masks of other bits, like ALL_SURFACES, and sets too large for the table search as before.
	if ((t & ~(SURFACE_MASKS - 1)) == 0 && m_locomotors.size() < 255)
	{
		const UnsignedByte first = m_firstForSurfaces[t];
		return first != 0 ? m_locomotors[first - 1] : nullptr;
	}
#endif
	for (LocomotorVector::iterator it = m_locomotors.begin(); it != m_locomotors.end(); ++it)
	{
		Locomotor* curLocomotor = *it;
		if (curLocomotor && (curLocomotor->getLegalSurfaces() & t))
			return curLocomotor;
	}
	return nullptr;
}


