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

// FILE: JetRunway.cpp
// TheSuperHackers @feature tedovichka 30/12/2026 The rule UnitMotion (GameRules.h): the takeoff, the way home and the landing of a jet as
// Zero Hour Reforged flies them (JetAIUpdate.cpp of its engine, by Olcay Seygan, GPL v3).
//
// Taking off, a jet rolls down the centre line at full throttle, leaves the ground at a share of the runway and climbs with a
// steady slope. Coming home, it flies one straight leg and one arc that ends on the extended centre line, so that its last
// stretch is straight. Landing, it steers for a point ahead of it on the centre line, down a glide that rounds out onto the
// threshold, and rolls out. One that cannot line up from where it is flies a circuit beside the runway first. The runway is the
// jet's only from the moment it turns in, so that others can take off meanwhile.
//
// Places are in the axes of the runway: along it from the threshold, negative before it, and across it, positive to the left.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/Xfer.h"
#include "GameLogic/JetRunway.h"
#include "GameLogic/Locomotor.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/JetAIUpdate.h"
#include "GameLogic/Module/ParkingPlaceBehavior.h"
#include "GameLogic/Module/PhysicsUpdate.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"

namespace
{

const Real FAR_AWAY = 99999.0f;

// The takeoff
const Real LIFTOFF_SHARE = 0.55f;					///< The wheels leave at this share of the runway
const Real ROTATE_SHARE = 0.25f;					///< and the climb builds up over this much more of it
const Real CLIMB_SLOPE = 0.21f;						///< 12 degrees

// The landing
const Real GLIDE_SLOPE = 0.176f;					///< 10 degrees
const Real FLARE_DIST = 50.0f;						///< The glide rounds out over this
const Real ROLLOUT_END_SHARE = 0.2f;			///< Of the lowest speed, at the far end of the runway
const Real MIN_LOOKAHEAD = 60.0f;					///< The point that it steers for is at least this far ahead on the centre line
const Real GO_AROUND_HEIGHT = 10.0f;			///< The margin over the runway of the takeoff, the check of the ground and the plan home
const Real LAND_LONG_HEIGHT = 20.0f;			///< Past the threshold and higher than this it goes round, lower it lands
const Real LINE_UP_SLACK = 8.0f;					///< So far beside the centre line it lands anyway,
const Real LINE_UP_ROOM = 3.0f;						///< and from further it needs so many times that distance to line up in
const Real HIGH_ON_FINAL = 20.0f;					///< More than this above the glide it flies the circuit
const Real STEEPEST_DESCENT = 0.27f;			///< 15 degrees, down to the glide in the circuit
const Real FINAL_DESCENT = 0.47f;					///< 25 degrees, on the last stretch
const Real LANDING_SINK = 18.0f;					///< A second, what its wings can do
const Real FINAL_DIST = 150.0f;						///< The straight stretch after the circuit
const Real HIGH_AT_TURN_IN = 10.0f;				///< More than this above the glide there, and the circuit goes further out
const Real MAX_EXTRA_CIRCUIT = 300.0f;
const Real HEIGHT_LAG_SECONDS = 0.1f;			///< The height follows its goal this late

// The way home
const Real RETURN_HANDOFF = 15.0f;				///< It lines up this far outside the place where the landing would turn in
const Real RETURN_LOOP_RADII = 3.0f;			///< Turns within so many radii of that place count as a loop,
const Real RETURN_LOOP_TURNS = 2.0f;			///< and after so many full circles the landing takes over
const Real JOIN_SHARE = 0.35f;						///< Of the turn radius: closer to the tangent than this it is on the arc
const Real REVERSE_BAND = 0.35f;					///< So close to straight back, both sides are the same nose
const Real REVERSE_ACROSS = 24.0f;

// The ground before the runway
const Real APPROACH_CHECK_DIST = 600.0f;
const Int APPROACH_SAMPLES = 24;

typedef ParkingPlaceBehaviorInterface::PPInfo PPInfo;

/// The height of a slope that far before it meets the ground, which it does level.
Real slopeHeight(Real dist, Real maxHeight, Real slope, Real roundDist)
{
	if (dist <= 0.0f)
		return 0.0f;
	const Real height = (dist < roundDist) ? slope * dist * dist / (2.0f * roundDist) : slope * (dist - 0.5f * roundDist);
	return min(height, maxHeight);
}

Real glideHeight(Real dist)
{
	return slopeHeight(dist, FAR_AWAY, GLIDE_SLOPE, FLARE_DIST);
}

/// How far out the circuit turns in: further for a jet that would come there above the glide.
Real turnOutDistance(Real along, Real height, Real radius, Real turnIn, Real toTurnIn)
{
	const Real turnInHeight = glideHeight(PI * radius + turnIn) + HIGH_AT_TURN_IN;
	const Real heightThere = (along > -turnIn) ? height - GLIDE_SLOPE * toTurnIn : height;
	return turnIn + clamp(0.0f, (heightThere - turnInHeight) / GLIDE_SLOPE, MAX_EXTRA_CIRCUIT);
}

/// Whether the ground before the runway rises over the glide.
Bool approachBlocked(const Coord3D& edge, Real outX, Real outY)
{
	for (Int sample = 1; sample <= APPROACH_SAMPLES; ++sample)
	{
		const Real dist = APPROACH_CHECK_DIST * (Real)sample / (Real)APPROACH_SAMPLES;
		const Real ground = TheTerrainLogic->getGroundHeight(edge.x + outX * dist, edge.y + outY * dist) - edge.z;
		if (ground > glideHeight(dist) + GO_AROUND_HEIGHT)
			return TRUE;
	}
	return FALSE;
}

/// The runway as a jet lands on it: a carrier's strip, or an airfield's from its far end, unless only that way leads over a hill.
struct Axes
{
	Coord3D touch, stop;
	Real ux, uy, length;

