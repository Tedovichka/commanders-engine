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

// TheSuperHackers @feature tedovichka 22/12/2026 Rules of retail C&C Generals where the code of Zero Hour does otherwise,
// for the mod that plays Generals' own data on this engine. Its mod.ini turns them on ("Rules = Generals",
// CommandLine.cpp applyModConfig) before the INI files are read; they are off in every other game, so that Zero Hour, the
// Community Patch and the other mods run exactly as before. With them on, the data checksum takes a mark of them
// (GameEngine::init), so that only engines with the same rules play together.
//
// What they change, each where Zero Hour's code differs from Generals' for the same data:
// - ActiveBody::estimateDamage: SNIPER damage hits a structure under construction as its armor says (Zero Hour gives it
//   none, its special case for the Pathfinder).
// - JetAIUpdate, taking off: the lift grows with the speed, up to the full lift at TakeoffSpeedForMaxLift of the top
//   speed, as in Generals, rather than with the distance along the runway.
// - ControlBar: the bar of the general's powers on the right of the screen shows while the player has a Command Center
//   (Generals' powers have no ShortcutPower flag, which Zero Hour's code asks for), and the window of the general's
//   promotions shows the rank in its StaticTextLevel, as in Generals. The interface only: no change to the game logic.

#pragma once

#include "Lib/BaseType.h"

class GameRules
{
public:
	/// Whether the rules of retail Generals are on (mod.ini: Rules = Generals).
	static Bool generals() { return s_generals; }
	static void setGenerals(Bool on) { s_generals = on; }

private:
	static Bool s_generals;
};
