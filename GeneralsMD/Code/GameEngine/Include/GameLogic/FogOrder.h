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

// TheSuperHackers @feature tedovichka 29/12/2026 The rule OrdersInFog, of Zero Hour Reforged: gather, attack and capture given
// at a building under the fog, which may be gone by then. The player is not to learn that before a unit of his gets there, so
// the order goes to the spot where the building stood: gatherers and capturers drive there, attackers fire one shot at the
// ground. The client of that mod writes the spot behind the arguments of the order, as the template and the position.

#pragma once

#include "GameLogic/AI.h"

class GameMessage;
class Object;

/// The dispatcher's: whether the building of the order is no longer there, and the units were sent to its spot.
Bool FogOrder_goToEmptySpot( const GameMessage *msg, const Object *target, const AIGroupPtr &group );

/// The building died, was sold or ran dry: units on their way to it, for a player that did not see it, go on to its spot.
void FogOrder_structureGone( const Object *structure );