	Bool set(const PPInfo& place, Bool deck)
	{
		touch = deck ? place.runwayLandingStart : place.runwayEnd;
		stop = deck ? place.runwayLandingEnd : place.runwayStart;
		ux = stop.x - touch.x;
		uy = stop.y - touch.y;
		length = WWMath::Sqrt(ux * ux + uy * uy);
		if (length < 1.0f)
			return FALSE;
		ux /= length;
		uy /= length;
		if (!deck && approachBlocked(touch, -ux, -uy) && !approachBlocked(stop, ux, uy))
		{
			std::swap(touch, stop);
			ux = -ux;
			uy = -uy;
		}
		return TRUE;
	}

	Real alongOf(const Coord3D& pos) const { return (pos.x - touch.x) * ux + (pos.y - touch.y) * uy; }
	Real acrossOf(const Coord3D& pos) const { return (pos.y - touch.y) * ux - (pos.x - touch.x) * uy; }
	Real offLineOf(const Object& jet) const { return stdAngleDiff(jet.getOrientation(), WWMath::Atan2(uy, ux)); }

	void place(Real along, Real across, Coord3D& out) const
	{
		out.x = touch.x + ux * along - uy * across;
		out.y = touch.y + uy * along + ux * across;
	}
};

/// The circuit, flown at half of the top speed.
struct Circuit
{
	Real minSpeed, speed, radius, turnIn;

