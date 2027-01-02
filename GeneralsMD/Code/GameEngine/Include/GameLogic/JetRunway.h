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

// FILE: JetRunway.h
// TheSuperHackers @feature tedovichka 30/12/2026 The rule UnitMotion (GameRules.h), from Zero Hour Reforged: how a jet takes off, comes
// home and lands. A runway is flown, not followed from point to point, see JetRunway.cpp.

#pragma once

#include "Lib/BaseType.h"

class JetAIUpdate;
class Object;
class ParkingPlaceBehaviorInterface;
class Xfer;

/// What a jet remembers of its way home.
struct JetApproach
{
	Bool onFinal;							///< It has turned in, and the runway is its own
	Bool turnsFromReverse;		///< It met the centre line nose out, and turns round to one side
	Int turnSide;							///< The side that it turns round to while its nose points away, 0 for none
	Real farthestHold;				///< Where its straight way in begins, which only moves out on one return
	Real turnNearHold;				///< How far it has turned one way near that place
	Real lastHeading;

	JetApproach();
	void beginReturn(Real heading);
	void endReturn();
	void beginRunway();
	void xfer(Xfer *xfer);
};

namespace JetRunway
{
	enum Flight
	{
		FLIES,			///< The goal of this frame is set
		ARRIVED,		///< This part of the flight is over
		NO_RUNWAY		///< Nothing to fly by: the path is followed as before
	};

	Flight takeOff(Object& jet, JetAIUpdate& ai, ParkingPlaceBehaviorInterface& airfield);
	Flight comeHome(Object& jet, JetAIUpdate& ai, ParkingPlaceBehaviorInterface& airfield, JetApproach& approach);
	Flight land(Object& jet, JetAIUpdate& ai, ParkingPlaceBehaviorInterface& airfield, JetApproach& approach);
}
