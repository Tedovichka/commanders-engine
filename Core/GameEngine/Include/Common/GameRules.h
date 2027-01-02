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

//
// TheSuperHackers @feature tedovichka 29/12/2026 Single rules by their names ("Rule = <name>", any number of them), for a
// mod whose own engine does otherwise than Zero Hour's code (Zero Hour Reforged). Off without that, and marked in the data
// checksum too. Each is where its name stands in the code, with what it changes at the enum below.

#pragma once

#include "Lib/BaseType.h"

class GameRules
{
public:
	/// Whether the rules of retail Generals are on (mod.ini: Rules = Generals).
	static Bool generals() { return s_generals; }
	static void setGenerals(Bool on) { s_generals = on; }

	enum Rule CPP_11(: Int)
	{
		BUILD_ON_EXPLORED_GROUND,	///< BuildOnExploredGround: a site needs ground that was seen once, not ground that is seen now
		MONEY_SOUNDS,			///< MoneySounds: money that comes and goes is heard by its player, whatever the options of a game server say
		EXTRA_ORDERS,			///< ExtraOrders: the orders Zero Hour has not: the stance, a unit on repeat, money to an ally, signals to allies, a guard's radius, unloading at a place
		BATTLE_RULES,			///< BattleRules: a kill's experience goes by the damage dealt and a heal earns some, men in a building without power hold fire, passengers fire in turns, a missile leads a victim on the ground, a reload keeps its progress when its rate changes, a point defense laser reloads its clip, a horde reaches as far as its data says, a battery without power or range does not assist, a vehicle without a crew is seen
		BLOCKED_SIGHT,			///< BlockedSight: hills, buildings and trees hide what is behind them, high ground sees further, see PartitionManager::doBlockedShroudReveal
		HIGH_GROUND_RANGE,		///< HighGroundRange: weapons reach further downhill and less far uphill, see Weapon_elevatedRange
		REVEAL_ATTACKERS,		///< RevealAttackers: who hits a unit out of the fog is shown to its side for a moment, see Object_revealAttackerInFog
		ORDERS_IN_FOG,			///< OrdersInFog: a building that a player remembers takes his orders under the fog, see ActionManager and FogOrder.h
		GUARD_IN_SIGHT,			///< GuardInSight: a unit on the ground that guards takes no target under the fog of its player
		FACTORIES,				///< Factories: 100 entries in the queue of a player, what was paid comes back, no research in an unfinished building, the door opens before the unit is done
		BUILDERS_KEEP_JOBS,		///< BuildersKeepJobs: a new plan waits for its turn, idle builders take up unfinished buildings, a plan nobody began is not solid and no enemy sees it
		SUPPLY_LINES,			///< SupplyLines: supply piles grow back, gatherers of a player reach as far as the computer's, a worker goes back to its pile after building, a Combat Chinook waits at the rally point, the whole load is taken at once, a crate comes down on its spot
		RALLY_ORDERS,			///< RallyOrders: new units attack-move to the rally point or get into what stands there, and keep an order given on the way out
		NEUTRAL_BUILDINGS_MEND,	///< NeutralBuildingsMend: civilian and tech buildings mend after ten quiet seconds
		SALVAGE_FOR_ALL,		///< SalvageForAll: any unit takes a salvage crate for its money, and the crate stays until then
		UNIT_MOTION,			///< UnitMotion: vehicles are faster on roads and roll through turns, soldiers, helicopters and jets ease into turns and stops, see Locomotor.cpp
		SHOT_FLIGHT,			///< ShotFlight: each shot lands on a point of its own on the victim, missiles fly smooth curves, and one that lost its target falls, see MissileAIUpdate.cpp
		BODIES_KEEP_MOMENTUM,	///< BodiesKeepMomentum: a vehicle killed on the move slides or tumbles on, shot aircraft glide and drift down, a blast throws units until they land, see SlowDeathBehavior.cpp
		CAPTURES_SHOW,			///< CapturesShow: a stealthed building stays revealed while it is captured, and who sees the building sees how far the capture is, see SpecialAbilityUpdate.cpp
		SHOWS_MORE,				///< ShowsMore: the players are told what the client of Zero Hour Reforged draws of its own: each blast and flame for the trees and the grass, each ability of a unit in sight for its label
		MOB_FORMATION,			///< MobFormation: an Angry Mob walks as one, each member at a place of its own around the nexus, see MobMemberSlavedUpdate.cpp
		HAZARD_CLEANERS,		///< HazardCleaners: a unit of a human player that cleans hazards goes to those near it by itself, and back, see CleanupHazardUpdate.cpp

		RULE_COUNT
	};
	static Bool has(Rule rule) { return (s_rules & (1u << rule)) != 0; }
	/// The rule of that name goes on; false when there is none.
	static Bool turnOn(const char* name);
	/// One bit for each rule that is on, for the data checksum.
	static UnsignedInt rules() { return s_rules; }

private:
	static Bool s_generals;
	static UnsignedInt s_rules;
};