	Circuit(const Locomotor& loco, BodyDamageType condition)
	{
		minSpeed = loco.getMinSpeed();
		speed = max(loco.getJetCornerSpeed(condition), minSpeed);
		const Real rate = loco.getJetTurnRate(condition);
		radius = (rate > 0.0f) ? speed / rate : 0.0f;
		turnIn = FINAL_DIST + radius;
	}
};

/// How far ahead on the centre line it steers: twice its turn radius.
Real lookAhead(const Object& jet, const Locomotor& loco)
{
	const Real speed = max(jet.getPhysics()->getForwardSpeed2D(), loco.getMinSpeed());
	const Real rate = loco.getJetTurnRate(jet.getBodyModule()->getDamageState());
	return max((rate > 0.0f) ? 2.0f * speed / rate : 0.0f, MIN_LOOKAHEAD);
}

/// Whether a straight line passes that close to the centre line somewhere along the runway.
Bool crossesRunway(Real a0, Real c0, Real a1, Real c1, Real runway, Real clearance)
{
	const Real da = a1 - a0, dc = c1 - c0;
	Real t0 = 0.0f, t1 = 1.0f;
	if (WWMath::Fabs(da) < 0.01f)
	{
		if (a0 < 0.0f || a0 > runway)
			return FALSE;
	}
	else
	{
		Real ta = -a0 / da, tb = (runway - a0) / da;
		if (ta > tb)
			std::swap(ta, tb);
		t0 = max(t0, ta);
		t1 = min(t1, tb);
		if (t0 > t1)
			return FALSE;
	}
	const Real from = c0 + t0 * dc, to = c0 + t1 * dc;
	const Real nearest = (from * to <= 0.0f) ? 0.0f : min(WWMath::Fabs(from), WWMath::Fabs(to));
	return nearest < clearance;
}

/// To which side of the runway heading a nose on the centre line points. Straight back is one side, however its angle wraps.
Real sideOnLine(Real offLine)
{
	return (WWMath::Fabs(offLine) > PI - REVERSE_BAND || offLine < 0.0f) ? -1.0f : 1.0f;
}

/// The point of the arc of that radius, which ends on the centre line at the hold, that the jet steers for: the tangent to it
/// from outside, else 45 degrees ahead on it. Returns whether it is the tangent.
Bool joinPoint(Real along, Real across, Real offLine, Real hold, Real radius, Real side, Bool allowTangent, Real& goalAlong, Real& goalAcross)
{
	const Real centreAcross = side * radius;
	const Real dx = along - hold, dy = across - centreAcross;
	const Real dist = WWMath::Sqrt(dx * dx + dy * dy);
	if (allowTangent && dist > radius)
	{
		const Real gamma = WWMath::Acos(min(radius / dist, 1.0f));
		const Real phi = WWMath::Atan2(dy, dx);
		Real best = 0.0f, tangentAlong = hold, tangentAcross = 0.0f;
		for (Int which = 0; which < 2; ++which)
		{
			const Real angle = (which == 0) ? phi + gamma : phi - gamma;
			const Real rx = radius * Cos(angle), ry = radius * Sin(angle);
			const Real velAlong = -side * ry, velAcross = side * rx;		// towards the threshold at the end of the arc
			if (WWMath::Atan2(velAcross, velAlong) * side > 0.0f)
				continue;
			const Real dot = (hold + rx - along) * velAlong + (centreAcross + ry - across) * velAcross;
			if (dot > best)
			{
				best = dot;
				tangentAlong = hold + rx;
				tangentAcross = centreAcross + ry;
			}
		}
		if (best > 0.0f && WWMath::Sqrt(sqr(tangentAlong - along) + sqr(tangentAcross - across)) >= radius * JOIN_SHARE)
		{
			goalAlong = tangentAlong;
			goalAcross = tangentAcross;
			return TRUE;
		}
	}

	const Real step = PI / 4.0f;
	Real theta = (offLine > step) ? offLine - step : (offLine < -step) ? offLine + step : 0.0f;
	if (theta * side > 0.0f)		// a nose that has crossed the heading aims at the end of the arc
		theta = 0.0f;
	goalAlong = hold - radius * WWMath::Fabs(Sin(theta));
	goalAcross = side * radius * (1.0f - Cos(theta));

	if ((goalAlong - along) * Cos(offLine) + (goalAcross - across) * Sin(offLine) < 0.0f)
	{
		// Past it and still off the line: round towards the centre line, on a circle that it can fly.
		const Real toward = (WWMath::Fabs(across) <= 1.0f) ? -sideOnLine(offLine) : (across >= 0.0f) ? -1.0f : 1.0f;
		goalAlong = along + radius * Sin(step);
		goalAcross = across + toward * radius * (1.0f - Cos(step));
	}
	return FALSE;
}

/// Whether a goal is inside the circle that the jet would fly turning to it, where it keeps its wings level instead
/// (Locomotor::moveTowardsPositionJet). With pushOut, the goal moves out of it.
Bool insideTurnCircle(Real along, Real across, Real offLine, Real speed, Real rate, Bool pushOut, Real& goalAlong, Real& goalAcross)
{
	const Real dx = goalAlong - along, dy = goalAcross - across;
	if ((WWMath::Fabs(dx) <= 0.1f && WWMath::Fabs(dy) <= 0.1f) || speed <= 0.0f || rate <= 0.0f)
		return FALSE;
	const Real error = stdAngleDiff(WWMath::Atan2(dy, dx), offLine);
	if (error == 0.0f)
		return FALSE;
	const Real radius = speed / rate, side = (error > 0.0f) ? 1.0f : -1.0f;
	const Real centreAlong = along - Sin(offLine) * radius * side, centreAcross = across + Cos(offLine) * radius * side;
	const Real gx = goalAlong - centreAlong, gy = goalAcross - centreAcross, squared = gx * gx + gy * gy;
	if (squared >= sqr(radius))
		return FALSE;
	if (pushOut && squared > 1.0e-8f)
	{
		const Real scale = (radius + 0.25f) / WWMath::Sqrt(squared);
		goalAlong = centreAlong + gx * scale;
		goalAcross = centreAcross + gy * scale;
	}
	return TRUE;
}

} // namespace

