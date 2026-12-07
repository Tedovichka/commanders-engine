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

// TheSuperHackers @bugfix tedovichka 04/11/2026 What the logic does where a mod's data leave it nothing to work with,
// instead of crashing. A header of its own, without the engine, for the unit tests
// (Tests/Google/Core/GameEngine/GameLogic/ModDataGuardsTest.cpp).

#pragma once

/// Whether a projectile with no detonation weapon collides with what it touched. A projectile that no weapon launched
/// (one an object creation list made, as Generals 2: Revolution Project's LightningShell of its lightning storm) has
/// no weapon to say what it hits on its way, so only the weapon's first rule holds
/// (WeaponTemplate::shouldProjectileCollideWith): it collides with the victim it was aimed at, and ignores any other
/// touch. One without a victim (INVALID_ID) collides with nothing.
inline bool projectileWithoutWeaponCollides(unsigned int victimID, unsigned int touchedID, unsigned int invalidID)
{
	return victimID != invalidID && victimID == touchedID;
}

/// Whether a parking place's runway is one its airfield has. An airfield whose ParkingPlaceBehavior has no runways
/// (HasRunways = No, as Generals 2: Revolution Project's helipads) still numbers its places' runways by column; its
/// aircraft land and take off at their place, as on a runway of no length there, with none to wait for.
inline bool parkingRunwayExists(int runway, int runwayCount)
{
	return runway >= 0 && runway < runwayCount;
}
