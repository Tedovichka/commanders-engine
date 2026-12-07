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

#include <gtest/gtest.h>

#include "GameLogic/ModDataGuards.h"

namespace
{
const unsigned int INVALID = 0;
}

TEST(ModDataGuards, AProjectileWithoutWeaponHitsOnlyItsVictim)
{
	EXPECT_TRUE(projectileWithoutWeaponCollides(118067, 118067, INVALID));
	EXPECT_FALSE(projectileWithoutWeaponCollides(118067, 95012, INVALID));
}

TEST(ModDataGuards, AProjectileWithoutWeaponOrVictimHitsNothing)
{
	// Generals 2: Revolution Project's LightningShell: made by its lightning storm, no launcher, no victim.
	EXPECT_FALSE(projectileWithoutWeaponCollides(INVALID, 95012, INVALID));
	EXPECT_FALSE(projectileWithoutWeaponCollides(INVALID, INVALID, INVALID));
}

TEST(ModDataGuards, ARunwayOfTheAirfield)
{
	EXPECT_TRUE(parkingRunwayExists(0, 2));
	EXPECT_TRUE(parkingRunwayExists(1, 2));
}

TEST(ModDataGuards, ARunwayTheAirfieldHasNot)
{
	// An airfield with HasRunways = No numbers its places' runways by column, and has none of them.
	EXPECT_FALSE(parkingRunwayExists(0, 0));
	EXPECT_FALSE(parkingRunwayExists(2, 2));
	EXPECT_FALSE(parkingRunwayExists(-1, 2));
}