//-------------------------------------------------------------------------------------------------
JetApproach::JetApproach() : onFinal(FALSE), turnsFromReverse(FALSE), turnSide(0), farthestHold(0.0f), turnNearHold(0.0f), lastHeading(0.0f)
{
}

//-------------------------------------------------------------------------------------------------
void JetApproach::beginReturn(Real heading)
{
	farthestHold = 0.0f;
	turnNearHold = 0.0f;
	lastHeading = heading;
}

//-------------------------------------------------------------------------------------------------
void JetApproach::endReturn()
{
	turnsFromReverse = FALSE;
	turnSide = 0;
}

//-------------------------------------------------------------------------------------------------
void JetApproach::beginRunway()
{
	onFinal = FALSE;
	turnSide = 0;
}

//-------------------------------------------------------------------------------------------------
void JetApproach::xfer(Xfer *xfer)
{
	xfer->xferBool(&onFinal);
	xfer->xferBool(&turnsFromReverse);
	xfer->xferInt(&turnSide);
	xfer->xferReal(&farthestHold);
	xfer->xferReal(&turnNearHold);
	xfer->xferReal(&lastHeading);
}

//-------------------------------------------------------------------------------------------------
JetRunway::Flight JetRunway::takeOff(Object& jet, JetAIUpdate& ai, ParkingPlaceBehaviorInterface& airfield)
{
	PPInfo place;
	airfield.calcPPInfo(jet.getID(), &place);
	const Coord3D& start = place.runwayStart;
	const Coord3D& end = place.runwayEnd;
	Real ux = end.x - start.x, uy = end.y - start.y;
	const Real length = WWMath::Sqrt(ux * ux + uy * uy);
	if (length < 1.0f)
		return ARRIVED;
	ux /= length;
	uy /= length;

	// The start may be where a jet waits in line; the runway itself has the length for the takeoff.
	const Real runway = place.runwayTakeoffDist;
	const Coord3D* pos = jet.getPosition();
	const Real along = runway + (pos->x - end.x) * ux + (pos->y - end.y) * uy;
	const Real runwayZ = (along < runway && runway > 0.0f) ? start.z + (end.z - start.z) * max(along, 0.0f) / runway : end.z;
	const Real deckOffset = airfield.getLandingDeckHeightOffset();
	const Real climbHeight = max(place.runwayExit.z - end.z - deckOffset, GO_AROUND_HEIGHT);

	const Real lead = jet.getPhysics()->getForwardSpeed2D() * HEIGHT_LAG_SECONDS * LOGICFRAMES_PER_SECOND;
	const Real height = slopeHeight(along + lead - LIFTOFF_SHARE * runway, climbHeight, CLIMB_SLOPE, ROTATE_SHARE * runway);
	if (height >= climbHeight)
		return ARRIVED;

	const Real ahead = along - runway + lookAhead(jet, *ai.getCurLocomotor());
	Coord3D goal;
	goal.x = end.x + ux * ahead;
	goal.y = end.y + uy * ahead;
	goal.z = (height > 0.0f) ? runwayZ + deckOffset + height : runwayZ;
	ai.setLocomotorGoalPositionExplicit(goal);
	return FLIES;
}

//-------------------------------------------------------------------------------------------------
JetRunway::Flight JetRunway::comeHome(Object& jet, JetAIUpdate& ai, ParkingPlaceBehaviorInterface& airfield, JetApproach& approach)
{
	const Real heading = jet.getOrientation();
	const Real turned = stdAngleDiff(heading, approach.lastHeading);
	approach.lastHeading = heading;

	Locomotor* loco = ai.getCurLocomotor();
	if (loco == nullptr || jet.isKindOf(KINDOF_PRODUCED_AT_HELIPAD) || !ai.friend_needsRunway() || airfield.getLandingDeckHeightOffset() != 0.0f
			|| !airfield.hasReservedSpace(jet.getID()))
		return NO_RUNWAY;
	PPInfo place;
	airfield.calcPPInfo(jet.getID(), &place);
	Axes runway;
	if (!runway.set(place, FALSE))
		return NO_RUNWAY;

	const BodyDamageType condition = jet.getBodyModule()->getDamageState();
	const Circuit circuit(*loco, condition);
	const Coord3D* pos = jet.getPosition();
	const Real along = runway.alongOf(*pos), across = runway.acrossOf(*pos), offLine = runway.offLineOf(jet);

	// Where its straight way in begins, planned from its cruising height, since it may still climb: far enough out to come down
	// on the glide, and with what its wings sink at the lowest speed. It only moves out, or a jet that turns over a hill would
	// chase it for ever.
	Real height = loco->getPreferredHeight() + TheTerrainLogic->getGroundHeight(runway.touch.x, runway.touch.y) - runway.touch.z;
	Real hold = -(turnOutDistance(-circuit.turnIn, height, circuit.radius, circuit.turnIn, 0.0f) + RETURN_HANDOFF);
	height = loco->getPreferredHeight() + TheTerrainLogic->getGroundHeight(runway.touch.x + runway.ux * hold, runway.touch.y + runway.uy * hold) - runway.touch.z;
	height = max(height, pos->z - runway.touch.z);
	hold = -(turnOutDistance(-circuit.turnIn, height, circuit.radius, circuit.turnIn, 0.0f) + RETURN_HANDOFF);
	const Real drop = max(height - 0.5f * GO_AROUND_HEIGHT, 0.0f);
	const Real bySink = drop * circuit.minSpeed / (LANDING_SINK / LOGICFRAMES_PER_SECOND);
	const Real bySlope = (height + GLIDE_SLOPE * 0.5f * FLARE_DIST) / STEEPEST_DESCENT;
	hold = min(hold, -max(bySink, bySlope));
	hold = min(hold, approach.farthestHold);
	approach.farthestHold = hold;

	if (WWMath::Fabs(across) <= LINE_UP_SLACK && WWMath::Fabs(offLine) < PI / 4.0f
			&& (along <= hold || (along < 0.0f && !approach.turnsFromReverse)))
		return ARRIVED;

	const Real side = (WWMath::Fabs(across) <= 1.0f) ? -sideOnLine(offLine) : (across >= 0.0f) ? 1.0f : -1.0f;
	const Real rate = loco->getJetTurnRate(condition);
	const Real maxSpeed = loco->getMaxSpeedForCondition(condition);
	const Real radius = (rate > 0.0f) ? maxSpeed / rate : 2.0f * circuit.radius;		// of the turn home, at its top speed
	const Coord3D* velocity = jet.getPhysics()->getVelocity();
	const Real speed = WWMath::Sqrt(sqr(velocity->x) + sqr(velocity->y));
	const Real radiusNow = max((rate > 0.0f) ? speed / rate : radius, radius);
	Real goalAlong = hold, goalAcross = 0.0f;
	if (radius > 2.0f)
	{
		if (WWMath::Sqrt(sqr(along - hold) + sqr(across)) < RETURN_LOOP_RADII * radius)
			approach.turnNearHold += turned;
		if (WWMath::Fabs(approach.turnNearHold) >= RETURN_LOOP_TURNS * 2.0f * PI)
			return ARRIVED;

		if (joinPoint(along, across, offLine, hold, radius, side, TRUE, goalAlong, goalAcross)
				&& insideTurnCircle(along, across, offLine, speed, rate, FALSE, goalAlong, goalAcross))
			joinPoint(along, across, offLine, hold, radius, side, FALSE, goalAlong, goalAcross);
	}

	// On the centre line with its nose straight out: it turns to one side until it faces the runway out at the hold.
	if (approach.turnsFromReverse && WWMath::Fabs(offLine) < PI / 4.0f && WWMath::Fabs(across) <= LINE_UP_SLACK && along <= hold)
		approach.turnsFromReverse = FALSE;
	else if (!approach.turnsFromReverse && WWMath::Fabs(offLine) > PI - REVERSE_BAND && WWMath::Fabs(across) <= REVERSE_ACROSS)
		approach.turnsFromReverse = goalAlong < along || (goalAlong - along) * Cos(offLine) + (goalAcross - across) * Sin(offLine) < 0.0f;
	if (approach.turnsFromReverse)
	{
		if (WWMath::Fabs(offLine) > PI / 2.0f && (speed > maxSpeed || along > hold))
		{
			goalAlong = along - max(radiusNow, MIN_LOOKAHEAD);		// out along the line until it is slow and far enough
			goalAcross = 0.0f;
		}
		else if (WWMath::Fabs(offLine) > PI / 2.0f)
		{
			const Real lateral = 2.0f * radiusNow + 0.25f * radius;
			goalAlong = along + lateral * Sin(offLine);
			goalAcross = across - lateral * Cos(offLine);
		}
		else
		{
			goalAlong = min(along + max(radiusNow, MIN_LOOKAHEAD), hold);
			goalAcross = 0.0f;
		}
	}

	// Past the threshold and flying on: it turns round on the side that it is on, and keeps to that side.
	if (approach.turnSide != 0 && WWMath::Fabs(offLine) > 0.75f * PI)
		approach.turnSide = 0;
	else if (approach.turnSide == 0 && !approach.turnsFromReverse && along > 0.0f && WWMath::Fabs(offLine) < PI / 2.0f)
		approach.turnSide = (across >= 0.0f) ? 1 : -1;
	if (approach.turnSide != 0)
	{
		const Real lateral = (2.0f * radiusNow + 0.25f * radius) * (Real)approach.turnSide;
		goalAlong = along - lateral * Sin(offLine);
		goalAcross = across + lateral * Cos(offLine);
	}

	// Out at the hold, by the line, and not turned yet: a point ahead, so that the rest of the turn stays out here.
	if (!approach.turnsFromReverse && along <= hold && WWMath::Fabs(across) <= LINE_UP_SLACK && WWMath::Fabs(offLine) < PI / 2.0f)
	{
		goalAlong = min(along + max(radius, MIN_LOOKAHEAD), hold);
		goalAcross = 0.0f;
	}

	insideTurnCircle(along, across, offLine, speed, rate, TRUE, goalAlong, goalAcross);

	const Real clearance = (circuit.radius > 1.0f) ? circuit.radius : MIN_LOOKAHEAD;
	if (!approach.turnsFromReverse && approach.turnSide == 0 && crossesRunway(along, across, goalAlong, goalAcross, runway.length, clearance))
	{
		goalAlong = along;
		goalAcross = side * (max(WWMath::Fabs(across) + clearance, 2.0f * circuit.radius) + clearance);
	}

	Coord3D goal;
	runway.place(goalAlong, goalAcross, goal);
	goal.z = pos->z;		// the glide is the landing's
	loco->setNoSlowDownAsApproachingDest(TRUE);
	ai.setLocomotorGoalPositionExplicit(goal);
	return FLIES;
}

//-------------------------------------------------------------------------------------------------
JetRunway::Flight JetRunway::land(Object& jet, JetAIUpdate& ai, ParkingPlaceBehaviorInterface& airfield, JetApproach& approach)
{
	PPInfo place;
	airfield.calcPPInfo(jet.getID(), &place);
	const Bool deck = jet.testStatus(OBJECT_STATUS_DECK_HEIGHT_OFFSET);
	Axes runway;
	if (!runway.set(place, deck))
		return ARRIVED;

	Locomotor* loco = ai.getCurLocomotor();
	const Circuit circuit(*loco, jet.getBodyModule()->getDamageState());
	const Real deckOffset = airfield.getLandingDeckHeightOffset();
	const Coord3D* pos = jet.getPosition();
	const Real along = runway.alongOf(*pos), across = runway.acrossOf(*pos), offLine = runway.offLineOf(jet);
	const Real runwayZ = (along < runway.length) ? runway.touch.z + (runway.stop.z - runway.touch.z) * max(along, 0.0f) / runway.length : runway.stop.z;
	const Real height = pos->z - runwayZ - deckOffset;
	const Real speed = jet.getPhysics()->getForwardSpeed2D();
	const Real lagFrames = HEIGHT_LAG_SECONDS * LOGICFRAMES_PER_SECOND;
	const Real lead = speed * lagFrames;

	// The way to the threshold, with what is left of the turn onto the centre line.
	Real glide = glideHeight(-along + circuit.radius * WWMath::Fabs(offLine) - lead);
	const Bool linedUp = along < 0.0f && WWMath::Fabs(offLine) < PI / 2.0f && height <= glide + HIGH_ON_FINAL
		&& (WWMath::Fabs(across) <= LINE_UP_SLACK || -along >= LINE_UP_ROOM * WWMath::Fabs(across));
	const Bool rollsOut = along >= 0.0f && height <= (approach.onFinal ? LAND_LONG_HEIGHT : GO_AROUND_HEIGHT);

	// The circuit goes out on the side of the runway that the jet heads for, two radii off the centre line.
	const Real side = (across + 2.0f * circuit.radius * Sin(offLine) >= 0.0f) ? 2.0f * circuit.radius : -2.0f * circuit.radius;
	Coord3D turnInPoint;
	runway.place(-circuit.turnIn, side, turnInPoint);
	const Real toTurnIn = WWMath::Sqrt(sqr(turnInPoint.x - pos->x) + sqr(turnInPoint.y - pos->y));
	const Real turnOut = turnOutDistance(along, height, circuit.radius, circuit.turnIn, toTurnIn);

	// Once it turns in, it goes on to the end, and only past the threshold and too high it goes round. The runway of an airfield
	// is its own from there; while another has it, it flies the circuit and asks again.
	if (along >= 0.0f && !rollsOut)
	{
		if (approach.onFinal && !deck)
			airfield.releaseRunway(jet.getID());
		approach.onFinal = FALSE;
	}
	else if (!approach.onFinal && (linedUp || rollsOut || along <= -turnOut))
	{
		approach.onFinal = deck || airfield.reserveRunway(jet.getID(), TRUE);
	}

	Coord3D goal;
	Real wantedSpeed = circuit.speed;
	if (approach.onFinal)
	{
		runway.place(along + lookAhead(jet, *loco), 0.0f, goal);
		Int turnSide = 0;
		if (WWMath::Fabs(offLine) >= PI / 2.0f)
		{
			// It heads away, and that point is behind it: it comes round towards the runway, on one side until its nose is round.
			turnSide = approach.turnSide;
			if (turnSide == 0)
				turnSide = (across - 2.0f * circuit.radius * Sin(offLine) >= 0.0f) ? -1 : 1;
			const Real farSide = 2.0f * circuit.radius * turnSide;
			goal.x -= runway.uy * farSide;
			goal.y += runway.ux * farSide;
		}
		approach.turnSide = turnSide;

		if (along >= 0.0f)
		{
			if (along >= runway.length - LINE_UP_SLACK)
				return ARRIVED;
			const Real endSpeed = ROLLOUT_END_SHARE * circuit.minSpeed;
			wantedSpeed = endSpeed + (circuit.minSpeed - endSpeed) * (runway.length - along) / runway.length;
		}
		else if (height > glide)
		{
			wantedSpeed = circuit.minSpeed;		// its wings sink no faster, so the slower it is, the lower it arrives
		}
		else if (-along < circuit.turnIn)
		{
			wantedSpeed = circuit.minSpeed + (circuit.speed - circuit.minSpeed) * (-along / circuit.turnIn);
		}
	}
	else
	{
		approach.turnSide = 0;
		runway.place(-turnOut, side, goal);
		const Real toTurn = WWMath::Sqrt(sqr(goal.x - pos->x) + sqr(goal.y - pos->y));
		glide = glideHeight(toTurn + PI * circuit.radius + circuit.turnIn - lead);
	}

	// It never climbs back to the glide, and comes down to it no steeper than this.
	Real wantedHeight = min(glide, height);
	if (!rollsOut)
		wantedHeight = max(wantedHeight, height - lagFrames * (approach.onFinal ? FINAL_DESCENT : STEEPEST_DESCENT) * speed);
	goal.z = (wantedHeight > 0.0f) ? runwayZ + deckOffset + wantedHeight : runwayZ;

	loco->setMaxSpeed(wantedSpeed);
	ai.setLocomotorGoalPositionExplicit(goal);
	return FLIES;
}
