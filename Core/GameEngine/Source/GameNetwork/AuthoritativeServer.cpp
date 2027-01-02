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

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include "GameNetwork/AuthoritativeServer.h"
#include "GameNetwork/ServerSaves.h"

#include <list>
#include <algorithm>
#include <ctime>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <iterator>
#include <set>
#include <string>
#include <vector>

#include "Common/GameEngine.h"
#include "Common/LogicTrace.h"
#include "Common/MessageStream.h"
#include "Common/ModelState.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "Common/ArchiveFileSystem.h"
#include "Common/AudioEventInfo.h"
#include "Common/AudioEventRTS.h"
#include "Common/Recorder.h"
#include "Common/ScoreKeeper.h"
#include "Common/ThingFactory.h"
#include "Common/NameKeyGenerator.h"
#include "Common/ThingTemplate.h"
#include "Common/XferCRC.h"
#include "Common/XferDeepCRC.h"
#include "Common/XferSave.h"
#include "GameClient/Eva.h"
#include "GameClient/GameClient.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Drawable.h"
#include "GameClient/FXList.h"
#include "GameClient/MapUtil.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/RadiusDecal.h"
#include "GameLogic/AI.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/ScriptActions.h"
#include "GameLogic/Scripts.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/PartitionManager.h"
#include "GameNetwork/GameInfo.h"
#include "GameLogic/GameLogic.h"
#include "Common/ActionManager.h"
#include "Common/Science.h"
#include "Common/Upgrade.h"
#include "GameLogic/ExperienceTracker.h"
#include "GameLogic/Module/JetAIUpdate.h"
#include "GameLogic/Module/StealthDetectorUpdate.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/CreateModule.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/Squad.h"
#include "GameLogic/VictoryConditions.h"
#include "GameLogic/Weapon.h"
#include "GameLogic/Module/LaserUpdate.h"
#include "GameLogic/Module/SpecialPowerModule.h"
#if RTS_ZEROHOUR
#include "GameLogic/Module/StealthUpdate.h"
#endif
#include "Common/SpecialPower.h"
#include "GameNetwork/MatchRecorder.h"
#include "GameNetwork/NetAuthorityEngine.h"
#include "GameNetwork/NetworkDefs.h"
#include "GameNetwork/ServerReplay.h"

#include "Broadcast.h"
#include "DelayedView.h"
#include "FrameClock.h"
#include "GameServer.h"
#include "InterestManager.h"
#include "LatencySimulator.h"
#include "MatchWaits.h"
#include "MotionTracker.h"
#include "SnapshotCodec.h"
#include "UdpSocket.h"

#if defined(__linux__)
#include <csignal>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace NetAuthority;

namespace
{

#define FRAMES_PER_SECOND (static_cast<uint32_t>(LOGICFRAMES_PER_SECOND))
#define GRACE_FRAMES_AFTER_EVERYONE_LEFT (static_cast<uint32_t>(FRAMES_PER_SECOND * 5))
/// How often the log gets a hash of the view that the broadcast sent.
#define BROADCAST_HASH_FRAMES (static_cast<UnsignedInt>(FRAMES_PER_SECOND * 10))

std::string s_configPath;
bool s_requested = false;
bool s_recordingAudio = false;
std::vector<ReplicatedAudioEvent> s_recordedAudio;
std::set<UnsignedInt> s_loopingAudio;          ///< Handles of looping sounds that play now
std::vector<UnsignedInt> s_recordedAudioStops;
std::vector<ReplicatedFXEvent> s_recordedFX;
std::vector<ReplicatedLaserEvent> s_recordedLasers;
std::vector<ReplicatedBeamEvent> s_recordedBeams;
std::set<UnsignedInt> s_liveBeams;               ///< The drawables of beams with no object that the clients have, started and not gone
UnsignedInt s_beamEventCounts[4] = { 0, 0, 0, 0 }; ///< The beam events recorded, by ReplicatedBeamEvent::Action, for tests
UnsignedInt s_floatingTextSource = 0;            ///< The object that the floating texts are about now, or 0
Int s_hiddenShooterOwner = -1;                   ///< The owner of the stealthed object that fires now, or -1
std::vector<ReplicatedFlash> s_recordedFlashes;
std::vector<ReplicatedCapture> s_recordedCaptures;
std::vector<ReplicatedObjectLook> s_recordedLooks;
std::vector<ReplicatedGarrisonGun> s_recordedGuns;
std::map<UnsignedInt, ReplicatedGarrisonGun> s_garrisonGuns; ///< As they were told last
std::vector<std::pair<UnsignedInt, UnicodeString> > s_recordedBeaconTexts;
std::vector<ReplicatedSignal> s_recordedSignals;
std::vector<ReplicatedMoneyTransfer> s_recordedTransfers;
std::vector<UnsignedInt> s_recordedSelections;
std::vector<Int> s_changedGroups; ///< Indices of the players whose groups the logic changed
std::vector<std::pair<UnsignedInt, UnsignedInt> > s_recordedLockons;  ///< A jet and the frames its lock-on lasts, 0 for its end
std::vector<ReplicatedAnimation> s_recordedAnimations;
std::vector<ReplicatedStreamProjectile> s_recordedStreamProjectiles;
std::vector<ReplicatedAttachedParticles> s_recordedParticles;
/// The particle systems that the game logic made itself this frame, as it has not placed them yet.
std::vector<ParticleSystemID> s_newLogicParticles;
/// Those that go in one event, for as long as they may still be shown to somebody.
struct LogicParticles
{
	ReplicatedLogicParticles event;
	UnsignedInt madeFrame;
	Bool forever;                     ///< Until its object goes, or the logic ends it
	UnsignedInt lifetime;             ///< Frames, unless forever
	UnsignedInt64 slotsTold;          ///< The slots whose clients have it, a bit for each
	size_t endedCount;
	std::vector<bool> ended;

	LogicParticles() : madeFrame(0), forever(FALSE), lifetime(0), slotsTold(0), endedCount(0) {}
};
std::list<LogicParticles> s_logicParticles;
/// The scorch marks that the game logic made itself, until each client has them.
struct LogicScorch
{
	ReplicatedScorch event;
	UnsignedInt age;                  ///< Frames since it was made
	UnsignedInt64 slotsTold;
};
std::list<LogicScorch> s_logicScorches;
/// The same of the blasts and flames that trees and grass answer.
struct LogicFoliageHit
{
	ReplicatedFoliageHit event;
	UnsignedInt age;                  ///< Frames since it was made
	UnsignedInt64 slotsTold;
};
std::list<LogicFoliageHit> s_logicFoliageHits;
UnsignedInt s_logicParticlesMade = 0;            ///< For the log
std::vector<ReplicatedStealthRevealed> s_recordedReveals;
std::vector<ReplicatedNotice> s_recordedNotices;

/// Special powers that started this frame: the owner's player index and the power.
std::vector<std::pair<Int, AsciiString> > s_recordedLaunches;
std::vector<ReplicatedFloatingText> s_recordedTexts;
std::vector<ReplicatedWorldAnimation> s_recordedWorldAnimations;
std::vector<ReplicatedScriptUI> s_recordedScriptUI;
/// The counters and timers of the scripts on the screen, by the name of the counter, with the value
/// the players have of each: what a player who connects again gets.
std::map<std::string, ReplicatedScriptUI> s_shownScriptTimers;
/// Whether the scripts show the timers at all.
Bool s_scriptTimersDisplayed = TRUE;

/// How the match goes, for the score screen of the clients.
MatchRecorder s_matchRecorder;

void recordObjectBuilt(const Player* player, const Object* object)
{
	if (TheGameLogic->isInGame() && player != nullptr && object != nullptr)
		s_matchRecorder.noteBuilt(*player, *object);
}

struct RecordedAbility
{
	ReplicatedAbility event;
	Bool hasTarget;
	Bool hidden;                      ///< Its enemies do not see who uses it
};
std::vector<RecordedAbility> s_recordedAbilities;
std::vector<ReplicatedMatchNote> s_recordedNotes;
/// Whose money the text is that comes next.
struct NextMoneyText
{
	Int owner;
	Int amount;
	Bool isBounty;
};
NextMoneyText s_nextMoneyText = { -1, 0, FALSE };

void recordMoneyText(Int amount, const Player* owner, Bool isBounty)
{
	s_nextMoneyText.owner = owner != nullptr ? owner->getPlayerIndex() : -1;
	s_nextMoneyText.amount = amount;
	s_nextMoneyText.isBounty = isBounty;
}

void recordSuperweaponHit(const Player* owner, const Coord3D& position, Bool goesOn)
{
	if (owner == nullptr || !TheGameLogic->isInGame())
		return;
	ReplicatedMatchNote note;
	note.kind = goesOn ? ReplicatedMatchNote::SUPERWEAPON_BEAM : ReplicatedMatchNote::SUPERWEAPON_HIT;
	note.playerIndex = owner->getPlayerIndex();
	note.position = position;
	s_recordedNotes.push_back(note);
}

void recordSpecialPowerLaunch(const Object* object, const SpecialPowerTemplate* power, const Coord3D* location)
{
	if (!TheGameLogic->isInGame() || object == nullptr || power == nullptr || object->getControllingPlayer() == nullptr)
		return;
	s_recordedLaunches.push_back(std::make_pair(object->getControllingPlayer()->getPlayerIndex(), power->getName()));
	s_matchRecorder.notePower(*object, *power);
	if (GameRules::has(GameRules::SHOWS_MORE))
	{
		RecordedAbility ability;
		ability.event.objectID = static_cast<UnsignedInt>(object->getID());
		ability.event.ownerIndex = object->getControllingPlayer()->getPlayerIndex();
		ability.event.power = power->getName();
		ability.event.position = *object->getPosition();
		if (location != nullptr)
			ability.event.target = *location;
		ability.hasTarget = location != nullptr;
		ability.hidden = object->testStatus(OBJECT_STATUS_STEALTHED) && !object->testStatus(OBJECT_STATUS_DETECTED);
		s_recordedAbilities.push_back(ability);
	}
}

// TheSuperHackers @bugfix tedovichka 09/11/2026 The decals that the logic draws on the ground (RadiusDecal), like the mark that
// shows the owner of a general's power where it will strike: those that the clients have, as they are now, which a new connection
// of a player who sees them gets; and their starts, changes and ends of this frame, at most one start or change of a decal a frame.
std::map<UnsignedInt, ReplicatedRadiusDecal> s_liveDecals;
std::vector<ReplicatedRadiusDecal> s_recordedDecals;
std::map<UnsignedInt, size_t> s_decalEventOfFrame;   ///< The start or change of a decal in s_recordedDecals, which its later changes join
UnsignedInt s_nextDecalID = 1;

UnsignedInt recordRadiusDecalStart(const RadiusDecalTemplate& tmpl, const Coord3D& pos, Real radius, const Player& owner)
{
	if (!TheGameLogic->isInGame() || owner.getPlayerIndex() < 0)
		return 0;
	ReplicatedRadiusDecal decal;
	decal.decalID = s_nextDecalID++;
	if (s_nextDecalID == 0)
		s_nextDecalID = 1;
	decal.action = ReplicatedRadiusDecal::DECAL_START;
	decal.ownerIndex = owner.getPlayerIndex();
	decal.onlyOwner = tmpl.isOnlyVisibleToOwningPlayer();
	decal.texture = tmpl.getTextureName();
	decal.shadowType = static_cast<UnsignedInt>(tmpl.getShadowType());
	decal.minOpacity = tmpl.getMinOpacity();
	decal.maxOpacity = tmpl.getMaxOpacity();
	decal.throbFrames = tmpl.getOpacityThrobTime();
	decal.color = static_cast<UnsignedInt>(tmpl.getColor());
	decal.radius = radius;
	decal.position = pos;
	s_liveDecals[decal.decalID] = decal;
	s_decalEventOfFrame[decal.decalID] = s_recordedDecals.size();
	s_recordedDecals.push_back(decal);
	return decal.decalID;
}

void recordRadiusDecalChange(UnsignedInt id, RadiusDecalChange change, const Coord3D* pos, Real opacity)
{
	const std::map<UnsignedInt, ReplicatedRadiusDecal>::iterator live = s_liveDecals.find(id);
	if (live == s_liveDecals.end())
		return;
	ReplicatedRadiusDecal& decal = live->second;
	if (change == RADIUS_DECAL_GONE)
	{
		ReplicatedRadiusDecal gone;
		gone.decalID = id;
		gone.action = ReplicatedRadiusDecal::DECAL_END;
		gone.ownerIndex = decal.ownerIndex;
		gone.onlyOwner = decal.onlyOwner;
		s_recordedDecals.push_back(gone);
		s_decalEventOfFrame.erase(id);
		s_liveDecals.erase(live);
		return;
	}
	if (change == RADIUS_DECAL_MOVED)
	{
		// The logic sets the place of some every frame, mostly where it was.
		if (pos == nullptr || (quantizePosition(pos->x) == quantizePosition(decal.position.x) && quantizePosition(pos->y) == quantizePosition(decal.position.y)
			&& quantizePosition(pos->z) == quantizePosition(decal.position.z)))
			return;
		decal.position = *pos;
	}
	else
	{
		// A spy drone that clears no shroud yet divides nothing by nothing for the opacity of its grid.
		if (opacity != opacity)
			opacity = 0.0f;
		// As the decal shows it: its shadow takes the opacity in steps of 1/255.
		if (decal.hasOpacity && REAL_TO_INT(255.0f * opacity) == REAL_TO_INT(255.0f * decal.opacity))
			return;
		decal.hasOpacity = TRUE;
		decal.opacity = opacity;
	}
	const std::map<UnsignedInt, size_t>::const_iterator ofFrame = s_decalEventOfFrame.find(id);
	if (ofFrame != s_decalEventOfFrame.end())
	{
		// Its start or change of this frame tells where the decal is at the end of the frame.
		ReplicatedRadiusDecal& event = s_recordedDecals[ofFrame->second];
		event.position = decal.position;
		event.hasOpacity = decal.hasOpacity;
		event.opacity = decal.opacity;
		return;
	}
	ReplicatedRadiusDecal changed = decal;
	changed.action = ReplicatedRadiusDecal::DECAL_CHANGE;
	s_decalEventOfFrame[id] = s_recordedDecals.size();
	s_recordedDecals.push_back(changed);
}

UnsignedInt s_totalAudioRecorded = 0;
UnsignedInt s_totalFXRecorded = 0;
UnsignedInt s_totalEventsQueued = 0;
UnsignedInt s_totalPrivateEventsQueued = 0;

/// The player of a game slot. Spectator slots follow the game slots and have no player.
Player* playerOfSlot(Int slot);

// The slots of the players who gave the match up in the lobby while their game was closed: the lobby, or
// the game node, writes them into <config>.leave, a line each, which this takes and removes. "<slot> save" is the player of a
// match against computer players who starts another one: his match ends as saved.
struct LeavingSlot
{
	Int slot;
	Bool save;
};

std::vector<LeavingSlot> takeLeavingSlots(const std::string& configPath)
{
	std::vector<LeavingSlot> slots;
	const std::string path = configPath + ".leave";
	FILE* file = std::fopen(path.c_str(), "r");
	if (file == nullptr)
		return slots;
	char line[64];
	while (std::fgets(line, sizeof(line), file) != nullptr)
	{
		LeavingSlot leaving;
		char word[16] = "";
		if (std::sscanf(line, "%d %15s", &leaving.slot, word) < 1)
			continue;
		leaving.save = std::strcmp(word, "save") == 0;
		slots.push_back(leaving);
	}
	std::fclose(file);
	std::remove(path.c_str());
	return slots;
}

// The slot of the player with this server player index, or -1.
Int slotOfPlayerIndex(Int playerIndex)
{
	for (Int slot = 0; slot < MAX_SLOTS; ++slot)
	{
		const Player* player = playerOfSlot(slot);
		if (player != nullptr && player->getPlayerIndex() == playerIndex)
			return slot;
	}
	return -1;
}

// The server player index of the player of the slot, or -1.
Int playerIndexOfSlot(Int slot)
{
	const Player* player = slot >= 0 ? playerOfSlot(slot) : nullptr;
	return player != nullptr && player->getPlayerIndex() >= 0 && player->getPlayerIndex() < 64 ? player->getPlayerIndex() : -1;
}

// The bit of the player of the slot in a mask of server player indices, or 0.
UnsignedInt64 playerMaskOfSlot(Int slot)
{
	const Player* player = playerOfSlot(slot);
	if (player == nullptr || player->getPlayerIndex() < 0 || player->getPlayerIndex() >= 64)
		return 0;
	return static_cast<UnsignedInt64>(1) << player->getPlayerIndex();
}

Player* playerOfSlot(Int slot)
{
	if (slot < 0 || slot >= MAX_SLOTS)
		return nullptr;
	return ThePlayerList->getPlayerFromSlotIndex(slot);
}

// TheSuperHackers @feature tedovichka 02/11/2026 A game that starts from the army and the base that a player had
// in an earlier game, for tests in a position like that of a long game: scenario=<file> in the config. The file has
// lines of the player, "money", "rank", "skillPoints", "sciencePurchasePoints", "science <name>" and "upgrade <name>
// <status>", and a line for each object: "object <template> <x> <y> <z> <angle> <part of the health> <veterancy>
// <construction percent> <id> <id of its container or 0> <its upgrades, comma separated, or ->". What the player
// had when the game started goes; the objects come where they stood, the passengers into their transports, a
// structure of the map that the player had captured to the player again. Shots, mines and the bunker of a
// Helix, which its upgrade makes, are not made, nor jets, which need their place on an airfield.
// TheSuperHackers @feature tedovichka 03/11/2026 For the battle test of tools/battle-test, one file has the armies of
// several players: a line "slot <n>" starts the lines of the player of slot n, the lines before any are for
// scenarioSlot. In the part of a player, "origin start" puts its objects from its start position of the map: x
// towards the middle of the map, y to the left of that, the angle from that direction, z above the ground; a ground
// object that would stand on a cliff, in water or in another object goes to the nearest free place. "attackMove
// <seconds> [<every seconds>]" orders all its units that long after the scenario to attack-move to the middle of
// the starts of the players, and again so often: for the players that no client orders, like computer players.
// TheSuperHackers @feature tedovichka 09/11/2026 Tests of moves, in the part of a player: "enter <seconds> <units>
// <container> [<report seconds>]" orders the units of that template into the nearest object of the container's
// template, "capture <seconds> <units> <target> [<report seconds>]" those of them that can capture buildings to capture
// the nearest one of the target's template that another player has (their power to capture ready), "disguise <seconds>
// <units> <target>" those of them that can to disguise as the nearest such one of any other player, "move <seconds> <units> <x> <y> [<report
// seconds>]" moves them there (from the start with "origin start"). As a player's click would: the units are selected
// and the order goes as the client's message. <report seconds> after it, 30 by default, the log tells how many got in,
// whether the target changed hands, or how far the units stand from where they went.
// TheSuperHackers @feature tedovichka 09/11/2026 "power <seconds> <structure> <x> <y> [<report seconds>]" fires the special
// power of that structure of the player at the place, as its button would (a superweapon, from the start with "origin
// start"), its power made ready first; the report tells the beams with no object that the clients were sent meanwhile.
// TheSuperHackers @feature tedovichka 09/11/2026 "popup <seconds> <label>" runs the script action of a popup message
// (INGAME_POPUP_MESSAGE) with that label of the game's text, asking it to pause the game, as a map's script may; the
// log tells whether the game paused.
// TheSuperHackers @feature tedovichka 29/12/2026 "shroud <seconds>" shrouds the whole map for the player, as the script action
// MAP_SHROUD_ALL does: then he explores it anew, for the tests of what a client that joins again knows of it.
// TheSuperHackers @feature tedovichka 29/12/2026 "charge <seconds> [<every seconds>]" makes all special powers of the player
// ready, for the tests that use every one of them.
// TheSuperHackers @feature tedovichka 30/12/2026 "idle" takes the computer from the player: nothing builds, attacks or sells,
// for the tests that need an enemy who only stands there.
// TheSuperHackers @feature tedovichka 30/12/2026 "strike <number> <what> <share> <degrees> [<shock>]" hits each unit that the player
// puts into the group of Ctrl and that number, once, with that share of its full health: a "shell", a "bullet", a "missile",
// a "blast" or "fire", which goes so many degrees to the left of the unit's nose, 0 for one hit from behind, and has a shock wave
// of that strength. For the tests of how units die: the same hit at the moment that the test wants.
struct ScenarioAttack
{
	// TheSuperHackers @feature tedovichka 13/11/2026 EVACUATE: the transports of a template let their passengers out, as the
	// button of the command bar does; WATCH: no order, the units of a template counted at that moment, as a move reports.
	enum Kind { ATTACK_MOVE, ENTER, CAPTURE, DISGUISE, MOVE, POWER, POPUP, EVACUATE, WATCH, SHROUD, CHARGE, STRIKE };
	Int slot;
	UnsignedInt frame;   ///< The logic frame of the next order
	UnsignedInt every;   ///< Frames from one order to the next, 0 for one order
	Bool guardAircraft = FALSE;   ///< The aircraft guard the middle instead (the melee)
	Kind kind = ATTACK_MOVE;
	AsciiString units;   ///< The template of the units of an order of a test of moves
	AsciiString target;  ///< The template of the object they enter or capture
	Coord3D place;       ///< Where a move goes
	AsciiString label;   ///< The label of the text of a popup
	Int group = 0;       ///< The control group that a strike hits
	Real share = 0.0f;   ///< Of the full health, that a strike takes
	Real degrees = 0.0f; ///< The way of a strike, to the left of the unit's nose
	Real shock = 0.0f;   ///< The strength of its shock wave
	std::set<ObjectID> struck; ///< What a strike has hit
	UnsignedInt reportFrames = 30 * LOGICFRAMES_PER_SECOND; ///< From the order to the report of its outcome
};

/// An order of a test of moves that was given, until the log tells its outcome.
struct ScenarioReport
{
	ScenarioAttack order;
	UnsignedInt frame;              ///< The logic frame of the report
	std::vector<ObjectID> ordered;  ///< The units that got the order
	ObjectID target;                ///< What they enter or capture
	Int targetOwner;                ///< The index of the player who had the target when the order went
	UnsignedInt beamEventsAtOrder[4]; ///< A power: the beam events recorded before the order, by action
};
static std::vector<ScenarioReport> s_scenarioReports;

/// Neither the computer player nor the scripts of his army do anything from now on.
static void idleComputer(Int slot)
{
	Player *player = playerOfSlot(slot);
	if (player == nullptr || !player->isSkirmishAIPlayer())
		return;
	player->setPlayerType(PLAYER_HUMAN, FALSE);
	SidesInfo *side = TheSidesList->getSideInfo(player->getPlayerIndex());
	ScriptList *scripts = side != nullptr ? side->getScriptList() : nullptr;
	if (scripts == nullptr)
		return;
	for (Script *script = scripts->getScript(); script != nullptr; script = script->getNext())
		script->setActive(FALSE);
	for (ScriptGroup *group = scripts->getScriptGroup(); group != nullptr; group = group->getNext())
		group->setActive(FALSE);
}

/// The middle the aircraft of the melee guard, when a melee runs (applyMelee()).
static Bool s_meleeRuns = FALSE;
static Coord3D s_meleeMiddle;

/// The structures that a scenario made, watched for when they fall or change hands (see watchScenarioStructures()).
struct ScenarioStructure
{
	ObjectID id;
	Int playerIndex;
	AsciiString name;
	Bool reported;
};
static std::vector<ScenarioStructure> s_scenarioStructures;

/// The start waypoint of the map of the player of a slot.
static Bool startOfSlot(Int slot, Coord3D& out)
{
	const GameSlot* gameSlot = TheGameInfo != nullptr && slot >= 0 && slot < MAX_SLOTS ? TheGameInfo->getConstSlot(slot) : nullptr;
	if (gameSlot == nullptr || !gameSlot->isOccupied() || gameSlot->getStartPos() < 0)
		return FALSE;
	AsciiString name;
	name.format("Player_%d_Start", gameSlot->getStartPos() + 1); // start pos waypoints are 1-based
	const Waypoint* waypoint = TheTerrainLogic->getWaypointByName(name);
	if (waypoint == nullptr)
		return FALSE;
	out = *waypoint->getLocation();
	return TRUE;
}

/// Where the armies of a battle test meet: the middle of the starts of the players of the game.
static Coord3D middleOfStarts()
{
	Coord3D middle;
	middle.zero();
	Int count = 0;
	for (Int slot = 0; slot < MAX_SLOTS; ++slot)
	{
		Coord3D start;
		if (!startOfSlot(slot, start))
			continue;
		middle.x += start.x;
		middle.y += start.y;
		++count;
	}
	if (count > 0)
	{
		middle.x /= count;
		middle.y /= count;
	}
	middle.z = TheTerrainLogic->getGroundHeight(middle.x, middle.y);
	return middle;
}

static void applyScenarioPart(const std::string& path, const std::vector<std::string>& lines, Int slot, std::vector<ScenarioAttack>& attacks)
{
	Player* player = playerOfSlot(slot);
	if (player == nullptr)
	{
		AuthorityLog("cannot start from the scenario \"%s\": no player for slot %d", path.c_str(), slot);
		return;
	}
	struct Entry
	{
		const ThingTemplate* thing;
		Coord3D position;
		Real angle;
		Real health;
		Int veterancy;
		UnsignedInt id;
		UnsignedInt container;
		std::vector<const UpgradeTemplate*> upgrades;
	};
	std::vector<Entry> entries;
	UnsignedInt money = 0;
	Bool hasMoney = FALSE;
	Int rank = 0;
	Int skillPoints = -1;
	Int sciencePoints = -1;
	std::vector<ScienceType> sciences;
	std::vector<const UpgradeTemplate*> playerUpgrades;
	Int unknown = 0;
	Int skipped = 0;
	Bool fromStart = FALSE;
	std::vector<size_t> movesOfPart; ///< The orders of tests of moves of this part, in attacks
	for (size_t lineIndex = 0; lineIndex < lines.size(); ++lineIndex)
	{
		const char* line = lines[lineIndex].c_str();
		char word[64];
		char name[256];
		if (std::sscanf(line, "%63s", word) != 1)
			continue;
		const std::string kind = word;
		if (kind == "money" && std::sscanf(line, "%*s %u", &money) == 1)
			hasMoney = TRUE;
		else if (kind == "rank")
			std::sscanf(line, "%*s %d", &rank);
		else if (kind == "idle")
			idleComputer(slot);
		else if (kind == "skillPoints")
			std::sscanf(line, "%*s %d", &skillPoints);
		else if (kind == "sciencePurchasePoints")
			std::sscanf(line, "%*s %d", &sciencePoints);
		else if (kind == "origin" && std::sscanf(line, "%*s %255s", name) == 1)
			fromStart = std::strcmp(name, "start") == 0;
		else if (kind == "attackMove")
		{
			float seconds = 0.0f;
			float every = 0.0f;
			if (std::sscanf(line, "%*s %f %f", &seconds, &every) >= 1)
			{
				ScenarioAttack attack;
				attack.slot = slot;
				attack.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(seconds * LOGICFRAMES_PER_SECOND);
				attack.every = static_cast<UnsignedInt>(every * LOGICFRAMES_PER_SECOND);
				attacks.push_back(attack);
			}
		}
		else if (kind == "shroud")
		{
			float seconds = 0.0f;
			if (std::sscanf(line, "%*s %f", &seconds) == 1)
			{
				ScenarioAttack shroud;
				shroud.slot = slot;
				shroud.every = 0;
				shroud.kind = ScenarioAttack::SHROUD;
				shroud.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(seconds * LOGICFRAMES_PER_SECOND);
				attacks.push_back(shroud);
			}
			else
				++unknown;
		}
		else if (kind == "charge")
		{
			float seconds = 0.0f;
			float every = 0.0f;
			if (std::sscanf(line, "%*s %f %f", &seconds, &every) >= 1)
			{
				ScenarioAttack charge;
				charge.slot = slot;
				charge.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(seconds * LOGICFRAMES_PER_SECOND);
				charge.every = static_cast<UnsignedInt>(every * LOGICFRAMES_PER_SECOND);
				charge.kind = ScenarioAttack::CHARGE;
				attacks.push_back(charge);
			}
			else
				++unknown;
		}
		else if (kind == "strike")
		{
			ScenarioAttack strike;
			if (std::sscanf(line, "%*s %d %255s %f %f %f", &strike.group, name, &strike.share, &strike.degrees, &strike.shock) >= 4)
			{
				strike.slot = slot;
				strike.frame = TheGameLogic->getFrame();
				strike.every = 0;
				strike.kind = ScenarioAttack::STRIKE;
				strike.label = name;
				attacks.push_back(strike);
			}
			else
				++unknown;
		}
		else if (kind == "popup")
		{
			float seconds = 0.0f;
			if (std::sscanf(line, "%*s %f %255s", &seconds, name) == 2)
			{
				ScenarioAttack popup;
				popup.slot = slot;
				popup.every = 0;
				popup.kind = ScenarioAttack::POPUP;
				popup.label = name;
				popup.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(seconds * LOGICFRAMES_PER_SECOND);
				attacks.push_back(popup);
			}
			else
				++unknown;
		}
		else if (kind == "evacuate")
		{
			float seconds = 0.0f;
			float report = 10.0f;
			if (std::sscanf(line, "%*s %f %255s %f", &seconds, name, &report) >= 2)
			{
				ScenarioAttack order;
				order.slot = slot;
				order.every = 0;
				order.kind = ScenarioAttack::EVACUATE;
				order.place.zero();
				order.units = name;
				order.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(seconds * LOGICFRAMES_PER_SECOND);
				order.reportFrames = static_cast<UnsignedInt>(report * LOGICFRAMES_PER_SECOND);
				attacks.push_back(order);
			}
			else
				++unknown;
		}
		else if (kind == "enter" || kind == "capture" || kind == "disguise" || kind == "move" || kind == "power" || kind == "watch")
		{
			float seconds = 0.0f;
			float report = 30.0f;
			char second[256];
			float x = 0.0f;
			float y = 0.0f;
			ScenarioAttack order;
			order.slot = slot;
			order.every = 0;
			order.place.zero();
			Bool ok = FALSE;
			if (kind == "move" || kind == "power" || kind == "watch")
			{
				ok = std::sscanf(line, "%*s %f %255s %f %f %f", &seconds, name, &x, &y, &report) >= 4;
				order.kind = kind == "move" ? ScenarioAttack::MOVE : kind == "watch" ? ScenarioAttack::WATCH : ScenarioAttack::POWER;
				order.place.x = x;
				order.place.y = y;
				if (order.kind == ScenarioAttack::WATCH)
					report = 0.0f;
			}
			else
			{
				ok = std::sscanf(line, "%*s %f %255s %255s %f", &seconds, name, second, &report) >= 3;
				order.kind = kind == "enter" ? ScenarioAttack::ENTER : kind == "disguise" ? ScenarioAttack::DISGUISE : ScenarioAttack::CAPTURE;
				if (ok)
					order.target = second;
			}
			if (!ok)
			{
				++unknown;
				continue;
			}
			order.units = name;
			order.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(seconds * LOGICFRAMES_PER_SECOND);
			order.reportFrames = static_cast<UnsignedInt>(report * LOGICFRAMES_PER_SECOND);
			attacks.push_back(order);
			movesOfPart.push_back(attacks.size() - 1);
		}
		else if (kind == "science" && std::sscanf(line, "%*s %255s", name) == 1)
		{
			const ScienceType science = TheScienceStore->getScienceFromInternalName(AsciiString(name));
			if (science != SCIENCE_INVALID)
				sciences.push_back(science);
		}
		else if (kind == "upgrade")
		{
			Int status = 0;
			const UpgradeTemplate* upgrade = std::sscanf(line, "%*s %255s %d", name, &status) == 2 ? TheUpgradeCenter->findUpgrade(name) : nullptr;
			if (upgrade != nullptr && status == UPGRADE_STATUS_COMPLETE)
				playerUpgrades.push_back(upgrade);
		}
		else if (kind == "object")
		{
			Entry entry;
			float construction;
			char upgrades[1024];
			if (std::sscanf(line, "%*s %255s %f %f %f %f %f %d %f %u %u %1023s", name, &entry.position.x, &entry.position.y, &entry.position.z,
				&entry.angle, &entry.health, &entry.veterancy, &construction, &entry.id, &entry.container, upgrades) != 11)
			{
				++unknown;
				continue;
			}
			entry.thing = TheThingFactory->findTemplate(AsciiString(name));
			if (entry.thing == nullptr)
			{
				++unknown;
				continue;
			}
			if (entry.thing->isKindOf(KINDOF_PROJECTILE) || entry.thing->isKindOf(KINDOF_INERT) || entry.thing->isKindOf(KINDOF_MINE)
				|| entry.thing->isKindOf(KINDOF_PORTABLE_STRUCTURE) || entry.health <= 0.0f || construction >= 0.0f)
			{
				++skipped;
				continue;
			}
			for (char* upgrade = std::strtok(upgrades, ","); upgrade != nullptr; upgrade = std::strtok(nullptr, ","))
			{
				// The upgrades of veterancy come with the level.
				const UpgradeTemplate* found = std::strncmp(upgrade, "Upgrade_Veterancy_", 18) == 0 ? nullptr : TheUpgradeCenter->findUpgrade(upgrade);
				if (found != nullptr)
					entry.upgrades.push_back(found);
			}
			entries.push_back(entry);
		}
	}

	std::vector<Object*> initial;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (object->getControllingPlayer() == player)
			initial.push_back(object);
	}
	// The objects from the start of the player: the start, and the direction from it to the middle of the starts.
	Coord3D origin;
	origin.zero();
	Real forward = 0.0f;
	if (fromStart)
	{
		if (!startOfSlot(slot, origin) && !initial.empty())
			origin = *initial.front()->getPosition();
		const Coord3D middle = middleOfStarts();
		if (std::fabs(middle.x - origin.x) + std::fabs(middle.y - origin.y) > 1.0f)
			forward = std::atan2(middle.y - origin.y, middle.x - origin.x);
		// For who writes a scenario: how far x goes to the middle.
		AuthorityLog("the objects of slot %d of the scenario stand from its start %.0f %.0f, %.0f from the middle of the starts %.0f %.0f",
			slot, origin.x, origin.y, std::sqrt((middle.x - origin.x) * (middle.x - origin.x) + (middle.y - origin.y) * (middle.y - origin.y)),
			middle.x, middle.y);
	}
	// The places of the moves of this part are from the start, as its objects.
	for (size_t i = 0; i < movesOfPart.size(); ++i)
	{
		ScenarioAttack& order = attacks[movesOfPart[i]];
		if (order.kind != ScenarioAttack::MOVE && order.kind != ScenarioAttack::POWER && order.kind != ScenarioAttack::WATCH)
			continue;
		if (fromStart)
		{
			const Coord3D relative = order.place;
			order.place.x = origin.x + relative.x * Cos(forward) - relative.y * Sin(forward);
			order.place.y = origin.y + relative.x * Sin(forward) + relative.y * Cos(forward);
		}
		order.place.z = TheTerrainLogic->getGroundHeight(order.place.x, order.place.y);
	}
	for (size_t i = 0; i < initial.size(); ++i)
		TheGameLogic->destroyObject(initial[i]);

	if (hasMoney)
	{
		player->getMoney()->withdraw(player->getMoney()->countMoney(), FALSE);
		player->getMoney()->deposit(money, FALSE, FALSE);
	}
	if (rank > 0)
		player->setRankLevel(rank);
	for (size_t i = 0; i < sciences.size(); ++i)
		player->grantScience(sciences[i]);
	if (skillPoints >= 0)
		player->addSkillPoints(skillPoints - player->getSkillPoints());
	if (sciencePoints >= 0)
		player->addSciencePurchasePoints(sciencePoints - player->getSciencePurchasePoints());
	for (size_t i = 0; i < playerUpgrades.size(); ++i)
		player->addUpgrade(playerUpgrades[i], UPGRADE_STATUS_COMPLETE);

	std::map<UnsignedInt, Object*> made;
	Int captured = 0;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		const Entry& entry = entries[i];
		Coord3D position = entry.position;
		Real angle = entry.angle;
		if (fromStart)
		{
			position.x = origin.x + entry.position.x * Cos(forward) - entry.position.y * Sin(forward);
			position.y = origin.y + entry.position.x * Sin(forward) + entry.position.y * Cos(forward);
			position.z = TheTerrainLogic->getGroundHeight(position.x, position.y) + entry.position.z;
			angle = normalizeAngle(entry.angle + forward);
			if (!entry.thing->isKindOf(KINDOF_AIRCRAFT) && !entry.thing->isKindOf(KINDOF_STRUCTURE))
			{
				FindPositionOptions options;
				options.maxRadius = 200.0f;
				options.startAngle = 0.0f; // No random number, which the logic would miss
				Coord3D free;
				if (ThePartitionManager->findPositionAround(&position, &options, &free))
					position = free;
			}
		}
		if (!entry.thing->isKindOf(KINDOF_AIRCRAFT))
			position.z = TheTerrainLogic->getGroundHeight(position.x, position.y);
		Object* object = nullptr;
		// A structure of the map that the player had captured stands there already.
		if (entry.thing->isKindOf(KINDOF_STRUCTURE))
		{
			for (Object* other = TheGameLogic->getFirstObject(); other != nullptr && object == nullptr; other = other->getNextObject())
			{
				const Coord3D* at = other->getPosition();
				if (other->getControllingPlayer() != player && other->getTemplate()->isEquivalentTo(entry.thing)
					&& std::fabs(at->x - position.x) < 20.0f && std::fabs(at->y - position.y) < 20.0f)
					object = other;
			}
			if (object != nullptr)
			{
				object->setTeam(player->getDefaultTeam());
				++captured;
			}
		}
		if (object == nullptr)
		{
			object = TheThingFactory->newObject(entry.thing, player->getDefaultTeam());
			if (object == nullptr)
				continue;
			// A jet starts in a hangar. A Comanche has the same module, and flies from where it is.
			const JetAIUpdate* jet = object->getAIUpdateInterface() != nullptr ? object->getAIUpdateInterface()->getJetAIUpdate() : nullptr;
			if (jet != nullptr && jet->friend_needsRunway())
			{
				TheGameLogic->destroyObject(object);
				++skipped;
				continue;
			}
			object->setPosition(&position);
			object->setOrientation(angle);
			if (object->getControllingPlayer() != player)
				object->setTeam(player->getDefaultTeam());
			// TheSuperHackers @bugfix tedovichka 09/11/2026 A structure is an obstacle of the paths, as one of the map
			// (GameLogic::startNewGame) or one built: units went through the bases of scenarios, and walked to the
			// middle of a building they entered on open cells.
			if (object->isKindOf(KINDOF_STRUCTURE))
				TheAI->pathfinder()->addObjectToPathfindMap(object);
			// TheSuperHackers @bugfix tedovichka 30/12/2026 What a unit or a building does once it is made, as out of a factory:
			// without it a Scud Launcher had no warhead locked, and fired toxin at buildings.
			for (BehaviorModule** module = object->getBehaviorModules(); *module != nullptr; ++module)
			{
				CreateModuleInterface* create = (*module)->getCreate();
				if (create != nullptr)
					create->onBuildComplete();
			}
		}
		if (object->getBodyModule() != nullptr && entry.health < 1.0f)
			object->getBodyModule()->setInitialHealth(REAL_TO_INT_CEIL(entry.health * 100.0f));
		if (object->getExperienceTracker() != nullptr && entry.veterancy > LEVEL_REGULAR)
			object->getExperienceTracker()->setVeterancyLevel(static_cast<VeterancyLevel>(entry.veterancy), FALSE);
		for (size_t u = 0; u < entry.upgrades.size(); ++u)
			object->giveUpgrade(entry.upgrades[u]);
		made[entry.id] = object;
		if (object->isKindOf(KINDOF_STRUCTURE))
		{
			ScenarioStructure watched = { object->getID(), player->getPlayerIndex(), entry.thing->getName(), FALSE };
			s_scenarioStructures.push_back(watched);
		}
	}
	Int boarded = 0;
	for (size_t i = 0; i < entries.size(); ++i)
	{
		if (entries[i].container == 0 || made.count(entries[i].id) == 0)
			continue;
		std::map<UnsignedInt, Object*>::const_iterator container = made.find(entries[i].container);
		Object* passenger = made[entries[i].id];
		if (container == made.end() || container->second->getContain() == nullptr
			|| !container->second->getContain()->isValidContainerFor(passenger, TRUE))
			continue;
		container->second->getContain()->addToContain(passenger);
		++boarded;
	}
	AuthorityLog("started from the scenario \"%s\" for player %d: %u objects of the start gone, %u objects made, %d structures of the map captured, %d passengers boarded, %d left out, %d unknown; %u sciences, %u upgrades, money %u, rank %d",
		path.c_str(), player->getPlayerIndex(), static_cast<unsigned>(initial.size()), static_cast<unsigned>(made.size()) - captured, captured, boarded, skipped, unknown,
		static_cast<unsigned>(sciences.size()), static_cast<unsigned>(playerUpgrades.size()), player->getMoney()->countMoney(), player->getRankLevel());
	if (fromStart)
		AuthorityLog("  the objects of slot %d stand from its start at %.0f %.0f, towards %.0f degrees", slot, origin.x, origin.y, forward * 180.0f / PI);
}

// TheSuperHackers @feature tedovichka 05/11/2026 The benchmark of the lobby, on any game and map: "melee <units>
// <reserve> <inner> <dense> <reserve from>" in the lines before any part of a slot gives every player of the game an army
// of its own faction, packed in the sector of a ring around the middle of the starts on the side of its start, in contact
// from the first second (tools/battle-test gen-armies.py --ring), and <reserve> more units of each army from <reserve from>
// out, which the attack-moves bring into the fight later. An army is the units that the faction builds (a button of the
// game builds them): infantry, ground vehicles and aircraft of its side with a weapon, not heroes, drones, dozers or
// harvesters, the 8 dearest vehicles, the 4 dearest infantry and every kind of aircraft, each kind of infantry twice the
// number of a kind of vehicle or aircraft. The aircraft stand behind the others, jets and helicopters alike.
// The players keep what they started with and no money. "attackMove" in the same lines orders every army: what walks or
// drives attack-moves to the middle, what flies guards it.
// TheSuperHackers @feature tedovichka 05/11/2026 The aircraft of the factions: helicopters and jets,
// all kinds, to defend the middle, and every unit of the bots to the middle.
struct MeleeKind
{
	const ThingTemplate* thing;
	Real spacing;   ///< Between two of them in a row, and from one row to the next
	Int count;
};

/// The rows of an army, from the front: the vehicles, the infantry, the aircraft.
enum MeleeRank
{
	MELEE_VEHICLE,
	MELEE_INFANTRY,
	MELEE_AIRCRAFT
};

static MeleeRank meleeRank(const ThingTemplate* thing)
{
	if (thing->isKindOf(KINDOF_AIRCRAFT))
		return MELEE_AIRCRAFT;
	return thing->isKindOf(KINDOF_VEHICLE) ? MELEE_VEHICLE : MELEE_INFANTRY;
}

/// The units that a button of the game builds: those a player can have, not the copies for cinematics or the cut ones.
static const std::set<std::string>& unitsOfButtons()
{
	static std::set<std::string> units;
	if (units.empty() && TheControlBar != nullptr)
	{
		for (const CommandButton* button = TheControlBar->getCommandButtons(); button != nullptr; button = button->getNext())
		{
			const ThingTemplate* thing = button->getThingTemplate();
			if (button->getCommandType() == GUI_COMMAND_UNIT_BUILD && thing != nullptr)
				units.insert(thing->getName().str());
		}
	}
	return units;
}

static std::vector<MeleeKind> meleeKinds(const Player* player, Int units, Real dense)
{
	std::vector<MeleeKind> kinds;
	const AsciiString side = player->getPlayerTemplate() != nullptr ? player->getPlayerTemplate()->getSide() : AsciiString::TheEmptyString;
	const std::set<std::string>& buttons = unitsOfButtons();
	for (const ThingTemplate* thing = TheThingFactory->firstTemplate(); thing != nullptr; thing = thing->friend_getNextTemplate())
	{
		if (side.isEmpty() || thing->getDefaultOwningSide() != side || thing->getBuildable() != BSTATUS_YES || thing->friend_getBuildCost() <= 0)
			continue;
		if (!buttons.empty() && buttons.count(thing->getName().str()) == 0)
			continue;
		if (!(thing->isKindOf(KINDOF_INFANTRY) || thing->isKindOf(KINDOF_VEHICLE) || thing->isKindOf(KINDOF_AIRCRAFT)) || thing->isKindOf(KINDOF_STRUCTURE)
			|| thing->isKindOf(KINDOF_HERO) || thing->isKindOf(KINDOF_DRONE) || thing->isKindOf(KINDOF_DOZER) || thing->isKindOf(KINDOF_HARVESTER)
			|| !thing->canPossiblyHaveAnyWeapon())
			continue;
		MeleeKind kind;
		kind.thing = thing;
		kind.spacing = std::max(12.0f, thing->getTemplateGeometryInfo().getMajorRadius() * 2.5f) * dense;
		kind.count = 0;
		kinds.push_back(kind);
	}
	// Vehicles in the front rows, then the infantry, then the aircraft; the dearest first, and by name for the same order
	// every time.
	struct Order
	{
		bool operator()(const MeleeKind& a, const MeleeKind& b) const
		{
			const MeleeRank rankA = meleeRank(a.thing);
			const MeleeRank rankB = meleeRank(b.thing);
			if (rankA != rankB)
				return rankA < rankB;
			if (a.thing->friend_getBuildCost() != b.thing->friend_getBuildCost())
				return a.thing->friend_getBuildCost() > b.thing->friend_getBuildCost();
			return a.thing->getName().compare(b.thing->getName()) < 0;
		}
	};
	std::sort(kinds.begin(), kinds.end(), Order());
	// At most 8 kinds of vehicles and 4 of infantry, the dearest of each, and every kind of aircraft.
	std::vector<MeleeKind> chosen;
	Int vehicles = 0;
	Int infantry = 0;
	for (size_t i = 0; i < kinds.size(); ++i)
	{
		const MeleeRank rank = meleeRank(kinds[i].thing);
		if (rank == MELEE_AIRCRAFT)
		{
			chosen.push_back(kinds[i]);
			continue;
		}
		Int& taken = rank == MELEE_VEHICLE ? vehicles : infantry;
		if (taken < (rank == MELEE_VEHICLE ? 8 : 4))
		{
			chosen.push_back(kinds[i]);
			++taken;
		}
	}
	kinds.swap(chosen);
	// Infantry twice the share of a vehicle or an aircraft, as the armies of the battle test: they stand closer.
	Int shares = 0;
	for (size_t i = 0; i < kinds.size(); ++i)
		shares += kinds[i].thing->isKindOf(KINDOF_INFANTRY) ? 2 : 1;
	Int given = 0;
	for (size_t i = 0; i < kinds.size() && shares > 0; ++i)
	{
		kinds[i].count = units * (kinds[i].thing->isKindOf(KINDOF_INFANTRY) ? 2 : 1) / shares;
		given += kinds[i].count;
	}
	for (size_t i = 0; given < units && !kinds.empty(); i = (i + 1) % kinds.size(), ++given)
		++kinds[i].count;
	return kinds;
}

/// The units of one army in the sector of the ring from angle low to high: rows of arcs from inner outwards, each kind
/// in its own rows, each row filled from the middle of the sector out, on free ground with a way to the middle. The
/// radius past the last row.
static Real placeMeleeArmy(Player* player, const std::vector<MeleeKind>& kinds, const Coord3D& middle, Real low, Real high, Real inner,
	Int& made, Int& refused)
{
	const Real GAP = 16.0f;   // Between the sectors of two armies
	Real radius = inner;
	const Real centre = (low + high) / 2.0f;
	for (size_t k = 0; k < kinds.size(); ++k)
	{
		const MeleeKind& kind = kinds[k];
		Int left = kind.count;
		Int emptyRows = 0;
		while (left > 0 && emptyRows < 8)
		{
			const Real step = kind.spacing / radius;
			const Real reach = (high - low) / 2.0f - (GAP / 2.0f + kind.spacing / 2.0f) / radius;
			Int placed = 0;
			for (Int n = 0; left > 0 && n * step <= reach; ++n)
			{
				for (Int side = 0; side < (n == 0 ? 1 : 2) && left > 0; ++side)
				{
					const Real angle = centre + (side == 0 ? 1.0f : -1.0f) * static_cast<Real>(n) * step;
					Coord3D wanted;
					wanted.x = middle.x + radius * Cos(angle);
					wanted.y = middle.y + radius * Sin(angle);
					wanted.z = TheTerrainLogic->getGroundHeight(wanted.x, wanted.y);
					FindPositionOptions options;
					options.maxRadius = kind.spacing / 2.0f;
					options.startAngle = 0.0f; // No random number, which the logic would miss
					Coord3D position;
					if (!ThePartitionManager->findPositionAround(&wanted, &options, &position))
						continue;
					position.z = TheTerrainLogic->getGroundHeight(position.x, position.y);
					Object* object = TheThingFactory->newObject(kind.thing, player->getDefaultTeam());
					if (object == nullptr)
						continue;
					object->setPosition(&position);
					object->setOrientation(normalizeAngle(angle + PI));
					// Not on ground cut off from the middle, as the top of a mesa: the army would never come down. What
					// flies goes over it (a jet stands on its wheels until it is ordered, by its locomotor of the ground).
					AIUpdateInterface* ai = object->getAIUpdateInterface();
					if (ai == nullptr || (!kind.thing->isKindOf(KINDOF_AIRCRAFT)
						&& !TheAI->pathfinder()->clientSafeQuickDoesPathExist(ai->getLocomotorSet(), &position, &middle)))
					{
						TheGameLogic->destroyObject(object);
						++refused;
						continue;
					}
					// The army takes the orders of the benchmark alone: the teams of the computer player do not recruit
					// it (Team::tryToRecruit) and take it off to where they go.
					ai->setIsRecruitable(FALSE);
					++made;
					++placed;
					--left;
				}
			}
			emptyRows = placed == 0 ? emptyRows + 1 : 0;
			radius += kind.spacing;
		}
	}
	return radius;
}

static void applyMelee(const std::string& path, const std::vector<std::string>& lines, std::vector<ScenarioAttack>& attacks)
{
	Int units = 0;
	Int reserve = 0;
	float inner = 150.0f;
	float dense = 1.0f;
	float reserveFrom = 1300.0f;
	float attackSeconds = -1.0f;
	float attackEvery = 0.0f;
	for (size_t i = 0; i < lines.size(); ++i)
	{
		char word[64];
		if (std::sscanf(lines[i].c_str(), "%63s", word) != 1)
			continue;
		if (std::strcmp(word, "melee") == 0)
			std::sscanf(lines[i].c_str(), "%*s %d %d %f %f %f", &units, &reserve, &inner, &dense, &reserveFrom);
		else if (std::strcmp(word, "attackMove") == 0)
			std::sscanf(lines[i].c_str(), "%*s %f %f", &attackSeconds, &attackEvery);
	}
	const Coord3D middle = middleOfStarts();
	struct Army
	{
		Int slot;
		Player* player;
		Real angle;
	};
	std::vector<Army> armies;
	for (Int slot = 0; slot < MAX_SLOTS; ++slot)
	{
		Player* player = playerOfSlot(slot);
		Coord3D start;
		if (player == nullptr || !startOfSlot(slot, start))
			continue;
		Army army = { slot, player, static_cast<Real>(std::atan2(start.y - middle.y, start.x - middle.x)) };
		armies.push_back(army);
	}
	if (armies.empty() || units <= 0)
	{
		AuthorityLog("the melee of the scenario \"%s\" has no players with a start, or no units", path.c_str());
		return;
	}
	// The sector of each army: from half way to the army before it, around the middle, to half way to the next one.
	std::vector<size_t> order(armies.size());
	for (size_t i = 0; i < order.size(); ++i)
		order[i] = i;
	struct ByAngle
	{
		const std::vector<Army>* armies;
		bool operator()(size_t a, size_t b) const { return (*armies)[a].angle < (*armies)[b].angle; }
	};
	ByAngle byAngle = { &armies };
	std::sort(order.begin(), order.end(), byAngle);
	for (size_t n = 0; n < order.size(); ++n)
	{
		const Army& army = armies[order[n]];
		const Real before = armies[order[(n + order.size() - 1) % order.size()]].angle;
		const Real after = armies[order[(n + 1) % order.size()]].angle;
		Real gapBefore = army.angle - before;
		Real gapAfter = after - army.angle;
		while (gapBefore <= 0.0f)
			gapBefore += 2.0f * PI;
		while (gapAfter <= 0.0f)
			gapAfter += 2.0f * PI;
		if (order.size() == 1)
			gapBefore = gapAfter = PI;
		const Real low = army.angle - gapBefore / 2.0f;
		const Real high = army.angle + gapAfter / 2.0f;

		Player* player = army.player;
		player->getMoney()->withdraw(player->getMoney()->countMoney(), FALSE);
		Int made = 0;
		Int refused = 0;
		const std::vector<MeleeKind> front = meleeKinds(player, units, dense);
		const Real reach = placeMeleeArmy(player, front, middle, low, high, inner, made, refused);
		Real reserveReach = 0.0f;
		if (reserve > 0)
		{
			const std::vector<MeleeKind> back = meleeKinds(player, reserve, dense);
			reserveReach = placeMeleeArmy(player, back, middle, low, high, std::max(reserveFrom, reach), made, refused);
		}
		std::string names;
		for (size_t k = 0; k < front.size(); ++k)
			names += (k > 0 ? ", " : "") + std::string(front[k].thing->getName().str());
		if (n == 0)
			AuthorityLog("melee: the units of each faction %s", unitsOfButtons().empty() ? "by their side alone (no buttons of the game here)" : "that a button builds");
		AuthorityLog("melee: slot %d, player %d of %s: %d units made (%d places cut off from the middle), sector %.0f to %.0f degrees, rows to %.0f%s; %s",
			army.slot, player->getPlayerIndex(), player->getPlayerTemplate() != nullptr ? player->getPlayerTemplate()->getSide().str() : "?", made, refused,
			low * 180.0f / PI, high * 180.0f / PI, reach, reserve > 0 ? "" : " (no reserve)", names.c_str());
		if (reserve > 0)
			AuthorityLog("  its reserve to %.0f", reserveReach);
		if (attackSeconds >= 0.0f)
		{
			ScenarioAttack attack;
			attack.slot = army.slot;
			attack.frame = TheGameLogic->getFrame() + static_cast<UnsignedInt>(attackSeconds * LOGICFRAMES_PER_SECOND);
			attack.every = static_cast<UnsignedInt>(attackEvery * LOGICFRAMES_PER_SECOND);
			attack.guardAircraft = TRUE;
			attacks.push_back(attack);
		}
	}
	s_meleeRuns = TRUE;
	s_meleeMiddle = middle;
	// TheSuperHackers @bugfix tedovichka 05/11/2026 Nobody is defeated in the melee: a network game defeats a player whose
	// last building that counts for victory falls, and blows up whatever he still has (VictoryConditions, killPlayer).
	// The bases stand among the reserves of the armies: on a test stand of v161 five of the eight players lost theirs in
	// the first 21 seconds, and their armies of 500 went up at once, to the eye at random. The benchmark ends with its
	// time, or when its spectator leaves.
	TheVictoryConditions->setVictoryConditions(0);
	AuthorityLog("melee: nobody is defeated, the game ends with its time");
}

// The log tells when a structure of the scenario falls or changes hands, and what hit it last: a player of a
// network game is defeated with his last building that counts for victory.
static void watchScenarioStructures()
{
	for (size_t i = 0; i < s_scenarioStructures.size(); ++i)
	{
		ScenarioStructure& watched = s_scenarioStructures[i];
		if (watched.reported)
			continue;
		const Object* object = TheGameLogic->findObjectByID(watched.id);
		const Player* owner = object != nullptr ? object->getControllingPlayer() : nullptr;
		if (object != nullptr && !object->isEffectivelyDead() && owner != nullptr && owner->getPlayerIndex() == watched.playerIndex)
			continue;
		watched.reported = TRUE;
		const BodyModuleInterface* body = object != nullptr ? object->getBodyModule() : nullptr;
		const DamageInfo* damage = body != nullptr ? body->getLastDamageInfo() : nullptr;
		AuthorityLog("the %s of player %d of the scenario %s on logic frame %u; the last damage from object %u (%s), type %d, death %d",
			watched.name.str(), watched.playerIndex, object == nullptr ? "is gone" : object->isEffectivelyDead() ? "died" : "changed hands",
			static_cast<unsigned>(TheGameLogic->getFrame()), damage != nullptr ? static_cast<unsigned>(damage->in.m_sourceID) : 0u,
			damage != nullptr && damage->in.m_sourceTemplate != nullptr ? damage->in.m_sourceTemplate->getName().str() : "none",
			damage != nullptr ? static_cast<int>(damage->in.m_damageType) : -1, damage != nullptr ? static_cast<int>(damage->in.m_deathType) : -1);
	}
}

static void applyScenario(const std::string& path, Int defaultSlot, std::vector<ScenarioAttack>& attacks)
{
	FILE* file = std::fopen(path.c_str(), "r");
	if (file == nullptr)
	{
		AuthorityLog("cannot start from the scenario \"%s\"", path.c_str());
		return;
	}
	// The parts of the players in the order of the file.
	std::vector<std::pair<Int, std::vector<std::string> > > parts(1, std::make_pair(defaultSlot, std::vector<std::string>()));
	char line[2048];
	while (std::fgets(line, sizeof(line), file) != nullptr)
	{
		Int slot;
		char word[64];
		if (std::sscanf(line, "%63s", word) != 1 || word[0] == '#')
			continue;
		if (std::strcmp(word, "slot") == 0 && std::sscanf(line, "%*s %d", &slot) == 1)
			parts.push_back(std::make_pair(slot, std::vector<std::string>()));
		else
			parts.back().second.push_back(line);
	}
	std::fclose(file);
	for (size_t i = 0; i < parts.size(); ++i)
	{
		if (i == 0 && parts.size() > 1 && parts[0].second.empty())
			continue;
		// The melee of a benchmark: the lines before any part of a slot are for every player.
		bool melee = false;
		for (size_t l = 0; i == 0 && l < parts[0].second.size() && !melee; ++l)
			melee = parts[0].second[l].compare(0, 6, "melee ") == 0;
		if (melee)
		{
			applyMelee(path, parts[0].second, attacks);
			continue;
		}
		applyScenarioPart(path, parts[i].second, parts[i].first, attacks);
	}
	const size_t attackMoves = static_cast<size_t>(std::count_if(attacks.begin(), attacks.end(),
		[](const ScenarioAttack& attack) { return attack.kind == ScenarioAttack::ATTACK_MOVE; }));
	if (attackMoves > 0)
	{
		const Coord3D middle = middleOfStarts();
		AuthorityLog("the units of %u players of the scenario attack-move to %.0f %.0f", static_cast<unsigned>(attackMoves), middle.x, middle.y);
	}
}

/// How often the server looks for changes of private state, like production queues.
const UnsignedInt PRIVATE_STATE_INTERVAL = 3;

/// The frame of the PRIVATE_STATE_INTERVAL frames on which the private state of an object goes (sendOwnedObjects): its
/// id mixed first, so that ids that come in steps of the interval, like a unit and the two objects made with it, still
/// spread over all the frames.
static UnsignedInt privateStateTurn(ObjectID id)
{
	return ((static_cast<UnsignedInt>(id) * 0x9E3779B1u) >> 16) % PRIVATE_STATE_INTERVAL;
}

/// Progress alone, like a growing production percentage, is sent at most this often: four times a second,
/// which the client draws smoothly. At 60 frames a second six frames sent it ten times a second for each
/// object, hundreds of events a second for a player with a big base, which held up his orders behind them.
#define PROGRESS_INTERVAL (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND / 4))
/// How often the server checks for defeated players.
const UnsignedInt GAME_RESULT_INTERVAL = 15;
/// How often the spectators get the numbers of the players for their list: once a second.
#define SPECTATOR_STATS_INTERVAL (static_cast<UnsignedInt>(LOGICFRAMES_PER_SECOND))

void recordFX(const FXList& fx, const Coord3D* primary, const Matrix3D* primaryMtx, Real primarySpeed,
	const Coord3D* secondary, Real overrideRadius, const Object* primaryObject, const Object* secondaryObject)
{
	if (!TheGameLogic->isInGame())
		return;
	s_recordedFX.push_back(ReplicatedFXEvent());
	ReadReplicatedFXEvent(fx, primary, primaryMtx, primarySpeed, secondary, overrideRadius, primaryObject, secondaryObject, s_recordedFX.back());
	if (s_hiddenShooterOwner >= 0)
	{
		s_recordedFX.back().primaryOwner = s_hiddenShooterOwner;
		s_recordedFX.back().friendsOnly = TRUE;
	}
	++s_totalFXRecorded;
}

void recordAttachedParticles(const ParticleSystemTemplate* tmpl, const Object* object)
{
	if (!TheGameLogic->isInGame() || tmpl == nullptr || object == nullptr)
		return;
	s_recordedParticles.push_back(ReplicatedAttachedParticles());
	ReplicatedAttachedParticles& event = s_recordedParticles.back();
	event.objectID = static_cast<UnsignedInt>(object->getID());
	event.templateName = tmpl->getName();
	event.position = *object->getPosition();
}

/// The game logic places the system and sets it up after this, so it is read at the end of the frame.
void recordLogicParticles(ParticleSystem& system)
{
	s_newLogicParticles.push_back(system.getSystemID());
}

void recordScorch(const Coord3D& position, Real radius, Int type)
{
	if (!TheGameLogic->isInGame())
		return;
	LogicScorch scorch;
	scorch.event.position = position;
	scorch.event.radius = radius;
	scorch.event.type = type;
	scorch.age = 0;
	scorch.slotsTold = 0;
	s_logicScorches.push_back(scorch);
}

void recordFoliageHit(const Coord3D& position, Real radius, Bool fire)
{
	if (!TheGameLogic->isInGame())
		return;
	// A stream of flames hits one place many times a second, and the ring of a nuclear blast grows by a little each frame.
	const Real SAME_PLACE = 8.0f;
	for (std::list<LogicFoliageHit>::reverse_iterator it = s_logicFoliageHits.rbegin(); it != s_logicFoliageHits.rend(); ++it)
	{
		if (it->age > LOGICFRAMES_PER_SECOND)
			break;
		if (it->event.fire == fire && radius <= it->event.radius + SAME_PLACE
			&& sqr(it->event.position.x - position.x) + sqr(it->event.position.y - position.y) <= sqr(SAME_PLACE))
			return;
	}
	LogicFoliageHit hit;
	hit.event.position = position;
	hit.event.radius = radius;
	hit.event.fire = fire;
	hit.age = 0;
	hit.slotsTold = 0;
	s_logicFoliageHits.push_back(hit);
}

void recordStealthRevealed(const Object& detector, const Object& found, Int enemyEvaMessage, Int ownEvaMessage)
{
	if (!TheGameLogic->isInGame())
		return;
	for (Int own = 0; own < 2; ++own)
	{
		const Player* player = own ? found.getControllingPlayer() : detector.getControllingPlayer();
		if (player == nullptr)
			continue;
		ReplicatedStealthRevealed revealed;
		revealed.playerIndex = player->getPlayerIndex();
		revealed.own = own != 0;
		revealed.trap = found.isKindOf(KINDOF_MINE) || found.isKindOf(KINDOF_BOOBY_TRAP) || found.isKindOf(KINDOF_DEMOTRAP);
		revealed.position = *found.getPosition();
		const Int message = own ? ownEvaMessage : enemyEvaMessage;
		if (message > EVA_Invalid && message < EVA_COUNT)
			revealed.evaMessage = TheEvaMessageNames[message];
		s_recordedReveals.push_back(revealed);
	}
}

void recordLaser(const Drawable& laser, const Object* parent, const Object* target, const Coord3D& start, const Coord3D& end,
	Bool endFollowsTarget, const AsciiString& parentBoneName, Int sizeDeltaFrames)
{
	if (!TheGameLogic->isInGame())
		return;
	// TheSuperHackers @bugfix tedovichka 09/11/2026 A beam with no object is a drawable that the logic makes and moves
	// itself, like those of the Particle Uplink Cannon: every player sees it, as in the game, from its start through
	// its moves (ParticleUplinkCannonUpdate inits it again every frame) to its end.
	if (laser.getObject() == nullptr)
	{
		const UnsignedInt id = static_cast<UnsignedInt>(laser.getID());
		ReplicatedBeamEvent beam;
		beam.beamID = id;
		beam.start = start;
		beam.end = end;
		if (s_liveBeams.count(id) == 0 || sizeDeltaFrames != 0)
		{
			beam.action = ReplicatedBeamEvent::BEAM_START;
			beam.templateName = laser.getTemplate() != nullptr ? laser.getTemplate()->getName() : AsciiString::TheEmptyString;
			beam.frames = sizeDeltaFrames;
			if (beam.templateName.isEmpty())
				return;
			s_liveBeams.insert(id);
		}
		else
		{
			beam.action = ReplicatedBeamEvent::BEAM_MOVE;
		}
		++s_beamEventCounts[beam.action];
		s_recordedBeams.push_back(beam);
		return;
	}
	s_recordedLasers.push_back(ReplicatedLaserEvent());
	ReadReplicatedLaserEvent(laser, parent, target, start, end, endFollowsTarget, parentBoneName, sizeDeltaFrames, s_recordedLasers.back());
}

/// A beam with no object narrows or goes: only those that the clients were told of.
void recordLaserChange(const Drawable& laser, UnsignedInt decayFrames, Bool ended)
{
	const UnsignedInt id = static_cast<UnsignedInt>(laser.getID());
	if (s_liveBeams.count(id) == 0)
		return;
	ReplicatedBeamEvent beam;
	beam.beamID = id;
	if (ended)
	{
		beam.action = ReplicatedBeamEvent::BEAM_END;
		s_liveBeams.erase(id);
	}
	else
	{
		beam.action = ReplicatedBeamEvent::BEAM_DECAY;
		beam.frames = static_cast<Int>(decayFrames);
	}
	++s_beamEventCounts[beam.action];
	s_recordedBeams.push_back(beam);
}

struct ServerSettings
{
	uint16_t port = 8088;
	uint32_t bindAddress = 0;              ///< The address the UDP port is on, in host byte order; 0 for every interface
	std::string gameOptions;
	std::vector<uint64_t> joinTokens;
	std::vector<uint64_t> spectatorTokens;
	uint32_t waitForPlayersSeconds = 120;
	uint32_t spectatorDelaySeconds = 30;   ///< Spectators watch the game this far behind, so they cannot scout for a player
	std::string broadcast;                 ///< The relay of the lobby that gives the game to its spectators, http://a.b.c.d:port/path
	uint64_t broadcastToken = 0;           ///< Shows the relay that the broadcast comes from this game
	uint32_t broadcastKeyframeSeconds = 10; ///< How often the broadcast carries the whole view, where new spectators start
	std::string broadcastFile;             ///< The broadcast also goes to this file, as the relay would get it: a recording, as for the benchmark
	uint32_t broadcastFileFrom = 0;        ///< From this second of the game on, with a keyframe at its start
	uint32_t broadcastFileSeconds = 0;     ///< For this many seconds of the game, 0 to the end
	uint32_t rejoinWindowSeconds = 180;    ///< How long the game waits in total for each player who lost the connection
	// TheSuperHackers @feature tedovichka 04/11/2026 The times of the waits, set shorter by tests, which need not wait out a minute.
	uint32_t voteWaitSeconds = VOTE_WAIT_SECONDS;         ///< What a vote to wait adds for a player the game waits for
	uint32_t pauseSeconds = PAUSE_SECONDS;                ///< The pause that the players agreed to
	// TheSuperHackers @feature tedovichka 19/12/2026 The pause of a match of one human against computer players: it lasts
	// until he goes on, at most this long, then the match ends as one that every player left, which frees the game slot.
	uint32_t soloPauseSeconds = SOLO_PAUSE_SECONDS;
	uint32_t pauseRequestSeconds = PAUSE_REQUEST_SECONDS; ///< The time to agree to a pause that a player asked for
	uint32_t lostAfterSeconds = 10;        ///< The silence after which the others hear of a player and the game waits for him
	uint32_t timeoutSeconds = 15;          ///< The silence after which his session ends; he may connect again
	// TheSuperHackers @feature tedovichka 04/11/2026 For the matches of test stands: the game runs so many times as fast
	// as the real time, the same frames with the same commands at the same frames, only sooner.
	uint32_t timeScale = 1;
	std::string statusFile;                ///< Where the server writes its state every second for the lobby service
	uint32_t fakeLatencyMinMs = 0;         ///< For tests: every client gets a round trip time between these two
	uint32_t fakeLatencyMaxMs = 0;
	uint32_t testFrames = 0;               ///< For tests: a game of computer players only, which ends after this many frames
	uint32_t testSpeed = 1;                ///< For tests of computer players: times the real time the game runs at, 0 as fast as it can
	uint32_t waitForSpectators = 0;        ///< A benchmark of the lobby: the game starts once this many spectators are in, and ends when they all left
	std::string namesFile;                 ///< Where the server writes its numbers of things, powers, upgrades, sciences and orders with their names, for a client of another engine
	bool testViews = false;                ///< For tests of computer players: the views of every player, as if each had a client
	double slowFrameMs = 1000.0 / FRAMES_PER_SECOND; ///< A logic update that takes longer goes into the log with where its time went
	bool slowFrameModules = false;         ///< The report of a slow frame names its longest module updates, which times them all
	std::string frameTimes;                ///< For benchmarks: each frame of the server into this file, its logic and all its work in ms
	bool viewsCheck = false;               ///< For tests: the oracle of the views also answers the slow way and counts the answers that differ
	uint32_t profileHz = 0;                ///< Samples of the main thread a second into <config>.profile.txt, 0 for none
	bool replay = false;                   ///< Writes the replay of the game into <config>.rep, which the normal game plays
	std::string playReplay;                ///< A match without players that plays this replay for spectators (ServerReplay.h)
	uint32_t playbackSnapshotSeconds = 30; ///< A playback keeps a snapshot every so many seconds of the game to go back to, 0 for none
	uint32_t playbackSnapshots = 24;       ///< The snapshots of a playback at once, beside the one of its start
	bool replayKeys = true;                ///< A match that writes its replay keeps its autosaves as the keys of the replay (ServerReplay.h)
	bool playbackKeys = false;             ///< A playback writes the keys of its replay, one every autosaveSeconds: for a replay without them
	bool overlapStats = false;             ///< For tests of moves: the ground vehicles that stand in each other, in the 10-second lines
	// TheSuperHackers @feature tedovichka 13/11/2026 For tests of moves: every unit that walks or drives into this file every
	// moveTraceEvery logic frames, with what its AI does, to see who stands still and why.
	std::string moveTrace;
	uint32_t moveTraceEvery = 15;
	std::string shroudTrace;               ///< For tests: what the player of scenarioSlot sees of the map, every 5 frames into this file
	bool memoryReport = false;             ///< At the end of the game, the memory of each pool and of the process into the log
	std::string prioritySearch = "bounded"; ///< How hunting units weigh targets: bounded, full (the old way) or check (both, compared)
	std::string stealthWake = "bounded";   ///< How a revealed unit finds the idle enemies that see it: bounded, full or check
	std::string census = "on";             ///< How players count their objects by template: on (by census), off (through the teams) or check (both, compared)
	std::string scriptIndex = "on";        ///< How scripts and groups are found by name: on (by index), off (through the lists) or check (both, compared)
	// TheSuperHackers @tweak tedovichka 08/11/2026 The fast path search, the square of spots and the lines kept while in
	// the same cells are the defaults: in the bench of 32 players with
	// two teams the paths waited no longer (1,900 waiting on average with classic, 11 with these), and the logic took
	// 72.7 s for logic frames 900-3600 against 92.3 s with classic and point (efcbfebb, 7e313572; two runs each, efficiency cores).
	// classic, point and exact still play as the game did, for comparisons.
	std::string pathSearch = "fast";       ///< How the paths of units are found: classic, fast or fast-local (Pathfinder::PathSearchMode)
	std::string groupSpots = "square";     ///< Where a group told to attack-move goes: point (all to it) or square (a spot each around it, AIGroup::setSquareSpots)
	std::string pathFollow = "cell";       ///< How a unit checks the lines of its path: exact (every frame) or cell (kept while in the same cells, Pathfinder::setCellPathFollow)
	std::string blockedCount = "classic";  ///< How long a unit stopped by another counts as blocked: classic (set back each frame, as the game did), steady (Pathfinder::setSteadyBlockedCount), or detour (steady, and it goes around after half a second, Pathfinder::setBlockedDetour)
	// TheSuperHackers @performance tedovichka 04/12/2026 Pairs of projectiles of one team in the same cells: classic (each pair
	// noted and tested, as the game did) or friends-pass (passed over when both ignore the projectiles of friends,
	// PartitionManager::setSkipFriendProjectilePairs). 288 toxin rebels firing at one target: partition 72-177 ms a frame
	// in classic, 1.45 million of the 1.48 million pairs a frame were of one team.
	std::string projectilePairs = "classic";
	std::string scenario;                  ///< The army and base that the player of scenarioSlot starts with, and those of the slots of its parts, see applyScenario()
	Int scenarioSlot = 0;
	bool deterministic = false;            ///< For tests: the same game whatever the speed, with the CRC of the world in the log
	uint32_t crcEvery = 300;               ///< For deterministic tests: the logic frames from one CRC of the world to the next
	bool crcLog = false;                   ///< For tests of replays: the CRC of the world every crcEvery frames, without deterministic paths
	uint32_t crcObjectsFrame = 0;          ///< For deterministic tests and crcLog: the frame of the CRC of each object, and of <config>.crc<frame>.bin, 0 for none
	uint32_t crcDumpObject = 0;            ///< For deterministic tests and crcLog: the object whose CRC data goes to <config>.object<id>.bin on that frame
	uint32_t crcObjectsEvery = 0;          ///< For deterministic tests and crcLog: the saved state of every object every so many logic frames, 0 for none
	uint32_t workerThreads = 3;            ///< Threads beside the main one for the views and snapshots of the clients, 0 for none
	uint32_t snapshotsPerSecond = 30;      ///< How often the clients get the world, which draw the frames between; at most the logic rate
	uint32_t snapshotBytes = 32 * 1024;    ///< The most a snapshot carries, the rest of the differences with the next ones; 0 for no limit
	uint32_t logicFramesPerSecond = 0;     ///< The rate of the logic this config asks for, 0 for any: it is set when the game loads (GameCommon.h)
	bool motionTracks = true;              ///< The states carry tracks of motion (MotionTracker.h); 0 sends where the objects are, for tests
	int32_t motionAngle = 0;               ///< How far a heading may stray from its track, in steps of 65536 a turn; 0 for the tracker's own
	std::string testTrace;                 ///< For tests: the views of the active players go to <testTrace>.p<player>.trace
	uint32_t testTraceFrom = 0;            ///< from this logic frame on, at every snapshot frame
	// TheSuperHackers @feature tedovichka 21/12/2026 The saved games of the game (ServerSaves.h): the folder of the saves, the one
	// autosave that each overwrites, the save that the game plays on from, and for tests a save at a logic frame.
	std::string saveDir;                   ///< The folder of the saves, <folder of the config>/saves by default
	uint32_t autosaveSeconds = 30;         ///< An autosave every so many seconds of the game, over the one before; 0 for none
	std::string loadGame;                  ///< A saved game to play on from, instead of a new game of the game options
	uint32_t saveAtFrame = 0;              ///< For tests: a save at the first logic frame from this one on, 0 for none
	uint32_t maxSaves = 10;                ///< The saves that the players asked for that the folder keeps, the oldest go first
	bool savePathMap = true;               ///< Saves keep the map of the pathfinder too (ServerSaves::setSavePathMap), 0 for none
	// For det4-save: the updates of the logic from frame crcTraceFrom on, crcTraceFrames of them, each with the CRCs of the
	// parts of the world and of each object after it (<config>.trace<frame>.txt), and what the logic does in them, line by
	// line, each with the frame and the object whose module updates (<config>.events.txt, Common/LogicTrace.h).
	uint32_t crcTraceFrom = 0;
	uint32_t crcTraceFrames = 0;
};

/// The slot of a key "slot<n>", -1 for other keys.
Int slotOfKey(const std::string& key)
{
	if (key.size() < 5 || key.size() > 6 || key.compare(0, 4, "slot") != 0)
		return -1;
	Int slot = 0;
	for (size_t i = 4; i < key.size(); ++i)
	{
		if (key[i] < '0' || key[i] > '9')
			return -1;
		slot = slot * 10 + (key[i] - '0');
	}
	if (key.size() == 6 && key[4] == '0')
		return -1; // "slot05" is not a slot
	return slot < MAX_SLOTS ? slot : -1;
}

std::string trim(const std::string& text)
{
	size_t begin = 0;
	size_t end = text.size();
	while (begin < end && (text[begin] == ' ' || text[begin] == '\t'))
		++begin;
	while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' || text[end - 1] == '\n'))
		--end;
	return text.substr(begin, end - begin);
}

bool parseHex64(const std::string& text, uint64_t& out)
{
	if (text.empty() || text.size() > 16)
		return false;
	uint64_t value = 0;
	for (size_t i = 0; i < text.size(); ++i)
	{
		const char c = text[i];
		uint64_t digit;
		if (c >= '0' && c <= '9')
			digit = static_cast<uint64_t>(c - '0');
		else if (c >= 'a' && c <= 'f')
			digit = static_cast<uint64_t>(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			digit = static_cast<uint64_t>(c - 'A' + 10);
		else
			return false;
		value = (value << 4) | digit;
	}
	out = value;
	return true;
}

// The times of the waits within what works: a silent player is lost after 2 s at least, and his session ends at least a
// second later, at most after 15 s, before his client gives up and says goodbye (see AuthoritativeServer::run). Each
// prints into the log as it is taken.
void clampWaitTimes(ServerSettings& settings)
{
	const auto within = [](uint32_t value, uint32_t low, uint32_t high) { return value < low ? low : value > high ? high : value; };
	settings.timeoutSeconds = within(settings.timeoutSeconds, 3, 15);
	settings.lostAfterSeconds = within(settings.lostAfterSeconds, 2, settings.timeoutSeconds - 1);
	settings.voteWaitSeconds = within(settings.voteWaitSeconds, 5, 600);
	settings.pauseSeconds = within(settings.pauseSeconds, 5, 600);
	settings.soloPauseSeconds = within(settings.soloPauseSeconds, 5, 7 * 24 * 60 * 60);
	settings.pauseRequestSeconds = within(settings.pauseRequestSeconds, 3, 120);
	settings.timeScale = within(settings.timeScale, 1, 8);
	if (settings.timeScale > 1)
		AuthorityLog("the game runs %u times as fast as the real time, for a test stand: its times in seconds are seconds of the game, "
			"those of the connections real ones", static_cast<unsigned>(settings.timeScale));
	AuthorityLog("a silent player is lost after %u s and his session ends after %u s; the game waits %u s in all for each who lost "
		"the connection, a vote to wait adds %u s; a pause lasts %u s, and the others have %u s to agree to it; the pause of a match "
		"of one human against computer players lasts until he goes on, at most %u s",
		static_cast<unsigned>(settings.lostAfterSeconds), static_cast<unsigned>(settings.timeoutSeconds),
		static_cast<unsigned>(settings.rejoinWindowSeconds), static_cast<unsigned>(settings.voteWaitSeconds),
		static_cast<unsigned>(settings.pauseSeconds), static_cast<unsigned>(settings.pauseRequestSeconds),
		static_cast<unsigned>(settings.soloPauseSeconds));
}

/// The numbers that this engine gives to what goes over the network, with their names: a client of another engine, which
/// loads the same rules in another order, turns them into its own.
bool writeNames(const std::string& path, uint32_t checksum)
{
	std::FILE *file = std::fopen(path.c_str(), "wb");
	if (file == nullptr)
		return false;
	std::fprintf(file, "names 1\ndata %08X\n", static_cast<unsigned>(checksum));
	std::vector<const ThingTemplate *> things;
	for (const ThingTemplate *thing = TheThingFactory->firstTemplate(); thing != nullptr; thing = thing->friend_getNextTemplate())
		things.push_back(thing);
	for (size_t i = things.size(); i-- > 0; )
		std::fprintf(file, "thing %d %s\n", things[i]->getTemplateID(), things[i]->getName().str());
	for (Int i = 0; i < TheSpecialPowerStore->getNumSpecialPowers(); ++i)
	{
		const SpecialPowerTemplate *power = TheSpecialPowerStore->getSpecialPowerTemplateByIndex(i);
		std::fprintf(file, "power %u %s\n", static_cast<unsigned>(power->getID()), power->getName().str());
	}
	Int index = 0;
	for (const UpgradeTemplate *upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext(), ++index)
		std::fprintf(file, "upgrade %d %s\n", index, upgrade->getUpgradeName().str());
	const std::vector<AsciiString> sciences = TheScienceStore->friend_getScienceNames();
	for (size_t i = 0; i < sciences.size(); ++i)
		std::fprintf(file, "science %u %s\n", static_cast<unsigned>(i), sciences[i].str());
	for (Int type = GameMessage::MSG_BEGIN_NETWORK_MESSAGES + 1; type < GameMessage::MSG_BEGIN_DEBUG_NETWORK_MESSAGES; ++type)
		std::fprintf(file, "order %d %s\n", type, GameMessage::getCommandTypeAsString(static_cast<GameMessage::Type>(type)));
	const bool written = std::ferror(file) == 0;
	return std::fclose(file) == 0 && written;
}

bool loadSettings(const std::string& path, ServerSettings& out)
{
	FILE* file = std::fopen(path.c_str(), "r");
	if (file == nullptr)
	{
		AuthorityLog("cannot open the config file \"%s\"", path.c_str());
		return false;
	}

	out.joinTokens.assign(MAX_SLOTS, 0);
	bool ok = true;
	char line[8192];
	int lineNumber = 0;
	while (std::fgets(line, sizeof(line), file) != nullptr)
	{
		++lineNumber;
		const std::string text = trim(line);
		if (text.empty() || text[0] == '#')
			continue;
		const size_t equals = text.find('=');
		if (equals == std::string::npos)
		{
			AuthorityLog("line %d has no '='", lineNumber);
			ok = false;
			continue;
		}
		const std::string key = trim(text.substr(0, equals));
		const std::string value = trim(text.substr(equals + 1));

		if (key == "bindAddress")
		{
			// 127.0.0.1 for a server that only the tunnel of its lobby or node reaches.
			if (!UdpSocket::parseIPv4(value.c_str(), out.bindAddress))
			{
				AuthorityLog("config: bindAddress is not an IPv4 address: %s", value.c_str());
				return false;
			}
		}
		else if (key == "port")
		{
			const long port = std::strtol(value.c_str(), nullptr, 10);
			if (port <= 0 || port > 65535)
			{
				AuthorityLog("invalid port \"%s\"", value.c_str());
				ok = false;
			}
			out.port = static_cast<uint16_t>(port);
		}
		else if (key == "gameOptions")
		{
			out.gameOptions = value;
		}
		else if (key == "prioritySearch")
		{
			if (value != "bounded" && value != "full" && value != "check")
			{
				AuthorityLog("prioritySearch is bounded, full or check, not \"%s\"", value.c_str());
				ok = false;
			}
			out.prioritySearch = value;
		}
		else if (key == "stealthWake")
		{
			if (value != "bounded" && value != "full" && value != "check")
			{
				AuthorityLog("stealthWake is bounded, full or check, not \"%s\"", value.c_str());
				ok = false;
			}
			out.stealthWake = value;
		}
		else if (key == "census")
		{
			if (value != "on" && value != "off" && value != "check")
			{
				AuthorityLog("census is on, off or check, not \"%s\"", value.c_str());
				ok = false;
			}
			out.census = value;
		}
		else if (key == "pathFollow")
		{
			if (value != "exact" && value != "cell")
			{
				AuthorityLog("pathFollow is exact or cell, not \"%s\"", value.c_str());
				ok = false;
			}
			out.pathFollow = value;
		}
		else if (key == "blockedCount")
		{
			if (value != "classic" && value != "steady" && value != "detour")
			{
				AuthorityLog("blockedCount is classic, steady or detour, not \"%s\"", value.c_str());
				ok = false;
			}
			out.blockedCount = value;
		}
		else if (key == "groupSpots")
		{
			if (value != "point" && value != "square")
			{
				AuthorityLog("groupSpots is point or square, not \"%s\"", value.c_str());
				ok = false;
			}
			out.groupSpots = value;
		}
		else if (key == "projectilePairs")
		{
			if (value != "classic" && value != "friends-pass")
			{
				AuthorityLog("projectilePairs is classic or friends-pass, not \"%s\"", value.c_str());
				ok = false;
			}
			out.projectilePairs = value;
		}
		else if (key == "pathSearch")
		{
			if (value != "classic" && value != "fast" && value != "fast-local")
			{
				AuthorityLog("pathSearch is classic, fast or fast-local, not \"%s\"", value.c_str());
				ok = false;
			}
			out.pathSearch = value;
		}
		else if (key == "scriptIndex")
		{
			if (value != "on" && value != "off" && value != "check")
			{
				AuthorityLog("scriptIndex is on, off or check, not \"%s\"", value.c_str());
				ok = false;
			}
			out.scriptIndex = value;
		}
		else if (key == "workerThreads")
		{
			out.workerThreads = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
			if (out.workerThreads > 16)
				out.workerThreads = 16;
		}
		else if (key == "deterministic")
		{
			out.deterministic = value == "1";
		}
		else if (key == "crcLog")
		{
			out.crcLog = value == "1";
		}
		else if (key == "crcEvery")
		{
			out.crcEvery = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
			if (out.crcEvery == 0)
				out.crcEvery = 1;
		}
		else if (key == "crcObjectsFrame")
		{
			out.crcObjectsFrame = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "crcObjectsEvery")
		{
			out.crcObjectsEvery = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "crcDumpObject")
		{
			out.crcDumpObject = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "scenario")
		{
			out.scenario = value;
		}
		else if (key == "scenarioSlot")
		{
			out.scenarioSlot = std::atoi(value.c_str());
		}
		else if (key == "replay")
		{
			out.replay = value == "1";
		}
		else if (key == "saveDir")
		{
			out.saveDir = value;
		}
		else if (key == "autosaveSeconds")
		{
			out.autosaveSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "loadGame")
		{
			out.loadGame = value;
		}
		else if (key == "saveAtFrame")
		{
			out.saveAtFrame = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "maxSaves")
		{
			out.maxSaves = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "savePathMap")
		{
			out.savePathMap = value != "0";
		}
		else if (key == "crcTraceFrom")
		{
			out.crcTraceFrom = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "crcTraceFrames")
		{
			out.crcTraceFrames = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "overlapStats")
		{
			out.overlapStats = value == "1";
		}
		else if (key == "moveTrace")
		{
			out.moveTrace = value;
		}
		else if (key == "moveTraceEvery")
		{
			out.moveTraceEvery = std::max<uint32_t>(1, static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10)));
		}
		else if (key == "shroudTrace")
		{
			out.shroudTrace = value;
		}
		else if (key == "memoryReport")
		{
			out.memoryReport = value == "1";
		}
		else if (key == "profileHz")
		{
			out.profileHz = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "testFrames")
		{
			out.testFrames = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "testTrace")
		{
			out.testTrace = value;
		}
		else if (key == "testTraceFrom")
		{
			out.testTraceFrom = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "motionAngle")
		{
			out.motionAngle = static_cast<int32_t>(std::strtol(value.c_str(), nullptr, 10));
		}
		else if (key == "motionTracks")
		{
			out.motionTracks = value != "0";
		}
		else if (key == "snapshotsPerSecond")
		{
			out.snapshotsPerSecond = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "snapshotBytes")
		{
			out.snapshotBytes = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "logicFramesPerSecond")
		{
			out.logicFramesPerSecond = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "playReplay")
		{
			out.playReplay = value;
		}
		else if (key == "playbackSnapshotSeconds")
			out.playbackSnapshotSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		else if (key == "playbackSnapshots")
			out.playbackSnapshots = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		else if (key == "replayKeys")
			out.replayKeys = value != "0";
		else if (key == "playbackKeys")
			out.playbackKeys = value == "1";
		else if (key == "testSpeed")
		{
			out.testSpeed = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "waitForSpectators")
		{
			out.waitForSpectators = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "namesFile")
		{
			out.namesFile = value;
		}
		else if (key == "testViews")
		{
			out.testViews = value == "1";
		}
		else if (key == "slowFrameMs")
		{
			out.slowFrameMs = std::strtod(value.c_str(), nullptr);
		}
		else if (key == "frameTimes")
		{
			out.frameTimes = value;
		}
		else if (key == "slowFrameModules")
		{
			out.slowFrameModules = value == "1";
		}
		else if (key == "viewsCheck")
		{
			out.viewsCheck = value == "1";
		}
		else if (key == "waitForPlayersSeconds")
		{
			out.waitForPlayersSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "spectatorDelaySeconds")
		{
			out.spectatorDelaySeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "rejoinWindowSeconds")
		{
			out.rejoinWindowSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "voteWaitSeconds")
		{
			out.voteWaitSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "pauseSeconds")
		{
			out.pauseSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "soloPauseSeconds")
		{
			out.soloPauseSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "pauseRequestSeconds")
		{
			out.pauseRequestSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "lostAfterSeconds")
		{
			out.lostAfterSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "timeoutSeconds")
		{
			out.timeoutSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "timeScale")
		{
			out.timeScale = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "fakeLatencyMinMs")
		{
			out.fakeLatencyMinMs = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "fakeLatencyMaxMs")
		{
			out.fakeLatencyMaxMs = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "statusFile")
		{
			out.statusFile = value;
		}
		else if (key == "broadcast")
		{
			NetAddress relay;
			std::string path;
			if (!parseHttpAddress(value, relay, path))
			{
				AuthorityLog("broadcast needs the address of the relay, like http://127.0.0.1:5080/relay/<game>");
				ok = false;
				continue;
			}
			out.broadcast = value;
		}
		else if (key == "broadcastFile")
		{
			out.broadcastFile = value;
		}
		else if (key == "broadcastFileFrom")
		{
			out.broadcastFileFrom = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "broadcastFileSeconds")
		{
			out.broadcastFileSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
		}
		else if (key == "broadcastToken")
		{
			if (!parseHex64(value, out.broadcastToken) || out.broadcastToken == 0)
			{
				AuthorityLog("broadcastToken needs a non zero hex token");
				ok = false;
			}
		}
		else if (key == "broadcastKeyframeSeconds")
		{
			out.broadcastKeyframeSeconds = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 10));
			if (out.broadcastKeyframeSeconds == 0)
				out.broadcastKeyframeSeconds = 1;
		}
		else if (key.compare(0, 9, "spectator") == 0 && key.size() == 10 && key[9] >= '0' && key[9] <= '9')
		{
			uint64_t token;
			if (!parseHex64(value, token) || token == 0)
			{
				AuthorityLog("%s needs a non zero hex token", key.c_str());
				ok = false;
				continue;
			}
			out.spectatorTokens.push_back(token);
		}
		else if (slotOfKey(key) >= 0)
		{
			uint64_t token;
			if (!parseHex64(value, token) || token == 0)
			{
				AuthorityLog("%s needs a non zero hex token", key.c_str());
				ok = false;
				continue;
			}
			// TheSuperHackers @bugfix tedovichka 01/11/2026 Slots 10 to 31 of a game of 32 players have two digits.
			out.joinTokens[static_cast<size_t>(slotOfKey(key))] = token;
		}
		else
		{
			AuthorityLog("unknown key \"%s\"", key.c_str());
			ok = false;
		}
	}
	std::fclose(file);

	// A replay brings its own game options.
	if (out.gameOptions.empty() && out.playReplay.empty())
	{
		AuthorityLog("gameOptions is missing");
		ok = false;
	}
	if (!out.broadcast.empty() && out.broadcastToken == 0)
	{
		AuthorityLog("broadcast needs broadcastToken");
		ok = false;
	}
	bool anySlot = out.testFrames > 0 || !out.playReplay.empty();
	for (size_t i = 0; i < out.joinTokens.size(); ++i)
		anySlot = anySlot || out.joinTokens[i] != 0;
	if (!anySlot)
	{
		AuthorityLog("no slot has a join token");
		ok = false;
	}
	return ok;
}

// TheSuperHackers @feature tedovichka 21/12/2026 The lines of the config that the logic of a match runs with, in the notes of its
// replay: its playback runs with the same (ServerReplay.h). The rate of the logic is the one the game was loaded for.
std::string replayLogicSettings(const ServerSettings& settings)
{
	char text[512];
	std::snprintf(text, sizeof(text), "logicFramesPerSecond=%u\npathSearch=%s\ngroupSpots=%s\npathFollow=%s\nblockedCount=%s\n"
		"projectilePairs=%s\nprioritySearch=%s\nstealthWake=%s\ncensus=%s\nscriptIndex=%s\ndeterministic=%d\n",
		static_cast<unsigned>(LOGICFRAMES_PER_SECOND), settings.pathSearch.c_str(), settings.groupSpots.c_str(), settings.pathFollow.c_str(),
		settings.blockedCount.c_str(), settings.projectilePairs.c_str(), settings.prioritySearch.c_str(), settings.stealthWake.c_str(),
		settings.census.c_str(), settings.scriptIndex.c_str(), settings.deterministic ? 1 : 0);
	return text;
}

// ------------------------------------------------------------------------------------------------
// Runs inside GameLogic::update after the recorder removed stray commands, and hands the logic
// the commands that arrived from the players.
class ServerCommandSource : public RecorderLiveCommandSource
{
public:
	void addCommand(Int slot, const CommandMessage& command)
	{
		Pending pending;
		pending.slot = slot;
		pending.isSelfDestruct = false;
		pending.command = command;
		m_pending.push_back(pending);
	}

	void addSelfDestruct(Int slot)
	{
		Pending pending;
		pending.slot = slot;
		pending.isSelfDestruct = true;
		m_pending.push_back(pending);
	}

	virtual void appendCommandsForFrame(UnsignedInt) override
	{
		// The first update loads the map. Its players exist from the next update on.
		if (!TheGameLogic->isInGame())
			return;

		for (size_t i = 0; i < m_pending.size(); ++i)
		{
			const Pending& pending = m_pending[i];
			Player* player = playerOfSlot(pending.slot);
			if (player == nullptr)
				continue;

			if (pending.isSelfDestruct)
			{
				// Like Network::processDestroyPlayerCommand for a player that left a network game.
				GameMessage* message = newInstance(GameMessage)(GameMessage::MSG_SELF_DESTRUCT);
				message->appendBooleanArgument(TRUE);
				message->friend_setPlayerIndex(player->getPlayerIndex());
				TheCommandList->appendMessage(message);
			}
			else
			{
				TheCommandList->appendMessage(CreateGameMessage(pending.command, player->getPlayerIndex()));
			}
		}
		m_pending.clear();
	}

private:
	struct Pending
	{
		Int slot;
		Bool isSelfDestruct;
		CommandMessage command;
	};

	std::vector<Pending> m_pending;
};

// The waits of the match for its players log as the server does, and blow up the bases of those who leave.
class ServerWaitsHost : public MatchWaitsHost
{
public:
	explicit ServerWaitsHost(ServerCommandSource& commands) : m_commands(commands) {}
	virtual void log(const std::string& line) override { AuthorityLog("%s", line.c_str()); }
	virtual void selfDestruct(int slot) override { m_commands.addSelfDestruct(slot); }

private:
	ServerCommandSource& m_commands;
};

// The order of the battle test for a player that no client orders, see applyScenario(): its units that can move
// are selected and attack-move, through the commands of its slot as if its client had sent them. With guardAircraft
// (the melee) what flies is selected apart and guards the target: the aircraft defend the middle. The units ordered,
// those that guard in guarding.
static Int orderAttackMove(ServerCommandSource& commands, Int slot, const Coord3D& target, Bool guardAircraft, Int& guarding)
{
	guarding = 0;
	const Player* player = playerOfSlot(slot);
	if (player == nullptr)
		return 0;
	CommandMessage select;
	select.type = GameMessage::MSG_CREATE_SELECTED_GROUP;
	CommandArgument argument;
	argument.type = COMMAND_ARG_BOOLEAN;
	argument.integer[0] = 1; // a new group
	select.arguments.push_back(argument);
	CommandMessage selectAircraft = select;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (object->getControllingPlayer() != player || object->isKindOf(KINDOF_STRUCTURE) || object->getAIUpdateInterface() == nullptr
			|| object->getContainedBy() != nullptr || object->isEffectivelyDead())
			continue;
		argument.type = COMMAND_ARG_OBJECTID;
		argument.integer[0] = static_cast<int32_t>(object->getID());
		(guardAircraft && object->isKindOf(KINDOF_AIRCRAFT) ? selectAircraft : select).arguments.push_back(argument);
	}
	CommandArgument location;
	location.type = COMMAND_ARG_LOCATION;
	location.real[0] = target.x;
	location.real[1] = target.y;
	location.real[2] = target.z;
	if (select.arguments.size() >= 2)
	{
		CommandMessage attack;
		attack.type = GameMessage::MSG_DO_ATTACKMOVETO;
		attack.arguments.push_back(location);
		commands.addCommand(slot, select);
		commands.addCommand(slot, attack);
	}
	if (selectAircraft.arguments.size() >= 2)
	{
		CommandMessage guard;
		guard.type = GameMessage::MSG_DO_GUARD_POSITION;
		guard.arguments.push_back(location);
		CommandArgument mode;
		mode.type = COMMAND_ARG_INTEGER;
		mode.integer[0] = GUARDMODE_NORMAL;
		guard.arguments.push_back(mode);
		commands.addCommand(slot, selectAircraft);
		commands.addCommand(slot, guard);
		guarding = static_cast<Int>(selectAircraft.arguments.size()) - 1;
	}
	return static_cast<Int>(select.arguments.size()) - 1 + guarding;
}

/// The units of a template that a player has, alive and in nothing, which an order reaches.
static void unitsOfTemplate(const Player* player, const AsciiString& name, std::vector<Object*>& out)
{
	out.clear();
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (object->getControllingPlayer() == player && object->getTemplate()->getName() == name && object->getAIUpdateInterface() != nullptr
			&& object->getContainedBy() == nullptr && !object->isEffectivelyDead())
			out.push_back(object);
	}
}

/// The object of a template nearest to a place; with notOf, one that player does not have.
static Object* nearestOfTemplate(const AsciiString& name, const Coord3D& place, const Player* notOf)
{
	Object* best = nullptr;
	Real bestDistance = 0.0f;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (object->getTemplate()->getName() != name || object->isEffectivelyDead() || (notOf != nullptr && object->getControllingPlayer() == notOf))
			continue;
		const Real dx = object->getPosition()->x - place.x;
		const Real dy = object->getPosition()->y - place.y;
		if (best == nullptr || dx * dx + dy * dy < bestDistance)
		{
			best = object;
			bestDistance = dx * dx + dy * dy;
		}
	}
	return best;
}

static const char* testMoveName(ScenarioAttack::Kind kind)
{
	return kind == ScenarioAttack::ENTER ? "enter" : kind == ScenarioAttack::CAPTURE ? "capture" : kind == ScenarioAttack::DISGUISE ? "disguise as" : kind == ScenarioAttack::POWER ? "fire"
		: kind == ScenarioAttack::EVACUATE ? "evacuate" : kind == ScenarioAttack::WATCH ? "watch" : "move";
}

/// The special powers of a player are ready at once.
static void chargePowers(Player* player)
{
	if (player == nullptr)
		return;
	const UnsignedInt now = TheGameLogic->getFrame();
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (object->getControllingPlayer() != player)
			continue;
		for (BehaviorModule** module = object->getBehaviorModules(); *module != nullptr; ++module)
		{
			SpecialPowerModuleInterface* power = (*module)->getSpecialPower();
			if (power == nullptr)
				continue;
			power->setReadyFrame(now);
			const SpecialPowerTemplate* its = power->getSpecialPowerTemplate();
			if (its != nullptr && its->isSharedNSync())
				player->expressSpecialPowerReadyFrame(its, now);
		}
	}
}

/// The hit of a strike of the scenario.
static void strikeObject(Object* object, const ScenarioAttack& strike)
{
	struct Hit { const char* name; DamageType damage; DeathType death; };
	static const Hit HITS[] =
	{
		{ "shell", DAMAGE_ARMOR_PIERCING, DEATH_NORMAL },
		{ "bullet", DAMAGE_SMALL_ARMS, DEATH_NORMAL },
		{ "missile", DAMAGE_INFANTRY_MISSILE, DEATH_NORMAL },
		{ "blast", DAMAGE_EXPLOSION, DEATH_EXPLODED },
		{ "fire", DAMAGE_FLAME, DEATH_BURNED },
	};
	const Real SHOCK_RADIUS = 50.0f;
	const Real SHOCK_TAPER = 0.5f;
	const Real SHOCK_DISTANCE = 10.0f;
	for (size_t i = 0; i < ARRAY_SIZE(HITS); ++i)
	{
		if (strike.label.compare(HITS[i].name) != 0)
			continue;
		const Real angle = object->getOrientation() + strike.degrees * PI / 180.0f;
		DamageInfo hit;
		hit.in.m_damageType = HITS[i].damage;
		hit.in.m_deathType = HITS[i].death;
		hit.in.m_sourceID = INVALID_ID;
		hit.in.m_sourcePlayerMask = 0;
		// Not less for the armor: the test wants the share.
		hit.in.m_amount = 100.0f;
		const Real taken = object->getBodyModule()->estimateDamage(hit.in);
		hit.in.m_amount = object->getBodyModule()->getMaxHealth() * strike.share * (taken > 0.0f ? hit.in.m_amount / taken : 1.0f);
		hit.in.m_shockWaveVector.x = Cos(angle) * SHOCK_DISTANCE;
		hit.in.m_shockWaveVector.y = Sin(angle) * SHOCK_DISTANCE;
		hit.in.m_shockWaveAmount = strike.shock;
		hit.in.m_shockWaveRadius = strike.shock > 0.0f ? SHOCK_RADIUS : 0.0f;
		hit.in.m_shockWaveTaperOff = SHOCK_TAPER;
		AuthorityLog("the scenario strikes object %u, %s, at %.1f %.1f", static_cast<unsigned>(object->getID()), object->getTemplate()->getName().str(),
			object->getPosition()->x, object->getPosition()->y);
		object->attemptDamage(&hit);
		return;
	}
}

/// What the player has put into the group of a strike since.
static void strikeGroup(ScenarioAttack& strike)
{
	Player* player = playerOfSlot(strike.slot);
	const Squad* group = player != nullptr ? player->getHotkeySquad(strike.group) : nullptr;
	if (group == nullptr)
		return;
	const VecObjectID ids = group->friend_getObjectIDs();
	for (size_t i = 0; i < ids.size(); ++i)
	{
		Object* object = TheGameLogic->findObjectByID(ids[i]);
		if (object != nullptr && strike.struck.insert(ids[i]).second)
			strikeObject(object, strike);
	}
}

/// The popup of a scenario, through the script action that a map's script runs, which asks for a pause.
static void runScenarioPopup(const ScenarioAttack& popup)
{
	if (TheScriptActions == nullptr || TheScriptEngine == nullptr)
		return;
	ScriptAction* action = newInstance(ScriptAction)(ScriptAction::INGAME_POPUP_MESSAGE);
	action->getParameter(0)->friend_setString(popup.label);
	action->getParameter(1)->friend_setInt(30);
	action->getParameter(2)->friend_setInt(30);
	action->getParameter(3)->friend_setInt(300);
	action->getParameter(4)->friend_setInt(TRUE);
	TheScriptActions->executeAction(action);
	deleteInstance(action);
	AuthorityLog("the popup %s of the scenario, which asks for a pause: the game %s", popup.label.str(),
		TheGameLogic->isGamePaused() ? "paused" : "did not pause");
}

/// Gives an order of a test of moves as the client of its player would: the units selected, then the message of the
/// click. It waits in s_scenarioReports for its report.
static void orderTestMove(ServerCommandSource& commands, const ScenarioAttack& order)
{
	const Player* player = playerOfSlot(order.slot);
	if (player == nullptr)
		return;
	if (order.kind == ScenarioAttack::POWER)
	{
		Object* structure = nullptr;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr && structure == nullptr; object = object->getNextObject())
		{
			if (object->getControllingPlayer() == player && object->getTemplate()->getName() == order.units && !object->isEffectivelyDead()
				&& !object->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION))
				structure = object;
		}
		SpecialPowerModuleInterface* power = nullptr;
		for (BehaviorModule** module = structure != nullptr ? structure->getBehaviorModules() : nullptr; module != nullptr && *module != nullptr && power == nullptr; ++module)
		{
			SpecialPowerModuleInterface* candidate = (*module)->getSpecialPower();
			if (candidate != nullptr && candidate->getSpecialPowerTemplate() != nullptr)
				power = candidate;
		}
		if (power == nullptr)
		{
			AuthorityLog("test of moves: slot %d has no %s with a special power to fire", order.slot, order.units.str());
			return;
		}
		power->setReadyFrame(TheGameLogic->getFrame());
		CommandMessage message;
		message.type = GameMessage::MSG_DO_SPECIAL_POWER_AT_LOCATION;
		CommandArgument argument;
		argument.type = COMMAND_ARG_INTEGER;
		argument.integer[0] = static_cast<int32_t>(power->getSpecialPowerTemplate()->getID());
		message.arguments.push_back(argument);
		CommandArgument place;
		place.type = COMMAND_ARG_LOCATION;
		place.real[0] = order.place.x;
		place.real[1] = order.place.y;
		place.real[2] = order.place.z;
		message.arguments.push_back(place);
		CommandArgument angle;
		angle.type = COMMAND_ARG_REAL;
		angle.real[0] = INVALID_ANGLE;
		message.arguments.push_back(angle);
		CommandArgument inWay;
		inWay.type = COMMAND_ARG_OBJECTID;
		inWay.integer[0] = static_cast<int32_t>(INVALID_ID);
		message.arguments.push_back(inWay);
		CommandArgument options;
		options.type = COMMAND_ARG_INTEGER;
		options.integer[0] = 0;
		message.arguments.push_back(options);
		CommandArgument source;
		source.type = COMMAND_ARG_OBJECTID;
		source.integer[0] = static_cast<int32_t>(structure->getID());
		message.arguments.push_back(source);
		commands.addCommand(order.slot, message);
		ScenarioReport report;
		report.order = order;
		report.frame = TheGameLogic->getFrame() + order.reportFrames;
		report.target = INVALID_ID;
		report.targetOwner = -1;
		report.ordered.push_back(structure->getID());
		for (Int action = 0; action < 4; ++action)
			report.beamEventsAtOrder[action] = s_beamEventCounts[action];
		s_scenarioReports.push_back(report);
		AuthorityLog("test of moves: slot %d fires %s of its %s %u at %.0f %.0f", order.slot, power->getSpecialPowerTemplate()->getName().str(),
			order.units.str(), static_cast<unsigned>(structure->getID()), order.place.x, order.place.y);
		return;
	}
	std::vector<Object*> units;
	unitsOfTemplate(player, order.units, units);
	if (order.kind == ScenarioAttack::WATCH || order.kind == ScenarioAttack::EVACUATE)
	{
		ScenarioReport report;
		report.order = order;
		report.frame = TheGameLogic->getFrame() + order.reportFrames;
		report.target = INVALID_ID;
		report.targetOwner = -1;
		Int passengers = 0;
		CommandMessage select;
		select.type = GameMessage::MSG_CREATE_SELECTED_GROUP;
		CommandArgument argument;
		argument.type = COMMAND_ARG_BOOLEAN;
		argument.integer[0] = 1; // a new group
		select.arguments.push_back(argument);
		for (size_t i = 0; i < units.size(); ++i)
		{
			report.ordered.push_back(units[i]->getID());
			if (order.kind != ScenarioAttack::EVACUATE)
				continue;
			const ContainModuleInterface* contain = units[i]->getContain();
			passengers += contain != nullptr ? static_cast<Int>(contain->getContainCount()) : 0;
			argument.type = COMMAND_ARG_OBJECTID;
			argument.integer[0] = static_cast<int32_t>(units[i]->getID());
			select.arguments.push_back(argument);
		}
		if (order.kind == ScenarioAttack::EVACUATE)
		{
			if (units.empty())
			{
				AuthorityLog("test of moves: slot %d has no %s to evacuate", order.slot, order.units.str());
				return;
			}
			CommandMessage evacuate;
			evacuate.type = GameMessage::MSG_EVACUATE;
			commands.addCommand(order.slot, select);
			commands.addCommand(order.slot, evacuate);
			AuthorityLog("test of moves: slot %d orders %u %s to evacuate their %d passengers", order.slot, static_cast<unsigned>(units.size()),
				order.units.str(), passengers);
		}
		s_scenarioReports.push_back(report);
		return;
	}
	const SpecialPowerTemplate* capture = nullptr;
	if (order.kind == ScenarioAttack::CAPTURE || order.kind == ScenarioAttack::DISGUISE)
	{
		std::vector<Object*> capturers;
		for (size_t i = 0; i < units.size(); ++i)
		{
			SpecialPowerModuleInterface* power = units[i]->findSpecialPowerModuleInterface(order.kind == ScenarioAttack::DISGUISE ? SPECIAL_DISGUISE_AS_VEHICLE : SPECIAL_INFANTRY_CAPTURE_BUILDING);
			if (power == nullptr || power->getSpecialPowerTemplate() == nullptr)
				continue;
			// The power of the units of a scenario charges from their start, as that of new units: the test is their
			// way to the building, so it is ready, as for units that waited.
			power->setReadyFrame(TheGameLogic->getFrame());
			capture = power->getSpecialPowerTemplate();
			capturers.push_back(units[i]);
		}
		units.swap(capturers);
	}
	if (units.empty())
	{
		AuthorityLog("test of moves: slot %d has no %s to %s", order.slot, order.units.str(), testMoveName(order.kind));
		return;
	}
	Coord3D middle;
	middle.zero();
	for (size_t i = 0; i < units.size(); ++i)
	{
		middle.x += units[i]->getPosition()->x / units.size();
		middle.y += units[i]->getPosition()->y / units.size();
	}
	const Object* target = nullptr;
	if (order.kind != ScenarioAttack::MOVE)
	{
		target = nearestOfTemplate(order.target, middle, order.kind != ScenarioAttack::ENTER ? player : nullptr);
		if (target == nullptr)
		{
			AuthorityLog("test of moves: no %s for the %s of slot %d to %s", order.target.str(), order.units.str(), order.slot,
				testMoveName(order.kind));
			return;
		}
	}

	CommandMessage select;
	select.type = GameMessage::MSG_CREATE_SELECTED_GROUP;
	CommandArgument argument;
	argument.type = COMMAND_ARG_BOOLEAN;
	argument.integer[0] = 1; // a new group
	select.arguments.push_back(argument);
	ScenarioReport report;
	report.order = order;
	report.frame = TheGameLogic->getFrame() + order.reportFrames;
	report.target = target != nullptr ? target->getID() : INVALID_ID;
	report.targetOwner = target != nullptr && target->getControllingPlayer() != nullptr ? target->getControllingPlayer()->getPlayerIndex() : -1;
	for (size_t i = 0; i < units.size(); ++i)
	{
		argument.type = COMMAND_ARG_OBJECTID;
		argument.integer[0] = static_cast<int32_t>(units[i]->getID());
		select.arguments.push_back(argument);
		report.ordered.push_back(units[i]->getID());
	}
	CommandMessage message;
	CommandArgument first;
	CommandArgument second;
	switch (order.kind)
	{
	case ScenarioAttack::ENTER:
		message.type = GameMessage::MSG_ENTER;
		first.type = COMMAND_ARG_OBJECTID;
		first.integer[0] = static_cast<int32_t>(INVALID_ID); // the selected group
		second.type = COMMAND_ARG_OBJECTID;
		second.integer[0] = static_cast<int32_t>(target->getID());
		message.arguments.push_back(first);
		message.arguments.push_back(second);
		break;
	case ScenarioAttack::CAPTURE:
	case ScenarioAttack::DISGUISE:
	{
		message.type = GameMessage::MSG_DO_SPECIAL_POWER_AT_OBJECT;
		first.type = COMMAND_ARG_INTEGER;
		first.integer[0] = static_cast<int32_t>(capture->getID());
		second.type = COMMAND_ARG_OBJECTID;
		second.integer[0] = static_cast<int32_t>(target->getID());
		CommandArgument options;
		options.type = COMMAND_ARG_INTEGER;
		options.integer[0] = 0;
		CommandArgument source;
		source.type = COMMAND_ARG_OBJECTID;
		source.integer[0] = static_cast<int32_t>(INVALID_ID); // the selected group
		message.arguments.push_back(first);
		message.arguments.push_back(second);
		message.arguments.push_back(options);
		message.arguments.push_back(source);
		break;
	}
	default:
		message.type = GameMessage::MSG_DO_MOVETO;
		first.type = COMMAND_ARG_LOCATION;
		first.real[0] = order.place.x;
		first.real[1] = order.place.y;
		first.real[2] = order.place.z;
		message.arguments.push_back(first);
		break;
	}
	commands.addCommand(order.slot, select);
	commands.addCommand(order.slot, message);
	s_scenarioReports.push_back(report);
	if (order.kind == ScenarioAttack::CAPTURE)
	{
		// Why a capture may not start: the power not ready, the target in the shroud or not to be captured.
		Int ready = 0;
		Int allowed = 0;
		for (size_t i = 0; i < units.size(); ++i)
		{
			const SpecialPowerModuleInterface* power = units[i]->findSpecialPowerModuleInterface(SPECIAL_INFANTRY_CAPTURE_BUILDING);
			if (power != nullptr && power->getPercentReady() >= 1.0f)
				++ready;
			if (TheActionManager->canDoSpecialPowerAtObject(units[i], target, CMD_FROM_PLAYER, capture, 0))
				++allowed;
		}
		AuthorityLog("test of moves: %d of the %u %s have the power to capture ready, %d may capture the %s; it is in shroud state %d for player %d",
			ready, static_cast<unsigned>(units.size()), order.units.str(), allowed, order.target.str(),
			static_cast<int>(target->getShroudedStatus(player->getPlayerIndex())), player->getPlayerIndex());
	}
	if (target != nullptr)
		AuthorityLog("test of moves: slot %d orders %u %s to %s the %s %u at %.0f %.0f, %.0f from their middle", order.slot,
			static_cast<unsigned>(units.size()), order.units.str(), testMoveName(order.kind), order.target.str(), static_cast<unsigned>(target->getID()),
			target->getPosition()->x, target->getPosition()->y,
			std::sqrt((target->getPosition()->x - middle.x) * (target->getPosition()->x - middle.x) + (target->getPosition()->y - middle.y) * (target->getPosition()->y - middle.y)));
	else
		AuthorityLog("test of moves: slot %d orders %u %s to move to %.0f %.0f, %.0f from their middle", order.slot,
			static_cast<unsigned>(units.size()), order.units.str(), order.place.x, order.place.y,
			std::sqrt((order.place.x - middle.x) * (order.place.x - middle.x) + (order.place.y - middle.y) * (order.place.y - middle.y)));
}

// TheSuperHackers @feature tedovichka 29/12/2026 The trace of a test of the shroud (shroudTrace of server.cfg): the frame, the
// cells of the map as CellShroudStatus, a digit each, row by row, and the last look of each object for the player of that
// slot. To compare it with the shroud that a client works out itself.
static void traceShroud(const std::string& path, Int slot)
{
	static std::FILE* file = nullptr;
	if (file == nullptr)
		file = std::fopen(path.c_str(), "w");
	const Player* player = playerOfSlot(slot);
	if (file == nullptr || player == nullptr)
		return;
	const Int playerIndex = player->getPlayerIndex();
	const Int width = ThePartitionManager->getCellCountX();
	const Int height = ThePartitionManager->getCellCountY();
	std::string cells;
	cells.reserve(static_cast<size_t>(width) * static_cast<size_t>(height));
	for (Int y = 0; y < height; ++y)
		for (Int x = 0; x < width; ++x)
			cells += static_cast<char>('0' + ThePartitionManager->getCellAt(x, y)->getShroudStatusForPlayer(playerIndex));
	std::fprintf(file, "%u %d %d %s", static_cast<unsigned>(TheGameLogic->getFrame()), width, height, cells.c_str());
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		const SightingInfo* look = object->friend_getPartitionSighting(0);
		if (!look->isInvalid() && BitIsSet(look->m_forWhom, player->getPlayerMask()))
			std::fprintf(file, " %d:%s:%.3f,%.3f,%.3f:%.1f", static_cast<int>(object->getID()), object->getTemplate()->getName().str(),
				look->m_where.x, look->m_where.y, look->m_where.z, look->m_howFar);
	}
	std::fputc('\n', file);
	std::fflush(file);
}

// TheSuperHackers @feature tedovichka 13/11/2026 The trace of a test of moves (moveTrace of server.cfg): a line for each unit
// that walks or drives, every moveTraceEvery frames, with where it is and what its AI does: whether it moves, waits for a
// path and for how many frames more that request is held back, how long it has been blocked, whether it is stuck or idle,
// and the states of its AI.
static void traceMoves(const std::string& path)
{
	static std::FILE* file = nullptr;
	if (file == nullptr)
	{
		file = std::fopen(path.c_str(), "w");
		if (file == nullptr)
			return;
		std::fprintf(file, "frame id template player x y contained moving waiting heldBackFrames blockedFrames stuck idle state aiState"
			" blocker blockerTemplate blockedHow blockedFramesAgo maxBlockedSpeed maxBlockedFramesEver temporaryState angle\n");
	}
	const UnsignedInt now = TheGameLogic->getFrame();
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (object->isEffectivelyDead() || object->isKindOf(KINDOF_STRUCTURE) || object->isKindOf(KINDOF_AIRCRAFT)
			|| !(object->isKindOf(KINDOF_INFANTRY) || object->isKindOf(KINDOF_VEHICLE)))
			continue;
		const AIUpdateInterface* ai = object->getAIUpdateInterface();
		if (ai == nullptr)
			continue;
		const Coord3D* at = object->getPosition();
		const UnsignedInt queued = ai->getQueueForPathFrame();
		// The unit that blocked this one last (processCollision), what that made of it and how many frames ago; the speed
		// the collisions of this frame let it have (-1: no limit); the most frames in a row it was ever counted blocked.
		const Object* blocker = ai->getTraceBlocker() != INVALID_ID ? TheGameLogic->findObjectByID(ai->getTraceBlocker()) : nullptr;
		const Real maxBlockedSpeed = ai->getCurMaxBlockedSpeed();
		std::fprintf(file, "%u %u %s %d %.1f %.1f %d %d %d %u %d %d %d %u %d %u %s %d %d %.2f %d %d %.1f\n", static_cast<unsigned>(now),
			static_cast<unsigned>(object->getID()),
			object->getTemplate()->getName().str(), object->getControllingPlayer() != nullptr ? object->getControllingPlayer()->getPlayerIndex() : -1,
			at->x, at->y, object->getContainedBy() != nullptr ? 1 : 0, ai->isMoving() ? 1 : 0, ai->isWaitingForPath() ? 1 : 0,
			ai->isWaitingForPath() && queued > now ? static_cast<unsigned>(queued - now) : 0u, static_cast<int>(ai->getNumFramesBlocked()),
			ai->isBlockedAndStuck() ? 1 : 0, ai->isIdle() ? 1 : 0, static_cast<unsigned>(ai->getCurrentStateID()),
			static_cast<int>(ai->getAIStateType()), static_cast<unsigned>(ai->getTraceBlocker()),
			blocker != nullptr ? blocker->getTemplate()->getName().str() : "-", ai->getTraceBlockedHow(),
			ai->getTraceBlocker() != INVALID_ID ? static_cast<int>(now - ai->getTraceBlockedFrame()) : -1,
			maxBlockedSpeed >= FAST_AS_POSSIBLE ? -1.0f : maxBlockedSpeed, ai->getTraceMaxBlockedFrames(),
			static_cast<int>(ai->getTemporaryStateID()), object->getOrientation() * 57.2958f);
	}
	std::fflush(file);
}

/// The outcomes of the orders of tests of moves whose time came: how many of the units got in, whether the target
/// changed hands, how far those outside stand from it or from the place of the move.
static void reportTestMoves()
{
	for (size_t i = 0; i < s_scenarioReports.size();)
	{
		const ScenarioReport& report = s_scenarioReports[i];
		if (TheGameLogic->getFrame() < report.frame)
		{
			++i;
			continue;
		}
		const Object* target = report.target != INVALID_ID ? TheGameLogic->findObjectByID(report.target) : nullptr;
		Coord3D place = report.order.place;
		if (target != nullptr)
			place = *target->getPosition();
		Int inside = 0;
		Int gone = 0;
		Int outside = 0;
		Real nearest = 0.0f;
		Real farthest = 0.0f;
		Real sum = 0.0f;
		for (size_t u = 0; u < report.ordered.size(); ++u)
		{
			const Object* unit = TheGameLogic->findObjectByID(report.ordered[u]);
			if (unit == nullptr || unit->isEffectivelyDead())
			{
				++gone;
				continue;
			}
			if (target != nullptr && unit->getContainedBy() == target)
			{
				++inside;
				continue;
			}
			const Real dx = unit->getPosition()->x - place.x;
			const Real dy = unit->getPosition()->y - place.y;
			const Real distance = std::sqrt(dx * dx + dy * dy);
			nearest = outside == 0 ? distance : std::min(nearest, distance);
			farthest = std::max(farthest, distance);
			sum += distance;
			++outside;
		}
		const Player* player = playerOfSlot(report.order.slot);
		const Int owner = target != nullptr && target->getControllingPlayer() != nullptr ? target->getControllingPlayer()->getPlayerIndex() : -1;
		const UnsignedInt seconds = report.order.reportFrames / LOGICFRAMES_PER_SECOND;
		if (report.order.kind == ScenarioAttack::WATCH || report.order.kind == ScenarioAttack::EVACUATE)
		{
			// What the units do: moving, waiting for a path (and of those, held back by a request made too soon), blocked,
			// stuck, idle; and for the transports the passengers still in them.
			Int moving = 0, waiting = 0, delayed = 0, blocked = 0, stuck = 0, idle = 0, passengers = 0;
			for (size_t u = 0; u < report.ordered.size(); ++u)
			{
				Object* unit = TheGameLogic->findObjectByID(report.ordered[u]);
				if (unit == nullptr || unit->isEffectivelyDead())
					continue;
				const ContainModuleInterface* contain = unit->getContain();
				passengers += contain != nullptr ? static_cast<Int>(contain->getContainCount()) : 0;
				const AIUpdateInterface* ai = unit->getAIUpdateInterface();
				if (ai == nullptr)
					continue;
				moving += ai->isMoving() ? 1 : 0;
				waiting += ai->isWaitingForPath() ? 1 : 0;
				delayed += ai->isWaitingForPath() && ai->getQueueForPathFrame() > TheGameLogic->getFrame() ? 1 : 0;
				blocked += ai->getNumFramesBlocked() > 0 ? 1 : 0;
				stuck += ai->isBlockedAndStuck() ? 1 : 0;
				idle += ai->isIdle() ? 1 : 0;
			}
			if (report.order.kind == ScenarioAttack::EVACUATE)
				AuthorityLog("test of moves: %u s after the order to evacuate, %d passengers are still in the %u %s of slot %d",
					seconds, passengers, static_cast<unsigned>(report.ordered.size()), report.order.units.str(), report.order.slot);
			else
				AuthorityLog("test of moves: watch at %u s: %d of %u %s of slot %d stand %.0f to %.0f from %.0f %.0f, %.0f on average, %d gone; "
					"%d moving, %d waiting for a path (%d held back), %d blocked, %d stuck, %d idle",
					TheGameLogic->getFrame() / LOGICFRAMES_PER_SECOND, outside, static_cast<unsigned>(report.ordered.size()), report.order.units.str(),
					report.order.slot, nearest, farthest, place.x, place.y, outside > 0 ? sum / outside : 0.0f, gone, moving, waiting, delayed, blocked,
					stuck, idle);
			s_scenarioReports.erase(s_scenarioReports.begin() + static_cast<std::ptrdiff_t>(i));
			continue;
		}
		if (report.order.kind == ScenarioAttack::POWER)
			AuthorityLog("test of moves: %u s after the order to fire the %s of slot %d, beams with no object: %u started, %u moves, %u narrowed, %u ended; %u live",
				seconds, report.order.units.str(), report.order.slot, s_beamEventCounts[0] - report.beamEventsAtOrder[0],
				s_beamEventCounts[1] - report.beamEventsAtOrder[1], s_beamEventCounts[2] - report.beamEventsAtOrder[2],
				s_beamEventCounts[3] - report.beamEventsAtOrder[3], static_cast<unsigned>(s_liveBeams.size()));
		else if (report.order.kind == ScenarioAttack::ENTER)
			AuthorityLog("test of moves: %u s after the order, %d of %u %s of slot %d are in the %s, %d gone; the %d outside stand %.0f to %.0f from its middle, %.0f on average",
				seconds, inside, static_cast<unsigned>(report.ordered.size()), report.order.units.str(), report.order.slot, report.order.target.str(), gone,
				outside, nearest, farthest, outside > 0 ? sum / outside : 0.0f);
		else if (report.order.kind == ScenarioAttack::CAPTURE)
			AuthorityLog("test of moves: %u s after the order, the %s %s (player %d before, %d now, slot %d is player %d); %d of %u %s gone, the others %.0f to %.0f from it",
				seconds, report.order.target.str(), target == nullptr ? "is gone" : player != nullptr && owner == player->getPlayerIndex() ? "was captured" : "was not captured",
				report.targetOwner, owner, report.order.slot, player != nullptr ? player->getPlayerIndex() : -1, gone, static_cast<unsigned>(report.ordered.size()),
				report.order.units.str(), nearest, farthest);
		else
			AuthorityLog("test of moves: %u s after the order, %d of %u %s of slot %d stand %.0f to %.0f from the place of the move, %.0f on average, %d gone",
				seconds, outside, static_cast<unsigned>(report.ordered.size()), report.order.units.str(), report.order.slot, nearest, farthest,
				outside > 0 ? sum / outside : 0.0f, gone);
		s_scenarioReports.erase(s_scenarioReports.begin() + static_cast<std::ptrdiff_t>(i));
	}
}

// TheSuperHackers @feature tedovichka 09/11/2026 For tests of moves (overlapStats=1 in server.cfg): once a second, the
// pairs of ground vehicles that stand in each other, their middles nearer than half or than a quarter of the sum of
// their radii (half the width of a box, the radius of a circle or cylinder), and the vehicles looked at.
struct VehicleOverlaps
{
	UnsignedInt samples = 0;
	UnsignedInt vehicles = 0;
	UnsignedInt half = 0;
	UnsignedInt quarter = 0;
};
static VehicleOverlaps s_vehicleOverlaps;

static void countVehicleOverlaps(VehicleOverlaps& out)
{
	struct Disc
	{
		Real x;
		Real y;
		Real radius;
	};
	std::vector<Disc> discs;
	Real largest = 0.0f;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		if (!object->isKindOf(KINDOF_VEHICLE) || object->isKindOf(KINDOF_AIRCRAFT) || object->isEffectivelyDead()
			|| object->getContainedBy() != nullptr || object->isAboveTerrain())
			continue;
		const GeometryInfo& geometry = object->getGeometryInfo();
		Disc disc = { object->getPosition()->x, object->getPosition()->y,
			geometry.getGeomType() == GEOMETRY_BOX ? geometry.getMinorRadius() : geometry.getMajorRadius() };
		discs.push_back(disc);
		largest = std::max(largest, disc.radius);
	}
	std::sort(discs.begin(), discs.end(), [](const Disc& a, const Disc& b) { return a.x < b.x; });
	++out.samples;
	out.vehicles += static_cast<UnsignedInt>(discs.size());
	for (size_t i = 0; i < discs.size(); ++i)
	{
		for (size_t j = i + 1; j < discs.size() && discs[j].x - discs[i].x < 0.5f * (discs[i].radius + largest); ++j)
		{
			const Real reach = discs[i].radius + discs[j].radius;
			const Real dx = discs[j].x - discs[i].x;
			const Real dy = discs[j].y - discs[i].y;
			const Real distance = dx * dx + dy * dy;
			if (distance < 0.25f * reach * reach)
			{
				++out.half;
				if (distance < 0.0625f * reach * reach)
					++out.quarter;
			}
		}
	}
}

// TheSuperHackers @feature tedovichka 05/11/2026 A jet reloads at an airfield, and the armies of the melee have none: one
// out of the ammo it flies home for (RETURN_TO_BASE_TO_RELOAD, as JetAIUpdate::isOutOfSpecialReloadAmmo() counts it) circled
// where it was made until the end. It gets its ammo again where it is, and guards the middle again. The jets rearmed.
static Int rearmMeleeAircraft()
{
	Int rearmed = 0;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		AIUpdateInterface* ai = object->getAIUpdateInterface();
		// Only the melee's own: the computer players may not recruit them (placeMeleeArmy()).
		if (!object->isKindOf(KINDOF_AIRCRAFT) || ai == nullptr || ai->isRecruitable() || object->isEffectivelyDead())
			continue;
		Int special = 0;
		Int out = 0;
		for (Int i = 0; i < WEAPONSLOT_COUNT; ++i)
		{
			const Weapon* weapon = object->getWeaponInWeaponSlot(static_cast<WeaponSlotType>(i));
			if (weapon == nullptr || weapon->getReloadType() != RETURN_TO_BASE_TO_RELOAD)
				continue;
			++special;
			if (weapon->getStatus() == OUT_OF_AMMO)
				++out;
		}
		if (special == 0 || out < special)
			continue;
		object->reloadAllAmmo(TRUE);
		ai->aiGuardPosition(&s_meleeMiddle, GUARDMODE_NORMAL, CMD_FROM_AI);
		++rearmed;
	}
	return rearmed;
}

/// The aircraft of the melee in the air and on the ground, for the log, and the dead ones still in the air: those
/// falling, a few, and dead Auroras that flew on (JetAIUpdate::chooseLocomotorSet), which grew without end.
static void countMeleeAircraft(Int& flying, Int& standing, Int& deadInTheAir)
{
	flying = 0;
	standing = 0;
	deadInTheAir = 0;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		const AIUpdateInterface* ai = object->getAIUpdateInterface();
		if (!object->isKindOf(KINDOF_AIRCRAFT) || ai == nullptr || ai->isRecruitable())
			continue;
		if (object->isEffectivelyDead())
			deadInTheAir += object->isSignificantlyAboveTerrain() ? 1 : 0;
		else
			++(object->isSignificantlyAboveTerrain() ? flying : standing);
	}
}

// TheSuperHackers @bugfix tedovichka 05/11/2026 Not all units went to the middle, above all those at
// the bases. Every ground unit of an army attack-moved to the same point, 1200 to 1600 away through the battle for
// those of the reserve: such a unit found no way there or got stuck, tried again five times three seconds apart
// (AIAttackMoveToState) and stood idle until the next order 20 seconds later, which went the same way. On a test stand
// 75 to 820 units of each army stood idle like that at the reserves and the bases. Every 5 seconds the ground units of
// the melee that stand idle more than 350 from the middle go on, each to its own place at most 500 nearer the middle
// on its line to it: short ways, and no two to the same point. Those that fight keep fighting, what flies guards the
// middle, the members of a mob follow their mob. The units sent on.
static Int sendIdleMeleeUnitsOn()
{
	const Real MIDDLE_REACH = 350.0f;   // Not "near" or "far": macros of Windows
	const Real STEP = 500.0f;
	Int sent = 0;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		AIUpdateInterface* ai = object->getAIUpdateInterface();
		// Only the melee's own (placeMeleeArmy()), on the ground, out in the world and idle.
		if (ai == nullptr || ai->isRecruitable() || object->isKindOf(KINDOF_AIRCRAFT) || object->isKindOf(KINDOF_STRUCTURE)
			|| object->getContainedBy() != nullptr || object->isEffectivelyDead() || !ai->isIdle())
			continue;
		const Coord3D* position = object->getPosition();
		const Real dx = s_meleeMiddle.x - position->x;
		const Real dy = s_meleeMiddle.y - position->y;
		const Real distance = std::sqrt(dx * dx + dy * dy);
		if (distance <= MIDDLE_REACH)
			continue;
		const Real step = std::min(STEP, distance - MIDDLE_REACH / 2.0f);
		Coord3D goal;
		goal.x = position->x + dx / distance * step;
		goal.y = position->y + dy / distance * step;
		goal.z = TheTerrainLogic->getGroundHeight(goal.x, goal.y);
		if (object->isAbleToAttack())
			ai->aiAttackMoveToPosition(&goal, NO_MAX_SHOTS_LIMIT, CMD_FROM_AI);
		else
			ai->aiMoveToPosition(&goal, CMD_FROM_AI);
		++sent;
	}
	return sent;
}

// Maps a slot to the view of the player in that slot.
// What the spectators see: the whole map without fog, a fixed time behind the game, so that a
// spectator cannot scout for a player. Public events go out with the same delay.
// TheSuperHackers @bugfix tedovichka 05/11/2026 A spectator of this server plays its frames, as the players do: its
// snapshots carry them (DelayedView of NetAuthority). Its tracks counted the frames of the game, fewer by the frames
// the server waited before the start: the spectator of a benchmark, which comes before the start, drew whatever moved
// that far ahead on its track, about three seconds on a test stand and its whole loading time on the site, up into
// the air or into the ground on a slope, and jumped back at every new track; the explosions went off where the units
// were not drawn.
class SpectatorFeed
{
public:
	SpectatorFeed(GameServer& server, UnsignedInt delayFrames)
		: m_server(server)
		, m_delayFrames(delayFrames)
		, m_view(delayFrames)
		, m_shown(&m_view.viewFor(0))
		, m_tableGeneration(static_cast<size_t>(server.getSlotCount()), 0)
		, m_tableSent(static_cast<size_t>(server.getSlotCount()))
	{
	}

	bool hasSpectators() const { return m_server.getSlotCount() > m_server.getPlayerSlotCount(); }

	/// The world of a logic frame, seen on serverFrame, the tracks of its objects in the frames of the server.
	void recordFrame(UnsignedInt logicFrame, UnsignedInt serverFrame, const std::vector<EntityInfo>& entities)
	{
		if (!hasSpectators())
			return;
		m_view.record(logicFrame, serverFrame, entities);
		// The frame it showed may have gone with the delay.
		m_shown = &m_view.viewFor(serverFrame);
	}

	void recordEvent(UnsignedInt logicFrame, const std::vector<uint8_t>& event)
	{
		if (hasSpectators())
			m_events.push_back(std::make_pair(logicFrame, event));
	}

	/// The view of the spectators for the snapshots of the frame of the server that send() was given.
	const EntityMap& getView() const { return *m_shown; }

	void send(UnsignedInt logicFrame, UnsignedInt serverFrame)
	{
		m_shown = &m_view.viewFor(serverFrame);
		// TheSuperHackers @bugfix tedovichka 05/11/2026 The player table goes out once the game has its players, and
		// again when it changes. A spectator there before the start, as the one of a benchmark, got it on the first
		// frame of the loop, when the game was only about to begin and the list had none of its players: the client
		// gave every object to the neutral player, without a color on the units or the radar, and never got the table
		// again.
		std::vector<uint8_t> table;
		if (m_view.hasFrame())
			WritePlayerTableEvent(table);
		for (Int slot = m_server.getPlayerSlotCount(); slot < m_server.getSlotCount(); ++slot)
		{
			const size_t index = static_cast<size_t>(slot);
			if (table.empty() || !m_server.isConnected(slot))
				continue;
			const uint32_t generation = m_server.getConnectionGeneration(slot);
			const bool newConnection = generation != m_tableGeneration[index];
			if (newConnection || table != m_tableSent[index])
			{
				m_server.queueEvent(slot, table);
				m_tableSent[index] = table;
			}
			if (newConnection)
			{
				m_tableGeneration[index] = generation;
				// The upgrades of the players as the feed has shown them so far, not as they are now:
				// the spectator learns of an upgrade with the delay of the feed.
				for (size_t i = 0; i < m_releasedUpgrades.size(); ++i)
				{
					if (!m_releasedUpgrades[i].empty())
						m_server.queueEvent(slot, m_releasedUpgrades[i]);
				}
				// And the border of the map, if its scripts switched to another one before he came.
				if (!m_releasedBoundary.empty())
					m_server.queueEvent(slot, m_releasedBoundary);
			}
		}
		while (!m_events.empty() && m_events.front().first + m_delayFrames <= logicFrame)
		{
			const std::vector<uint8_t>& event = m_events.front().second;
			for (Int slot = m_server.getPlayerSlotCount(); slot < m_server.getSlotCount(); ++slot)
				m_server.queueEvent(slot, event);
			Int player = -1;
			std::vector<const UpgradeTemplate*> complete;
			if (GetEventKind(event) == ENGINE_EVENT_PLAYER_UPGRADES && ReadPlayerUpgradesEvent(event, player, complete))
			{
				if (m_releasedUpgrades.size() <= static_cast<size_t>(player))
					m_releasedUpgrades.resize(static_cast<size_t>(player) + 1);
				m_releasedUpgrades[static_cast<size_t>(player)] = event;
			}
			else if (GetEventKind(event) == ENGINE_EVENT_MAP_BOUNDARY)
				m_releasedBoundary = event;
			m_events.pop_front();
		}
	}

private:
	GameServer& m_server;
	UnsignedInt m_delayFrames;
	DelayedView m_view;
	const EntityMap* m_shown;
	std::vector<uint32_t> m_tableGeneration;
	std::vector<std::vector<uint8_t> > m_tableSent;   ///< The player table each spectator got last
	std::deque<std::pair<UnsignedInt, std::vector<uint8_t> > > m_events;
	/// The last list of finished upgrades of each player that went out to the spectators.
	std::vector<std::vector<uint8_t> > m_releasedUpgrades;
	/// The last border of the map that went out to the spectators; empty while the map keeps its first one.
	std::vector<uint8_t> m_releasedBoundary;
};

// The broadcast for the spectators of the lobby: the whole map without fog, sent to the relay of
// the lobby as the game plays. The relay holds it back by the delay of the spectators and gives it
// to all of them, so the game server does the same work for one spectator as for a thousand.
// TheSuperHackers @feature tedovichka 03/11/2026 It may also go to a file, as the relay would get it: a recording
// of some seconds of the game that a spectator plays without a game server, as the benchmark does. The recording
// starts with a hello and a keyframe and ends with the end of the broadcast. Without a relay only the file gets it.
class BroadcastFeed
{
public:
	/// playFramesPerSecond: the frames a second of the real time that the spectators play, more than the game's own when it
	/// runs faster than the real time (timeScale of a test stand).
	BroadcastFeed(const std::string& relayAddress, uint64_t token, UnsignedInt keyframeFrames, UnsignedInt playFramesPerSecond)
		: m_keyframeFrames(keyframeFrames)
		, m_lastKeyframe(0)
		, m_keyframes(0)
		, m_lastKeyframeBytes(0)
		, m_recording(nullptr)
		, m_recordFrom(0)
		, m_recordUntil(0)
		, m_recordStarted(false)
		, m_recordedBytes(0)
	{
		if (!relayAddress.empty())
		{
			NetAddress relay;
			std::string path;
			parseHttpAddress(relayAddress, relay, path);
			m_uplink.reset(new BroadcastUplink(relay, path, token, playFramesPerSecond, TheGlobalData->m_iniCRC));
		}
	}

	~BroadcastFeed()
	{
		if (m_recording != nullptr)
			std::fclose(m_recording);
	}

	/// The recording into a file: from a logic frame on, until another one, or 0 for the end of the game.
	bool record(const std::string& path, UnsignedInt fromFrame, UnsignedInt untilFrame)
	{
		m_recording = std::fopen(path.c_str(), "wb");
		if (m_recording == nullptr)
			return false;
		m_recordFrom = fromFrame;
		m_recordUntil = untilFrame;
		return true;
	}

	void recordEvent(const std::vector<uint8_t>& event)
	{
		m_events.push_back(event);
	}

	/// TheSuperHackers @feature tedovichka 22/12/2026 For a playback that steps the logic without showing it (ServerReplay.h):
	/// the events recorded since the last frame go, but those of the state with keepState.
	void dropEvents(bool keepState)
	{
		if (!keepState)
		{
			m_events.clear();
			return;
		}
		size_t kept = 0;
		for (size_t i = 0; i < m_events.size(); ++i)
		{
			if (IsStateEvent(m_events[i]))
			{
				if (kept != i)
					m_events[kept].swap(m_events[i]);
				++kept;
			}
		}
		m_events.resize(kept);
	}

	/// The snapshots of a playback: the sequence of the last frame, the records of a fork that goes on after it, and the
	/// connection that a snapshot lets go.
	uint32_t getSequence() const { return m_encoder.getSequence(); }
	void continueAfter(uint32_t sequence) { m_encoder.continueAfter(sequence); }
	void dropConnection()
	{
		if (m_uplink)
			m_uplink->dropConnection();
	}

	/// Call once per server frame, after the events of the frame. entities is null when the game did
	/// not move: then only its events go out.
	void update(const std::vector<EntityInfo>* entities)
	{
		if (m_uplink)
			m_uplink->update(steadyMilliseconds());
		logMessages();
		m_records.clear();
		if (entities != nullptr)
		{
			// The entities come in the order of their ids.
			m_view.clear();
			m_view.reserve(entities->size());
			for (size_t i = 0; i < entities->size(); ++i)
				m_view.pushBack((*entities)[i].id, (*entities)[i].state);
			m_encoder.writeFrame(TheGameLogic->getFrame(), m_view, m_events, m_records);
			// Spectators log the same, to show that they saw what the game server sent.
			if (TheGameLogic->getFrame() != 0 && TheGameLogic->getFrame() % BROADCAST_HASH_FRAMES == 0)
				AuthorityLog("broadcast view of logic frame %u: %u objects, hash %016llx", static_cast<unsigned>(TheGameLogic->getFrame()),
					static_cast<unsigned>(m_encoder.getView().size()), static_cast<unsigned long long>(hashView(m_encoder.getView())));
		}
		else if (!m_events.empty())
		{
			m_encoder.writeEvents(TheGameLogic->getFrame(), m_events, m_records);
		}
		m_events.clear();
		if (m_uplink && entities != nullptr)
			m_uplink->send(m_records, false);
		else if (m_uplink)
			m_uplink->sendEvents(m_records);
		if (m_recordStarted)
		{
			writeRecording(m_records);
			if (m_recordUntil != 0 && TheGameLogic->getFrame() >= m_recordUntil)
				endRecording();
		}
	}

	/// A new connection to the relay starts with a keyframe, and new spectators need one every few seconds; a
	/// recording starts with one.
	bool wantsKeyframe() const
	{
		if (!m_encoder.hasFrame())
			return false;
		if (m_recording != nullptr && !m_recordStarted && m_encoder.getFrame() >= m_recordFrom)
			return true;
		return m_uplink && m_uplink->isStreaming()
			&& (m_uplink->needsKeyframe() || m_encoder.getFrame() >= m_lastKeyframe + m_keyframeFrames);
	}

	void sendKeyframe(const EventList& state)
	{
		m_records.clear();
		if (!m_encoder.writeKeyframe(state, m_records))
			return;
		if (m_uplink)
			m_uplink->send(m_records, true);
		if (m_recording != nullptr && !m_recordStarted && m_encoder.getFrame() >= m_recordFrom)
		{
			std::vector<uint8_t> hello;
			writeBroadcastHello(FRAMES_PER_SECOND, 0, TheGlobalData->m_iniCRC, hello);
			writeRecording(hello);
			writeRecording(m_records);
			m_recordStarted = true;
			AuthorityLog("recording the broadcast from logic frame %u", static_cast<unsigned>(m_encoder.getFrame()));
		}
		m_lastKeyframe = m_encoder.getFrame();
		++m_keyframes;
		m_lastKeyframeBytes = static_cast<UnsignedInt>(m_records.size());
	}

	/// Tells the relay that the game is over and waits a little for the rest of the stream to leave.
	void finish()
	{
		endRecording();
		if (!m_uplink)
			return;
		m_uplink->finish(BROADCAST_END_GAME_OVER, 3000);
		logMessages();
		AuthorityLog("broadcast ended after %llu bytes", static_cast<unsigned long long>(m_uplink->getBytesSent()));
	}

	void logStatistics() const
	{
		if (m_uplink)
			AuthorityLog("  broadcast: %s, %llu bytes sent in %u connections, %u keyframes, the last %u bytes, %u bytes waiting",
				m_uplink->isStreaming() ? "streaming" : "not connected", static_cast<unsigned long long>(m_uplink->getBytesSent()),
				m_uplink->getConnections(), m_keyframes, m_lastKeyframeBytes, static_cast<unsigned>(m_uplink->getQueuedBytes()));
		if (m_recording != nullptr)
			AuthorityLog("  broadcast recording: %s, %llu bytes", m_recordStarted ? "recording" : "waiting for its start",
				static_cast<unsigned long long>(m_recordedBytes));
	}

private:
	void logMessages()
	{
		if (!m_uplink)
			return;
		const std::vector<std::string> messages = m_uplink->takeMessages();
		for (size_t i = 0; i < messages.size(); ++i)
			AuthorityLog("broadcast: %s", messages[i].c_str());
	}

	void writeRecording(const std::vector<uint8_t>& records)
	{
		if (m_recording == nullptr || records.empty())
			return;
		std::fwrite(records.data(), 1, records.size(), m_recording);
		m_recordedBytes += records.size();
	}

	void endRecording()
	{
		if (m_recording == nullptr)
			return;
		if (m_recordStarted)
		{
			std::vector<uint8_t> end;
			writeBroadcastEnd(BROADCAST_END_GAME_OVER, end);
			writeRecording(end);
			AuthorityLog("recorded the broadcast to logic frame %u: %llu bytes", static_cast<unsigned>(TheGameLogic->getFrame()),
				static_cast<unsigned long long>(m_recordedBytes));
		}
		std::fclose(m_recording);
		m_recording = nullptr;
		m_recordStarted = false;
	}

	std::unique_ptr<BroadcastUplink> m_uplink;   ///< Null without a relay
	BroadcastEncoder m_encoder;
	EntityMap m_view;                   ///< Filled every frame, then it holds the view before
	EventList m_events;
	std::vector<uint8_t> m_records;
	UnsignedInt m_keyframeFrames;
	UnsignedInt m_lastKeyframe;
	UnsignedInt m_keyframes;
	UnsignedInt m_lastKeyframeBytes;
	FILE* m_recording;
	UnsignedInt m_recordFrom;
	UnsignedInt m_recordUntil;
	bool m_recordStarted;
	uint64_t m_recordedBytes;
};

class SlotViews : public SlotViewProvider
{
public:
	SlotViews(const InterestManager& interest, const SpectatorFeed& spectators) : m_interest(interest), m_spectators(spectators) {}

	virtual const EntityMap& getViewForSlot(int slot) const override
	{
		static const EntityMap empty;
		if (!TheGameLogic->isInGame())
			return empty;
		if (slot >= MAX_SLOTS)
			return m_spectators.getView();
		const Player* player = playerOfSlot(slot);
		if (player == nullptr)
			return empty;
		return m_interest.getView(player->getPlayerIndex());
	}

private:
	const InterestManager& m_interest;
	const SpectatorFeed& m_spectators;
};

// Sends each slot what it needs besides the snapshot: the player table after it connected,
// its money when it changed, and the sounds it can hear.
class SlotEventSender
{
public:
	SlotEventSender(GameServer& server, SpectatorFeed& spectators, BroadcastFeed* broadcast)
		: m_server(server)
		, m_spectators(spectators)
		, m_broadcast(broadcast)
		, m_tableGeneration(static_cast<size_t>(server.getSlotCount()), 0)
		, m_money(static_cast<size_t>(server.getSlotCount()), 0)
		, m_radar(static_cast<size_t>(server.getSlotCount()), false)
		, m_moneySent(static_cast<size_t>(server.getSlotCount()), false)
		, m_progressSent(static_cast<size_t>(server.getSlotCount()))
		, m_owned(static_cast<size_t>(server.getSlotCount()))
		, m_ownedSeen(static_cast<size_t>(server.getSlotCount()))
		, m_formedSent(static_cast<size_t>(server.getSlotCount()))
		, m_resultSent(static_cast<size_t>(server.getSlotCount()))
		, m_scoreSent(static_cast<size_t>(server.getSlotCount()), 0)
		, m_scoreAsked(static_cast<size_t>(server.getSlotCount()), false)
		, m_superweaponsSent(static_cast<size_t>(server.getSlotCount()) + 1)
		, m_scriptCommandsSent(static_cast<size_t>(server.getSlotCount()))
		, m_boundarySent(static_cast<size_t>(server.getSlotCount()), -1)
		, m_boundaryRecorded(0)
		, m_exploredDue(static_cast<size_t>(server.getSlotCount()), false)
		, m_shownGeneration(static_cast<size_t>(server.getSlotCount()), 0)
		, m_shown(static_cast<size_t>(server.getSlotCount()))
		, m_superweaponsScanned(FALSE)
		, m_loggedDefeated(0)
		, m_loggedGameOver(FALSE)
	{
		std::fill(std::begin(m_rankTold), std::end(m_rankTold), 0);
	}

	/// The player leaves the match on purpose, and wants to see its score.
	void askScore(Int slot) { m_scoreAsked[static_cast<size_t>(slot)] = true; }

	void sendFrameEvents(const VisibilityOracle& oracle)
	{
		std::vector<uint8_t> event;
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
		{
			if (!m_server.isConnected(slot))
				continue;
			const Player* player = playerOfSlot(slot);
			if (player == nullptr)
				continue;
			const size_t index = static_cast<size_t>(slot);

			const uint32_t generation = m_server.getConnectionGeneration(slot);
			if (generation != m_tableGeneration[index])
			{
				WritePlayerTableEvent(event);
				m_server.queueEvent(slot, event);
				m_tableGeneration[index] = generation;
				m_moneySent[index] = false;
				// A new connection knows nothing yet.
				m_progressSent[index].clear();
				m_owned[index].clear();
				m_formedSent[index].clear();
				m_resultSent[index].clear();
				m_superweaponsSent[index].clear();
				m_scriptCommandsSent[index].clear();
				m_boundarySent[index] = -1;
				if (slot < 64)
				{
					for (std::list<LogicParticles>::iterator it = s_logicParticles.begin(); it != s_logicParticles.end(); ++it)
						it->slotsTold &= ~(static_cast<UnsignedInt64>(1) << slot);
					for (std::list<LogicScorch>::iterator it = s_logicScorches.begin(); it != s_logicScorches.end(); ++it)
						it->slotsTold &= ~(static_cast<UnsignedInt64>(1) << slot);
					for (std::list<LogicFoliageHit>::iterator it = s_logicFoliageHits.begin(); it != s_logicFoliageHits.end(); ++it)
						it->slotsTold &= ~(static_cast<UnsignedInt64>(1) << slot);
				}
				if (slot < m_server.getPlayerSlotCount())
					sendGroups(slot, *player);
				// The finished upgrades of every player, for what they show on its objects.
				for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
				{
					WritePlayerUpgradesEvent(*ThePlayerList->getNthPlayer(i), event);
					m_server.queueEvent(slot, event);
				}
				// The timers and counters that the scripts show, with their values now.
				for (std::map<std::string, ReplicatedScriptUI>::const_iterator it = s_shownScriptTimers.begin(); it != s_shownScriptTimers.end(); ++it)
				{
					WriteScriptUIEvent(it->second, event);
					m_server.queueEvent(slot, event);
				}
				if (!s_scriptTimersDisplayed)
				{
					ReplicatedScriptUI ui;
					ui.action = SCRIPT_UI_TIMER_DISPLAY;
					ui.flag = FALSE;
					WriteScriptUIEvent(ui, event);
					m_server.queueEvent(slot, event);
				}
				// The decals on the ground that the player sees now, like the mark at the target of its power: the client
				// dropped those it had when it connected again.
				for (std::map<UnsignedInt, ReplicatedRadiusDecal>::const_iterator it = s_liveDecals.begin(); it != s_liveDecals.end(); ++it)
				{
					if (it->second.onlyOwner && it->second.ownerIndex != player->getPlayerIndex())
						continue;
					WriteRadiusDecalEvent(it->second, event);
					m_server.queueEvent(slot, event);
				}
			}

			const UnsignedInt money = player->getMoney()->countMoney();
			const bool hasRadar = player->hasRadar() != FALSE;
			const Int moneyEarned = playerOfSlot(slot)->getScoreKeeper()->getTotalMoneyEarned();
			if (!m_moneySent[index] || money != m_money[index] || hasRadar != m_radar[index])
			{
				WritePlayerStateEvent(money, hasRadar, moneyEarned, event);
				m_server.queueEvent(slot, event);
				m_money[index] = money;
				m_radar[index] = hasRadar;
				m_moneySent[index] = true;
			}
		}

		// TheSuperHackers @performance tedovichka 08/11/2026 The private state of the objects goes a part on each frame
		// (sendOwnedObjects); the rest as before, every third frame.
		const UnsignedInt privateTurn = TheGameLogic->getFrame() % PRIVATE_STATE_INTERVAL;
		if (privateTurn == 0)
		{
			sendScriptCommands();
			sendPlayerProgress();
		}
		sendOwnedObjects(privateTurn);
		if (privateTurn == 0)
			sendPlayerUpgrades();
		sendMapBoundary();
		sendExplored();

		for (size_t i = 0; i < s_recordedAudio.size(); ++i)
		{
			WriteAudioEvent(s_recordedAudio[i], event);
			const GameEventInfo scope = GetAudioEventScope(s_recordedAudio[i]);
			sendToPlayersWhoMaySee(scope, event, oracle);
			if (scope.scope == EVENT_SCOPE_EVERYONE || scope.scope == EVENT_SCOPE_AT_LOCATION)
				recordForSpectators(event);
		}
		s_recordedAudio.clear();

		// A stop is sent to everyone. Those who never heard the sound ignore it.
		for (size_t i = 0; i < s_recordedAudioStops.size(); ++i)
		{
			WriteAudioStopEvent(s_recordedAudioStops[i], event);
			for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
			{
				if (m_server.isConnected(slot) && m_server.queueEvent(slot, event))
					++s_totalEventsQueued;
			}
			recordForSpectators(event);
		}
		s_recordedAudioStops.clear();

		for (size_t i = 0; i < s_recordedFX.size(); ++i)
		{
			WriteFXEvent(s_recordedFX[i], event);
			sendToPlayersWhoMaySee(GetFXEventScope(s_recordedFX[i]), event, oracle, s_recordedFX[i].primaryObjectID);
			recordForSpectators(event);
		}
		s_recordedFX.clear();

		for (size_t i = 0; i < s_recordedLasers.size(); ++i)
		{
			WriteLaserEvent(s_recordedLasers[i], event);
			recordForSpectators(event);
			const GameEventInfo atStart = GetLaserEventScope(s_recordedLasers[i], FALSE);
			const GameEventInfo atEnd = GetLaserEventScope(s_recordedLasers[i], TRUE);
			for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
			{
				const Player* player = playerOfSlot(slot);
				if (!m_server.isConnected(slot) || player == nullptr)
					continue;
				if ((shouldReceiveEvent(player->getPlayerIndex(), atStart, oracle) || shouldReceiveEvent(player->getPlayerIndex(), atEnd, oracle))
					&& m_server.queueEvent(slot, event))
					++s_totalEventsQueued;
			}
		}
		s_recordedLasers.clear();

		if (!s_recordedBeams.empty())
		{
			GameEventInfo everyone;
			everyone.scope = EVENT_SCOPE_EVERYONE;
			for (size_t i = 0; i < s_recordedBeams.size(); ++i)
			{
				WriteBeamEvent(s_recordedBeams[i], event);
				sendToPlayersWhoMaySee(everyone, event, oracle);
				recordForSpectators(event);
			}
			s_recordedBeams.clear();
		}

		for (size_t i = 0; i < s_recordedParticles.size(); ++i)
		{
			WriteAttachedParticlesEvent(s_recordedParticles[i], event);
			sendToPlayersWhoMaySee(GetAttachedParticlesScope(s_recordedParticles[i]), event, oracle, s_recordedParticles[i].objectID);
			recordForSpectators(event);
		}
		s_recordedParticles.clear();

		sendLogicParticles(oracle);
		sendLogicScorches(oracle);
		sendFoliageHits(oracle);

		for (size_t i = 0; i < s_recordedReveals.size(); ++i)
		{
			WriteStealthRevealedEvent(s_recordedReveals[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_ONLY;
			scope.owner = s_recordedReveals[i].playerIndex;
			sendToPlayersWhoMaySee(scope, event, oracle);
		}
		s_recordedReveals.clear();

		for (size_t i = 0; i < s_recordedNotices.size(); ++i)
		{
			WriteNoticeEvent(s_recordedNotices[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_ONLY;
			scope.owner = s_recordedNotices[i].playerIndex;
			if (s_recordedNotices[i].notice != NOTICE_PLAYER_RADAR)
				sendToPlayersWhoMaySee(scope, event, oracle);
			for (Int slot = 0; s_recordedNotices[i].notice == NOTICE_PLAYER_RADAR && slot < m_server.getPlayerSlotCount(); ++slot)
			{
				if (m_server.isConnected(slot) && m_server.queueEvent(slot, event))
					++s_totalEventsQueued;
			}
			recordForSpectators(event);
		}
		s_recordedNotices.clear();

		// EVA tells everybody when a superweapon or one of a few general's powers starts.
		for (size_t i = 0; i < s_recordedLaunches.size(); ++i)
		{
			WriteSpecialPowerLaunchEvent(s_recordedLaunches[i].first, s_recordedLaunches[i].second, event);
			for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
			{
				if (m_server.isConnected(slot) && m_server.queueEvent(slot, event))
					++s_totalEventsQueued;
			}
			recordForSpectators(event);
		}
		s_recordedLaunches.clear();

		for (size_t i = 0; i < s_recordedAbilities.size(); ++i)
		{
			ReplicatedAbility& ability = s_recordedAbilities[i].event;
			GameEventInfo scope;
			scope.owner = ability.ownerIndex;
			scope.x = quantizePosition(ability.position.x);
			scope.y = quantizePosition(ability.position.y);
			if (s_recordedAbilities[i].hidden)
				scope.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
			WriteAbilityEvent(ability, event);
			sendToPlayersWhoMaySee(scope, event, oracle);
			ability.hasTarget = s_recordedAbilities[i].hasTarget;
			WriteAbilityEvent(ability, event);
			recordForSpectators(event);
		}
		s_recordedAbilities.clear();

		sendMatchNotes(oracle);

		// The timers of the scripts on the screen count by themselves on the clients; their values come
		// every half second, as they change.
		if (TheGameLogic->getFrame() % (LOGICFRAMES_PER_SECOND / 2) == 0)
		{
			for (std::map<std::string, ReplicatedScriptUI>::iterator it = s_shownScriptTimers.begin(); it != s_shownScriptTimers.end(); ++it)
			{
				const TCounter* counter = TheScriptEngine->getCounter(it->second.name);
				const Int value = counter != nullptr ? counter->value : 0;
				if (value == it->second.value)
					continue;
				it->second.value = value;
				ReplicatedScriptUI ui;
				ui.action = SCRIPT_UI_COUNTER;
				ui.name = it->second.name;
				ui.value = value;
				ui.flag = counter != nullptr && counter->isCountdownTimer;
				s_recordedScriptUI.push_back(ui);
			}
		}
		// What the scripts show, everybody sees.
		for (size_t i = 0; i < s_recordedScriptUI.size(); ++i)
		{
			WriteScriptUIEvent(s_recordedScriptUI[i], event);
			for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
			{
				if (m_server.isConnected(slot) && m_server.queueEvent(slot, event))
					++s_totalEventsQueued;
			}
			recordForSpectators(event);
		}
		s_recordedScriptUI.clear();

		for (size_t i = 0; i < s_recordedTexts.size(); ++i)
		{
			WriteFloatingTextEvent(s_recordedTexts[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = -1;
			scope.x = quantizePosition(s_recordedTexts[i].position.x);
			scope.y = quantizePosition(s_recordedTexts[i].position.y);
			const Object* source = s_recordedTexts[i].sourceID != 0 ? TheGameLogic->findObjectByID(static_cast<ObjectID>(s_recordedTexts[i].sourceID)) : nullptr;
			if (s_recordedTexts[i].moneyOwner >= 0)
			{
				// The client says itself in which color.
				scope.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
				scope.owner = s_recordedTexts[i].moneyOwner;
				source = nullptr;
			}
			if (source == nullptr)
				sendToPlayersWhoMaySee(scope, event, oracle);
			else
				sendToPlayersWhoMayNotice(*source, scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedTexts.clear();

		// As a game draws them: for each player who sees the place (InGameUI::updateAndDrawWorldAnimations draws none
		// over a place its player does not see).
		for (size_t i = 0; i < s_recordedWorldAnimations.size(); ++i)
		{
			WriteWorldAnimationEvent(s_recordedWorldAnimations[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = -1;
			scope.x = quantizePosition(s_recordedWorldAnimations[i].position.x);
			scope.y = quantizePosition(s_recordedWorldAnimations[i].position.y);
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedWorldAnimations.clear();

		for (size_t i = 0; i < s_recordedFlashes.size(); ++i)
		{
			WriteFlashEvent(s_recordedFlashes[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = -1;
			scope.x = quantizePosition(s_recordedFlashes[i].position.x);
			scope.y = quantizePosition(s_recordedFlashes[i].position.y);
			sendToPlayersWhoMaySee(scope, event, oracle, s_recordedFlashes[i].objectID);
			recordForSpectators(event);
		}
		s_recordedFlashes.clear();

		for (size_t i = 0; i < s_recordedCaptures.size(); ++i)
		{
			WriteCaptureEvent(s_recordedCaptures[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = -1;
			scope.x = quantizePosition(s_recordedCaptures[i].position.x);
			scope.y = quantizePosition(s_recordedCaptures[i].position.y);
			sendToPlayersWhoMaySee(scope, event, oracle, s_recordedCaptures[i].objectID);
			recordForSpectators(event);
		}
		s_recordedCaptures.clear();

		for (size_t i = 0; i < s_recordedLooks.size(); ++i)
		{
			// By now the object is where its maker put it.
			const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(s_recordedLooks[i].objectID));
			if (object == nullptr)
				continue;
			WriteObjectLookEvent(s_recordedLooks[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = -1;
			scope.x = quantizePosition(object->getPosition()->x);
			scope.y = quantizePosition(object->getPosition()->y);
			sendToPlayersWhoMaySee(scope, event, oracle, s_recordedLooks[i].objectID);
			recordForSpectators(event);
		}
		s_recordedLooks.clear();

		for (size_t i = 0; i < s_recordedGuns.size(); ++i)
		{
			WriteGarrisonGunEvent(s_recordedGuns[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = -1;
			scope.x = quantizePosition(s_recordedGuns[i].position.x);
			scope.y = quantizePosition(s_recordedGuns[i].position.y);
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedGuns.clear();

		for (size_t i = 0; i < s_recordedBeaconTexts.size(); ++i)
		{
			const Object* beacon = TheGameLogic->findObjectByID(static_cast<ObjectID>(s_recordedBeaconTexts[i].first));
			if (beacon == nullptr || beacon->getControllingPlayer() == nullptr)
				continue;
			WriteBeaconTextEvent(s_recordedBeaconTexts[i].first, s_recordedBeaconTexts[i].second, event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
			scope.owner = beacon->getControllingPlayer()->getPlayerIndex();
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedBeaconTexts.clear();

		for (size_t i = 0; i < s_recordedSignals.size(); ++i)
		{
			WriteSignalEvent(s_recordedSignals[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
			scope.owner = s_recordedSignals[i].playerIndex;
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedSignals.clear();

		for (size_t i = 0; i < s_recordedTransfers.size(); ++i)
		{
			WriteMoneyTransferEvent(s_recordedTransfers[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_ONLY;
			scope.owner = s_recordedTransfers[i].fromIndex;
			sendToPlayersWhoMaySee(scope, event, oracle);
			scope.owner = s_recordedTransfers[i].toIndex;
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedTransfers.clear();

		for (size_t i = 0; i < s_recordedSelections.size(); ++i)
		{
			const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(s_recordedSelections[i]));
			if (object == nullptr || object->getControllingPlayer() == nullptr)
				continue;
			WriteSelectionEvent(s_recordedSelections[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_ONLY;
			scope.owner = object->getControllingPlayer()->getPlayerIndex();
			sendToPlayersWhoMaySee(scope, event, oracle);
		}
		s_recordedSelections.clear();

		for (Int slot = 0; !s_changedGroups.empty() && slot < m_server.getPlayerSlotCount(); ++slot)
		{
			const Player* player = playerOfSlot(slot);
			if (player != nullptr && m_server.isConnected(slot) && std::find(s_changedGroups.begin(), s_changedGroups.end(), player->getPlayerIndex()) != s_changedGroups.end())
				sendGroups(slot, *player);
		}
		s_changedGroups.clear();

		for (size_t i = 0; i < s_recordedLockons.size(); ++i)
		{
			const Object* jet = TheGameLogic->findObjectByID(static_cast<ObjectID>(s_recordedLockons[i].first));
			if (jet == nullptr)
				continue;
			WriteLockonEvent(s_recordedLockons[i].first, s_recordedLockons[i].second, event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = jet->getControllingPlayer() != nullptr ? jet->getControllingPlayer()->getPlayerIndex() : -1;
			scope.x = quantizePosition(jet->getPosition()->x);
			scope.y = quantizePosition(jet->getPosition()->y);
			sendToPlayersWhoMayNotice(*jet, scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedLockons.clear();

		for (size_t i = 0; i < s_recordedAnimations.size(); ++i)
		{
			ReplicatedAnimation& animation = s_recordedAnimations[i];
			const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(animation.objectID));
			if (object == nullptr)
				continue;
			// The model conditions that the snapshot of this frame carries, which the client times the animation of.
			ReadModelConditions(*object, animation.modelCondition);
			WriteAnimationEvent(animation, event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = object->getControllingPlayer() != nullptr ? object->getControllingPlayer()->getPlayerIndex() : -1;
			scope.x = quantizePosition(object->getPosition()->x);
			scope.y = quantizePosition(object->getPosition()->y);
			sendToPlayersWhoMayNotice(*object, scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedAnimations.clear();

		for (size_t i = 0; i < s_recordedStreamProjectiles.size(); ++i)
		{
			const Object* source = TheGameLogic->findObjectByID(static_cast<ObjectID>(s_recordedStreamProjectiles[i].sourceID));
			WriteStreamProjectileEvent(s_recordedStreamProjectiles[i], event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_AT_LOCATION;
			scope.owner = source != nullptr && source->getControllingPlayer() != nullptr ? source->getControllingPlayer()->getPlayerIndex() : -1;
			scope.x = quantizePosition(s_recordedStreamProjectiles[i].position.x);
			scope.y = quantizePosition(s_recordedStreamProjectiles[i].position.y);
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
		s_recordedStreamProjectiles.clear();

		// TheSuperHackers @bugfix tedovichka 09/11/2026 The decals that the logic drew on the ground, like the mark at the target of a
		// general's power: as the game showed them, to their owner alone (OnlyVisibleToOwningPlayer, which every one of the game has),
		// else to everybody, wherever they are.
		for (size_t i = 0; i < s_recordedDecals.size(); ++i)
		{
			const ReplicatedRadiusDecal& decal = s_recordedDecals[i];
			WriteRadiusDecalEvent(decal, event);
			GameEventInfo scope;
			scope.scope = decal.onlyOwner ? EVENT_SCOPE_OWNER_ONLY : EVENT_SCOPE_EVERYONE;
			scope.owner = decal.ownerIndex;
			sendToPlayersWhoMaySee(scope, event, oracle);
			if (!decal.onlyOwner)
				recordForSpectators(event);
		}
		s_recordedDecals.clear();
		s_decalEventOfFrame.clear();

		if (TheGameLogic->getFrame() % SPECTATOR_STATS_INTERVAL == 0)
			sendSpectatorStats();
		if (TheGameLogic->getFrame() % GAME_RESULT_INTERVAL == 0)
		{
			sendBroadcastTable();
			sendGameResult();
			sendSuperweapons();
		}
	}

	// Every connected slot learns at once that the game waits, spectators too. The broadcast learns
	// it with its frames, which come late anyway.
	void sendPause(const ReplicatedPause& pause)
	{
		std::vector<uint8_t> event;
		WritePauseEvent(pause, event);
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
			m_server.queueEvent(slot, event);
		if (m_broadcast != nullptr)
			m_broadcast->recordEvent(event);
		m_pauseEvent = event;
	}

	// The player of a slot hears that the save he asked for is written, also while the game is paused.
	void sendGameSaved(Int slot)
	{
		ReplicatedNotice notice;
		notice.notice = NOTICE_GAME_SAVED;
		notice.playerIndex = playerIndexOfSlot(slot);
		std::vector<uint8_t> event;
		WriteNoticeEvent(notice, event);
		m_server.queueEvent(slot, event);
	}

	// What a spectator who starts with a keyframe of the broadcast needs at once: the players, the
	// result so far, whether the game waits, and the superweapons with their timers.
	void writeBroadcastState(EventList& out) const
	{
		std::vector<uint8_t> event;
		WritePlayerTableEvent(event);
		out.push_back(event);
		if (!m_spectatorResult.empty())
			out.push_back(m_spectatorResult);
		if (!m_spectatorStats.empty())
			out.push_back(m_spectatorStats);
		if (!m_pauseEvent.empty())
			out.push_back(m_pauseEvent);
		const SuperweaponMap& known = m_superweaponsSent.back();
		for (SuperweaponMap::const_iterator it = known.begin(); it != known.end(); ++it)
		{
			ReplicatedSuperweapon replicated;
			replicated.objectID = it->first;
			replicated.playerIndex = it->second.player;
			replicated.powerName = it->second.power;
			replicated.serverFrame = TheGameLogic->getFrame();
			replicated.readyFrame = it->second.readyFrame;
			replicated.ready = it->second.ready;
			WriteSuperweaponEvent(replicated, event);
			out.push_back(event);
		}
		// The finished upgrades of the players, and the timers that the scripts show.
		for (size_t i = 0; i < m_upgradesSent.size(); ++i)
		{
			if (!m_upgradesSent[i].empty())
				out.push_back(m_upgradesSent[i]);
		}
		for (std::map<std::string, ReplicatedScriptUI>::const_iterator it = s_shownScriptTimers.begin(); it != s_shownScriptTimers.end(); ++it)
		{
			WriteScriptUIEvent(it->second, event);
			out.push_back(event);
		}
		if (!s_scriptTimersDisplayed)
		{
			ReplicatedScriptUI ui;
			ui.action = SCRIPT_UI_TIMER_DISPLAY;
			ui.flag = FALSE;
			WriteScriptUIEvent(ui, event);
			out.push_back(event);
		}
		// The border of the map, where its scripts switched to another one.
		if (TheTerrainLogic->getActiveBoundary() != 0)
		{
			WriteMapBoundaryEvent(TheTerrainLogic->getActiveBoundary(), event);
			out.push_back(event);
		}
	}

private:
	void recordForSpectators(const std::vector<uint8_t>& event)
	{
		m_spectators.recordEvent(TheGameLogic->getFrame(), event);
		if (m_broadcast != nullptr)
			m_broadcast->recordEvent(event);
	}

	struct OwnedObjectRecord
	{
		std::vector<uint8_t> structure;   ///< The private state without progress
		std::vector<uint8_t> full;
		UnsignedInt frame;
	};

	// Who lost and who won, for everyone. The server runs the victory conditions of a network
	// game; the clients run skirmish games without scripts and learn the result from here.
	// TheSuperHackers @bugfix tedovichka 06/11/2026 The broadcast gets the player table again when it changes, as the
	// spectators of this server do (SpectatorFeed::send). Its keyframes carry it, but the relay gives a spectator only the
	// keyframe he starts from, and the first one went out before the game had its players: a spectator of the lobby who
	// started from it kept a table of one player all game (hud-spectator of v176), every object neutral and without its
	// color, the superweapons of nobody (four of 24 showed) and none of the numbers of the players.
	void sendBroadcastTable()
	{
		if (m_broadcast == nullptr)
			return;
		std::vector<uint8_t> table;
		WritePlayerTableEvent(table);
		if (table == m_broadcastTable)
			return;
		m_broadcast->recordEvent(table);
		m_broadcastTable.swap(table);
	}

	static bool writeStatsOfPlayers(std::vector<uint8_t>& event)
	{
		std::vector<ReplicatedPlayerStats> players;
		for (Int slot = 0; slot < MAX_SLOTS; ++slot)
		{
			Player* player = playerOfSlot(slot);
			if (player == nullptr || player->isPlayerObserver())
				continue;
			players.push_back(ReplicatedPlayerStats());
			CollectPlayerStats(*player, players.back());
		}
		WritePlayerStatsEvent(players, event);
		return !players.empty();
	}

	// TheSuperHackers @feature tedovichka 29/12/2026 The numbers of every player and how the match went, for the score screen of
	// a client that has one: to everybody once the match is decided, as it stood then, and to a player who is out and leaves
	// the others to it, as it stands now. Before that a player could scout with them.
	void sendScore(Bool gameOver)
	{
		if (gameOver && m_finalScore.empty())
		{
			writeScore(m_finalScore);
			for (size_t i = 0; i < m_finalScore.size(); ++i)
				recordForSpectators(m_finalScore[i]);
		}
		std::vector<std::vector<uint8_t> > score;
		for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
		{
			const size_t index = static_cast<size_t>(slot);
			if (!m_server.isConnected(slot))
				continue;
			const uint32_t generation = m_server.getConnectionGeneration(slot);
			if (gameOver)
			{
				if (m_scoreSent[index] != generation && queueEvents(slot, m_finalScore))
					m_scoreSent[index] = generation;
				continue;
			}
			Player* player = m_scoreAsked[index] ? playerOfSlot(slot) : nullptr;
			if (player == nullptr || !TheVictoryConditions->hasSinglePlayerBeenDefeated(player))
				continue;
			if (score.empty())
				writeScore(score);
			if (queueEvents(slot, score))
				m_scoreAsked[index] = false;
		}
	}

	static void writeScore(std::vector<std::vector<uint8_t> >& events)
	{
		WriteMatchRecordEvents(s_matchRecorder.getRecord(), events);
		std::vector<uint8_t> stats;
		if (writeStatsOfPlayers(stats))
			events.insert(events.begin(), stats);
	}

	/// False when the client takes no more events now: they all go again then, a record starts anew with its first part.
	bool queueEvents(Int slot, const std::vector<std::vector<uint8_t> >& events)
	{
		for (size_t i = 0; i < events.size(); ++i)
		{
			if (!m_server.queueEvent(slot, events[i]))
				return false;
		}
		return true;
	}

	// TheSuperHackers @feature tedovichka 06/11/2026 The numbers of every player for the list of the spectators, which
	// their clients have no other way to know: money, income, rank, units and buildings, and those of the score. Only the
	// spectators get them, with their delay, as they get the world: a player could scout with them.
	// TheSuperHackers @feature tedovichka 29/12/2026 And the players who are out, who watch the rest of the match and see all
	// of the world as the spectators do.
	void sendSpectatorStats()
	{
		const bool watched = m_spectators.hasSpectators() || m_broadcast != nullptr;
		std::vector<Int> out;
		for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
		{
			Player* player = m_server.isConnected(slot) ? playerOfSlot(slot) : nullptr;
			if (player != nullptr && TheVictoryConditions->hasSinglePlayerBeenDefeated(player))
				out.push_back(slot);
		}
		if (!watched && out.empty())
			return;
		std::vector<uint8_t> event;
		// Not before the game has its players.
		if (!writeStatsOfPlayers(event))
			return;
		for (size_t i = 0; i < out.size(); ++i)
			m_server.queueEvent(out[i], event);
		if (!watched || event == m_spectatorStats)
			return;
		recordForSpectators(event);
		m_spectatorStats.swap(event);
	}

	void sendGameResult()
	{
		UnsignedInt64 defeated = 0;
		UnsignedInt64 victorious = 0;
		for (Int slot = 0; slot < MAX_SLOTS; ++slot)
		{
			Player* player = playerOfSlot(slot);
			if (player == nullptr || player->getPlayerIndex() < 0 || player->getPlayerIndex() >= 64)
				continue;
			const UnsignedInt64 bit = static_cast<UnsignedInt64>(1) << player->getPlayerIndex();
			if (TheVictoryConditions->hasSinglePlayerBeenDefeated(player))
				defeated |= bit;
			if (TheVictoryConditions->hasAchievedVictory(player))
				victorious |= bit;
		}
		const Bool gameOver = TheVictoryConditions->getEndFrame() != 0;

		std::vector<uint8_t> event;
		WriteGameResultEvent(defeated, victorious, gameOver, event);
		if (event != m_spectatorResult)
		{
			recordForSpectators(event);
			m_spectatorResult = event;
		}
		for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
		{
			const size_t index = static_cast<size_t>(slot);
			if (!m_server.isConnected(slot) || event == m_resultSent[index])
				continue;
			if (m_server.queueEvent(slot, event))
				m_resultSent[index] = event;
		}
		if (defeated != m_loggedDefeated || gameOver != m_loggedGameOver)
		{
			AuthorityLog("game result: defeated players 0x%llx, victorious players 0x%llx, game %s", static_cast<unsigned long long>(defeated),
				static_cast<unsigned long long>(victorious), gameOver ? "over" : "running");
			m_loggedDefeated = defeated;
			m_loggedGameOver = gameOver;
		}
		sendScore(gameOver);
	}

	struct SuperweaponState
	{
		Int player;
		AsciiString power;
		UnsignedInt readyFrame;
		Bool ready;
	};
	typedef std::map<UnsignedInt, SuperweaponState> SuperweaponMap;

	// The superweapons of all players and their timers, which the game shows to everybody, also
	// those in the fog. Changes go out; a timer that only counts down is no change.
	void sendSuperweapons()
	{
		SuperweaponMap current;
		std::set<UnsignedInt> built;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			if (!object->isKindOf(KINDOF_STRUCTURE) || object->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION) || object->isEffectivelyDead())
				continue;
			const Player* owner = object->getControllingPlayer();
			if (owner == nullptr)
				continue;
			for (BehaviorModule** module = object->getBehaviorModules(); *module != nullptr; ++module)
			{
				const SpecialPowerModuleInterface* power = (*module)->getSpecialPower();
				if (power == nullptr || power->getSpecialPowerTemplate() == nullptr || !power->getSpecialPowerTemplate()->hasPublicTimer())
					continue;
				// The powers of a command center that a general's science unlocks show once the owner has it, as in the game.
				const ScienceType required = power->getSpecialPowerTemplate()->getRequiredScience();
				if (required != SCIENCE_INVALID && !owner->hasScience(required))
					continue;
				const UnsignedInt id = static_cast<UnsignedInt>(object->getID());
				SuperweaponState& state = current[id];
				state.player = owner->getPlayerIndex();
				state.power = power->getSpecialPowerTemplate()->getName();
				state.readyFrame = power->getReadyFrame();
				state.ready = power->isReady();
				// Superweapons of the map at the start were not built.
				if (m_superweaponsScanned && m_superweapons.count(id) == 0)
					built.insert(id);
				break;
			}
		}
		m_superweapons.swap(current);
		m_superweaponsScanned = TRUE;

		// The spectator feed gets everything again every 10 seconds, for spectators who came later.
		SuperweaponMap& feed = m_superweaponsSent.back();
		if (TheGameLogic->getFrame() % (GAME_RESULT_INTERVAL * 20) == 0)
			feed.clear();
		std::vector<uint8_t> event;
		for (size_t target = 0; target < m_superweaponsSent.size(); ++target)
		{
			const bool spectators = target + 1 == m_superweaponsSent.size();
			const Int slot = static_cast<Int>(target);
			if (!spectators && (slot >= m_server.getPlayerSlotCount() || !m_server.isConnected(slot)))
				continue;
			SuperweaponMap& sent = m_superweaponsSent[target];
			for (SuperweaponMap::const_iterator it = m_superweapons.begin(); it != m_superweapons.end(); ++it)
			{
				const SuperweaponMap::iterator old = sent.find(it->first);
				const SuperweaponState& state = it->second;
				if (old != sent.end() && old->second.player == state.player && old->second.power == state.power && old->second.ready == state.ready
					&& (old->second.readyFrame > state.readyFrame ? old->second.readyFrame - state.readyFrame : state.readyFrame - old->second.readyFrame) < LOGICFRAMES_PER_SECOND)
					continue;
				ReplicatedSuperweapon replicated;
				replicated.objectID = it->first;
				replicated.playerIndex = state.player;
				replicated.powerName = state.power;
				replicated.serverFrame = TheGameLogic->getFrame();
				replicated.readyFrame = state.readyFrame;
				replicated.ready = state.ready;
				replicated.built = built.count(it->first) != 0 && old == sent.end();
				const Object* building = replicated.built && GameRules::has(GameRules::SHOWS_MORE) ? TheGameLogic->findObjectByID(static_cast<ObjectID>(it->first)) : nullptr;
				if (building != nullptr && building->isKindOf(KINDOF_FS_SUPERWEAPON))
					replicated.buildingName = building->getTemplate()->getName();
				WriteSuperweaponEvent(replicated, event);
				if (spectators)
					recordForSpectators(event);
				else if (!m_server.queueEvent(slot, event))
					continue;
				sent[it->first] = state;
			}
			for (SuperweaponMap::iterator it = sent.begin(); it != sent.end();)
			{
				if (m_superweapons.count(it->first) != 0)
				{
					++it;
					continue;
				}
				ReplicatedSuperweapon replicated;
				replicated.objectID = it->first;
				replicated.playerIndex = it->second.player;
				replicated.powerName = it->second.power;
				replicated.serverFrame = TheGameLogic->getFrame();
				replicated.removed = TRUE;
				WriteSuperweaponEvent(replicated, event);
				if (spectators)
					recordForSpectators(event);
				else
					m_server.queueEvent(slot, event);
				sent.erase(it++);
			}
		}
	}

	/// The finished upgrades of each player whose list changed, to every player and spectator.
	void sendPlayerUpgrades()
	{
		std::vector<uint8_t> event;
		const Int count = ThePlayerList->getPlayerCount();
		if (m_upgradesSent.size() != static_cast<size_t>(count))
			m_upgradesSent.resize(static_cast<size_t>(count));
		for (Int i = 0; i < count; ++i)
		{
			WritePlayerUpgradesEvent(*ThePlayerList->getNthPlayer(i), event);
			if (event == m_upgradesSent[static_cast<size_t>(i)])
				continue;
			m_upgradesSent[static_cast<size_t>(i)] = event;
			for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
			{
				if (m_server.isConnected(slot))
					m_server.queueEvent(slot, event);
			}
			recordForSpectators(event);
		}
	}

	// What the scripts of the map allow to build and the buttons they put into command sets, to every player when it
	// changed and to one who connects: a map like Art of Defense forbids units, which the player saw and ordered in vain.
	void sendScriptCommands()
	{
		std::vector<uint8_t> current;
		WriteScriptCommandsEvent(current);
		std::vector<uint8_t> event;
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
		{
			const size_t index = static_cast<size_t>(slot);
			if (!m_server.isConnected(slot) || m_scriptCommandsSent[index] == current)
				continue;
			event = current;
			if (m_server.queueEvent(slot, event))
				m_scriptCommandsSent[index] = current;
		}
	}

	// TheSuperHackers @bugfix tedovichka 09/11/2026 The border of the map that its scripts switched to (MAP_SWITCH_BORDER),
	// to every player when it changed and to one who connects, and through the feed to the spectators. The client loads
	// the first border of the map file and runs no scripts: on AOD - General & his army Final Remade, whose first border
	// is 0 by 10 and whose scripts switch to the 6030 by 2220 of the 17th, the camera of every player stayed in that
	// strip, the screen black.
	void sendMapBoundary()
	{
		const Int boundary = TheTerrainLogic->getActiveBoundary();
		std::vector<uint8_t> event;
		for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
		{
			const size_t index = static_cast<size_t>(slot);
			if (!m_server.isConnected(slot) || m_boundarySent[index] == boundary)
				continue;
			WriteMapBoundaryEvent(boundary, event);
			if (m_server.queueEvent(slot, event))
			{
				m_boundarySent[index] = boundary;
				// The cells of another border, or a client that knows none yet.
				const Player* player = playerOfSlot(slot);
				if (player != nullptr)
					ThePartitionManager->noteAllExplored(player->getPlayerIndex());
				m_exploredDue[index] = true;
			}
		}
		if (boundary != m_boundaryRecorded)
		{
			WriteMapBoundaryEvent(boundary, event);
			recordForSpectators(event);
			m_boundaryRecorded = boundary;
		}
	}

	// TheSuperHackers @bugfix tedovichka 29/12/2026 What each player explored of the map (ENGINE_EVENT_EXPLORED), and what is
	// shown to him for good: all of it to a client that connects and after a switch of the border, then once a second
	// the rows of cells where something changed (PartitionManager::noteExplored). His client lifts the shroud around the units
	// itself, but it knew nothing of what they saw before it joined, nor of what the scripts of the map and the crates reveal:
	// after a load or a reconnect the explored map was black.
	void sendExplored()
	{
		const UnsignedInt frame = TheGameLogic->getFrame();
		const Int width = ThePartitionManager->getCellCountX();
		const Int height = ThePartitionManager->getCellCountY();
		if (width <= 0 || static_cast<size_t>(width) > MAX_EXPLORED_CELLS)
			return;
		const Int rowsOfEvent = static_cast<Int>(MAX_EXPLORED_CELLS) / width;
		std::vector<uint8_t> event;
		std::vector<UnsignedByte> shown;
		for (Int slot = 0; slot < m_server.getPlayerSlotCount(); ++slot)
		{
			const size_t index = static_cast<size_t>(slot);
			const Player* player = playerOfSlot(slot);
			if (!m_server.isConnected(slot) || player == nullptr || m_boundarySent[index] != TheTerrainLogic->getActiveBoundary())
				continue;
			// Each slot has a frame of the second. What the rule RevealAttackers shows for a moment does not wait for it.
			const Int playerIndex = player->getPlayerIndex();
			if (!m_exploredDue[index] && !ThePartitionManager->haveTimedRevealsChanged(playerIndex)
				&& (frame + static_cast<UnsignedInt>(slot)) % LOGICFRAMES_PER_SECOND != 0)
				continue;
			m_exploredDue[index] = false;
			ThePartitionManager->clearTimedRevealsChanged(playerIndex);
			if (m_shownGeneration[index] != ThePartitionManager->getShownGeneration())
			{
				m_shownGeneration[index] = ThePartitionManager->getShownGeneration();
				ThePartitionManager->getShownForGood(playerIndex, shown);
				if (shown.size() != m_shown[index].size())
					ThePartitionManager->noteAllExplored(playerIndex);
				else
				{
					for (Int row = 0; row < height; ++row)
					{
						const std::ptrdiff_t from = static_cast<std::ptrdiff_t>(row) * width;
						if (!std::equal(shown.begin() + from, shown.begin() + from + width, m_shown[index].begin() + from))
							ThePartitionManager->noteExplored(row, playerIndex);
					}
				}
				m_shown[index].swap(shown);
			}
			for (Int row = 0; row < height;)
			{
				if (!ThePartitionManager->isExploredNoted(row, playerIndex))
				{
					++row;
					continue;
				}
				ExploredRows rows;
				rows.boundary = static_cast<uint32_t>(m_boundarySent[index]);
				rows.width = static_cast<uint32_t>(width);
				rows.firstRow = static_cast<uint32_t>(row);
				Int end = row;
				for (; end < height && end - row < rowsOfEvent && ThePartitionManager->isExploredNoted(end, playerIndex); ++end)
				{
					for (Int x = 0; x < width; ++x)
					{
						const Bool shroud = ThePartitionManager->getCellAt(x, end)->getShroudStatusForPlayer(playerIndex) == CELLSHROUD_SHROUDED;
						const Bool withoutLooker = m_shown[index][static_cast<size_t>(end) * static_cast<size_t>(width) + static_cast<size_t>(x)] != 0
							|| ThePartitionManager->isRevealedForNow(x, end, playerIndex);
						rows.cells.push_back(withoutLooker ? EXPLORED_CELL_SHOWN : shroud ? EXPLORED_CELL_NOT : EXPLORED_CELL_SEEN);
					}
				}
				WriteExploredEvent(rows, event);
				// A client that takes no more events now gets the rows in the next second.
				if (!m_server.queueEvent(slot, event))
					break;
				for (; row < end; ++row)
					ThePartitionManager->clearExploredNote(row, playerIndex);
				++s_totalPrivateEventsQueued;
			}
		}
	}

	/// The groups of Ctrl and a number of the player to his client, which has none as it joins. The empty ones too: a client that
	/// only connected again may have one that the server did not get.
	void sendGroups(Int slot, const Player& player)
	{
		std::vector<uint8_t> event;
		for (Int number = 0; number < NUM_HOTKEY_SQUADS; ++number)
		{
			const Squad* squad = const_cast<Player&>(player).getHotkeySquad(number);
			if (squad == nullptr)
				continue;
			ReplicatedGroup group;
			group.group = number;
			const VecObjectID& ids = squad->friend_getObjectIDs();
			for (size_t i = 0; i < ids.size(); ++i)
			{
				if (TheGameLogic->findObjectByID(ids[i]) == nullptr)
					continue;
				if (group.objects.size() == MAX_GROUP_EVENT_UNITS)
				{
					WriteGroupEvent(group, event);
					m_server.queueEvent(slot, event);
					group.first = FALSE;
					group.objects.clear();
				}
				group.objects.push_back(static_cast<UnsignedInt>(ids[i]));
			}
			WriteGroupEvent(group, event);
			m_server.queueEvent(slot, event);
		}
	}

	void sendPlayerProgress()
	{
		std::vector<uint8_t> event;
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
		{
			Player* player = playerOfSlot(slot);
			if (!m_server.isConnected(slot) || player == nullptr)
				continue;
			WritePlayerProgressEvent(*player, event);
			const size_t index = static_cast<size_t>(slot);
			if (event != m_progressSent[index] && m_server.queueEvent(slot, event))
			{
				m_progressSent[index] = event;
				++s_totalPrivateEventsQueued;
			}
		}
	}

	// TheSuperHackers @performance tedovichka 08/11/2026 The objects whose turn (privateStateTurn) is this frame's of the
	// three, a third of them on each frame. All of them on every third frame cost those frames 2.9 ms more than the
	// others in the bench of 32 players with two teams (5,000 objects, 7e313572): the whole difference between them. Each
	// object still goes every third frame, always on the same one of the three. The objects that died or changed hands
	// are forgotten once all three frames have looked at the objects.
	void sendOwnedObjects(UnsignedInt turn)
	{
		const UnsignedInt frame = TheGameLogic->getFrame();
		std::vector<Int> slotOfPlayer(MAX_PLAYER_COUNT, -1);
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
		{
			const Player* player = playerOfSlot(slot);
			if (m_server.isConnected(slot) && player != nullptr && player->getPlayerIndex() >= 0 && player->getPlayerIndex() < MAX_PLAYER_COUNT)
				slotOfPlayer[static_cast<size_t>(player->getPlayerIndex())] = slot;
		}

		// The objects seen in the three frames, for each slot.
		std::vector<std::set<ObjectID> >& seen = m_ownedSeen;
		if (seen.size() != m_owned.size())
			seen.resize(m_owned.size());
		if (turn == 0)
		{
			for (size_t index = 0; index < seen.size(); ++index)
				seen[index].clear();
		}
		std::vector<uint8_t> full;
		std::vector<uint8_t> structure;
		std::vector<uint8_t> event;
		for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
		{
			if (privateStateTurn(object->getID()) != turn)
				continue;
			const Player* owner = object->getControllingPlayer();
			if (owner == nullptr || owner->getPlayerIndex() < 0 || owner->getPlayerIndex() >= MAX_PLAYER_COUNT)
				continue;
			const Int slot = slotOfPlayer[static_cast<size_t>(owner->getPlayerIndex())];
			if (slot < 0)
				continue;
			const size_t index = static_cast<size_t>(slot);
			std::map<ObjectID, OwnedObjectRecord>& records = m_owned[index];
			const ObjectID id = object->getID();

			// TheSuperHackers @bugfix tedovichka 26/12/2026 Whether the unit is in a formation of its player (Ctrl+F). No client
			// learned it: the letter beside the units never showed, so a player could not tell whether the key had worked,
			// and each new try switched the formation off and on again.
			const Bool formed = object->getFormationID() != NO_FORMATION_ID;
			if (formed != (m_formedSent[index].count(id) != 0))
			{
				WriteFormationEvent(static_cast<UnsignedInt>(id), formed, event);
				if (m_server.queueEvent(slot, event))
				{
					if (formed)
						m_formedSent[index].insert(id);
					else
						m_formedSent[index].erase(id);
				}
			}

			WriteOwnedObjectBody(*object, TRUE, full);
			std::map<ObjectID, OwnedObjectRecord>::iterator it = records.find(id);
			if (full.empty() && it == records.end())
				continue;
			seen[index].insert(id);
			if (it != records.end() && it->second.full == full)
				continue;

			WriteOwnedObjectBody(*object, FALSE, structure);
			const bool structural = it == records.end() || it->second.structure != structure;
			if (!structural && frame - it->second.frame < PROGRESS_INTERVAL)
				continue;

			WriteOwnedObjectEvent(static_cast<UnsignedInt>(id), frame, full, event);
			if (m_server.queueEvent(slot, event))
			{
				OwnedObjectRecord& record = records[id];
				record.structure.swap(structure);
				record.full.swap(full);
				record.frame = frame;
				++s_totalPrivateEventsQueued;
			}
		}

		if (turn + 1 < PRIVATE_STATE_INTERVAL)
			return;

		ForgetGoneOwnedObjects();

		// Forget objects that died or changed hands. A new owner gets their state as new.
		for (size_t index = 0; index < m_owned.size(); ++index)
		{
			std::map<ObjectID, OwnedObjectRecord>& records = m_owned[index];
			for (std::map<ObjectID, OwnedObjectRecord>::iterator it = records.begin(); it != records.end();)
			{
				if (seen[index].count(it->first) == 0)
					records.erase(it++);
				else
					++it;
			}
			// The ids of units that are gone are never used again; one that changed hands is told to its new owner.
			std::set<ObjectID>& formed = m_formedSent[index];
			for (std::set<ObjectID>::iterator it = formed.begin(); it != formed.end();)
			{
				const Object* object = TheGameLogic->findObjectByID(*it);
				const Player* owner = object != nullptr ? object->getControllingPlayer() : nullptr;
				if (owner == nullptr || owner != playerOfSlot(static_cast<Int>(index)))
					formed.erase(it++);
				else
					++it;
			}
		}
	}

	// Like Object::isLogicallyVisible() for each player: enemies do not notice an object that stealth
	// hides, even where they see the place. The owner and allies always do.
	void sendToPlayersWhoMayNotice(const Object& object, const GameEventInfo& scope, const std::vector<uint8_t>& event, const VisibilityOracle& oracle)
	{
		const Object* outer = object.getOuterObject();
		const Bool hidden = !outer->isKindOf(KINDOF_DISGUISER) && outer->testStatus(OBJECT_STATUS_STEALTHED) && !outer->testStatus(OBJECT_STATUS_DETECTED);
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
		{
			if (!m_server.isConnected(slot))
				continue;
			const Player* player = playerOfSlot(slot);
			if (player == nullptr)
				continue;
			const Bool friendly = player == object.getControllingPlayer() || player->getRelationship(object.getTeam()) == ALLIES;
			if (hidden && !friendly)
				continue;
			if ((friendly || shouldReceiveEvent(player->getPlayerIndex(), scope, oracle)) && m_server.queueEvent(slot, event))
				++s_totalEventsQueued;
		}
	}

	/// The particle systems that the game logic made this frame, as it left them: those of one template on one object,
	/// like the many sparks of an EMP on a tank, make one event.
	void collectLogicParticles()
	{
		const UnsignedInt now = TheGameLogic->getFrame();
		LogicParticles* last = nullptr;
		for (size_t i = 0; i < s_newLogicParticles.size(); ++i)
		{
			ParticleSystem* system = TheParticleSystemManager->findParticleSystem(s_newLogicParticles[i]);
			if (system == nullptr)
				continue;
			LogicParticles made;
			ReplicatedLogicParticles& event = made.event;
			const Object* object = nullptr;
			Bool attached = FALSE;
			if (system->getAttachedDrawable() != INVALID_DRAWABLE_ID)
			{
				attached = TRUE;
				const Drawable* drawable = TheGameClient->findDrawableByID(system->getAttachedDrawable());
				object = drawable != nullptr ? drawable->getObject() : nullptr;
			}
			else if (system->getAttachedObject() != INVALID_ID)
			{
				attached = TRUE;
				object = TheGameLogic->findObjectByID(system->getAttachedObject());
			}
			if (system->isDestroyed() || system->isStopped() || (attached && object == nullptr))
			{
				deleteInstance(system);
				continue;
			}
			event.firstID = static_cast<UnsignedInt>(system->getSystemID());
			event.templateHash = HashParticleTemplateName(system->getTemplate()->getName());
			event.objectID = object != nullptr ? static_cast<UnsignedInt>(object->getID()) : 0;
			event.hasLifetime = system->friend_hasOwnSystemLifetime();
			event.lifetime = system->friend_getSystemLifetime();
			event.hasParticleLifetime = system->friend_hasOwnParticleLifetime();
			event.minParticleLifetime = system->friend_getParticleLifetime().getMinimumValue();
			event.maxParticleLifetime = system->friend_getParticleLifetime().getMaximumValue();
			const Matrix3D& transform = system->friend_getLocalTransform();
			for (Int row = 0; row < 3; ++row)
			{
				for (Int column = 0; column < 3; ++column)
				{
					event.rotation[row * 3 + column] = transform[row][column];
					if (fabs(transform[row][column] - (row == column ? 1.0f : 0.0f)) > 0.0001f)
						event.hasRotation = TRUE;
				}
			}
			ReplicatedLogicParticles::System place;
			place.position.set(transform[0][3], transform[1][3], transform[2][3]);
			place.delay = system->friend_getDelayLeft();
			made.madeFrame = now;
			made.forever = system->isSystemForever();
			made.lifetime = event.lifetime;
			++s_logicParticlesMade;
			if (last != nullptr && object != nullptr && last->event.objectID == event.objectID && last->event.templateHash == event.templateHash
				&& last->event.hasLifetime == event.hasLifetime && last->event.lifetime == event.lifetime && !event.hasRotation && !last->event.hasRotation
				&& !event.hasParticleLifetime && !last->event.hasParticleLifetime && last->event.systems.size() < MAX_LOGIC_PARTICLES_OF_EVENT
				&& last->event.firstID + last->event.systems.size() == event.firstID)
			{
				last->event.systems.push_back(place);
				last->ended.push_back(false);
				continue;
			}
			event.systems.push_back(place);
			made.ended.push_back(false);
			s_logicParticles.push_back(made);
			last = &s_logicParticles.back();
		}
		s_newLogicParticles.clear();
	}

	/// Each client gets a system as its player comes to see the place of it, for as long as it lasts.
	void sendLogicParticles(const VisibilityOracle& oracle)
	{
		const size_t MAX_LIVE = 2000;
		const UnsignedInt LATE_CHECK_FRAMES = 10;
		collectLogicParticles();
		const UnsignedInt now = TheGameLogic->getFrame();
		std::vector<uint8_t> bytes;
		for (std::list<LogicParticles>::iterator it = s_logicParticles.begin(); it != s_logicParticles.end();)
		{
			LogicParticles& particles = *it;
			ReplicatedLogicParticles& event = particles.event;
			const UnsignedInt age = now - particles.madeFrame;
			const Object* object = event.objectID != 0 ? TheGameLogic->findObjectByID(static_cast<ObjectID>(event.objectID)) : nullptr;
			// The logic ends what it placed in the world by its ID. What it attached ends with the object.
			if (event.objectID == 0)
			{
				for (size_t i = 0; i < event.systems.size(); ++i)
				{
					const UnsignedInt id = event.firstID + static_cast<UnsignedInt>(i);
					ParticleSystem* system = particles.ended[i] ? nullptr : TheParticleSystemManager->findParticleSystem(static_cast<ParticleSystemID>(id));
					if (particles.ended[i] || (system != nullptr && !system->isDestroyed() && !system->isStopped()))
						continue;
					particles.ended[i] = true;
					++particles.endedCount;
					ReplicatedLogicParticles end;
					end.ended = TRUE;
					end.firstID = id;
					WriteLogicParticlesEvent(end, bytes);
					for (Int slot = 0; slot < m_server.getSlotCount() && slot < 64; ++slot)
					{
						if ((particles.slotsTold >> slot & 1) != 0 && m_server.isConnected(slot) && m_server.queueEvent(slot, bytes))
							++s_totalEventsQueued;
					}
					recordForSpectators(bytes);
				}
			}
			if (particles.endedCount == event.systems.size() || (event.objectID != 0 && (object == nullptr || object->isDestroyed()))
				|| (!particles.forever && age >= particles.lifetime && age != 0) || s_logicParticles.size() > MAX_LIVE)
			{
				for (size_t i = 0; i < event.systems.size(); ++i)
				{
					ParticleSystem* system = TheParticleSystemManager->findParticleSystem(static_cast<ParticleSystemID>(event.firstID + i));
					if (system != nullptr)
						deleteInstance(system);
				}
				it = s_logicParticles.erase(it);
				continue;
			}
			if (age == 0 || (age % LATE_CHECK_FRAMES == 0 && particles.endedCount == 0))
			{
				GameEventInfo scope;
				const Coord3D& position = object != nullptr ? *object->getPosition() : event.systems[0].position;
				scope.x = quantizePosition(position.x);
				scope.y = quantizePosition(position.y);
				if (object != nullptr && object->testStatus(OBJECT_STATUS_STEALTHED) && !object->testStatus(OBJECT_STATUS_DETECTED))
				{
					scope.scope = EVENT_SCOPE_OWNER_ONLY;
					scope.owner = object->getControllingPlayer() != nullptr ? object->getControllingPlayer()->getPlayerIndex() : -1;
				}
				if (age != 0 && !particles.forever)
				{
					event.hasLifetime = TRUE;
					event.lifetime = particles.lifetime - age;
				}
				bytes.clear();
				for (Int slot = 0; slot < m_server.getSlotCount() && slot < 64; ++slot)
				{
					const UnsignedInt64 bit = static_cast<UnsignedInt64>(1) << slot;
					const Player* player = (particles.slotsTold & bit) == 0 && m_server.isConnected(slot) ? playerOfSlot(slot) : nullptr;
					if (player == nullptr || !shouldReceiveEvent(player->getPlayerIndex(), scope, oracle))
						continue;
					if (bytes.empty())
						WriteLogicParticlesEvent(event, bytes);
					if (m_server.queueEvent(slot, bytes))
						++s_totalEventsQueued;
					particles.slotsTold |= bit;
				}
				if (age == 0)
				{
					if (bytes.empty())
						WriteLogicParticlesEvent(event, bytes);
					recordForSpectators(bytes);
				}
			}
			++it;
		}
	}

	/// A mark stays on the ground: each client gets it as its player comes to see the place, and again after it comes back.
	void sendLogicScorches(const VisibilityOracle& oracle)
	{
		const size_t MAX_KEPT = 512;            // the client's ground shows no more of them
		const UnsignedInt LATE_CHECK_FRAMES = 10;
		while (s_logicScorches.size() > MAX_KEPT)
			s_logicScorches.pop_front();
		std::vector<uint8_t> bytes;
		for (std::list<LogicScorch>::iterator it = s_logicScorches.begin(); it != s_logicScorches.end(); ++it)
		{
			const UnsignedInt age = it->age++;
			if (age % LATE_CHECK_FRAMES != 0)
				continue;
			GameEventInfo scope;
			scope.x = quantizePosition(it->event.position.x);
			scope.y = quantizePosition(it->event.position.y);
			WriteScorchEvent(it->event, bytes);
			for (Int slot = 0; slot < m_server.getSlotCount() && slot < 64; ++slot)
			{
				const UnsignedInt64 bit = static_cast<UnsignedInt64>(1) << slot;
				const Player* player = (it->slotsTold & bit) == 0 && m_server.isConnected(slot) ? playerOfSlot(slot) : nullptr;
				if (player == nullptr || !shouldReceiveEvent(player->getPlayerIndex(), scope, oracle))
					continue;
				if (m_server.queueEvent(slot, bytes))
					++s_totalEventsQueued;
				it->slotsTold |= bit;
			}
			if (age == 0)
				recordForSpectators(bytes);
		}
	}

	/// The promotions of a player for his side, the hits of superweapons for the camera of the spectators.
	void sendMatchNotes(const VisibilityOracle& oracle)
	{
		std::vector<uint8_t> event;
		for (size_t i = 0; i < s_recordedNotes.size(); ++i)
		{
			WriteMatchNoteEvent(s_recordedNotes[i], event);
			recordForSpectators(event);
		}
		s_recordedNotes.clear();
		if (!GameRules::has(GameRules::SHOWS_MORE))
			return;
		for (Int i = 0; i < ThePlayerList->getPlayerCount() && i < MAX_PLAYER_COUNT; ++i)
		{
			const Player* player = ThePlayerList->getNthPlayer(i);
			if (player == nullptr || !player->isPlayableSide() || player->isPlayerObserver())
				continue;
			const Int rank = player->getRankLevel();
			const Bool promoted = m_rankTold[i] != 0 && rank > m_rankTold[i];
			m_rankTold[i] = rank;
			if (!promoted)
				continue;
			ReplicatedMatchNote note;
			note.kind = ReplicatedMatchNote::RANK;
			note.playerIndex = i;
			note.number = rank;
			WriteMatchNoteEvent(note, event);
			GameEventInfo scope;
			scope.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
			scope.owner = i;
			sendToPlayersWhoMaySee(scope, event, oracle);
			recordForSpectators(event);
		}
	}

	/// A player who sees the place later finds its trees burnt and thrown down.
	void sendFoliageHits(const VisibilityOracle& oracle)
	{
		const size_t MAX_KEPT = 512;
		const UnsignedInt LATE_CHECK_FRAMES = 10;
		while (s_logicFoliageHits.size() > MAX_KEPT)
			s_logicFoliageHits.pop_front();
		std::vector<uint8_t> bytes;
		for (std::list<LogicFoliageHit>::iterator it = s_logicFoliageHits.begin(); it != s_logicFoliageHits.end(); ++it)
		{
			it->event.ago = it->age++;
			if (it->event.ago % LATE_CHECK_FRAMES != 0)
				continue;
			GameEventInfo scope;
			scope.x = quantizePosition(it->event.position.x);
			scope.y = quantizePosition(it->event.position.y);
			WriteFoliageHitEvent(it->event, bytes);
			for (Int slot = 0; slot < m_server.getSlotCount() && slot < 64; ++slot)
			{
				const UnsignedInt64 bit = static_cast<UnsignedInt64>(1) << slot;
				const Player* player = (it->slotsTold & bit) == 0 && m_server.isConnected(slot) ? playerOfSlot(slot) : nullptr;
				if (player == nullptr || !shouldReceiveEvent(player->getPlayerIndex(), scope, oracle))
					continue;
				if (m_server.queueEvent(slot, bytes))
					++s_totalEventsQueued;
				it->slotsTold |= bit;
			}
			if (it->event.ago == 0)
				recordForSpectators(bytes);
		}
	}

	// TheSuperHackers @bugfix tedovichka 30/12/2026 What shows on an object goes to those who see any part of it, as the game
	// asks for the object there (FXList::doFXObj). The place of a building is its middle, which stays in the fog while a unit
	// at its side sees the building: an explosion on it did not show, nor did it flash while a unit captured it.
	void sendToPlayersWhoMaySee(const GameEventInfo& scope, const std::vector<uint8_t>& event, const VisibilityOracle& oracle, UnsignedInt shownOnID = 0)
	{
		const Object* shownOn = nullptr;
		if (shownOnID != 0 && scope.scope == EVENT_SCOPE_AT_LOCATION)
			shownOn = TheGameLogic->findObjectByID(static_cast<ObjectID>(shownOnID));
		if (shownOn != nullptr && (shownOn->getContainedBy() != nullptr || !shownOn->isKindOf(KINDOF_STRUCTURE)))
			shownOn = nullptr;
		for (Int slot = 0; slot < m_server.getSlotCount(); ++slot)
		{
			if (!m_server.isConnected(slot))
				continue;
			const Player* player = playerOfSlot(slot);
			if (player == nullptr)
				continue;
			if (!shouldReceiveEvent(player->getPlayerIndex(), scope, oracle)
				&& (shownOn == nullptr || shownOn->getShroudedStatus(player->getPlayerIndex()) > OBJECTSHROUD_PARTIAL_CLEAR))
				continue;
			if (m_server.queueEvent(slot, event))
				++s_totalEventsQueued;
		}
	}

	GameServer& m_server;
	SpectatorFeed& m_spectators;
	BroadcastFeed* m_broadcast;
	std::vector<uint8_t> m_spectatorResult;
	std::vector<std::vector<uint8_t> > m_finalScore; ///< The events of sendScore() once the match is decided
	std::vector<uint8_t> m_spectatorStats;          ///< The numbers of the players that went to the spectators last
	std::vector<uint8_t> m_broadcastTable;          ///< The player table that went into the broadcast last
	std::vector<uint8_t> m_pauseEvent;
	std::vector<uint32_t> m_tableGeneration;
	std::vector<UnsignedInt> m_money;
	std::vector<bool> m_radar;
	std::vector<bool> m_moneySent;
	std::vector<std::vector<uint8_t> > m_progressSent;
	/// The last list of finished upgrades sent of each player, by player index.
	std::vector<std::vector<uint8_t> > m_upgradesSent;
	std::vector<std::map<ObjectID, OwnedObjectRecord> > m_owned;
	std::vector<std::set<ObjectID> > m_ownedSeen;   ///< Per slot, the objects that sendOwnedObjects saw in this round of three frames
	std::vector<std::set<ObjectID> > m_formedSent;  ///< Per slot, its units in a formation, as its client knows them
	std::vector<std::vector<uint8_t> > m_resultSent;
	std::vector<uint32_t> m_scoreSent;              ///< The connection of each slot that got the final score
	std::vector<bool> m_scoreAsked;
	SuperweaponMap m_superweapons;                 ///< As the last scan found them
	std::vector<SuperweaponMap> m_superweaponsSent; ///< Per slot, and last for the spectator feed
	std::vector<std::vector<uint8_t> > m_scriptCommandsSent; ///< Per slot, the last event of what the scripts allow to build
	std::vector<Int> m_boundarySent;                ///< Per slot, the border of the map it got last, -1 for none yet
	Int m_boundaryRecorded;                         ///< The border of the map that the spectators were given last
	std::vector<bool> m_exploredDue;                ///< Per slot, whether what its player explored goes now, not in its frame of the second
	std::vector<UnsignedInt> m_shownGeneration;     ///< Per slot, the generation of m_shown (PartitionManager::getShownGeneration)
	std::vector<std::vector<UnsignedByte> > m_shown; ///< Per slot, the cells that are shown to its player for good
	Bool m_superweaponsScanned;
	Int m_rankTold[MAX_PLAYER_COUNT];              ///< The rank of each player, or 0 before the first frame
	UnsignedInt64 m_loggedDefeated;
	Bool m_loggedGameOver;
};

Int connectedPlayers(const GameServer& server)
{
	Int count = 0;
	for (Int slot = 0; slot < server.getPlayerSlotCount(); ++slot)
	{
		if (server.isConnected(slot))
			++count;
	}
	return count;
}

Int connectedSpectators(const GameServer& server)
{
	Int count = 0;
	for (Int slot = server.getPlayerSlotCount(); slot < server.getSlotCount(); ++slot)
	{
		if (server.isConnected(slot))
			++count;
	}
	return count;
}

Bool isDefeated(Int slot)
{
	Player* player = playerOfSlot(slot);
	return TheGameLogic->isInGame() && player != nullptr && TheVictoryConditions->hasSinglePlayerBeenDefeated(player);
}

// For the same test: the whole state of one object, modules and all, as a saved game holds it, in
// <config>.object<id>.<frame>.save.
void SaveObject(const std::string& configPath, UnsignedInt id)
{
	Object* obj = TheGameLogic->findObjectByID(static_cast<ObjectID>(id));
	if (obj == nullptr)
		return;
	char name[48];
	snprintf(name, sizeof(name), ".object%u.%u.save", static_cast<unsigned>(id), static_cast<unsigned>(TheGameLogic->getFrame()));
	XferSave save;
	save.open(AsciiString((configPath + name).c_str()));
	save.xferSnapshot(obj);
	save.close();
}

// The memory of the game server at the end of a game: what each pool of the memory manager holds and
// the most of it that the game used, the largest first, and the memory of the process, for the tuning
// of the pools of the server, whose sizes are those of the game with its interface.
void LogMemoryReport()
{
#ifndef DISABLE_GAMEMEMORY
	// The pools exist only with the memory manager of the game, not in a build for the sanitizers.
	struct PoolUse
	{
		const char *name;
		Int blockSize;
		Int totalBlocks;
		Int initialBlocks;
		Int peakBlocks;
	};
	std::vector<PoolUse> pools;
	TheMemoryPoolFactory->reportPools([](void *context, const char *name, Int blockSize, Int totalBlocks, Int initialBlocks, Int peakBlocks)
		{
			static_cast<std::vector<PoolUse>*>(context)->push_back(PoolUse{ name, blockSize, totalBlocks, initialBlocks, peakBlocks });
		}, &pools);
	std::sort(pools.begin(), pools.end(), [](const PoolUse& a, const PoolUse& b)
		{
			return static_cast<double>(a.blockSize) * a.totalBlocks > static_cast<double>(b.blockSize) * b.totalBlocks;
		});
	const double mb = 1024.0 * 1024.0;
	double held = 0.0;
	double used = 0.0;
	for (const PoolUse& pool : pools)
	{
		held += static_cast<double>(pool.blockSize) * pool.totalBlocks;
		used += static_cast<double>(pool.blockSize) * pool.peakBlocks;
	}
	AuthorityLog("memory: %u pools hold %.1f MB, of which the game used at most %.1f MB", static_cast<unsigned>(pools.size()), held / mb, used / mb);
	for (size_t i = 0; i < pools.size() && i < 60; ++i)
	{
		const PoolUse& pool = pools[i];
		AuthorityLog("  pool %-40s %6d bytes x %7d blocks (first blob %7d, at most %7d used): %7.2f MB, used %7.2f MB", pool.name, pool.blockSize,
			pool.totalBlocks, pool.initialBlocks, pool.peakBlocks, static_cast<double>(pool.blockSize) * pool.totalBlocks / mb,
			static_cast<double>(pool.blockSize) * pool.peakBlocks / mb);
	}
#if RTS_LINUX_SERVER
	if (FILE *status = std::fopen("/proc/self/status", "r"))
	{
		char line[256];
		while (std::fgets(line, sizeof(line), status) != nullptr)
		{
			if (std::strncmp(line, "VmHWM:", 6) == 0 || std::strncmp(line, "VmRSS:", 6) == 0 || std::strncmp(line, "RssAnon:", 8) == 0)
			{
				line[std::strcspn(line, "\n")] = '\0';
				AuthorityLog("  process %s", line);
			}
		}
		std::fclose(status);
	}
#endif
#endif
}

// For a test that finds where two builds of the same game part: the CRC of each object of the world,
// and the data of the CRC of the world in <config>.crc<frame>.bin, as XferDeepCRC writes it; with
// the data of one object, which shows in which of its modules the builds part.
/// The FNV hash of the state of a snapshot, as a saved game holds it; with bytes, those of the state too.
uint32_t hashOfSavedState(const std::string& path, Snapshot* snapshot, std::vector<char>* bytes = nullptr)
{
	{
		XferSave save;
		save.open(AsciiString(path.c_str()));
		save.xferSnapshot(snapshot);
		save.close();
	}
	uint32_t hash = 2166136261u;
	if (bytes != nullptr)
		bytes->clear();
	if (FILE* file = std::fopen(path.c_str(), "rb"))
	{
		int c;
		while ((c = std::fgetc(file)) != EOF)
		{
			hash = (hash ^ static_cast<uint32_t>(c)) * 16777619u;
			if (bytes != nullptr)
				bytes->push_back(static_cast<char>(c));
		}
		std::fclose(file);
	}
	return hash;
}

/// A record of <config>.states<frame>.bin: the object, the place of its module (-1 for the whole object) and the bytes.
void writeStateRecord(FILE* file, UnsignedInt id, Int place, const std::vector<char>& bytes)
{
	const uint32_t head[3] = { static_cast<uint32_t>(id), static_cast<uint32_t>(place), static_cast<uint32_t>(bytes.size()) };
	std::fwrite(head, sizeof(head), 1, file);
	if (!bytes.empty())
		std::fwrite(bytes.data(), 1, bytes.size(), file);
}

/// For the dumps of det4-save: a hash of the cells, bridges and zones of the pathfinder (Pathfinder::friend_getMapState).
UnsignedInt hashOfPathMap()
{
	std::vector<UnsignedInt> pathMap;
	TheAI->pathfinder()->friend_getMapState(pathMap);
	UnsignedInt hash = 2166136261u;
	for (size_t i = 0; i < pathMap.size(); ++i)
		hash = (hash ^ pathMap[i]) * 16777619u;
	return hash;
}

/// For the dumps of det4-save: a hash of the units and goals in the cells of the pathfinder (Pathfinder::friend_getUnitCells).
UnsignedInt hashOfUnitCells()
{
	std::vector<Pathfinder::UnitCell> cells;
	TheAI->pathfinder()->friend_getUnitCells(cells);
	UnsignedInt hash = 2166136261u;
	const auto add = [&hash](UnsignedInt word) { hash = (hash ^ word) * 16777619u; };
	for (size_t i = 0; i < cells.size(); ++i)
	{
		add(static_cast<UnsignedInt>(cells[i].layer));
		add(static_cast<UnsignedInt>(cells[i].x));
		add(static_cast<UnsignedInt>(cells[i].y));
		add(static_cast<UnsignedInt>(cells[i].flags) | (static_cast<UnsignedInt>(cells[i].aircraftGoal) << 8));
		add(static_cast<UnsignedInt>(cells[i].goalUnit));
		add(static_cast<UnsignedInt>(cells[i].posUnit));
		add(static_cast<UnsignedInt>(cells[i].goalAircraft));
	}
	return hash;
}

// TheSuperHackers @feature tedovichka 22/12/2026 For crcObjectsEvery: the hash of the whole state of every object, as a saved
// game holds it, a line each. A match cannot be played again as it went, so its states must be in its log at many frames:
// beside those of its playback, the first object that differs and the frame before which it went otherwise.
void LogObjectStates(const std::string& configPath)
{
	const UnsignedInt frame = TheGameLogic->getFrame();
	const std::string statePath = configPath + ".state.tmp";
	for (Object* obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
		AuthorityLog("state of object %u %s on logic frame %u: %08x", static_cast<unsigned>(obj->getID()),
			obj->getTemplate()->getName().str(), static_cast<unsigned>(frame), static_cast<unsigned>(hashOfSavedState(statePath, obj)));
	std::remove(statePath.c_str());
}

void LogObjectCRCs(const std::string& configPath, UnsignedInt dumpObject)
{
	const UnsignedInt frame = TheGameLogic->getFrame();
	// TheSuperHackers @feature tedovichka 21/12/2026 The state of every module of every object, into <config>.modules<frame>.txt:
	// which modules of an object a loaded game has otherwise than the game.
	char modulesName[32];
	snprintf(modulesName, sizeof(modulesName), ".modules%u.txt", static_cast<unsigned>(frame));
	FILE* modules = std::fopen((configPath + modulesName).c_str(), "w");
	char statesName[32];
	snprintf(statesName, sizeof(statesName), ".states%u.bin", static_cast<unsigned>(frame));
	FILE* states = std::fopen((configPath + statesName).c_str(), "wb");
	if (modules != nullptr)
	{
		const std::string modulePath = configPath + ".module.tmp";
		std::vector<char> bytes;
		for (Object* obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
		{
			hashOfSavedState(modulePath, obj, &bytes);
			if (states != nullptr)
				writeStateRecord(states, obj->getID(), -1, bytes);
			Int place = 0;
			for (BehaviorModule** module = obj->getBehaviorModules(); *module != nullptr; ++module, ++place)
			{
				const uint32_t hash = hashOfSavedState(modulePath, *module, &bytes);
				if (states != nullptr)
					writeStateRecord(states, obj->getID(), place, bytes);
				std::fprintf(modules, "%u %s %d %s %s %08x\n", static_cast<unsigned>(obj->getID()), obj->getTemplate()->getName().str(), place,
					TheNameKeyGenerator->keyToName((*module)->getModuleNameKey()).str(),
					TheNameKeyGenerator->keyToName((*module)->getModuleTagNameKey()).str(), static_cast<unsigned>(hash));
			}
		}
		std::fclose(modules);
		std::remove(modulePath.c_str());
	}
	if (states != nullptr)
		std::fclose(states);
	for (Object* obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
	{
		XferCRC crc;
		crc.open("objectCRC");
		crc.xferSnapshot(obj);
		crc.close();
		AuthorityLog("crc of object %u %s on logic frame %u: %08x", static_cast<unsigned>(obj->getID()),
			obj->getTemplate()->getName().str(), static_cast<unsigned>(frame), static_cast<unsigned>(crc.getCRC()));

		// The CRC holds little of an object: its whole state, as a saved game holds it, shows a part
		// that has gone apart before the CRC sees it.
		const std::string statePath = configPath + ".state.tmp";
		{
			XferSave save;
			save.open(AsciiString(statePath.c_str()));
			save.xferSnapshot(obj);
			save.close();
		}
		uint32_t hash = 2166136261u;
		if (FILE* file = std::fopen(statePath.c_str(), "rb"))
		{
			int c;
			while ((c = std::fgetc(file)) != EOF)
				hash = (hash ^ static_cast<uint32_t>(c)) * 16777619u;
			std::fclose(file);
		}
		AuthorityLog("state of object %u %s on logic frame %u: %08x", static_cast<unsigned>(obj->getID()),
			obj->getTemplate()->getName().str(), static_cast<unsigned>(frame), static_cast<unsigned>(hash));
		if (static_cast<UnsignedInt>(obj->getID()) == dumpObject)
		{
			char name[32];
			snprintf(name, sizeof(name), ".object%u.bin", static_cast<unsigned>(dumpObject));
			XferDeepCRC deep;
			deep.open(AsciiString((configPath + name).c_str()));
			deep.xferSnapshot(obj);
			deep.close();
		}
	}
	// TheSuperHackers @feature tedovichka 21/12/2026 The parts of the CRC of the world, which a loaded game compares with the game.
	const auto crcOf = [](Snapshot* snapshot)
	{
		XferCRC part;
		part.open("part");
		part.xferSnapshot(snapshot);
		part.close();
		return static_cast<unsigned>(part.getCRC());
	};
	XferCRC objects;
	objects.open("objects");
	for (Object* obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
		objects.xferSnapshot(obj);
	objects.close();
	AuthorityLog("crc of the parts of logic frame %u: objects %08x, random %08x, partition %08x, players %08x, ai %08x, pathfinder %08x, pathmap %08x, units %08x",
		static_cast<unsigned>(frame), static_cast<unsigned>(objects.getCRC()), static_cast<unsigned>(GetGameLogicRandomSeedCRC()),
		crcOf(ThePartitionManager), crcOf(ThePlayerList), crcOf(TheAI), crcOf(TheAI->pathfinder()), static_cast<unsigned>(hashOfPathMap()),
		static_cast<unsigned>(hashOfUnitCells()));
	char suffix[32];
	snprintf(suffix, sizeof(suffix), ".crc%u.bin", static_cast<unsigned>(frame));
	TheGameLogic->getCRC(CRC_RECALC, AsciiString((configPath + suffix).c_str()));
}

// TheSuperHackers @feature tedovichka 21/12/2026 The trace of crcTraceFrom: what the logic does, line by line.
FILE* s_logicTrace = nullptr;

void traceLogic(const char* format, ...)
{
	if (s_logicTrace == nullptr)
		return;
	std::fprintf(s_logicTrace, "%u %u ", static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(TheGameLogic->friend_getCurUpdateObjectID()));
	va_list args;
	va_start(args, format);
	std::vfprintf(s_logicTrace, format, args);
	va_end(args);
	std::fputc('\n', s_logicTrace);
}

/// The order of the update modules, which decides who goes first in a frame: its hash, and each into <config>.sleepy<frame>.txt.
uint32_t traceSleepyOrder(const std::string& configPath, UnsignedInt frame)
{
	std::vector<std::pair<ObjectID, Int> > order;
	TheGameLogic->friend_getSleepyOrder(order);
	std::vector<UnsignedInt> priorities;
	TheGameLogic->friend_getSleepyPriorities(priorities);
	char name[32];
	snprintf(name, sizeof(name), ".sleepy%u.txt", static_cast<unsigned>(frame));
	FILE* file = std::fopen((configPath + name).c_str(), "w");
	uint32_t hash = 2166136261u;
	for (size_t i = 0; i < order.size(); ++i)
	{
		const uint32_t priority = i < priorities.size() ? priorities[i] : 0;
		hash = (hash ^ static_cast<uint32_t>(order[i].first)) * 16777619u;
		hash = (hash ^ static_cast<uint32_t>(order[i].second)) * 16777619u;
		hash = (hash ^ priority) * 16777619u;
		if (file != nullptr)
			std::fprintf(file, "%u %d %u.%u\n", static_cast<unsigned>(order[i].first), static_cast<int>(order[i].second), priority >> 2, priority & 3);
	}
	if (file != nullptr)
		std::fclose(file);
	return hash;
}

/// After an update of the trace: the CRCs of the parts of the world into the log, and of each object into <config>.trace<frame>.txt.
void traceFrameCRCs(const std::string& configPath)
{
	const UnsignedInt frame = TheGameLogic->getFrame();
	const auto crcOf = [](Snapshot* snapshot)
	{
		XferCRC part;
		part.open("part");
		part.xferSnapshot(snapshot);
		part.close();
		return static_cast<unsigned>(part.getCRC());
	};
	char name[32];
	snprintf(name, sizeof(name), ".trace%u.txt", static_cast<unsigned>(frame));
	FILE* file = std::fopen((configPath + name).c_str(), "w");
	XferCRC objects;
	objects.open("objects");
	for (Object* obj = TheGameLogic->getFirstObject(); obj != nullptr; obj = obj->getNextObject())
	{
		objects.xferSnapshot(obj);
		if (file != nullptr)
			std::fprintf(file, "%u %s %08x\n", static_cast<unsigned>(obj->getID()), obj->getTemplate()->getName().str(), crcOf(obj));
	}
	objects.close();
	if (file != nullptr)
		std::fclose(file);
	AuthorityLog("crc of the parts of logic frame %u: objects %08x, random %08x, partition %08x, players %08x, ai %08x, pathfinder %08x, pathmap %08x, units %08x, sleepy %08x",
		static_cast<unsigned>(frame), static_cast<unsigned>(objects.getCRC()), static_cast<unsigned>(GetGameLogicRandomSeedCRC()),
		crcOf(ThePartitionManager), crcOf(ThePlayerList), crcOf(TheAI), crcOf(TheAI->pathfinder()), static_cast<unsigned>(hashOfPathMap()),
		static_cast<unsigned>(hashOfUnitCells()), static_cast<unsigned>(traceSleepyOrder(configPath, frame)));
	std::vector<UnsignedInt> sums;
	ThePartitionManager->friend_getShroudSums(sums);
	std::string players;
	for (size_t p = 0; p + 2 < sums.size(); p += 3)
	{
		if (sums[p + 1] == 0 && sums[p + 2] == 0)
			continue;
		char part[64];
		snprintf(part, sizeof(part), "%s%u %08x/%u/%u", players.empty() ? "" : ", ", static_cast<unsigned>(p / 3),
			static_cast<unsigned>(sums[p]), static_cast<unsigned>(sums[p + 1]), static_cast<unsigned>(sums[p + 2]));
		players += part;
	}
	AuthorityLog("shroud of logic frame %u (player: hash/looked/fogged): %s", static_cast<unsigned>(frame), players.c_str());
}

// Where the time of a frame goes: the game logic, or the replication around it. The log shows the
// average and the worst of each part every ten seconds.
class FramePartTimes
{
public:
	enum Part
	{
		LOGIC,
		ENTITIES,
		VIEWS,
		SPECTATORS,
		EVENTS,
		SNAPSHOTS,
		BROADCAST,
		PART_COUNT
	};

	FramePartTimes() : m_start(0)
	{
		for (Int i = 0; i < PART_COUNT; ++i)
		{
			m_total[i] = 0;
			m_worst[i] = 0;
		}
	}

	void start() { m_start = steadyMicroseconds(); }

	/// Ends a part and starts the next one.
	void stop(Part part)
	{
		const uint64_t now = steadyMicroseconds();
		const uint64_t time = now - m_start;
		m_total[part] += time;
		if (time > m_worst[part])
			m_worst[part] = time;
		m_start = now;
	}

	void log(UnsignedInt frames)
	{
		static const char* const names[PART_COUNT] = { "logic", "entities", "views", "spectators", "events", "snapshots", "broadcast" };
		char line[512];
		size_t used = 0;
		for (Int i = 0; i < PART_COUNT && used < sizeof(line); ++i)
		{
			const int written = std::snprintf(line + used, sizeof(line) - used, "%s%s %.2f/%.1f", i == 0 ? "" : ", ", names[i],
				static_cast<double>(m_total[i]) / (frames > 0 ? frames : 1) / 1000.0, static_cast<double>(m_worst[i]) / 1000.0);
			if (written < 0)
				break;
			used += static_cast<size_t>(written);
			m_total[i] = 0;
			m_worst[i] = 0;
		}
		AuthorityLog("  frame parts in ms, average/worst: %s", line);
	}

private:
	uint64_t m_start;
	uint64_t m_total[PART_COUNT];
	uint64_t m_worst[PART_COUNT];
};

// A thread that looks at the main thread from outside.
//
// A frame that has not ended after HANG_SECONDS is stuck. The lobby service stops a server that
// writes no status for 30 seconds, and a stopped server tells nothing, so this thread writes
// where the main thread is before that: twice, ten seconds apart, to tell a loop from a wait.
//
// With profileHz in the config it also samples the main thread that often and appends each
// sample, the stack of the moment, to <config>.profile.txt. Under Wine and Rosetta no profiler
// of the host sees the functions of the game, this one does.
//
// The addresses are those of the exe at its preferred base, as the debug file of the build has
// them; tools/symbolize-hang.sh and tools/profile-report.py in the work folder turn them into
// functions and lines.
#ifdef _WIN32
class MainThreadWatch
{
public:
	MainThreadWatch(uint32_t profileHz, const std::string& profilePath) : m_mainThread(nullptr), m_thread(nullptr), m_stop(nullptr),
		m_beat(static_cast<LONG>(GetTickCount())), m_frame(0), m_stackBase(0), m_codeStart(0), m_codeEnd(0), m_relocation(0),
		m_copy(nullptr), m_profileHz(profileHz > 1000 ? 1000 : profileHz), m_profilePath(profilePath), m_profile(nullptr), m_samples(0)
	{
		const BYTE* image = reinterpret_cast<const BYTE*>(GetModuleHandle(nullptr));
		const IMAGE_NT_HEADERS* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(image + reinterpret_cast<const IMAGE_DOS_HEADER*>(image)->e_lfanew);
		m_codeStart = reinterpret_cast<uintptr_t>(image) + headers->OptionalHeader.BaseOfCode;
		m_codeEnd = m_codeStart + headers->OptionalHeader.SizeOfCode;
		m_relocation = reinterpret_cast<uintptr_t>(image) - headers->OptionalHeader.ImageBase;
		m_stackBase = reinterpret_cast<uintptr_t>(reinterpret_cast<NT_TIB*>(NtCurrentTeb())->StackBase);
		// The main thread is stopped while its stack is copied, so the copy goes to memory taken now.
		m_copy = static_cast<uint32_t*>(VirtualAlloc(nullptr, STACK_COPY_BYTES, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
		DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_mainThread,
			THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
		m_stop = CreateEvent(nullptr, TRUE, FALSE, nullptr);
		if (m_profileHz > 0)
		{
			m_profile = std::fopen(m_profilePath.c_str(), "w");
			if (m_profile == nullptr)
				AuthorityLog("cannot write the profile to \"%s\"", m_profilePath.c_str());
			else
				AuthorityLog("sampling the main thread %u times a second into \"%s\"", static_cast<unsigned>(m_profileHz), m_profilePath.c_str());
		}
		if (m_copy != nullptr && m_mainThread != nullptr && m_stop != nullptr)
			m_thread = CreateThread(nullptr, 64 * 1024, threadMain, this, 0, nullptr);
	}

	~MainThreadWatch()
	{
		if (m_thread != nullptr)
		{
			SetEvent(m_stop);
			WaitForSingleObject(m_thread, 5000);
			CloseHandle(m_thread);
		}
		if (m_profile != nullptr)
		{
			std::fclose(m_profile);
			AuthorityLog("profile: %u samples", static_cast<unsigned>(m_samples));
		}
		if (m_stop != nullptr)
			CloseHandle(m_stop);
		if (m_mainThread != nullptr)
			CloseHandle(m_mainThread);
		if (m_copy != nullptr)
			VirtualFree(m_copy, 0, MEM_RELEASE);
	}

	/// The main thread calls this once a frame.
	void beat(UnsignedInt logicFrame)
	{
		InterlockedExchange(&m_frame, static_cast<LONG>(logicFrame));
		InterlockedExchange(&m_beat, static_cast<LONG>(GetTickCount()));
	}

private:
	enum
	{
		HANG_SECONDS = 10,
		DUMPS_PER_HANG = 2,
		STACK_COPY_BYTES = 512 * 1024,
		SAMPLE_COPY_BYTES = 64 * 1024,  ///< A sample needs the top of the stack only
		MAX_CALLERS = 48,
		MIN_FRAME_CHAIN = 4,             ///< Fewer frames from EBP mean a build without frame pointers
		CALLERS_PER_LINE = 12
	};

	static DWORD WINAPI threadMain(void* self)
	{
		static_cast<MainThreadWatch*>(self)->watch();
		return 0;
	}

	void watch()
	{
		const DWORD wait = m_profile != nullptr ? 1000 / m_profileHz : 1000;
		LONG lastBeat = m_beat;
		Int dumps = 0;
		while (WaitForSingleObject(m_stop, wait) == WAIT_TIMEOUT)
		{
			if (m_profile != nullptr)
				sample();
			const LONG beat = m_beat;
			if (beat != lastBeat)
			{
				lastBeat = beat;
				dumps = 0;
			}
			const DWORD silent = GetTickCount() - static_cast<DWORD>(beat);
			if (dumps < DUMPS_PER_HANG && silent >= static_cast<DWORD>(HANG_SECONDS * 1000 * (dumps + 1)))
			{
				dump(silent);
				++dumps;
			}
		}
	}

	/// Whether the code right before this address calls something, as the return address of a call has.
	bool followsCall(uintptr_t address) const
	{
		if (address < m_codeStart + 7 || address >= m_codeEnd)
			return false;
		const BYTE* p = reinterpret_cast<const BYTE*>(address);
		if (p[-5] == 0xE8)
			return true; // call rel32
		if (p[-6] == 0xFF && p[-5] == 0x15)
			return true; // call [disp32]
		if (p[-2] == 0xFF && ((p[-1] & 0xF8) == 0xD0 || ((p[-1] & 0xF8) == 0x10 && (p[-1] & 7) != 4 && (p[-1] & 7) != 5)))
			return true; // call reg, call [reg]
		if (p[-3] == 0xFF && (((p[-2] & 0xF8) == 0x50 && (p[-2] & 7) != 4) || p[-2] == 0x14))
			return true; // call [reg+disp8], call [sib]
		if (p[-4] == 0xFF && p[-3] == 0x54)
			return true; // call [sib+disp8]
		if (p[-6] == 0xFF && (p[-5] & 0xF8) == 0x90 && (p[-5] & 7) != 4)
			return true; // call [reg+disp32]
		if (p[-7] == 0xFF && p[-6] == 0x94)
			return true; // call [sib+disp32]
		return false;
	}

	/// Stops the main thread for as long as it takes to copy the top of its stack, and finds the
	/// callers in the copy. A build with frame pointers (-fno-omit-frame-pointer) has the chain of
	/// saved EBPs, which gives the callers exactly. Without it the callers are every word of the
	/// stack that returns to after a call in the exe: the frames of the stack, with now and then a
	/// stale one among them. Returns how many callers there are, -1 if the thread could not be read.
	Int readMainThread(size_t copyBytes, uintptr_t& eip, bool& eipInExe, uintptr_t* callers, Int maxCallers)
	{
		CONTEXT context;
		std::memset(&context, 0, sizeof(context));
		context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
		if (SuspendThread(m_mainThread) == static_cast<DWORD>(-1))
			return -1;
		size_t words = 0;
		if (GetThreadContext(m_mainThread, &context) && context.Esp < m_stackBase)
		{
			const size_t bytes = m_stackBase - context.Esp < copyBytes ? m_stackBase - context.Esp : copyBytes;
			std::memcpy(m_copy, reinterpret_cast<const void*>(context.Esp), bytes);
			words = bytes / sizeof(uint32_t);
		}
		ResumeThread(m_mainThread);
		if (words == 0)
			return -1;

		eip = context.Eip;
		eipInExe = eip >= m_codeStart && eip < m_codeEnd;
		if (eipInExe)
			eip -= m_relocation;
		const uintptr_t esp = context.Esp;
		const uintptr_t top = esp + words * sizeof(uint32_t);

		Int count = 0;
		uintptr_t ebp = context.Ebp;
		// A function outside the exe seldom has a frame of its own: the exe function that called it is
		// the first return address under the frame of that function.
		if (!eipInExe)
		{
			for (size_t i = 0; i < words && esp + i * sizeof(uint32_t) < ebp; ++i)
			{
				if (followsCall(m_copy[i]))
				{
					callers[count++] = m_copy[i] - m_relocation;
					break;
				}
			}
		}
		Int chain = 0;
		while (count < maxCallers && ebp >= esp && ebp + 2 * sizeof(uint32_t) <= top && (ebp & 3) == 0)
		{
			const size_t index = (ebp - esp) / sizeof(uint32_t);
			const uintptr_t next = m_copy[index];
			const uintptr_t caller = m_copy[index + 1];
			if (!followsCall(caller))
				break;
			callers[count++] = caller - m_relocation;
			++chain;
			if (next <= ebp)
				break;
			ebp = next;
		}
		if (chain >= MIN_FRAME_CHAIN)
			return count;

		count = 0;
		for (size_t i = 0; i < words && count < maxCallers; ++i)
		{
			if (followsCall(m_copy[i]))
				callers[count++] = m_copy[i] - m_relocation;
		}
		return count;
	}

	void dump(DWORD silent)
	{
		uintptr_t eip = 0;
		bool eipInExe = false;
		uintptr_t callers[MAX_CALLERS];
		const Int count = readMainThread(STACK_COPY_BYTES, eip, eipInExe, callers, MAX_CALLERS);
		if (count < 0)
		{
			AuthorityLog("hang: logic frame %ld has run for %lu s, the main thread cannot be read", m_frame, silent / 1000);
			return;
		}
		AuthorityLog("hang: logic frame %ld has run for %lu s, the main thread is at %08lx%s; callers from the top of the stack:",
			m_frame, silent / 1000, static_cast<unsigned long>(eip), eipInExe ? "" : " outside the exe");
		for (Int first = 0; first < count; first += CALLERS_PER_LINE)
		{
			char line[CALLERS_PER_LINE * 9 + 1];
			size_t used = 0;
			for (Int i = first; i < count && i < first + CALLERS_PER_LINE; ++i)
				used += static_cast<size_t>(std::snprintf(line + used, sizeof(line) - used, " %08lx", static_cast<unsigned long>(callers[i])));
			AuthorityLog("hang: %s", line);
		}
	}

	/// One line of the profile: the logic frame, where the main thread is ("x" outside the exe) and its callers.
	void sample()
	{
		uintptr_t eip = 0;
		bool eipInExe = false;
		uintptr_t callers[MAX_CALLERS];
		const Int count = readMainThread(SAMPLE_COPY_BYTES, eip, eipInExe, callers, MAX_CALLERS);
		if (count < 0)
			return;
		std::fprintf(m_profile, "%ld ", m_frame);
		if (eipInExe)
			std::fprintf(m_profile, "%lx", static_cast<unsigned long>(eip));
		else
			std::fputc('x', m_profile);
		for (Int i = 0; i < count; ++i)
			std::fprintf(m_profile, " %lx", static_cast<unsigned long>(callers[i]));
		std::fputc('\n', m_profile);
		if (++m_samples % (m_profileHz * 10) == 0)
			std::fflush(m_profile); // A server that is stopped keeps what it sampled
	}

	HANDLE m_mainThread;
	HANDLE m_thread;
	HANDLE m_stop;
	volatile LONG m_beat;
	volatile LONG m_frame;
	uintptr_t m_stackBase;
	uintptr_t m_codeStart;
	uintptr_t m_codeEnd;
	uintptr_t m_relocation;
	uint32_t* m_copy;
	uint32_t m_profileHz;
	std::string m_profilePath;
	FILE* m_profile;
	uint32_t m_samples;
};
#else
// The Linux server: its profiler is perf, which sees the functions of a native program. The watch
// of a hang comes back with a native look at the main thread.
class MainThreadWatch
{
public:
	MainThreadWatch(uint32_t profileHz, const std::string&)
	{
		if (profileHz > 0)
			AuthorityLog("profileHz is for the Windows server; on Linux, perf record -g -p <pid> samples the server");
	}

	void beat(UnsignedInt) {}
};
#endif // _WIN32

// The clients that the server turned away, with why: other data of the game, another rate of the logic, or
// another version of the protocol, as a tab of the browser that kept the engine of before an update. Also while
// the server waits for the players, where such a client would otherwise only be missing.
void logRejects(GameServer& server)
{
	const std::vector<GameServer::DataReject> rejects = server.takeDataRejects();
	for (size_t i = 0; i < rejects.size(); ++i)
	{
		const uint32_t ip = rejects[i].from.ip;
		if (rejects[i].unknownSession)
		{
			char slot[48] = "a session the server never had";
			if (rejects[i].slot >= 0)
				std::snprintf(slot, sizeof(slot), "the session of slot %d", rejects[i].slot);
			AuthorityLog("told %u.%u.%u.%u:%u that %s is gone",
				static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
				static_cast<unsigned>(ip & 0xFF), static_cast<unsigned>(rejects[i].from.port), slot);
		}
		else if (rejects[i].protocolVersion != 0)
			AuthorityLog("rejected slot %d from %u.%u.%u.%u:%u: its client speaks protocol %u, ours %u", rejects[i].slot,
				static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
				static_cast<unsigned>(ip & 0xFF), static_cast<unsigned>(rejects[i].from.port), static_cast<unsigned>(rejects[i].protocolVersion),
				static_cast<unsigned>(PROTOCOL_VERSION));
		else if (rejects[i].framesPerSecond != 0)
			AuthorityLog("rejected slot %d from %u.%u.%u.%u:%u: its engine steps %u frames of the logic a second, ours %u", rejects[i].slot,
				static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
				static_cast<unsigned>(ip & 0xFF), static_cast<unsigned>(rejects[i].from.port), static_cast<unsigned>(rejects[i].framesPerSecond),
				static_cast<unsigned>(FRAMES_PER_SECOND));
		else
			AuthorityLog("rejected slot %d from %u.%u.%u.%u:%u: its data of the game have the checksum %08X, ours %08X", rejects[i].slot,
				static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
				static_cast<unsigned>(ip & 0xFF), static_cast<unsigned>(rejects[i].from.port), static_cast<unsigned>(rejects[i].checksum),
				static_cast<unsigned>(TheGlobalData->m_iniCRC));
	}
}

// The state of a server that did not start, for the lobby service: its config asked for another rate of the
// logic than the one the game was loaded for, as in a fork of a host of another rate.
void writeRefusedStatus(const std::string& path, uint32_t askedFramesPerSecond, uint32_t loadedFramesPerSecond)
{
	if (path.empty())
		return;
	const std::string temporary = path + ".tmp";
	FILE* file = std::fopen(temporary.c_str(), "w");
	if (file == nullptr)
		return;
	std::fprintf(file, "{\"state\":\"refused\",\"reason\":\"the config asks for %u frames of the logic a second, the game was loaded for %u\","
		"\"logicFramesPerSecond\":%u,\"loadedLogicFramesPerSecond\":%u,\"logicFrame\":0,\"gameOver\":false,\"slots\":[]}\n",
		static_cast<unsigned>(askedFramesPerSecond), static_cast<unsigned>(loadedFramesPerSecond),
		static_cast<unsigned>(askedFramesPerSecond), static_cast<unsigned>(loadedFramesPerSecond));
	std::fclose(file);
	// On Windows a rename does not replace an existing file.
	std::remove(path.c_str());
	std::rename(temporary.c_str(), path.c_str());
}

// The lobby service reads this file to follow the game: who is connected, whether the game
// waits for someone, and how it ended. It is replaced as a whole, so a reader never sees half.
class StatusWriter
{
public:
	explicit StatusWriter(const std::string& path) : m_path(path) {}

	void write(const char* state, const GameServer& server, const std::vector<uint64_t>& joinTokens,
		const std::vector<bool>& inGame, const std::vector<bool>& waiting, UnsignedInt pauseSecondsLeft)
	{
		if (m_path.empty())
			return;
		const std::string temporary = m_path + ".tmp";
		FILE* file = std::fopen(temporary.c_str(), "w");
		if (file == nullptr)
			return;
		const Bool started = TheGameLogic->isInGame();
		const Bool gameOver = started && TheVictoryConditions->getEndFrame() != 0;
		Int spectatorsConnected = 0;
		for (Int slot = server.getPlayerSlotCount(); slot < server.getSlotCount(); ++slot)
		{
			if (server.isConnected(slot))
				++spectatorsConnected;
		}
		std::fprintf(file, "{\"state\":\"%s\",\"logicFramesPerSecond\":%u,\"logicFrame\":%u,\"gameOver\":%s,\"pauseSecondsLeft\":%u,\"spectators\":%d,\"slots\":[",
			state, static_cast<unsigned>(FRAMES_PER_SECOND), static_cast<unsigned>(started ? TheGameLogic->getFrame() : 0), gameOver ? "true" : "false",
			static_cast<unsigned>(pauseSecondsLeft), spectatorsConnected);
		bool first = true;
		for (Int slot = 0; slot < MAX_SLOTS && static_cast<size_t>(slot) < joinTokens.size(); ++slot)
		{
			if (joinTokens[static_cast<size_t>(slot)] == 0)
				continue;
			Player* player = started ? playerOfSlot(slot) : nullptr;
			const Bool defeated = player != nullptr && TheVictoryConditions->hasSinglePlayerBeenDefeated(player);
			const Bool victorious = player != nullptr && TheVictoryConditions->hasAchievedVictory(player);
			// TheSuperHackers @feature tedovichka 03/11/2026 The connection of the player for the list of the players:
			// the round trip and its jitter, -1 unmeasured, the lost snapshots of the last seconds, and the silence.
			const ConnectionQuality quality = server.getConnectionQuality(slot);
			std::fprintf(file, "%s{\"slot\":%d,\"connected\":%s,\"lost\":%s,\"waiting\":%s,\"inGame\":%s,\"defeated\":%s,\"victorious\":%s,"
				"\"pingMs\":%d,\"jitterMs\":%d,\"snapshotsKnown\":%u,\"snapshotsLost\":%u,\"silentMs\":%u}",
				first ? "" : ",", slot, server.isConnected(slot) ? "true" : "false", server.isLost(slot) ? "true" : "false",
				waiting[static_cast<size_t>(slot)] ? "true" : "false", inGame[static_cast<size_t>(slot)] ? "true" : "false",
				defeated ? "true" : "false", victorious ? "true" : "false",
				quality.measured ? static_cast<int>(quality.roundTripMs) : -1, quality.measured ? static_cast<int>(quality.jitterMs) : -1,
				static_cast<unsigned>(quality.snapshotsKnown), static_cast<unsigned>(quality.snapshotsLost), static_cast<unsigned>(quality.silentMs));
			first = false;
		}
		// What the score screen would show, for every player in the game including computer players.
		// The lobby shows it after the game.
		std::fprintf(file, "],\"players\":[");
		first = true;
		for (Int slot = 0; started && slot < MAX_SLOTS; ++slot)
		{
			Player* player = playerOfSlot(slot);
			if (player == nullptr)
				continue;
			ScoreKeeper* score = player->getScoreKeeper();
			std::fprintf(file, "%s{\"slot\":%d,\"defeated\":%s,\"victorious\":%s,\"score\":%d,\"moneyEarned\":%d,\"moneySpent\":%d,"
				"\"unitsBuilt\":%d,\"unitsLost\":%d,\"unitsDestroyed\":%d,\"buildingsBuilt\":%d,\"buildingsLost\":%d,\"buildingsDestroyed\":%d}",
				first ? "" : ",", slot, TheVictoryConditions->hasSinglePlayerBeenDefeated(player) ? "true" : "false",
				TheVictoryConditions->hasAchievedVictory(player) ? "true" : "false", score->calculateScore(), score->getTotalMoneyEarned(),
				score->getTotalMoneySpent(), score->getTotalUnitsBuilt(), score->getTotalUnitsLost(), score->getTotalUnitsDestroyed(),
				score->getTotalBuildingsBuilt(), score->getTotalBuildingsLost(), score->getTotalBuildingsDestroyed());
			first = false;
		}
		std::fprintf(file, "]");
		// TheSuperHackers @feature tedovichka 09/11/2026 How the server kept up since the last status, for the graph of the
		// players' list of the lobby: the logic frames it stepped in that real time, a second at its rate, and the work of
		// its frames, the average and the slowest. A paused game steps none.
		if (started)
		{
			const uint64_t now = steadyMicroseconds();
			const UnsignedInt frame = TheGameLogic->getFrame();
			if (m_perfSince != 0 && now > m_perfSince && frame >= m_perfFrame)
			{
				const double seconds = static_cast<double>(now - m_perfSince) / 1000000.0;
				std::fprintf(file, ",\"perf\":{\"seconds\":%.3f,\"logicFrames\":%u,\"framesPerSecond\":%.2f,\"targetFramesPerSecond\":%.2f,"
					"\"workAvgMs\":%.2f,\"workMaxMs\":%.2f}",
					seconds, static_cast<unsigned>(frame - m_perfFrame), static_cast<double>(frame - m_perfFrame) / seconds, m_targetFramesPerSecond,
					m_perfFrames > 0 ? m_perfWorkMs / static_cast<double>(m_perfFrames) : 0.0, m_perfWorstMs);
			}
			m_perfSince = now;
			m_perfFrame = frame;
			m_perfWorkMs = 0.0;
			m_perfWorstMs = 0.0;
			m_perfFrames = 0;
		}
		// TheSuperHackers @feature tedovichka 05/11/2026 The times of the frames of a test game, as a benchmark of the lobby,
		// for the result of the player who watches it: the logic and all the work of each frame of the game so far, in ms.
		if (!m_logicMs.empty())
		{
			std::fprintf(file, ",\"frameTimes\":{\"frames\":%u,\"logicMs\":{\"avg\":%.3f,\"p50\":%.3f,\"p99\":%.3f,\"max\":%.3f},"
				"\"workMs\":{\"avg\":%.3f,\"p50\":%.3f,\"p99\":%.3f,\"max\":%.3f}}",
				static_cast<unsigned>(m_logicMs.size()), average(m_logicMs), percentile(m_logicMs, 0.5), percentile(m_logicMs, 0.99), percentile(m_logicMs, 1.0),
				average(m_workMs), percentile(m_workMs, 0.5), percentile(m_workMs, 0.99), percentile(m_workMs, 1.0));
		}
		if (!m_saves.empty())
			std::fprintf(file, ",\"saves\":%s", m_saves.c_str());
		if (!m_savedExit.empty())
			std::fprintf(file, ",\"savedExit\":\"%s\"", m_savedExit.c_str());
		if (m_loadedFrame != 0)
			std::fprintf(file, ",\"loadedFrame\":%u", static_cast<unsigned>(m_loadedFrame));
		if (!m_playback.empty())
			std::fprintf(file, ",\"playback\":%s", m_playback.c_str());
		std::fprintf(file, "}\n");
		std::fclose(file);
		// On Windows a rename does not replace an existing file.
		std::remove(m_path.c_str());
		std::rename(temporary.c_str(), m_path.c_str());
	}

	/// A frame of a test game for the times of the status: its logic (none, below 0, when the logic did not step) and all its work.
	void addFrame(double logicMs, double workMs)
	{
		if (logicMs >= 0.0)
			m_logicMs.push_back(static_cast<float>(logicMs));
		m_workMs.push_back(static_cast<float>(workMs));
	}

	/// A frame of any game for the performance of the status: all its work.
	void countFrame(double workMs)
	{
		m_perfWorkMs += workMs;
		if (workMs > m_perfWorstMs)
			m_perfWorstMs = workMs;
		++m_perfFrames;
	}

	/// The logic frames a second of real time that keep the game at full speed: the rate times the speed of a test stand.
	void setTargetFramesPerSecond(double framesPerSecond) { m_targetFramesPerSecond = framesPerSecond; }

	/// TheSuperHackers @feature tedovichka 21/12/2026 The saves of the game, a JSON array (SaveWriter::toJson), and the logic
	/// frame of the save that the game went on from, 0 for none: the lobby lists the saves of the match.
	void setSaves(const std::string& json) { m_saves = json; }
	/// The players agreed to save and exit: the match ends as saved, in this save.
	void setSavedExit(const std::string& name) { m_savedExit = name; }
	void setLoadedFrame(UnsignedInt frame) { m_loadedFrame = frame; }
	/// TheSuperHackers @feature tedovichka 22/12/2026 How the playback of a replay plays (ServerReplay::statusJson).
	void setPlayback(const std::string& json) { m_playback = json; }

private:
	static double average(const std::vector<float>& values)
	{
		double sum = 0.0;
		for (size_t i = 0; i < values.size(); ++i)
			sum += values[i];
		return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
	}

	static double percentile(std::vector<float> values, double fraction)
	{
		if (values.empty())
			return 0.0;
		const size_t index = std::min(values.size() - 1, static_cast<size_t>(fraction * static_cast<double>(values.size())));
		std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
		return values[index];
	}

	std::string m_path;
	std::string m_saves;
	std::string m_savedExit;
	UnsignedInt m_loadedFrame = 0;
	std::string m_playback;
	std::vector<float> m_logicMs;
	std::vector<float> m_workMs;
	// Since the last status: when it was written, the logic frame then, and the work of the frames since.
	uint64_t m_perfSince = 0;
	UnsignedInt m_perfFrame = 0;
	double m_perfWorkMs = 0.0;
	double m_perfWorstMs = 0.0;
	UnsignedInt m_perfFrames = 0;
	double m_targetFramesPerSecond = 0.0;
};

// TheSuperHackers @feature tedovichka 21/12/2026 The saves of the game (ServerSaves.h): <name>.sav in the folder of the saves,
// and beside it <name>.json, what the lobby lists: the kind (auto or manual), the logic frame, the size, the time, the slot
// of the player who asked (-1 for none) and the slots that were defeated. The Linux server writes each save in a fork of
// itself, which has the world of that moment and writes it while the game goes on; elsewhere the game waits for the save.
class SaveWriter
{
public:
	struct Saved
	{
		std::string name;              ///< The file without .sav
		std::string kind;              ///< "auto" or "manual"
		UnsignedInt logicFrame = 0;
		uint64_t bytes = 0;
		int64_t savedAt = 0;           ///< Unix seconds
		Int slot = -1;
		std::vector<Int> defeated;
	};

	SaveWriter(const std::string& folder, uint32_t maxManual) : m_folder(folder), m_maxManual(maxManual) {}

	const std::string& getFolder() const { return m_folder; }
	bool busy() const { return m_pid > 0; }
	/// Whether the last save that ended was written.
	bool lastSucceeded() const { return m_lastSucceeded; }

	/// Starts a save; false if one runs or it could not start. keyPath: the save stays there too once the next one replaces it,
	/// as a key of the replay of the match (ServerReplay.h, Linux); empty for none.
	bool start(const std::string& name, const std::string& kind, Int slot, const std::vector<Int>& defeated, const ServerSaves::Header& header,
		const std::string& keyPath = std::string())
	{
		if (busy())
			return false;
		CreateDirectory(m_folder.c_str(), nullptr);
		m_pending = Saved();
		m_pending.name = name;
		m_pending.kind = kind;
		m_pending.logicFrame = header.logicFrame;
		m_pending.savedAt = static_cast<int64_t>(std::time(nullptr));
		m_pending.slot = slot;
		m_pending.defeated = defeated;
		m_startedAt = steadyMicroseconds();
		const std::string path = pathOf(name);
#if defined(__linux__)
		std::fflush(nullptr);
		const uint64_t forkStart = steadyMicroseconds();
		const pid_t pid = fork();
		m_forkMicroseconds = steadyMicroseconds() - forkStart;
		if (pid == 0)
		{
			// The fork has the world of this moment, and only this thread. It writes the save and ends, without the
			// destructors and buffers of the game.
			std::string error;
			uint64_t bytes = 0;
			const bool ok = ServerSaves::write(path, header, error, bytes);
			if (!ok)
				std::fprintf(stderr, "the save %s failed: %s\n", path.c_str(), error.c_str());
			// The next save comes as a file of its own under the same name, so the key keeps this one.
			else if (!keyPath.empty() && link(path.c_str(), keyPath.c_str()) != 0)
				std::fprintf(stderr, "the key %s failed: %s\n", keyPath.c_str(), std::strerror(errno));
			_exit(ok ? 0 : 1);
		}
		if (pid > 0)
		{
			m_pid = pid;
			return true;
		}
		AuthorityLog("cannot fork for the save %s, the game waits for it", name.c_str());
#endif
		std::string error;
		uint64_t bytes = 0;
		const bool ok = ServerSaves::write(path, header, error, bytes);
		finish(ok, bytes, error);
		return ok;
	}

	/// After a save that ended: true when the list of saves changed. wait: until the save that runs ends.
	bool poll(bool wait)
	{
#if defined(__linux__)
		if (m_pid <= 0)
			return finishedSync();
		int status = 0;
		const pid_t done = waitpid(m_pid, &status, wait ? 0 : WNOHANG);
		if (done == 0)
		{
			// A fork that hangs, as one that inherited a lock, is given up.
			if (steadyMicroseconds() - m_startedAt > 300ull * 1000000ull)
			{
				kill(m_pid, SIGKILL);
				waitpid(m_pid, &status, 0);
				m_pid = 0;
				finish(false, 0, "the fork of the save hung");
				return true;
			}
			return false;
		}
		const bool ok = done == m_pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
		m_pid = 0;
		struct stat info;
		const uint64_t bytes = ok && stat(pathOf(m_pending.name).c_str(), &info) == 0 ? static_cast<uint64_t>(info.st_size) : 0;
		finish(ok && bytes > 0, bytes, ok ? "" : "the fork of the save failed");
		m_changed = false;
		return true;
#else
		(void)wait;
		return finishedSync();
#endif
	}

	/// The game ended: its autosave goes.
	void removeAutosave()
	{
		for (size_t i = 0; i < m_saves.size(); ++i)
		{
			if (m_saves[i].kind != "auto")
				continue;
			std::remove(pathOf(m_saves[i].name).c_str());
			std::remove((m_folder + "/" + m_saves[i].name + ".json").c_str());
			m_saves.erase(m_saves.begin() + static_cast<std::ptrdiff_t>(i));
			return;
		}
	}

	/// The saves of the game so far, a JSON array for the status.
	std::string toJson() const
	{
		std::string json = "[";
		for (size_t i = 0; i < m_saves.size(); ++i)
		{
			if (i > 0)
				json += ",";
			json += jsonOf(m_saves[i]);
		}
		return json + "]";
	}

private:
	std::string pathOf(const std::string& name) const { return m_folder + "/" + name + ".sav"; }

	bool finishedSync()
	{
		const bool changed = m_changed;
		m_changed = false;
		return changed;
	}

	static std::string jsonOf(const Saved& saved)
	{
		char text[256];
		std::snprintf(text, sizeof(text), "{\"file\":\"%s.sav\",\"kind\":\"%s\",\"logicFrame\":%u,\"seconds\":%u,\"bytes\":%llu,\"savedAt\":%lld,\"slot\":%d,\"defeated\":[",
			saved.name.c_str(), saved.kind.c_str(), static_cast<unsigned>(saved.logicFrame), static_cast<unsigned>(saved.logicFrame / FRAMES_PER_SECOND),
			static_cast<unsigned long long>(saved.bytes), static_cast<long long>(saved.savedAt), static_cast<int>(saved.slot));
		std::string json = text;
		for (size_t i = 0; i < saved.defeated.size(); ++i)
		{
			std::snprintf(text, sizeof(text), "%s%d", i > 0 ? "," : "", static_cast<int>(saved.defeated[i]));
			json += text;
		}
		return json + "]}";
	}

	void finish(bool ok, uint64_t bytes, const std::string& error)
	{
		const double ms = static_cast<double>(steadyMicroseconds() - m_startedAt) / 1000.0;
		m_lastSucceeded = ok;
		if (!ok)
		{
			AuthorityLog("the %s save %s of logic frame %u failed: %s", m_pending.kind.c_str(), m_pending.name.c_str(),
				static_cast<unsigned>(m_pending.logicFrame), error.c_str());
			return;
		}
		m_pending.bytes = bytes;
		AuthorityLog("saved the game of logic frame %u as %s (%s), %llu bytes in %.0f ms, of which the game waited %.1f ms",
			static_cast<unsigned>(m_pending.logicFrame), m_pending.name.c_str(), m_pending.kind.c_str(), static_cast<unsigned long long>(bytes), ms,
			m_forkMicroseconds != 0 ? static_cast<double>(m_forkMicroseconds) / 1000.0 : ms);
		m_forkMicroseconds = 0;
		const std::string json = jsonOf(m_pending) + "\n";
		const std::string meta = m_folder + "/" + m_pending.name + ".json";
		const std::string temporary = meta + ".tmp";
		FILE* file = std::fopen(temporary.c_str(), "w");
		if (file != nullptr)
		{
			std::fputs(json.c_str(), file);
			std::fclose(file);
			std::remove(meta.c_str());
			std::rename(temporary.c_str(), meta.c_str());
		}
		size_t i = 0;
		while (i < m_saves.size() && m_saves[i].name != m_pending.name)
			++i;
		if (i < m_saves.size())
			m_saves[i] = m_pending;
		else
			m_saves.push_back(m_pending);
		// The folder keeps the newest saves that the players asked for.
		size_t manual = 0;
		for (size_t k = 0; k < m_saves.size(); ++k)
			manual += m_saves[k].kind == "manual" ? 1 : 0;
		for (size_t k = 0; k < m_saves.size() && manual > m_maxManual;)
		{
			if (m_saves[k].kind != "manual")
			{
				++k;
				continue;
			}
			std::remove(pathOf(m_saves[k].name).c_str());
			std::remove((m_folder + "/" + m_saves[k].name + ".json").c_str());
			AuthorityLog("the save %s went, the folder keeps %u saves of the players", m_saves[k].name.c_str(), static_cast<unsigned>(m_maxManual));
			m_saves.erase(m_saves.begin() + static_cast<std::ptrdiff_t>(k));
			--manual;
		}
		m_changed = true;
	}

	std::string m_folder;
	uint32_t m_maxManual;
	std::vector<Saved> m_saves;
	Saved m_pending;
	uint64_t m_startedAt = 0;
	uint64_t m_forkMicroseconds = 0;  ///< What the fork of the save cost the game, 0 for a save without a fork
	bool m_changed = false;
#if defined(__linux__)
	pid_t m_pid = 0;
#else
	int m_pid = 0;
#endif
	bool m_lastSucceeded = false;
};

// TheSuperHackers @feature tedovichka 21/12/2026 The settings of the server that change the logic, as a saved game keeps them:
// a game that goes on from a save with other ones goes on otherwise than the game would have.
std::string logicSettingsOf(const ServerSettings& settings)
{
	char text[512];
	std::snprintf(text, sizeof(text), "pathSearch=%s\ngroupSpots=%s\npathFollow=%s\nblockedCount=%s\nprojectilePairs=%s\n"
		"prioritySearch=%s\nstealthWake=%s\ncensus=%s\nscriptIndex=%s\ndeterministic=%d\n",
		settings.pathSearch.c_str(), settings.groupSpots.c_str(), settings.pathFollow.c_str(), settings.blockedCount.c_str(),
		settings.projectilePairs.c_str(), settings.prioritySearch.c_str(), settings.stealthWake.c_str(), settings.census.c_str(),
		settings.scriptIndex.c_str(), settings.deterministic ? 1 : 0);
	return text;
}

// TheSuperHackers @feature tedovichka 21/12/2026 What the players of the views know of the structures (InterestManager), in the
// bytes of a save: for each active player its index and count, then each structure's id, whether it is a ghost and its state.
std::string knownStructuresOf(const InterestManager& interest)
{
	std::string bytes;
	const auto putWord = [&bytes](uint32_t value)
	{
		for (int i = 0; i < 4; ++i)
			bytes.push_back(static_cast<char>((value >> (8 * i)) & 0xff));
	};
	for (int player = 0; player < interest.getPlayerCount(); ++player)
	{
		if (!interest.isPlayerActive(player))
			continue;
		const std::vector<InterestManager::KnownStructure> known = interest.getKnownStructures(player);
		putWord(static_cast<uint32_t>(player));
		putWord(static_cast<uint32_t>(known.size()));
		for (size_t i = 0; i < known.size(); ++i)
		{
			putWord(known[i].id);
			bytes.push_back(known[i].ghost ? 1 : 0);
			bytes.append(reinterpret_cast<const char*>(&known[i].state), sizeof(EntityState));
		}
	}
	return bytes;
}

/// The knowledge of knownStructuresOf by player; false if the bytes are broken.
bool readKnownStructures(const std::string& bytes, std::map<int, std::vector<InterestManager::KnownStructure> >& out)
{
	out.clear();
	size_t at = 0;
	const auto getWord = [&bytes, &at](uint32_t& value)
	{
		if (at + 4 > bytes.size())
			return false;
		value = 0;
		for (int i = 0; i < 4; ++i)
			value |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
		at += 4;
		return true;
	};
	while (at < bytes.size())
	{
		uint32_t player = 0;
		uint32_t count = 0;
		if (!getWord(player) || !getWord(count) || count > bytes.size())
			return false;
		std::vector<InterestManager::KnownStructure>& known = out[static_cast<int>(player)];
		known.resize(count);
		for (uint32_t i = 0; i < count; ++i)
		{
			if (!getWord(known[i].id) || at + 1 + sizeof(EntityState) > bytes.size())
				return false;
			known[i].ghost = bytes[at] != 0;
			std::memcpy(&known[i].state, bytes.data() + at + 1, sizeof(EntityState));
			at += 1 + sizeof(EntityState);
		}
	}
	return true;
}

// Everything goes through the latency simulator, which passes it straight on when it is off.
void receiveAll(UdpSocket& socket, GameServer& server, LatencySimulator& latency, std::vector<uint8_t>& buffer)
{
	const uint64_t now = steadyMilliseconds();
	latency.setTime(now);
	server.setTime(now);
	NetAddress from;
	int size;
	while ((size = socket.receiveFrom(from, buffer.data(), buffer.size())) > 0)
		latency.receive(from, buffer.data(), static_cast<size_t>(size));
	latency.update([&server](const NetAddress& sender, const uint8_t* data, size_t length) { server.onDatagram(sender, data, length); });

	const std::vector<std::pair<NetAddress, uint32_t> > fresh = latency.takeNewAddresses();
	for (size_t i = 0; i < fresh.size() && latency.isEnabled(); ++i)
	{
		const uint32_t ip = fresh[i].first.ip;
		AuthorityLog("fake latency for %u.%u.%u.%u:%u: %u ms round trip", (ip >> 24) & 255u, (ip >> 16) & 255u, (ip >> 8) & 255u, ip & 255u,
			static_cast<unsigned>(fresh[i].first.port), static_cast<unsigned>(fresh[i].second));
	}
}

} // namespace

// ------------------------------------------------------------------------------------------------
void AuthoritativeServer::request(const char* configPath)
{
	s_configPath = configPath != nullptr ? configPath : "";
	s_requested = true;
}

Bool AuthoritativeServer::isRequested()
{
	return s_requested;
}

namespace
{
std::string s_hostSocket;
bool s_hostRequested = false;
}

#if RTS_LINUX_SERVER
extern int RunServerHost(const char* socketPath, int (*runGame)(const char* configPath), unsigned dataChecksum);
extern void PreloadHostAssets();
#endif

void AuthoritativeServer::requestHost(const char* socketPath)
{
	s_hostSocket = socketPath != nullptr ? socketPath : "";
	s_hostRequested = true;
	// The game loads and plays as in a server process: the engine asks isRequested() while it does.
	s_requested = true;
}

Bool AuthoritativeServer::isHostRequested()
{
	return s_hostRequested;
}

Int AuthoritativeServer::runHost()
{
#if RTS_LINUX_SERVER
	// The models and animations of all things, for all its games.
	PreloadHostAssets();
	// Each fork runs one game as a server process of its own would, from the state of the loaded game.
	return RunServerHost(s_hostSocket.c_str(), [](const char* configPath) -> int
		{
			s_configPath = configPath;
			if (!TheArchiveFileSystem->reopenArchiveFiles())
				std::fprintf(stderr, "the archives of the game did not open again\n");
			// A custom map that the node installed after the host loaded the game.
			if (TheMapCache)
				TheMapCache->updateCache();
			return run();
		}, TheGlobalData->m_iniCRC);
#else
	std::fprintf(stderr, "only the Linux server hosts games in forks of itself\n");
	return 1;
#endif
}

void AuthoritativeServer::recordAudioEvent(const AudioEventRTS& event, UnsignedInt handle)
{
	if (!s_recordingAudio || !TheGameLogic->isInGame())
		return;
	// The music is that of each player, which the scripts of the music in each client pick (see
	// ScriptEngine::updateMusicScripts). The server's would be that of its own local player, and it
	// could not stop it.
	const AudioEventInfo* info = event.getAudioEventInfo();
	if (info != nullptr && info->m_soundType == AT_Music)
		return;
	// A sound of a drawable, like the engine of an aircraft or the hum of a building, is started by
	// the drawable of each client, as in a normal game. The server's drawables play no part in it:
	// it would come without its place and be heard at full volume over the whole map.
	// TheSuperHackers @bugfix tedovichka 30/12/2026 But a beam that the logic makes with no object has a sound of the logic, like
	// the roar of the Particle Uplink Cannon where it burns the ground, and that goes with the place of the beam.
	if (event.getOwnerType() == OT_Drawable)
	{
		AudioEventRTS sound(event);
		static const NameKeyType laserKey = TheNameKeyGenerator->nameToKey("LaserUpdate");
		Drawable* drawable = TheGameClient->findDrawableByID(sound.getDrawableID());
		if (drawable == nullptr || drawable->getObject() != nullptr || drawable->findClientUpdateModule(laserKey) == nullptr)
			return;
	}
	// The sounds that the multiplayer scripts play at the end of the game for the local player of the
	// server, which is the neutral player of its game, like the voice of a defeat, and the sounds of an
	// interface of no player, like a message: each client plays those of its own player and interface
	// (see AuthoritativeClient::beginEndOfGame). The sounds of the scripts of the map go to everybody.
	const Player* local = ThePlayerList->getLocalPlayer();
	const Script* script = TheScriptEngine->getExecutingScript();
	if (event.getIsLogicalAudio() && local != nullptr && event.getPlayerIndex() == local->getPlayerIndex()
		&& script != nullptr && script->getName().startsWith("Multiplayer"))
		return;
	if (info != nullptr && (info->m_type & ST_UI) != 0 && event.getPlayerIndex() < 0)
		return;
	// TheSuperHackers @bugfix tedovichka 30/12/2026 No client can play more sounds of one frame, and the names of the events
	// count their copies in 16 bits: 70000 warnings of low power in one frame of a scenario overran the count, and the string
	// was freed in use.
	static const size_t mostSounds = 4096;
	if (s_recordedAudio.size() >= mostSounds && (info == nullptr || !info->isPermanentSound()))
		return;
	s_recordedAudio.push_back(ReplicatedAudioEvent());
	ReadReplicatedAudioEvent(event, s_recordedAudio.back());
	// Only a sound that loops forever needs its stop sent.
	if (info != nullptr && info->isPermanentSound())
	{
		s_recordedAudio.back().handle = handle;
		s_loopingAudio.insert(handle);
	}
	++s_totalAudioRecorded;
}

Bool AuthoritativeServer::isAudioPlaying(UnsignedInt handle)
{
	return s_loopingAudio.find(handle) != s_loopingAudio.end();
}

void AuthoritativeServer::recordShot(const Object& object, Int weaponSlot, Int barrel)
{
	RecordReplicatedShot(object, weaponSlot, barrel);
}

void AuthoritativeServer::recordNotice(const Object& about, Int notice, const char* text)
{
	if (!TheGameLogic->isInGame() || about.getControllingPlayer() == nullptr)
		return;
	ReplicatedNotice recorded;
	recorded.notice = static_cast<uint8_t>(notice);
	recorded.playerIndex = about.getControllingPlayer()->getPlayerIndex();
	recorded.text = text;
	recorded.position = *about.getPosition();
	recorded.isStructure = about.isKindOf(KINDOF_STRUCTURE);
	s_recordedNotices.push_back(recorded);
}

void AuthoritativeServer::recordRadarEvent(const Player& player, const Coord3D& position, Int type)
{
	if (!TheGameLogic->isInGame())
		return;
	ReplicatedNotice recorded;
	recorded.notice = NOTICE_PLAYER_RADAR;
	recorded.playerIndex = player.getPlayerIndex();
	recorded.position = position;
	recorded.radarEvent = type;
	s_recordedNotices.push_back(recorded);
}

void AuthoritativeServer::recordFloatingText(const UnicodeString& text, const Coord3D& position, UnsignedInt color)
{
	if (!TheGameLogic->isInGame() || text.isEmpty())
		return;
	s_recordedTexts.push_back(ReplicatedFloatingText());
	s_recordedTexts.back().text = text;
	s_recordedTexts.back().position = position;
	s_recordedTexts.back().color = color;
	s_recordedTexts.back().sourceID = s_floatingTextSource;
	s_recordedTexts.back().moneyOwner = s_nextMoneyText.owner;
	s_recordedTexts.back().money = s_nextMoneyText.amount;
	s_recordedTexts.back().isBounty = s_nextMoneyText.isBounty;
	s_nextMoneyText.owner = -1;
}

void AuthoritativeServer::recordWorldAnimation(const AsciiString& animation, const Coord3D& position, UnsignedInt options,
	Real durationInSeconds, Real zRisePerSecond)
{
	if (!TheGameLogic->isInGame() || animation.isEmpty())
		return;
	s_recordedWorldAnimations.push_back(ReplicatedWorldAnimation());
	ReplicatedWorldAnimation& recorded = s_recordedWorldAnimations.back();
	recorded.animation = animation;
	recorded.position = position;
	recorded.options = options;
	recorded.durationInSeconds = durationInSeconds;
	recorded.zRisePerSecond = zRisePerSecond;
}

void AuthoritativeServer::recordScriptUI(Int action, const AsciiString& name, const AsciiString& label, Int value, Bool flag,
	Int x, Int y, Int width)
{
	if (!TheGameLogic->isInGame())
		return;
	ReplicatedScriptUI ui;
	ui.action = static_cast<uint8_t>(action);
	ui.name = name;
	ui.label = label;
	ui.value = value;
	ui.flag = flag;
	ui.x = x;
	ui.y = y;
	ui.width = width;
	if (action == SCRIPT_UI_TIMER_SHOW)
	{
		// The value goes with it: the screen of the client reads it at once.
		const TCounter* counter = TheScriptEngine->getCounter(name);
		ui.value = counter != nullptr ? counter->value : 0;
		s_shownScriptTimers[name.str()] = ui;
	}
	else if (action == SCRIPT_UI_TIMER_HIDE)
		s_shownScriptTimers.erase(name.str());
	else if (action == SCRIPT_UI_TIMER_DISPLAY)
		s_scriptTimersDisplayed = flag;
	s_recordedScriptUI.push_back(ui);
}

void AuthoritativeServer::recordFlash(const Object& object, const RGBColor* color)
{
	if (!TheGameLogic->isInGame())
		return;
	s_recordedFlashes.push_back(ReplicatedFlash());
	ReplicatedFlash& flash = s_recordedFlashes.back();
	flash.objectID = static_cast<UnsignedInt>(object.getID());
	flash.hasColor = color != nullptr;
	if (color != nullptr)
		flash.color = *color;
	flash.position = *object.getPosition();
}

void AuthoritativeServer::recordCapture(const Object& building, const Object& captor, Real progress, Real progressPerFrame, Bool won)
{
	if (!isRequested() || !TheGameLogic->isInGame())
		return;
	s_recordedCaptures.push_back(ReplicatedCapture());
	ReplicatedCapture& capture = s_recordedCaptures.back();
	capture.objectID = static_cast<UnsignedInt>(building.getID());
	capture.color = static_cast<UnsignedInt>(captor.getIndicatorColor());
	capture.captorID = static_cast<UnsignedInt>(captor.getID());
	capture.progress = progress;
	capture.progressPerFrame = progressPerFrame;
	capture.won = won;
	capture.position = *building.getPosition();
}

void AuthoritativeServer::recordFade(const Object& object, Bool in, UnsignedInt frames)
{
	if (!isRequested() || !TheGameLogic->isInGame())
		return;
	s_recordedLooks.push_back(ReplicatedObjectLook());
	ReplicatedObjectLook& look = s_recordedLooks.back();
	look.kind = in ? ReplicatedObjectLook::LOOK_FADE_IN : ReplicatedObjectLook::LOOK_FADE_OUT;
	look.objectID = static_cast<UnsignedInt>(object.getID());
	look.frames = frames;
}

void AuthoritativeServer::recordPart(const Object& object, const AsciiString& part, Bool shown)
{
	if (!isRequested() || !TheGameLogic->isInGame())
		return;
	s_recordedLooks.push_back(ReplicatedObjectLook());
	ReplicatedObjectLook& look = s_recordedLooks.back();
	look.kind = shown ? ReplicatedObjectLook::LOOK_PART_SHOWN : ReplicatedObjectLook::LOOK_PART_HIDDEN;
	look.objectID = static_cast<UnsignedInt>(object.getID());
	look.part = part;
}

void AuthoritativeServer::recordGarrisonGun(const Object& building, const Drawable& gun, Bool gone)
{
	if (!isRequested() || !TheGameLogic->isInGame())
		return;
	const Real TURN_TOLD = 5.0f * PI / 180.0f;
	ReplicatedGarrisonGun state;
	state.gunID = static_cast<UnsignedInt>(gun.getID());
	state.buildingID = static_cast<UnsignedInt>(building.getID());
	state.position = *gun.getPosition();
	state.angle = gun.getOrientation();
	state.firing = gun.getModelConditionFlags().test(MODELCONDITION_FIRING_A);
	state.gone = gone;
	const std::map<UnsignedInt, ReplicatedGarrisonGun>::iterator told = s_garrisonGuns.find(state.gunID);
	if (told != s_garrisonGuns.end())
	{
		if (!gone && told->second.firing == state.firing && fabs(normalizeAngle(told->second.angle - state.angle)) < TURN_TOLD)
			return;
		if (gone)
			s_garrisonGuns.erase(told);
	}
	else if (gone)
		return;
	if (!gone)
		s_garrisonGuns[state.gunID] = state;
	s_recordedGuns.push_back(state);
}

void AuthoritativeServer::recordBeaconText(const Object& beacon, const UnicodeString& text)
{
	if (TheGameLogic->isInGame() && IsBeacon(beacon))
		s_recordedBeaconTexts.push_back(std::make_pair(static_cast<UnsignedInt>(beacon.getID()), text));
}

void AuthoritativeServer::recordSignal(const Player& player, Int kind, const Coord3D& position, const Coord3D& origin, ObjectID target)
{
	if (!TheGameLogic->isInGame())
		return;
	s_recordedSignals.push_back(ReplicatedSignal());
	ReplicatedSignal& signal = s_recordedSignals.back();
	signal.playerIndex = player.getPlayerIndex();
	signal.kind = kind;
	signal.position = position;
	signal.origin = origin;
	signal.targetID = static_cast<UnsignedInt>(target);
}

void AuthoritativeServer::recordMoneyTransfer(const Player& from, const Player& to, UnsignedInt amount)
{
	if (!TheGameLogic->isInGame())
		return;
	s_recordedTransfers.push_back(ReplicatedMoneyTransfer());
	s_recordedTransfers.back().fromIndex = from.getPlayerIndex();
	s_recordedTransfers.back().toIndex = to.getPlayerIndex();
	s_recordedTransfers.back().amount = amount;
}

void AuthoritativeServer::recordSelection(const Object& object)
{
	if (TheGameLogic->isInGame())
		s_recordedSelections.push_back(static_cast<UnsignedInt>(object.getID()));
}

void AuthoritativeServer::passSelection(const Object& from, const Object& to)
{
	const Player* player = to.getControllingPlayer();
	if (player != nullptr && player == from.getControllingPlayer() && player->hasSelected(&from))
		recordSelection(to);
}

void AuthoritativeServer::recordGroupsChanged(const Player& player)
{
	if (TheGameLogic->isInGame())
		s_changedGroups.push_back(player.getPlayerIndex());
}

void AuthoritativeServer::recordLockon(const Object& jet, UnsignedInt frames)
{
	if (TheGameLogic->isInGame())
		s_recordedLockons.push_back(std::make_pair(static_cast<UnsignedInt>(jet.getID()), frames));
}

void AuthoritativeServer::recordAnimation(const Object& object, Int timing, UnsignedInt frames)
{
	if (!TheGameLogic->isInGame() || timing < 0 || timing >= ANIMATION_TIMING_COUNT)
		return;
	s_recordedAnimations.push_back(ReplicatedAnimation());
	ReplicatedAnimation& animation = s_recordedAnimations.back();
	animation.objectID = static_cast<UnsignedInt>(object.getID());
	animation.timing = static_cast<uint8_t>(timing);
	animation.frames = frames;
}

void AuthoritativeServer::recordStreamProjectile(const Object& stream, const Object& source, const Object& projectile,
	const Object* victim, const Coord3D* victimPosition)
{
	if (!TheGameLogic->isInGame())
		return;
	s_recordedStreamProjectiles.push_back(ReplicatedStreamProjectile());
	ReplicatedStreamProjectile& shot = s_recordedStreamProjectiles.back();
	shot.streamID = static_cast<UnsignedInt>(stream.getID());
	shot.sourceID = static_cast<UnsignedInt>(source.getID());
	shot.projectileID = static_cast<UnsignedInt>(projectile.getID());
	shot.victimID = victim != nullptr ? static_cast<UnsignedInt>(victim->getID()) : 0u;
	shot.hasVictimPosition = victimPosition != nullptr;
	if (victimPosition != nullptr)
		shot.victimPosition = *victimPosition;
	shot.position = *source.getPosition();
}

void AuthoritativeServer::setFloatingTextSource(const Object* object)
{
	s_floatingTextSource = object != nullptr ? static_cast<UnsignedInt>(object->getID()) : 0u;
}

void AuthoritativeServer::setHiddenShooter(const Object* object)
{
	const Player* owner = object != nullptr ? object->getControllingPlayer() : nullptr;
	s_hiddenShooterOwner = owner != nullptr ? owner->getPlayerIndex() : -1;
}

void AuthoritativeServer::recordAudioStop(UnsignedInt handle)
{
	if (s_loopingAudio.erase(handle) != 0 && s_recordingAudio && TheGameLogic->isInGame())
		s_recordedAudioStops.push_back(handle);
}

/// Sync reports of one slot over the last statistics period.
struct SyncStatistics
{
	UnsignedInt reports = 0;
	UnsignedInt withDifferences = 0;
	UnsignedInt viewsBroken = 0;    ///< The client rebuilt a view that differs from what the server sent
	UnsignedInt viewsUnknown = 0;   ///< The snapshot had left the history, so the hash was not checked
};

static const char* templateName(uint32_t templateId)
{
	const ThingTemplate* thing = TheThingFactory->findByTemplateID(static_cast<UnsignedShort>(templateId));
	return thing != nullptr ? thing->getName().str() : "unknown";
}

/// Logs what the clients found when they compared their worlds with their views. Lines start with
/// SYNC, so they are easy to find in the log.
static void logSyncReports(const GameServer& server, const std::vector<ReceivedSyncReport>& reports, std::vector<SyncStatistics>& statistics)
{
	static const char* const kinds[SYNC_KIND_COUNT] = { "missing", "extra", "template", "owner", "position", "health" };
	for (size_t i = 0; i < reports.size(); ++i)
	{
		const ReceivedSyncReport& received = reports[i];
		const SyncReport& report = received.report;
		const Int slot = received.slot;
		SyncStatistics& stats = statistics[static_cast<size_t>(slot)];
		++stats.reports;
		const char* who = slot >= MAX_SLOTS ? "spectator" : "slot";
		const Int number = slot >= MAX_SLOTS ? slot - MAX_SLOTS : slot;
		if (!received.viewKnown)
			++stats.viewsUnknown;
		else if (!received.viewMatches)
		{
			++stats.viewsBroken;
			const EntityMap* sent = server.getSentView(slot, report.snapshotSequence);
			AuthorityLog("SYNC %s %d: the view of snapshot %u arrived broken, %u objects instead of %u", who, number,
				static_cast<unsigned>(report.snapshotSequence), static_cast<unsigned>(report.viewSize),
				static_cast<unsigned>(sent != nullptr ? sent->size() : 0));
		}
		if (report.getDifferenceCount() == 0)
			continue;
		++stats.withDifferences;
		AuthorityLog("SYNC %s %d: the world differs from snapshot %u with %u objects%s: %u missing, %u extra, %u template, %u owner, %u position, %u health",
			who, number, static_cast<unsigned>(report.snapshotSequence), static_cast<unsigned>(report.viewSize),
			report.viewComplete ? "" : " (incomplete)", report.counts[SYNC_MISSING], report.counts[SYNC_EXTRA], report.counts[SYNC_TEMPLATE],
			report.counts[SYNC_OWNER], report.counts[SYNC_POSITION], report.counts[SYNC_HEALTH]);
		const EntityMap* sent = server.getSentView(slot, report.snapshotSequence);
		for (size_t e = 0; e < report.examples.size(); ++e)
		{
			const SyncDifference& d = report.examples[e];
			const EntityMap::const_iterator it = sent != nullptr ? sent->find(d.id) : EntityMap::const_iterator();
			const bool known = sent != nullptr && it != sent->end();
			const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(d.id));
			char server[192];
			// Where its track started: the client compares with where the track has it in the frame of the snapshot.
			if (known)
				std::snprintf(server, sizeof(server), "%s of player %u at (%.0f, %.0f) in frame %u, moving (%.2f, %.2f) a frame, health %u",
					templateName(it->second.templateId), static_cast<unsigned>(it->second.owner), static_cast<double>(dequantizePosition(it->second.x)),
					static_cast<double>(dequantizePosition(it->second.y)), static_cast<unsigned>(it->second.motionFrame),
					static_cast<double>(it->second.velocityX) / (MOTION_RATE_STEPS * POSITION_STEPS_PER_UNIT),
					static_cast<double>(it->second.velocityY) / (MOTION_RATE_STEPS * POSITION_STEPS_PER_UNIT), static_cast<unsigned>(it->second.health));
			else
				std::snprintf(server, sizeof(server), "%s", object != nullptr ? "not in the view, in the game" : "not in the game");
			if (d.kind == SYNC_MISSING)
				AuthorityLog("SYNC   object %u %s: server %s", static_cast<unsigned>(d.id), kinds[d.kind], server);
			else
				AuthorityLog("SYNC   object %u %s: client %s of player %u at (%.0f, %.0f), health %u; server %s", static_cast<unsigned>(d.id),
					kinds[d.kind], templateName(d.templateId), static_cast<unsigned>(d.owner), static_cast<double>(dequantizePosition(d.x)),
					static_cast<double>(dequantizePosition(d.y)), static_cast<unsigned>(d.health), server);
		}
	}
}

/// Only the players that clients play need a view of the game. Spectators get theirs from the
/// spectator feed, computer players and the players of the map need none. Returns false until the
/// logic created the players: it loads the map a frame after the game started.
/// For tests of the snapshots: the view of each active player at each snapshot frame, as a stream of
/// complete snapshots, each against the one before and preceded by its size in 4 bytes. A tool plays
/// them through the encoder of the snapshots as a client would get them, without the game.
class ViewTrace
{
public:
	explicit ViewTrace(const std::string& path) : m_path(path) {}
	~ViewTrace()
	{
		for (std::map<Int, PlayerTrace>::iterator it = m_players.begin(); it != m_players.end(); ++it)
			if (it->second.file != nullptr)
				std::fclose(it->second.file);
		// The names of the kinds of objects, which the traces have only by their ids.
		std::FILE* names = std::fopen((m_path + ".templates.txt").c_str(), "w");
		if (names != nullptr)
		{
			for (const ThingTemplate* thing = TheThingFactory->firstTemplate(); thing != nullptr; thing = thing->friend_getNextTemplate())
				std::fprintf(names, "%u %s\n", static_cast<unsigned>(thing->getTemplateID()), thing->getName().str());
			std::fclose(names);
		}
	}

	void record(const InterestManager& interest, uint32_t frame)
	{
		for (Int player = 0; player < interest.getPlayerCount(); ++player)
		{
			if (!interest.isPlayerActive(player))
				continue;
			PlayerTrace& trace = m_players[player];
			if (trace.file == nullptr)
			{
				char name[32];
				std::snprintf(name, sizeof(name), ".p%d.trace", static_cast<int>(player));
				trace.file = std::fopen((m_path + name).c_str(), "wb");
				if (trace.file == nullptr)
					continue;
			}
			const EntityMap& view = interest.getView(player);
			ByteWriter writer;
			writeCompleteSnapshot(writer, frame, trace.frame, frame, trace.view, view);
			const uint32_t size = static_cast<uint32_t>(writer.getSize());
			const uint8_t header[4] = { static_cast<uint8_t>(size), static_cast<uint8_t>(size >> 8), static_cast<uint8_t>(size >> 16), static_cast<uint8_t>(size >> 24) };
			std::fwrite(header, 1, sizeof(header), trace.file);
			std::fwrite(writer.getBytes().data(), 1, size, trace.file);
			trace.view = view;
			trace.frame = frame;
		}
	}

private:
	struct PlayerTrace
	{
		std::FILE* file = nullptr;
		EntityMap view;
		uint32_t frame = 0;
	};
	std::string m_path;
	std::map<Int, PlayerTrace> m_players;
};

static bool activateClientPlayers(InterestManager& interest, const ServerSettings& settings)
{
	if (ThePlayerList->getPlayerCount() <= 1)
		return false;
	for (Int player = 0; player < interest.getPlayerCount(); ++player)
		interest.setPlayerActive(player, false);
	// A test of computer players can weigh the views of a game of as many people.
	const bool everySlot = settings.testViews && settings.testFrames > 0;
	for (Int slot = 0; slot < MAX_SLOTS && static_cast<size_t>(slot) < settings.joinTokens.size(); ++slot)
	{
		if (settings.joinTokens[static_cast<size_t>(slot)] == 0 && !(everySlot && playerOfSlot(slot) != nullptr))
			continue;
		Player* player = playerOfSlot(slot);
		if (player == nullptr)
		{
			AuthorityLog("slot %d has no player in the game, its client sees nothing", slot);
			continue;
		}
		interest.setPlayerActive(player->getPlayerIndex(), true);
		AuthorityLog("slot %d plays player %d", slot, player->getPlayerIndex());
	}
	return true;
}

/// TheSuperHackers @performance tedovichka 02/11/2026 Where the time of a slow logic update went: the
/// sections of GameLogic::update, the work of the pathfinding queue, and the longest module updates if
/// they were timed.
static void LogSlowFrame(double logicMs)
{
	const GameLogic::UpdateTimes& times = TheGameLogic->getLastUpdateTimes();
	char sections[512];
	size_t used = 0;
	sections[0] = '\0';
	for (Int i = 0; i < GameLogic::UPDATE_SECTION_COUNT && used < sizeof(sections); ++i)
		used += static_cast<size_t>(std::snprintf(sections + used, sizeof(sections) - used, "%s%s %.1f", i > 0 ? ", " : "",
			GameLogic::getUpdateSectionName(i), static_cast<double>(times.sectionMs[i])));
	Int paths = 0;
	Int cells = 0;
	Bool zones = FALSE;
	if (TheAI != nullptr && TheAI->pathfinder() != nullptr)
		TheAI->pathfinder()->getLastQueueWork(paths, cells, zones);
	char modules[512];
	used = 0;
	modules[0] = '\0';
	for (Int i = 0; i < GameLogic::SLOW_MODULES && times.slowest[i].thing != nullptr && used < sizeof(modules); ++i)
		used += static_cast<size_t>(std::snprintf(modules + used, sizeof(modules) - used, "%s%s of %s %u %.1f ms", i > 0 ? ", " : "; longest: ",
			TheNameKeyGenerator->keyToName(times.slowest[i].module).str(), times.slowest[i].thing->getName().str(),
			static_cast<unsigned>(times.slowest[i].object), static_cast<double>(times.slowest[i].ms)));
	AuthorityLog("slow frame %u: logic %.1f ms: %s; %u module updates%s; pathfinding %s%d paths, %d cells",
		static_cast<unsigned>(TheGameLogic->getFrame()), logicMs, sections, times.modulesRun, modules, zones ? "recalculated the zones, " : "",
		paths, cells);
}

Int AuthoritativeServer::run()
{
	OpenAuthorityLog(s_configPath.c_str());
	AuthorityLog("server starting with config \"%s\"", s_configPath.c_str());

	ServerSettings settings;
	if (!loadSettings(s_configPath, settings))
		return 1;
	clampWaitTimes(settings);
	// TheSuperHackers @feature tedovichka 21/12/2026 The saves go beside the config of the game, unless the config names a folder;
	// a game with loadGame goes on from that save.
	std::string saveFolder = settings.saveDir;
	if (saveFolder.empty())
	{
		const size_t slash = s_configPath.find_last_of("/\\");
		saveFolder = (slash == std::string::npos ? std::string(".") : s_configPath.substr(0, slash)) + "/saves";
	}
	bool loading = !settings.loadGame.empty();
	// TheSuperHackers @feature tedovichka 03/11/2026 The rate of the logic was set when the game loaded: by
	// this config, or by the host that loaded the game for its forks (-logicFramesPerSecond, COMMANDERS_LOGIC_FPS).
	// The times of the data are frames of that rate, so a config that asks for another cannot run here.
	AuthorityLog("the game logic steps %d frames a second", LOGICFRAMES_PER_SECOND);
	if (settings.logicFramesPerSecond != 0 && settings.logicFramesPerSecond != FRAMES_PER_SECOND)
	{
		AuthorityLog("refused: the config asks for %u frames of the logic a second, but the game was loaded for %u; it must run as a process of its own",
			static_cast<unsigned>(settings.logicFramesPerSecond), static_cast<unsigned>(FRAMES_PER_SECOND));
		writeRefusedStatus(settings.statusFile, settings.logicFramesPerSecond, FRAMES_PER_SECOND);
		return 3;
	}

	UdpSocket socket;
	if (!socket.open(settings.port, settings.bindAddress))
	{
		AuthorityLog("cannot open UDP port %u", static_cast<unsigned>(settings.port));
		return 1;
	}

	ServerConfig config;
	config.joinTokens = settings.joinTokens;
	config.spectatorTokens = settings.spectatorTokens;
	config.framesPerSecond = FRAMES_PER_SECOND;
	// The world goes out so many times a second, spread over the frames; the views are made then too.
	config.snapshotsPerSecond = settings.snapshotsPerSecond > 0 && settings.snapshotsPerSecond < FRAMES_PER_SECOND ? settings.snapshotsPerSecond : FRAMES_PER_SECOND;
	if (FRAMES_PER_SECOND % config.snapshotsPerSecond == 0)
		AuthorityLog("snapshots every %u frames, %u a second", static_cast<unsigned>(FRAMES_PER_SECOND / config.snapshotsPerSecond),
			static_cast<unsigned>(config.snapshotsPerSecond));
	else
		AuthorityLog("snapshots every %.2f frames, %u a second", static_cast<double>(FRAMES_PER_SECOND) / config.snapshotsPerSecond,
			static_cast<unsigned>(config.snapshotsPerSecond));
	// TheSuperHackers @bugfix tedovichka 08/11/2026 A snapshot carries at most snapshotBytes, and the rest of the
	// differences go with the next ones (ViewSender), a different part each time. Without a limit a player who came back
	// after his network dropped (8 Nov, 32 players on Destruction Station 32, his acknowledgements 270 ms
	// late) got his whole view in each snapshot: 340 KB on average, 690 KB the largest, 20 of them in 10 s, 280 frames
	// held back for his acknowledgements. Half of them were lost, their 12,000 objects each went again, and in the two
	// and a half minutes from his return to the end of the match his view never held more than 1,216 of its 24,865
	// entities. A snapshot of play is a few KB; the largest of the bench of 32 players with two teams was 14 KB.
	config.maxSnapshotBytes = settings.snapshotBytes;
	if (settings.snapshotBytes != 0)
		AuthorityLog("snapshots of %u bytes at most, the rest of the differences with the next ones", static_cast<unsigned>(settings.snapshotBytes));
	// A player who lost the connection may come back with the same join token while the game waits.
	config.allowRejoin = true;
	// TheSuperHackers @tweak tedovichka 03/11/2026 A player silent for a few seconds, as on a hiccup of his network,
	// troubles nobody: the game goes on without his orders, and only after 10 s the others hear of it and it waits
	// for him. His session lasts 5 s more, so that a network back by then goes on as before, without a new
	// connection. Not longer: the client gives up after 20 s without the server (AuthoritativeClient.cpp) and says
	// goodbye, which a session still alive would take for leaving on purpose. The 5 s cover the frames that a busy
	// server skips, as the timeouts count frames, and the different times the two ends heard each other last.
	// A config may set both shorter, for tests (lostAfterSeconds, timeoutSeconds), never longer.
	// The silences of the connections are real ones also when the game runs faster than the real time (timeScale), whose
	// frames come so much sooner; the clients play the frames at the rate that they come.
	config.lostAfterFrames = FRAMES_PER_SECOND * settings.lostAfterSeconds * settings.timeScale;
	config.timeoutFrames = FRAMES_PER_SECOND * settings.timeoutSeconds * settings.timeScale;
	config.playFramesPerSecond = FRAMES_PER_SECOND * settings.timeScale;
	// Clients with other data of the game, as without the patch the server loads, cannot join.
	config.dataChecksum = TheGlobalData->m_iniCRC;
	AuthorityLog("the data of the game have the checksum %08X", static_cast<unsigned>(config.dataChecksum));
	if (!settings.namesFile.empty() && !writeNames(settings.namesFile, config.dataChecksum))
		AuthorityLog("the names could not be written to %s", settings.namesFile.c_str());

	EngineCommandPolicy policy;
	LatencySimulator latency(socket, settings.fakeLatencyMinMs, settings.fakeLatencyMaxMs, makeSecureRandom64());
	if (latency.isEnabled())
		AuthorityLog("fake latency on: every client gets %u to %u ms round trip", static_cast<unsigned>(settings.fakeLatencyMinMs),
			static_cast<unsigned>(settings.fakeLatencyMaxMs));
	GameServer server(config, latency, &policy, makeSecureRandom64());
	InterestManager interest(MAX_PLAYER_COUNT);
	SpectatorFeed spectators(server, settings.spectatorDelaySeconds * FRAMES_PER_SECOND);
	SlotViews views(interest, spectators);
	EngineVisibilityOracle oracle;
	oracle.setCheck(settings.viewsCheck);
	ServerCommandSource commandSource;
	std::vector<uint8_t> buffer(UdpSocket::MAX_DATAGRAM_SIZE);
	std::vector<EntityInfo> entities;
	StatusWriter status(settings.statusFile);
	status.setTargetFramesPerSecond(static_cast<double>(FRAMES_PER_SECOND) * settings.timeScale);
	// TheSuperHackers @feature tedovichka 21/12/2026 A match without players that plays a replay for its spectators (ServerReplay.h).
	ServerReplay playback;
	if (!settings.playReplay.empty())
	{
		std::string error;
		if (!playback.open(settings.playReplay, replayLogicSettings(settings), error))
		{
			AuthorityLog("refused: the replay \"%s\" does not play here: %s", settings.playReplay.c_str(), error.c_str());
			status.write("abandoned", server, settings.joinTokens, std::vector<bool>(MAX_SLOTS, false), std::vector<bool>(MAX_SLOTS, false), 0);
			return 1;
		}
		AuthorityLog("playing the replay \"%s\" of %u logic frames for its spectators", settings.playReplay.c_str(), playback.getLength());
	}

	Int expectedPlayers = 0;
	for (size_t i = 0; i < settings.joinTokens.size(); ++i)
	{
		if (settings.joinTokens[i] != 0)
			++expectedPlayers;
	}
	AuthorityLog("listening on UDP port %u for %d players and %u spectators, spectators see the game %u seconds late",
		static_cast<unsigned>(socket.getLocalPort()), expectedPlayers, static_cast<unsigned>(settings.spectatorTokens.size()),
		static_cast<unsigned>(settings.spectatorDelaySeconds));
	// The spectators of the lobby watch through its relay, which holds the broadcast back by their delay.
	MotionTracker::Tolerances motionTolerances;
	if (settings.motionAngle > 0)
		motionTolerances.angle = settings.motionAngle;
	MotionTracker motion(motionTolerances);
	// The debris that tumbles from what blew up only looks: it keeps to its tracks more loosely.
	if (const ThingTemplate* debris = TheThingFactory->findTemplate("GenericDebris"))
		motion.setLooseKinds(std::vector<uint32_t>(1, debris->getTemplateID()), MotionTracker::looseTolerances());
	std::unique_ptr<ViewTrace> viewTrace;
	// The views of the players that clients play, or with testViews in a game of computer players of all.
	if (!settings.testTrace.empty())
	{
		viewTrace.reset(new ViewTrace(settings.testTrace));
		AuthorityLog("the views of the players go to %s.p<player>.trace from frame %u", settings.testTrace.c_str(),
			static_cast<unsigned>(settings.testTraceFrom));
	}
	std::unique_ptr<BroadcastFeed> broadcast;
	if (!settings.broadcast.empty() || !settings.broadcastFile.empty())
	{
		broadcast.reset(new BroadcastFeed(settings.broadcast, settings.broadcastToken, settings.broadcastKeyframeSeconds * FRAMES_PER_SECOND,
			FRAMES_PER_SECOND * settings.timeScale));
		if (!settings.broadcast.empty())
			AuthorityLog("broadcasting to %s, a keyframe every %u seconds", settings.broadcast.c_str(),
				static_cast<unsigned>(settings.broadcastKeyframeSeconds));
		if (!settings.broadcastFile.empty())
		{
			const UnsignedInt from = settings.broadcastFileFrom * FRAMES_PER_SECOND;
			const UnsignedInt until = settings.broadcastFileSeconds != 0 ? from + settings.broadcastFileSeconds * FRAMES_PER_SECOND : 0;
			if (broadcast->record(settings.broadcastFile, from, until))
				AuthorityLog("the broadcast goes to %s from second %u of the game, for %u seconds%s", settings.broadcastFile.c_str(),
					static_cast<unsigned>(settings.broadcastFileFrom), static_cast<unsigned>(settings.broadcastFileSeconds),
					settings.broadcastFileSeconds == 0 ? ", to the end" : "");
			else
				AuthorityLog("cannot write the recording of the broadcast to %s", settings.broadcastFile.c_str());
		}
	}
	// TheSuperHackers @feature tedovichka 22/12/2026 The snapshots of a playback to go back to (ServerReplay.h).
	if (playback.isOpen())
	{
		BroadcastFeed* feed = broadcast.get();
		playback.setSnapshots(settings.playbackSnapshotSeconds * FRAMES_PER_SECOND, settings.playbackSnapshots,
			[feed]() { if (feed != nullptr) feed->dropConnection(); },
			[feed]() { return feed != nullptr ? feed->getSequence() : 0u; },
			[feed](uint32_t sequence) { if (feed != nullptr) feed->continueAfter(sequence); });
	}

	// A test of computer players may run faster than the real time, to reach a late game sooner: the
	// times of its frames are measured all the same. A game with players runs in real time, or timeScale
	// times as fast on a test stand.
	const uint32_t speed = settings.testFrames > 0 ? settings.testSpeed : 1;
	FrameClock clock(FRAMES_PER_SECOND * (speed > 0 ? speed : 1) * settings.timeScale);
	uint32_t serverFrame = 0;
	// TheSuperHackers @feature tedovichka 21/12/2026 A game that goes on from a save counts the frames of the server on from those
	// of the save: the clock of the match goes on from its time.
	if (loading)
	{
		uint32_t savedLogicFrame = 0;
		uint32_t savedServerFrames = 0;
		if (!ServerSaves::readFrames(settings.loadGame, savedLogicFrame, savedServerFrames))
		{
			AuthorityLog("cannot read the saved game \"%s\"", settings.loadGame.c_str());
			status.write("abandoned", server, settings.joinTokens, std::vector<bool>(MAX_SLOTS, false), std::vector<bool>(MAX_SLOTS, false), 0);
			return 1;
		}
		AuthorityLog("goes on from the saved game \"%s\" of logic frame %u", settings.loadGame.c_str(), static_cast<unsigned>(savedLogicFrame));
		serverFrame = savedServerFrames;
	}
	const uint32_t firstServerFrame = serverFrame;
	// The frames of a second of the real time.
	const uint32_t realSecond = FRAMES_PER_SECOND * settings.timeScale;

	// Wait until every player joined, or until the wait time ends with at least one player: real seconds, as the players
	// load the game in them.
	const uint32_t waitFrames = settings.waitForPlayersSeconds * realSecond;
	// TheSuperHackers @feature tedovichka 05/11/2026 A benchmark of the lobby, a test game of computer players that its
	// spectator measures: the game starts once the spectator loaded the map and is in, so that every run shows the same
	// battle from its first second.
	while (connectedPlayers(server) < expectedPlayers || connectedSpectators(server) < static_cast<Int>(settings.waitForSpectators))
	{
		if (serverFrame - firstServerFrame >= waitFrames)
			break;
		receiveAll(socket, server, latency, buffer);
		server.update(++serverFrame);
		logRejects(server);
		server.setTime(steadyMilliseconds());
		server.sendSnapshots(serverFrame, views);
		if (serverFrame % realSecond == 0)
			status.write("waiting", server, settings.joinTokens, std::vector<bool>(MAX_SLOTS, false), std::vector<bool>(MAX_SLOTS, false), 0);
		if (serverFrame % (realSecond * 10) == 0)
			AuthorityLog("waiting for players: %d of %d connected", connectedPlayers(server), expectedPlayers);
		clock.waitForNextFrame();
	}
	if (settings.waitForSpectators > 0 && connectedSpectators(server) == 0)
	{
		AuthorityLog("no spectator came for the benchmark");
		status.write("abandoned", server, settings.joinTokens, std::vector<bool>(MAX_SLOTS, false), std::vector<bool>(MAX_SLOTS, false), 0);
		return 1;
	}
	if (settings.testFrames > 0 && speed == 0)
		AuthorityLog("test game of computer players for %u frames, as fast as the server can", static_cast<unsigned>(settings.testFrames));
	else if (settings.testFrames > 0)
		AuthorityLog("test game of computer players for %u frames, at %u times the real time", static_cast<unsigned>(settings.testFrames),
			static_cast<unsigned>(speed));
	else if (connectedPlayers(server) == 0 && !playback.isOpen())
	{
		AuthorityLog("nobody joined");
		status.write("abandoned", server, settings.joinTokens, std::vector<bool>(MAX_SLOTS, false), std::vector<bool>(MAX_SLOTS, false), 0);
		return 1;
	}
	// Commands and departures from the lobby phase do not belong to the game.
	server.takeCommands();
	server.takeDisconnections();

	// Players who did not make it in time leave the game right away. In a game that goes on from a save, the game waits for
	// them as for players who lost the connection (see below, once the save is loaded).
	std::vector<bool> inGame(MAX_SLOTS, false);
	for (Int slot = 0; slot < MAX_SLOTS; ++slot)
	{
		if (settings.joinTokens[static_cast<size_t>(slot)] == 0)
			continue;
		if (server.isConnected(slot))
			inGame[static_cast<size_t>(slot)] = true;
		else if (!loading)
			commandSource.addSelfDestruct(slot);
	}

	// The game starts on the next frame: every player table tells it, for the clock of the match.
	uint32_t gameStartServerFrame = serverFrame + 1;
	if (!loading)
		SetGameStartServerFrame(gameStartServerFrame);

	Pathfinder::setAuthoritativeServer(TRUE);
	Pathfinder::setDeterministic(settings.deterministic);
	Pathfinder::setPathSearchMode(settings.pathSearch == "fast" ? Pathfinder::PATH_SEARCH_FAST
		: settings.pathSearch == "fast-local" ? Pathfinder::PATH_SEARCH_FAST_LOCAL : Pathfinder::PATH_SEARCH_CLASSIC);
	AuthorityLog("paths are found %s", settings.pathSearch == "classic" ? "as the game found them (pathSearch=classic)"
		: settings.pathSearch == "fast" ? "fast: the cell to go to first, then one search (pathSearch=fast)"
		: "fast, with the units only near the start of a search (pathSearch=fast-local)");
	AIGroup::setSquareSpots(settings.groupSpots == "square");
	PartitionManager::setSkipFriendProjectilePairs(settings.projectilePairs == "friends-pass");
	if (settings.projectilePairs == "friends-pass")
		AuthorityLog("two projectiles of one team that ignore the projectiles of friends are no pair of the partition (projectilePairs=friends-pass)");
	Pathfinder::setCellPathFollow(settings.pathFollow == "cell");
	if (settings.pathFollow == "cell")
		AuthorityLog("a unit keeps the verdicts of the lines of its path while they start and end in the same cells (pathFollow=cell)");
	Pathfinder::setSteadyBlockedCount(settings.blockedCount == "steady" || settings.blockedCount == "detour");
	Pathfinder::setBlockedDetour(settings.blockedCount == "detour");
	if (settings.blockedCount == "steady")
		AuthorityLog("a unit stopped by another keeps counting the frames it is blocked: units that cross go through after a "
			"second, and path again after two (blockedCount=steady)");
	else if (settings.blockedCount == "detour")
		AuthorityLog("a unit stopped by another keeps counting the frames it is blocked and goes around the units near it "
			"after half a second; units that cross go through after a second when it finds no way (blockedCount=detour)");
	AuthorityLog("a group told to attack-move goes %s", settings.groupSpots == "square"
		? "to a spot each, in a square around the place (groupSpots=square)" : "all to the place itself (groupSpots=point)");
	{
		// The model conditions of every object are read every frame as words of 64 bits, copied out
		// of the bitset when its memory has them in that order.
		ModelConditionFlags flags;
		flags.set(MODELCONDITION_FIRING_A);
		flags.set(MODELCONDITION_COUNT - 1);
		UnsignedInt64 copied[2];
		UnsignedInt64 bitByBit[2];
		flags.toUnsignedInt64s(copied, 2);
		flags.toUnsignedInt64sBitByBit(bitByBit, 2);
		AuthorityLog("model conditions are read %s", copied[0] == bitByBit[0] && copied[1] == bitByBit[1] ? "as words" : "BIT BY BIT, the words differ");
	}
	if (settings.deterministic)
		AuthorityLog("deterministic: paths by count of cells, the CRC of the world every %u logic frames", static_cast<unsigned>(settings.crcEvery));
#if RTS_ZEROHOUR && !RETAIL_COMPATIBLE_CRC
	AI::setPrioritySearch(settings.prioritySearch != "full", settings.prioritySearch == "check");
	if (settings.prioritySearch != "bounded")
		AuthorityLog("hunting units weigh their targets with the %s search", settings.prioritySearch == "full" ? "full" : "checked");
	StealthUpdate::setBoundedWake(settings.stealthWake != "full", settings.stealthWake == "check");
	if (settings.stealthWake != "bounded")
		AuthorityLog("revealed units wake the enemies that see them with the %s scan", settings.stealthWake == "full" ? "full" : "checked");
#endif
#if RTS_ZEROHOUR
	Player::setCensusMode(settings.census == "off" ? Player::CENSUS_OFF : settings.census == "check" ? Player::CENSUS_CHECK : Player::CENSUS_ON);
	if (settings.census != "on")
		AuthorityLog("players count their objects by template %s", settings.census == "off" ? "through their teams" : "by census, checked against their teams");
	ScriptEngine::setScriptIndexMode(settings.scriptIndex == "off" ? ScriptEngine::SCRIPT_INDEX_OFF
		: settings.scriptIndex == "check" ? ScriptEngine::SCRIPT_INDEX_CHECK : ScriptEngine::SCRIPT_INDEX_ON);
	if (settings.scriptIndex != "on")
		AuthorityLog("scripts are found by name %s", settings.scriptIndex == "off" ? "through the lists" : "by index, checked against the lists");
#endif
	const AsciiString gameOptions(settings.gameOptions.c_str());
	// TheSuperHackers @feature tedovichka 28/12/2026 A server that the loader of the playback forked goes on from a key of the
	// replay, a saved game of its match, with the frames of the server counted on from it.
	if (playback.isOpen() && playback.forkLoader())
	{
		loading = true;
		settings.loadGame = playback.getKeyPath();
		uint32_t savedLogicFrame = 0;
		uint32_t savedServerFrames = 0;
		if (!ServerSaves::readFrames(settings.loadGame, savedLogicFrame, savedServerFrames))
			playback.keyFailed();
		serverFrame = std::max(serverFrame, savedServerFrames);
	}
	if (playback.isOpen() ? !playback.start() : !TheRecorder->startLiveGame(gameOptions, &commandSource))
	{
		AuthorityLog(playback.isOpen() ? "the replay does not start" : "the game options are not valid");
		status.write("abandoned", server, settings.joinTokens, inGame, std::vector<bool>(MAX_SLOTS, false), 0);
		server.disconnectAll(DISCONNECT_GAME_OVER);
		return 1;
	}
	// TheSuperHackers @feature tedovichka 21/12/2026 A saved game goes on from where it was saved: the live game of its options
	// without the new game of them, which the save brings, then the world of the save (ServerSaves.h).
	std::vector<Int> lateSlots;
	UnsignedInt loadedFrame = 0;
	std::map<int, std::vector<InterestManager::KnownStructure> > loadedKnowledge;
	if (loading)
	{
		TheCommandList->reset();
		TheGameLogic->prepareNewGame(GAME_REPLAY, DIFFICULTY_NORMAL, 0);
		ServerSaves::Header header;
		std::string error;
		std::string notes;
		const uint64_t loadStart = steadyMicroseconds();
		if (!ServerSaves::load(settings.loadGame, header, error, notes))
		{
			AuthorityLog("cannot go on from the saved game: %s", error.c_str());
			if (playback.isOpen())
				playback.keyFailed();
			status.write("abandoned", server, settings.joinTokens, inGame, std::vector<bool>(MAX_SLOTS, false), 0);
			server.disconnectAll(DISCONNECT_GAME_OVER);
			return 1;
		}
		loadedFrame = TheGameLogic->getFrame();
		AuthorityLog("loaded the saved game \"%s\" of logic frame %u in %.0f ms", settings.loadGame.c_str(), static_cast<unsigned>(loadedFrame),
			static_cast<double>(steadyMicroseconds() - loadStart) / 1000.0);
		if (!notes.empty())
			AuthorityLog("the load could not put back: %s", notes.c_str());
		if (header.gameOptions != settings.gameOptions)
			AuthorityLog("the saved game started with other game options than this config's: \"%s\"", header.gameOptions.c_str());
		if (header.settings != logicSettingsOf(settings))
			AuthorityLog("the saved game ran with other settings of the logic: %s", header.settings.c_str());
		if (!readKnownStructures(header.server, loadedKnowledge))
			AuthorityLog("the saved game has broken views, the players know only what they see");
		if (settings.deterministic || settings.crcLog)
		{
			AuthorityLog("crc of the loaded game at logic frame %u: %08x", static_cast<unsigned>(loadedFrame),
				static_cast<unsigned>(TheGameLogic->getCRC(CRC_RECALC)));
			// For det4-save: the CRC of every object and the parts of the loaded world, as crcObjectsFrame gives those of the game.
			if (settings.crcObjectsFrame == loadedFrame)
				LogObjectCRCs(s_configPath, settings.crcDumpObject);
		}
		// TheSuperHackers @bugfix tedovichka 29/12/2026 A game whose room shows the whole map, saved before the switch of the
		// border by a script kept it shown (ScriptActions::doBorderSwitch): it is shown again.
		if (TheGameInfo != nullptr && TheGameInfo->getVision() == GameInfo::VISION_ALL && TheTerrainLogic->getActiveBoundary() != 0)
		{
			for (Int slot = 0; slot < MAX_SLOTS; ++slot)
			{
				const Player* player = playerOfSlot(slot);
				if (player != nullptr && !ThePartitionManager->isWholeMapShown(player->getPlayerIndex()))
					ThePartitionManager->revealMapForPlayerPermanently(player->getPlayerIndex());
			}
		}
		// The clock of the match goes on from the time of the save.
		const uint32_t elapsed = std::min(header.elapsedServerFrames, serverFrame + 1);
		gameStartServerFrame = serverFrame + 1 - elapsed;
		SetGameStartServerFrame(gameStartServerFrame);
		if (!playback.isOpen())
			status.setLoadedFrame(loadedFrame);
		else if (!playback.startedFromKey())
			playback.keyFailed();
		// The players of the save who are not here yet, and not out of the game: the game waits for them.
		for (Int slot = 0; slot < MAX_SLOTS; ++slot)
		{
			if (settings.joinTokens[static_cast<size_t>(slot)] == 0 || inGame[static_cast<size_t>(slot)] || isDefeated(slot))
				continue;
			inGame[static_cast<size_t>(slot)] = true;
			lateSlots.push_back(slot);
		}
	}
	// The frames of the snapshots count from the start of the wait for the players, the logic frames
	// from here: the client trace of the test turns one into the other with this number.
	AuthorityLog("game started with %d of %d players at server frame %u", connectedPlayers(server), expectedPlayers,
		static_cast<unsigned>(serverFrame));
	// The sounds of its scripts are not sent: they are for nobody who plays (see recordAudioEvent()).
	if (Player* local = ThePlayerList->getLocalPlayer())
		AuthorityLog("the local player of the server is %ls, player %d", local->getPlayerDisplayName().str(), local->getPlayerIndex());
	// TheSuperHackers @feature tedovichka 01/11/2026 The replay of the game, for the test that compares
	// the client of the server with the normal game of the same game, see ClientTrace.h.
	// A game that goes on from a save has the replay of its start beside it, which a new replay must not overwrite.
	if (settings.replay && loading)
		AuthorityLog("no replay of a game that goes on from a save: the replay of its start stays as it was");
	// A replay that plays is no game of its own: it writes none.
	if (settings.replay && !loading && !playback.isOpen())
	{
		const std::string replayPath = s_configPath + ".rep";
		if (TheRecorder->startLiveRecording(AsciiString(replayPath.c_str())))
			AuthorityLog("writing the replay of the game to \"%s\"", replayPath.c_str());
		else
			AuthorityLog("cannot write the replay of the game to \"%s\"", replayPath.c_str());
		// What its playback needs beside it (ServerReplay.h).
		if (!ServerReplay::startNotes(replayPath, replayLogicSettings(settings)))
			AuthorityLog("cannot write the notes of the replay to \"%s.notes\"", replayPath.c_str());
	}

	SlotEventSender eventSender(server, spectators, broadcast.get());
	Bool scenarioDone = settings.scenario.empty() || loading;
	std::vector<ScenarioAttack> scenarioAttacks;
	s_recordingAudio = true;
	// Effects are not played on the server. They are sent to the clients, which play them.
	TheFXListRecorder = recordFX;
	TheLaserRecorder = recordLaser;
	TheLaserChangeRecorder = recordLaserChange;
	TheAttachedParticleRecorder = recordAttachedParticles;
	TheLogicParticleRecorder = recordLogicParticles;
	TheStealthRevealedRecorder = recordStealthRevealed;
	TheScorchRecorder = recordScorch;
	TheFoliageHitRecorder = GameRules::has(GameRules::SHOWS_MORE) ? recordFoliageHit : nullptr;
	TheMoneyTextRecorder = GameRules::has(GameRules::SHOWS_MORE) ? recordMoneyText : nullptr;
	TheSuperweaponHitRecorder = GameRules::has(GameRules::SHOWS_MORE) ? recordSuperweaponHit : nullptr;
	TheSpecialPowerLaunchRecorder = recordSpecialPowerLaunch;
	s_matchRecorder = MatchRecorder();
	TheObjectBuiltRecorder = recordObjectBuilt;
	// The decals that the logic draws on the ground are drawn by the clients of the players who see them.
	TheRadiusDecalStartRecorder = recordRadiusDecalStart;
	TheRadiusDecalChangeRecorder = recordRadiusDecalChange;

	// TheSuperHackers @refactor tedovichka 04/11/2026 The waits of the match for players who lost the connection, the
	// votes to wait for them or kick them, and the pauses the players ask for, by the frame (MatchWaits of NetAuthority,
	// which its unit tests run frame by frame).
	WaitTimes waitTimes;
	waitTimes.framesPerSecond = FRAMES_PER_SECOND;
	waitTimes.rejoinWindowSeconds = settings.rejoinWindowSeconds;
	waitTimes.voteWaitSeconds = settings.voteWaitSeconds;
	waitTimes.pauseSeconds = settings.pauseSeconds;
	waitTimes.soloPauseSeconds = settings.soloPauseSeconds;
	waitTimes.pauseRequestSeconds = settings.pauseRequestSeconds;
	ServerWaitsHost waitsHost(commandSource);
	MatchWaits waits(MAX_SLOTS, waitTimes, waitsHost);
	// TheSuperHackers @feature tedovichka 19/12/2026 One human against computer players: nobody else waits for his pause,
	// which does not end by itself (the clients count the humans of the game too, soloMatch of AuthoritativeClient).
	waits.setSolo(expectedPlayers == 1);
	if (waits.isSolo())
		AuthorityLog("a match of one human against computer players: his pause lasts until he goes on, at most %u s",
			static_cast<unsigned>(settings.soloPauseSeconds));
	for (size_t i = 0; i < lateSlots.size(); ++i)
		waits.onDisconnected(lateSlots[i], false, false, inGame);

	// TheSuperHackers @feature tedovichka 21/12/2026 The saves of the game: one autosave every autosaveSeconds of the game over
	// the one before, and the saves that the players ask for (and saveAtFrame for tests), between two frames.
	ServerSaves::setSavePathMap(settings.savePathMap);
	SaveWriter saves(saveFolder, settings.maxSaves);
	const UnsignedInt autosaveFrames = settings.autosaveSeconds * LOGICFRAMES_PER_SECOND;
	UnsignedInt nextAutosaveFrame = loadedFrame + autosaveFrames;
	// TheSuperHackers @feature tedovichka 28/12/2026 The autosaves that are the keys of a replay come sooner the more work the
	// logic has: from a key, a seek steps to any frame before the next one in KEY_STEP_MS or so.
	const double KEY_STEP_MS = 2500.0;
	const UnsignedInt MIN_KEY_SECONDS = 10;
	uint64_t keyLogicMicroseconds = 0;
	const auto keyIsDue = [&](UnsignedInt frame)
	{
		return static_cast<double>(keyLogicMicroseconds) >= KEY_STEP_MS * 1000.0
			&& frame + autosaveFrames >= nextAutosaveFrame + std::min(autosaveFrames, MIN_KEY_SECONDS * LOGICFRAMES_PER_SECOND);
	};
	Bool testSaveDone = settings.saveAtFrame == 0;
	Int saveAskedBy = -1;
	Int saveToldTo = -1;
	Bool saveAsked = FALSE;
	// TheSuperHackers @feature tedovichka 21/12/2026 Every player agreed to save and exit: the match ends as saved once its save is written.
	Bool savedExit = FALSE;
	uint32_t lastSaveAskFrame = 0;
	const uint32_t SAVE_ASK_SECONDS = 5;
	const UnsignedInt SOLO_SAVE_WORTH_SECONDS = 60;
	const std::string logicSettings = logicSettingsOf(settings);
	// TheSuperHackers @feature tedovichka 28/12/2026 The keys of the replay that the game writes, or that it plays (ServerReplay.h).
	std::string keyFolder;
#if defined(__linux__)
	if (playback.isOpen() ? settings.playbackKeys : settings.replayKeys && settings.replay && !loading && autosaveFrames != 0)
		keyFolder = ServerReplay::keyFolderOf(playback.isOpen() ? settings.playReplay : s_configPath + ".rep");
	if (!keyFolder.empty())
		CreateDirectory(keyFolder.c_str(), nullptr);
#endif
	const auto keyPathNow = [&keyFolder]()
	{
		const Int position = keyFolder.empty() ? -1 : TheRecorder->getNextOrderPosition();
		return position < 0 ? std::string() : keyFolder + "/" + ServerReplay::keyNameOf(TheGameLogic->getFrame(), position);
	};
	std::vector<MatchWaits::SlotFacts> slotFacts(MAX_SLOTS);
	ReplicatedPause sentPause;
	UnsignedInt commandsDuringPause = 0;
	Bool soloPauseRanOut = FALSE;

	uint32_t framesWithoutPlayers = 0;
	// How long the server works on a frame, to know how many games one core can run.
	uint64_t workTotalMicroseconds = 0;
	FramePartTimes parts;
	uint64_t workWorstMicroseconds = 0;
	// Slow logic updates in the last 10 seconds, and how many of them the log described.
	const UnsignedInt SLOW_FRAMES_LOGGED = 10;
	UnsignedInt slowFrames = 0;
	UnsignedInt slowFramesLogged = 0;
	TheGameLogic->setModuleTiming(settings.slowFrameModules);
	uint32_t workFrames = 0;
	bool viewsActive = false;
	std::vector<SyncStatistics> syncStatistics(static_cast<size_t>(server.getSlotCount()));
	Bool gameRunning = TRUE;
	// The views of the players and the snapshots of the clients split by player: the threads take
	// them while the main thread waits, and the game does not run meanwhile. Only a game of more than
	// eight players needs them: a server of two players crashed once in the tree of a snapshot sender,
	// with its memory spoiled, and until it is known by whom, the small games run on one thread.
	Int players = 0;
	for (size_t i = 0; i < settings.joinTokens.size(); ++i)
		players += settings.joinTokens[i] != 0 ? 1 : 0;
	// A playback forks its snapshots, which have only the thread that forks (ServerReplay.h): it has no others.
	WorkerPool workers(players > 8 && !playback.isOpen() ? static_cast<int>(settings.workerThreads) : 0);
	MainThreadWatch watch(settings.profileHz, s_configPath + ".profile.txt");
	// TheSuperHackers @feature tedovichka 03/11/2026 For bench-server of tools/battle-test: the times of every frame,
	// which the summaries give as averages only, for their percentiles. A line a frame of the game: the frame of the
	// server, the logic frame, the ms of the logic (-1 for a frame without a step of it) and of all the work.
	FILE* frameTimesFile = settings.frameTimes.empty() ? nullptr : std::fopen(settings.frameTimes.c_str(), "w");
	if (frameTimesFile != nullptr)
		std::fprintf(frameTimesFile, "# server frame, logic frame, logic ms, work ms; %d logic frames a second\n", static_cast<int>(LOGICFRAMES_PER_SECOND));
	double frameLogicMs = -1.0;
	while (gameRunning)
	{
		watch.beat(TheGameLogic->getFrame());
		const uint64_t workStart = steadyMicroseconds();
		frameLogicMs = -1.0;
		receiveAll(socket, server, latency, buffer);
		server.update(++serverFrame);

		logSyncReports(server, server.takeSyncReports(), syncStatistics);

		logRejects(server);

		// A match against computer players of less than a minute is not worth a save: its player starts it anew.
		waits.setSoloSaveWorth(TheGameLogic->isInGame() && TheGameLogic->getFrame() >= SOLO_SAVE_WORTH_SECONDS * LOGICFRAMES_PER_SECOND);

		const std::vector<Disconnection> departures = server.takeDisconnections();
		for (size_t i = 0; i < departures.size(); ++i)
		{
			const Int slot = departures[i].slot;
			if (slot >= MAX_SLOTS)
			{
				AuthorityLog("spectator %d left", slot - MAX_SLOTS);
				continue;
			}
			waits.onDisconnected(slot, departures[i].reason == DISCONNECT_REQUESTED, isDefeated(slot), inGame);
		}

		// Players who gave the match up in the lobby leave it as if on purpose: a surrender.
		if (serverFrame % FRAMES_PER_SECOND == 0)
		{
			const std::vector<LeavingSlot> leaving = takeLeavingSlots(s_configPath);
			for (size_t i = 0; i < leaving.size(); ++i)
			{
				if (leaving[i].save)
					waits.onLeftForAnother(leaving[i].slot, isDefeated(leaving[i].slot), inGame);
				else
					waits.onGaveUp(leaving[i].slot, inGame);
			}
		}

		// The votes about the players that the game waits for come with the commands, and go no further.
		std::vector<ServerCommand> commands = server.takeCommands();
		for (size_t i = 0; i < commands.size();)
		{
			EngineVote vote;
			Int target;
			if (!ReadVoteCommand(commands[i].command, vote, target))
			{
				++i;
				continue;
			}
			// TheSuperHackers @feature tedovichka 21/12/2026 A player who plays asks for a save, which comes between two frames:
			// one in SAVE_ASK_SECONDS at most.
			if (vote == VOTE_SAVE)
			{
				const Int slot = commands[i].slot;
				if (slot >= 0 && slot < MAX_SLOTS && inGame[static_cast<size_t>(slot)] && !isDefeated(slot) && !saveAsked
					&& (lastSaveAskFrame == 0 || serverFrame - lastSaveAskFrame >= SAVE_ASK_SECONDS * realSecond))
				{
					saveAsked = TRUE;
					saveAskedBy = slot;
					lastSaveAskFrame = serverFrame;
					AuthorityLog("slot %d asks for a save of the game", slot);
				}
				commands.erase(commands.begin() + static_cast<std::ptrdiff_t>(i));
				continue;
			}
			const MatchWaits::Vote kind = vote == VOTE_KICK ? MatchWaits::VOTE_KICK : vote == VOTE_WAIT ? MatchWaits::VOTE_WAIT
				: vote == VOTE_PAUSE ? MatchWaits::VOTE_PAUSE : vote == VOTE_SAVE_EXIT ? MatchWaits::VOTE_SAVE_EXIT : MatchWaits::VOTE_RESUME;
			const Bool aboutTheGame = vote == VOTE_PAUSE || vote == VOTE_RESUME || vote == VOTE_SAVE_EXIT;
			waits.onVote(commands[i].slot, kind, aboutTheGame ? -1 : slotOfPlayerIndex(target), inGame);
			commands.erase(commands.begin() + static_cast<std::ptrdiff_t>(i));
		}

		// What the server knows of each slot, for the waits of this frame.
		for (Int slot = 0; slot < MAX_SLOTS; ++slot)
		{
			MatchWaits::SlotFacts& facts = slotFacts[static_cast<size_t>(slot)];
			facts.connected = server.isConnected(slot);
			facts.lost = server.isLost(slot);
			facts.defeated = isDefeated(slot);
		}
		waits.update(slotFacts, server.getPlayerSlotCount(), inGame);
		// The pause of a solo match ran out: its player left the match (MatchWaits blew his base up), and the server ends
		// it as one that every player left: nobody is connected, and the game ends after its grace.
		if (waits.hasSoloPauseRunOut() && !soloPauseRanOut)
		{
			soloPauseRanOut = TRUE;
			AuthorityLog("the pause of the solo match ran out, the match ends");
			server.disconnectAll(DISCONNECT_GAME_OVER);
		}

		// What the players see of the waits: by the indices of the players, not the slots of the server.
		ReplicatedPause pause;
		for (const MatchWaits::Waiting& waited : waits.getWaiting())
		{
			const Player* player = playerOfSlot(waited.slot);
			if (player == nullptr || player->getPlayerIndex() < 0 || player->getPlayerIndex() >= 64)
				continue;
			ReplicatedPause::Waiting waiting;
			waiting.playerIndex = player->getPlayerIndex();
			waiting.secondsLeft = (waited.framesLeft + FRAMES_PER_SECOND - 1) / FRAMES_PER_SECOND;
			for (Int voter : waited.kickVoters)
				waiting.kickVoters |= playerMaskOfSlot(voter);
			for (Int voter : waited.waitVoters)
				waiting.waitVoters |= playerMaskOfSlot(voter);
			waiting.votesNeeded = waited.votesNeeded;
			waiting.waitNeeded = waited.waitNeeded;
			waiting.waitedSeconds = waited.waitedFrames / FRAMES_PER_SECOND;
			pause.waiting.push_back(waiting);
		}
		if (waits.getPauseRequestSlot() >= 0)
		{
			pause.requestedBy = playerIndexOfSlot(waits.getPauseRequestSlot());
			pause.requestSecondsLeft = (waits.getPauseRequestFramesLeft() + FRAMES_PER_SECOND - 1) / FRAMES_PER_SECOND;
			for (Int voter : waits.getPauseApprovals())
				pause.requestVoters |= playerMaskOfSlot(voter);
			pause.requestNeeded = waits.getPauseNeeded();
		}
		if (waits.getSaveExitRequestSlot() >= 0)
		{
			pause.saveExitBy = playerIndexOfSlot(waits.getSaveExitRequestSlot());
			pause.saveExitSecondsLeft = (waits.getSaveExitRequestFramesLeft() + FRAMES_PER_SECOND - 1) / FRAMES_PER_SECOND;
			for (Int voter : waits.getSaveExitApprovals())
				pause.saveExitVoters |= playerMaskOfSlot(voter);
			pause.saveExitNeeded = static_cast<UnsignedInt>(waits.getVoters().size());
		}
		if (waits.getAgreedPauseFramesLeft() > 0)
		{
			pause.pausedBy = playerIndexOfSlot(waits.getPausedBySlot());
			pause.pauseSecondsLeft = (waits.getAgreedPauseFramesLeft() + FRAMES_PER_SECOND - 1) / FRAMES_PER_SECOND;
			for (Int voter : waits.getResumeVotes())
				pause.resumeVoters |= playerMaskOfSlot(voter);
			pause.resumeNeeded = static_cast<UnsignedInt>(waits.getVoters().size());
		}

		const Bool paused = pause.isPaused();
		if (pause != sentPause)
		{
			eventSender.sendPause(pause);
			if (paused && !sentPause.isPaused())
				AuthorityLog("the game is paused, waiting for %u players%s", static_cast<unsigned>(pause.waiting.size()),
					pause.pauseSecondsLeft > 0 ? ", for a pause the players agreed to" : "");
			else if (!paused && sentPause.isPaused())
				AuthorityLog("the game goes on");
			sentPause = pause;
		}

		Bool frameRecorded = FALSE;
		// A player who left the game or was defeated gives no more orders.
		for (size_t i = 0; i < commands.size();)
		{
			const Int slot = commands[i].slot;
			if (slot < 0 || slot >= MAX_SLOTS || !inGame[static_cast<size_t>(slot)] || isDefeated(slot))
				commands.erase(commands.begin() + static_cast<std::ptrdiff_t>(i));
			else
				++i;
		}
		// What the world is now: the states of the objects with their tracks, and on the frames of the snapshots
		// the views of the players.
		const auto lookAtTheWorld = [&]()
		{
			CollectReplicatedEntities(entities, &workers);
			// Every view, the spectators and the broadcast get the tracks of the motion, not where the
			// objects are: a unit that keeps to its track keeps its state from frame to frame.
			// TheSuperHackers @bugfix tedovichka 03/11/2026 The tracks count the frames of the server, which
			// the snapshots of the players carry and their clients play. They counted the frames of the
			// logic, fewer by the frames the server waited for the players and those of the pauses: the
			// clients drew whatever moved as far ahead on its track, and jumped at every new track, like
			// a Dragon Tank whose turret sweeps as it puts up a wall of fire.
			// TheSuperHackers @feature tedovichka 22/12/2026 A playback steps the logic more than once a frame when it plays
			// faster, and jumps when it seeks: its tracks count the frames of the logic.
			if (settings.motionTracks)
				motion.trackAll(playback.isOpen() ? TheGameLogic->getFrame() : serverFrame, entities, &workers);
			parts.stop(FramePartTimes::ENTITIES);
			oracle.prepareFrame();
			// The defeated see their allies and nothing else: the game opened the map for them.
			UnsignedInt64 blind = 0;
			for (Int slot = 0; slot < MAX_SLOTS; ++slot)
			{
				const Player* player = isDefeated(slot) ? playerOfSlot(slot) : nullptr;
				if (player != nullptr && player->getPlayerIndex() < 64)
					blind |= 1ull << player->getPlayerIndex();
			}
			oracle.setBlindPlayers(blind);
			// Only the snapshots need the views of the players.
			if (server.isSnapshotFrame(serverFrame))
			{
				interest.update(entities, oracle, &workers);
				if (viewTrace != nullptr && TheGameLogic->getFrame() >= settings.testTraceFrom)
					viewTrace->record(interest, serverFrame);
			}
			parts.stop(FramePartTimes::VIEWS);
		};

		// One update of the logic, traced on the frames of crcTraceFrom.
		const auto updateLogic = [&settings, &keyLogicMicroseconds]()
		{
			const Bool traced = settings.crcTraceFrames > 0 && TheGameLogic->isInGame() && TheGameLogic->getFrame() >= settings.crcTraceFrom
				&& TheGameLogic->getFrame() < settings.crcTraceFrom + settings.crcTraceFrames;
			if (traced)
			{
				if (s_logicTrace == nullptr)
				{
					s_logicTrace = std::fopen((s_configPath + ".events.txt").c_str(), "w");
					traceSleepyOrder(s_configPath, TheGameLogic->getFrame());
				}
				TheLogicTrace = traceLogic;
			}
			const uint64_t updateStart = steadyMicroseconds();
			TheGameLogic->UPDATE();
			if (TheGameLogic->isInGame() && !TheGameLogic->isInShellGame())
				s_matchRecorder.update(TheGameLogic->getFrame(), TheVictoryConditions->getEndFrame());
			keyLogicMicroseconds += steadyMicroseconds() - updateStart;
			if (traced)
			{
				TheLogicTrace = nullptr;
				if (s_logicTrace != nullptr)
					std::fflush(s_logicTrace);
				traceFrameCRCs(s_configPath);
			}
		};

		// The game waits for the key, as nobody plays it. A fork writes it, as the autosave of a match: the world does not go
		// on as it would have in the process that wrote it.
		const auto writePlaybackKeyIfDue = [&]()
		{
			const UnsignedInt frame = TheGameLogic->getFrame();
			std::string why;
			if (keyFolder.empty() || !playback.isOpen() || !TheGameLogic->isInGame() || autosaveFrames == 0 || (frame < nextAutosaveFrame && !keyIsDue(frame))
				|| TheVictoryConditions->getEndFrame() != 0 || !ServerSaves::canSave(why))
				return;
			nextAutosaveFrame = frame + autosaveFrames;
			keyLogicMicroseconds = 0;
			const std::string path = keyPathNow();
			if (path.empty())
				return;
			ServerSaves::Header header;
			header.logicFrame = frame;
			header.elapsedServerFrames = frame;
			header.gameOptions = settings.gameOptions;
			header.settings = logicSettings;
#if defined(__linux__)
			std::fflush(nullptr);
			const pid_t pid = fork();
			if (pid == 0)
			{
				std::string error;
				uint64_t bytes = 0;
				const bool ok = ServerSaves::write(path, header, error, bytes);
				if (!ok)
					std::fprintf(stderr, "no key of logic frame %u: %s\n", static_cast<unsigned>(frame), error.c_str());
				_exit(ok ? 0 : 1);
			}
			int status = 0;
			if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
				AuthorityLog("no key of logic frame %u", static_cast<unsigned>(frame));
#endif
		};

		// A replay stands at its start until a spectator watches it, and while he pauses it or it seeks a moment ahead; it
		// steps the logic more than once in a frame when he plays it faster (ServerReplay.h).
		const auto playbackStep = [&](bool keepState)
		{
			updateLogic();
			if ((settings.deterministic || settings.crcLog) && TheGameLogic->isInGame() && TheGameLogic->getFrame() % settings.crcEvery == 0)
				AuthorityLog("crc of logic frame %u: %08x", static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(TheGameLogic->getCRC(CRC_RECALC)));
			// TheSuperHackers @feature tedovichka 22/12/2026 The CRC of every object on crcObjectsFrame, as the match logs it: where
			// a playback goes otherwise than its match, or than another playback of it, it shows which object went first.
			if ((settings.deterministic || settings.crcLog) && settings.crcObjectsFrame != 0 && TheGameLogic->isInGame()
				&& TheGameLogic->getFrame() == settings.crcObjectsFrame)
				LogObjectCRCs(s_configPath, settings.crcDumpObject);
			if ((settings.deterministic || settings.crcLog) && settings.crcObjectsEvery > 0 && TheGameLogic->isInGame()
				&& TheGameLogic->getFrame() % settings.crcObjectsEvery == 0)
				LogObjectStates(s_configPath);
			if (!TheGameLogic->isInGame())
				return;
			// TheSuperHackers @bugfix tedovichka 22/12/2026 The tracks of the motion go on from every frame they saw: the
			// ring of the last ones, where an object strayed, the rates of its old track. They see every step, as they saw
			// every frame of the match; otherwise the view of the broadcast after a faster stretch or a seek is not the
			// match's, though the world is, until every object took a new track.
			// TheSuperHackers @performance tedovichka 28/12/2026 A seek has them see only the last seconds before the frame it
			// goes to: they took a fifth of its time, and one that starts at a key has none of before it either.
			if (settings.motionTracks)
			{
				if (playback.isNearShown())
				{
					CollectReplicatedEntities(entities, &workers);
					motion.trackAll(TheGameLogic->getFrame(), entities, &workers);
				}
				else
				{
					motion.forgetOthers(TheGameLogic->getFrame());
				}
			}
			oracle.prepareFrame();
			eventSender.sendFrameEvents(oracle);
			if (broadcast != nullptr)
				broadcast->dropEvents(keepState);
			writePlaybackKeyIfDue();
		};
		const Bool waitingForSpectator = playback.isHeld(s_configPath, serverFrame, FRAMES_PER_SECOND);
		const Bool held = waitingForSpectator || (playback.isOpen() && !playback.advance(s_configPath, serverFrame, playbackStep));
		for (size_t i = 0; i < commands.size(); ++i)
		{
			if (commands[i].command.type == GameMessage::MSG_SELF_DESTRUCT)
				eventSender.askScore(commands[i].slot);
		}
		if (paused || held)
		{
			// A frozen world takes no orders, but a surrender: it comes once the game goes on.
			for (size_t i = 0; i < commands.size(); ++i)
			{
				if (commands[i].command.type == GameMessage::MSG_SELF_DESTRUCT)
					commandSource.addCommand(commands[i].slot, commands[i].command);
				else
					++commandsDuringPause;
			}
			// The frames of the server go on, and the clients play the tracks at them: with the tracks of before
			// the pause whatever moved would go on along its track until the game goes on, and jump back. The
			// tracker sees it stand. The spectators and the broadcast count the frames of the game, which stand.
			if (TheGameLogic->isInGame() && viewsActive && !playback.isOpen())
			{
				parts.start();
				lookAtTheWorld();
			}
		}
		else
		{
			for (size_t i = 0; i < commands.size(); ++i)
				commandSource.addCommand(commands[i].slot, commands[i].command);

			// The recorder hands the commands to the logic during this update.
			parts.start();
			const uint64_t logicStart = steadyMicroseconds();
			updateLogic();
			parts.stop(FramePartTimes::LOGIC);
			const double logicMs = static_cast<double>(steadyMicroseconds() - logicStart) / 1000.0;
			frameLogicMs = logicMs;
			if (logicMs >= settings.slowFrameMs && TheGameLogic->isInGame() && TheGameLogic->getFrame() > 1)
			{
				++slowFrames;
				if (slowFramesLogged < SLOW_FRAMES_LOGGED)
				{
					++slowFramesLogged;
					LogSlowFrame(logicMs);
				}
			}
			// The same game built twice must have the same world: the CRC that multiplayer games
			// compare to find a desync. Tests compare it between builds.
			// A match and the playback of its replay log the same CRCs with crcLog.
			if ((settings.deterministic || settings.crcLog) && TheGameLogic->isInGame() && TheGameLogic->getFrame() % settings.crcEvery == 0)
				AuthorityLog("crc of logic frame %u: %08x", static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(TheGameLogic->getCRC(CRC_RECALC)));
			if ((settings.deterministic || settings.crcLog) && settings.crcObjectsFrame != 0 && TheGameLogic->isInGame()
				&& TheGameLogic->getFrame() == settings.crcObjectsFrame)
				LogObjectCRCs(s_configPath, settings.crcDumpObject);
			if ((settings.deterministic || settings.crcLog) && settings.crcObjectsEvery > 0 && TheGameLogic->isInGame()
				&& TheGameLogic->getFrame() % settings.crcObjectsEvery == 0)
				LogObjectStates(s_configPath);
			if (settings.deterministic && settings.crcDumpObject != 0 && TheGameLogic->isInGame()
				&& TheGameLogic->getFrame() + 1 >= settings.crcObjectsFrame && TheGameLogic->getFrame() <= settings.crcObjectsFrame)
				SaveObject(s_configPath, settings.crcDumpObject);

			if (TheGameLogic->isInGame())
			{
				if (!viewsActive)
				{
					viewsActive = activateClientPlayers(interest, settings);
					// TheSuperHackers @feature tedovichka 21/12/2026 The players of a loaded game know what they knew of the
					// structures when it was saved.
					if (viewsActive)
					{
						for (std::map<int, std::vector<InterestManager::KnownStructure> >::iterator it = loadedKnowledge.begin();
							it != loadedKnowledge.end(); ++it)
						{
							if (interest.isPlayerActive(it->first))
								interest.setKnownStructures(it->first, it->second);
						}
						loadedKnowledge.clear();
					}
				}
				// A second into the game: the teams of the players have their owners only after the first frames,
				// and the objects made before went to the neutral player, which left the player with nothing.
				if (viewsActive && !scenarioDone && TheGameLogic->getFrame() >= LOGICFRAMES_PER_SECOND)
				{
					applyScenario(settings.scenario, settings.scenarioSlot, scenarioAttacks);
					scenarioDone = true;
				}
				for (size_t i = 0; i < scenarioAttacks.size();)
				{
					ScenarioAttack& attack = scenarioAttacks[i];
					if (TheGameLogic->getFrame() < attack.frame)
					{
						++i;
						continue;
					}
					if (attack.kind == ScenarioAttack::POPUP)
					{
						runScenarioPopup(attack);
						scenarioAttacks.erase(scenarioAttacks.begin() + static_cast<std::ptrdiff_t>(i));
						continue;
					}
					if (attack.kind == ScenarioAttack::SHROUD)
					{
						const Player* player = playerOfSlot(attack.slot);
						if (player != nullptr)
							ThePartitionManager->shroudMapForPlayer(player->getPlayerIndex());
						AuthorityLog("the scenario shrouds the map for slot %d", attack.slot);
						scenarioAttacks.erase(scenarioAttacks.begin() + static_cast<std::ptrdiff_t>(i));
						continue;
					}
					if (attack.kind == ScenarioAttack::STRIKE)
					{
						strikeGroup(attack);
						++i;
						continue;
					}
					if (attack.kind == ScenarioAttack::CHARGE)
					{
						chargePowers(playerOfSlot(attack.slot));
						if (attack.every == 0)
						{
							scenarioAttacks.erase(scenarioAttacks.begin() + static_cast<std::ptrdiff_t>(i));
							continue;
						}
						attack.frame += attack.every;
						++i;
						continue;
					}
					if (attack.kind != ScenarioAttack::ATTACK_MOVE)
					{
						orderTestMove(commandSource, attack);
						scenarioAttacks.erase(scenarioAttacks.begin() + static_cast<std::ptrdiff_t>(i));
						continue;
					}
					Int guarding = 0;
					const Int units = orderAttackMove(commandSource, attack.slot, middleOfStarts(), attack.guardAircraft, guarding);
					if (attack.guardAircraft)
						AuthorityLog("slot %d: %d units ordered to attack-move, %d aircraft to guard the middle", attack.slot, units - guarding, guarding);
					else
						AuthorityLog("slot %d: %d units ordered to attack-move", attack.slot, units);
					if (attack.every == 0)
					{
						scenarioAttacks.erase(scenarioAttacks.begin() + static_cast<std::ptrdiff_t>(i));
						continue;
					}
					attack.frame += attack.every;
					++i;
				}
				// The jets of the melee keep their ammo, once a second, and its idle ground units far from the middle go on
				// every 5 seconds; every 10 seconds the log tells how many fly and how many were sent on.
				if (s_meleeRuns && TheGameLogic->getFrame() % LOGICFRAMES_PER_SECOND == 0)
				{
					static Int rearmed = 0;
					static Int sentOn = 0;
					rearmed += rearmMeleeAircraft();
					if (TheGameLogic->getFrame() % (5 * LOGICFRAMES_PER_SECOND) == 0)
						sentOn += sendIdleMeleeUnitsOn();
					if (TheGameLogic->getFrame() % (10 * LOGICFRAMES_PER_SECOND) == 0)
					{
						Int flying = 0;
						Int standing = 0;
						Int deadInTheAir = 0;
						countMeleeAircraft(flying, standing, deadInTheAir);
						AuthorityLog("melee: %d aircraft in the air, %d on the ground, %d dead in the air, %d jets rearmed and %d idle ground units sent on in the last 10 s",
							flying, standing, deadInTheAir, rearmed, sentOn);
						rearmed = 0;
						sentOn = 0;
					}
				}
				watchScenarioStructures();
				reportTestMoves();
				if (!settings.moveTrace.empty() && TheGameLogic->getFrame() % settings.moveTraceEvery == 0)
					traceMoves(settings.moveTrace);
				if (!settings.shroudTrace.empty() && TheGameLogic->getFrame() % 5 == 0)
					traceShroud(settings.shroudTrace, settings.scenarioSlot);
				static UnsignedInt overlapFrame = 0;
				if (settings.overlapStats && TheGameLogic->getFrame() % LOGICFRAMES_PER_SECOND == 0 && TheGameLogic->getFrame() != overlapFrame)
				{
					overlapFrame = TheGameLogic->getFrame();
					countVehicleOverlaps(s_vehicleOverlaps);
					if (overlapFrame % (10 * LOGICFRAMES_PER_SECOND) == 0)
					{
						AuthorityLog("overlap: %u pairs of ground vehicles within half their radii and %u within a quarter, over %u samples of %.1f vehicles on average",
							s_vehicleOverlaps.half, s_vehicleOverlaps.quarter, s_vehicleOverlaps.samples,
							s_vehicleOverlaps.samples > 0 ? static_cast<double>(s_vehicleOverlaps.vehicles) / s_vehicleOverlaps.samples : 0.0);
						s_vehicleOverlaps = VehicleOverlaps();
					}
				}
				lookAtTheWorld();
				// What the clients would learn must not change either.
				if (settings.deterministic && viewsActive && TheGameLogic->getFrame() % settings.crcEvery == 0)
				{
					AuthorityLog("views of logic frame %u: %08x", static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(interest.hashViews()));
					if (settings.viewsCheck)
					{
						UnsignedInt64 answers, differ;
						oracle.takeCheck(answers, differ);
						AuthorityLog("views check of logic frame %u: %llu answers, %llu differ", static_cast<unsigned>(TheGameLogic->getFrame()),
							static_cast<unsigned long long>(answers), static_cast<unsigned long long>(differ));
					}
					parts.start(); // The hash is no part of the frame.
				}
				// The spectators of this server play its frames, as the players do: their tracks count them too.
				spectators.recordFrame(TheGameLogic->getFrame(), serverFrame, entities);
				// The broadcast counts the frames of the game: so do its tracks.
				if (settings.motionTracks && broadcast != nullptr)
				{
					const uint32_t lead = playback.isOpen() ? 0 : serverFrame - TheGameLogic->getFrame();
					for (size_t i = 0; i < entities.size(); ++i)
						entities[i].state.motionFrame -= lead;
				}
				parts.stop(FramePartTimes::SPECTATORS);
				eventSender.sendFrameEvents(oracle);
				parts.stop(FramePartTimes::EVENTS);
				frameRecorded = TRUE;
			}
		}
		parts.start();
		spectators.send(TheGameLogic->getFrame(), serverFrame);
		server.setTime(steadyMilliseconds());
		server.sendSnapshots(serverFrame, views, &workers);
		parts.stop(FramePartTimes::SNAPSHOTS);
		if (broadcast != nullptr)
		{
			std::vector<uint8_t> playbackEvent;
			if (playback.isOpen())
				playback.writeStateEvent(playbackEvent);
			if (playback.isOpen() && playback.takeStateChanged())
				broadcast->recordEvent(playbackEvent);
			// TheSuperHackers @bugfix tedovichka 22/12/2026 A seek ahead dropped the events of its steps, the changes of the state
			// with them, and the keyframe after it carries the state with the sequence of the frame before it: a spectator who
			// watches already gets that frame, and the relay gives him no keyframe but the one he started from. So he never heard
			// of what changed during the seek, as the end of the game: the frame after a seek carries the whole state too.
			const Bool keyframeAfterSeek = playback.takeKeyframeWanted();
			if (keyframeAfterSeek && !playback.isSeeking())
			{
				EventList state;
				eventSender.writeBroadcastState(state);
				for (size_t i = 0; i < state.size(); ++i)
					broadcast->recordEvent(state[i]);
			}
			broadcast->update(frameRecorded ? &entities : nullptr);
			if ((broadcast->wantsKeyframe() || keyframeAfterSeek) && !playback.isSeeking())
			{
				EventList state;
				eventSender.writeBroadcastState(state);
				if (playback.isOpen())
					state.push_back(playbackEvent);
				broadcast->sendKeyframe(state);
			}
			parts.stop(FramePartTimes::BROADCAST);
		}
		const uint64_t lateNow = steadyMilliseconds();
		latency.setTime(lateNow);
		server.setTime(lateNow);
		latency.update([&server](const NetAddress& sender, const uint8_t* data, size_t length) { server.onDatagram(sender, data, length); });

		// TheSuperHackers @feature tedovichka 21/12/2026 The saves, between two frames of the logic: a save that ended goes into the
		// status, then a save that is due starts, with the world as the frame left it.
		if (saves.poll(false))
			status.setSaves(saves.toJson());
		if (saveToldTo >= 0 && !saves.busy())
		{
			if (saves.lastSucceeded())
				eventSender.sendGameSaved(saveToldTo);
			saveToldTo = -1;
		}
		// A test game, which runs faster than its saves are written, waits for the save before: its saves are of the frames
		// it names, which det4-save compares. A game with players goes on, and its next save comes once the one before is written.
		if (saves.busy() && settings.testFrames > 0 && TheGameLogic->isInGame())
		{
			const UnsignedInt frame = TheGameLogic->getFrame();
			if (((!testSaveDone && frame >= settings.saveAtFrame) || (autosaveFrames != 0 && frame >= nextAutosaveFrame)) && saves.poll(true))
				status.setSaves(saves.toJson());
		}
		// The save and exit that every player agreed to: the save that runs comes first.
		const Bool saveExit = waits.getSaveExitAgreedBy() >= 0 && !savedExit;
		if (saveExit && saves.busy() && saves.poll(true))
			status.setSaves(saves.toJson());
		// A replay that plays saves nothing: it is the game of a match that ended.
		if (TheGameLogic->isInGame() && TheVictoryConditions->getEndFrame() == 0 && !saves.busy() && !playback.isOpen())
		{
			const UnsignedInt frame = TheGameLogic->getFrame();
			const Bool testSave = !testSaveDone && frame >= settings.saveAtFrame;
			const Bool autosave = autosaveFrames != 0 && (frame >= nextAutosaveFrame || (!keyFolder.empty() && keyIsDue(frame)));
			std::string why;
			if ((saveAsked || testSave || autosave || saveExit) && ServerSaves::canSave(why))
			{
				ServerSaves::Header header;
				header.logicFrame = frame;
				header.elapsedServerFrames = serverFrame + 1 - gameStartServerFrame;
				header.gameOptions = settings.gameOptions;
				header.settings = logicSettings;
				header.server = knownStructuresOf(interest);
				std::vector<Int> defeated;
				for (Int slot = 0; slot < MAX_SLOTS; ++slot)
				{
					if (settings.joinTokens[static_cast<size_t>(slot)] != 0 && isDefeated(slot))
						defeated.push_back(slot);
				}
				const Bool manual = saveAsked || testSave || saveExit;
				char name[32];
				if (manual)
					std::snprintf(name, sizeof(name), "save-%u", static_cast<unsigned>(frame));
				else
					std::snprintf(name, sizeof(name), "autosave");
				saves.start(name, manual ? "manual" : "auto", saveExit ? waits.getSaveExitAgreedBy() : manual ? saveAskedBy : -1, defeated, header,
					manual ? std::string() : keyPathNow());
				if (saveExit)
				{
					// The match ends as saved once the save is written: nobody wins or loses. A save that fails ends nothing.
					saves.poll(true);
					status.setSaves(saves.toJson());
					if (saves.lastSucceeded())
					{
						savedExit = TRUE;
						status.setSavedExit(name);
						AuthorityLog("the match ends as saved in %s", name);
						gameRunning = FALSE;
					}
					else
					{
						AuthorityLog("the save to exit could not be written, the match goes on");
						waits.saveExitFailed();
					}
				}
				else if (saveAsked)
				{
					saveToldTo = saveAskedBy;
					saveAsked = FALSE;
					saveAskedBy = -1;
				}
				else if (testSave)
					testSaveDone = TRUE;
				else
				{
					nextAutosaveFrame = frame + autosaveFrames;
					keyLogicMicroseconds = 0;
				}
				if (saves.poll(false))
					status.setSaves(saves.toJson());
			}
		}

		if (playback.isOpen())
		{
			// A replay plays to its end, or ends when nobody came to watch it.
			if (playback.hasEnded())
			{
				AuthorityLog("the replay ended at logic frame %u", static_cast<unsigned>(TheGameLogic->getFrame()));
				gameRunning = FALSE;
			}
			else if (playback.getHeldFrames() >= waitFrames)
			{
				AuthorityLog("nobody watched the replay");
				gameRunning = FALSE;
			}
		}
		else if (settings.testFrames > 0)
		{
			if (TheGameLogic->getFrame() >= settings.testFrames)
				gameRunning = FALSE;
			// The spectator of a benchmark went: nobody measures it any more.
			if (settings.waitForSpectators > 0 && connectedSpectators(server) > 0)
				framesWithoutPlayers = 0;
			else if (settings.waitForSpectators > 0 && ++framesWithoutPlayers > GRACE_FRAMES_AFTER_EVERYONE_LEFT)
				gameRunning = FALSE;
		}
		else if (connectedPlayers(server) == 0 && !paused)
		{
			if (++framesWithoutPlayers > GRACE_FRAMES_AFTER_EVERYONE_LEFT)
				gameRunning = FALSE;
		}
		else
		{
			framesWithoutPlayers = 0;
		}

		if (TheGameEngine->getQuitting())
			gameRunning = FALSE;

		const uint64_t work = steadyMicroseconds() - workStart;
		if (settings.testFrames > 0 && TheGameLogic->isInGame())
			status.addFrame(frameLogicMs, static_cast<double>(work) / 1000.0);
		if (TheGameLogic->isInGame())
			status.countFrame(static_cast<double>(work) / 1000.0);
		if (frameTimesFile != nullptr && TheGameLogic->isInGame())
			std::fprintf(frameTimesFile, "%u %u %.3f %.3f\n", static_cast<unsigned>(serverFrame), static_cast<unsigned>(TheGameLogic->getFrame()),
				frameLogicMs, static_cast<double>(work) / 1000.0);
		if (frameTimesFile != nullptr && serverFrame % FRAMES_PER_SECOND == 0)
			std::fflush(frameTimesFile);
		workTotalMicroseconds += work;
		++workFrames;
		if (work > workWorstMicroseconds)
			workWorstMicroseconds = work;

		if (serverFrame % FRAMES_PER_SECOND == 0)
		{
			std::vector<bool> waiting(MAX_SLOTS, false);
			UnsignedInt secondsLeft = 0;
			for (size_t i = 0; i < pause.waiting.size(); ++i)
			{
				const Int slot = slotOfPlayerIndex(pause.waiting[i].playerIndex);
				if (slot >= 0)
					waiting[static_cast<size_t>(slot)] = true;
				secondsLeft = std::max(secondsLeft, pause.waiting[i].secondsLeft);
			}
			// The world goes on when the last of the pauses ends, for players and the one the players agreed to. The player
			// of a solo match who is away during its pause may come back while it lasts: the lobby offers him that long.
			secondsLeft = std::max(secondsLeft, pause.pauseSecondsLeft);
			if (playback.isOpen())
				status.setPlayback(playback.statusJson());
			status.write(paused ? "paused" : waitingForSpectator ? "waiting" : "running", server, settings.joinTokens, inGame, waiting, secondsLeft);
		}

		if (serverFrame % (FRAMES_PER_SECOND * 10) == 0)
		{
			AuthorityLog("logic frame %u, %d of %d players connected, %u objects, %u sounds and %u effects recorded, %u events sent, %u private updates, %u commands dropped during pauses",
				static_cast<unsigned>(TheGameLogic->getFrame()), connectedPlayers(server), expectedPlayers,
				static_cast<unsigned>(entities.size()), s_totalAudioRecorded, s_totalFXRecorded, s_totalEventsQueued, s_totalPrivateEventsQueued,
				commandsDuringPause);
			if (TheScriptEngine != nullptr)
				AuthorityLog("  scripts: %d of %d counters and %d of %d flags in use; %d counters and %d flags found no place",
					TheScriptEngine->getCounterCount(), static_cast<Int>(ScriptEngine::MAX_COUNTERS) - 1, TheScriptEngine->getFlagCount(),
					static_cast<Int>(ScriptEngine::MAX_FLAGS) - 1, TheScriptEngine->getRefusedCounterCount(), TheScriptEngine->getRefusedFlagCount());
			if (workFrames > 0)
			{
				const double average = static_cast<double>(workTotalMicroseconds) / workFrames / 1000.0;
				AuthorityLog("  frame work: average %.2f ms, worst %.2f ms, %.1f%% of the frame time", average,
					static_cast<double>(workWorstMicroseconds) / 1000.0, average * FRAMES_PER_SECOND / 10.0);
				parts.log(workFrames);
				if (slowFrames > 0)
					AuthorityLog("  slow frames over %.1f ms: %u, %u of them described", settings.slowFrameMs, slowFrames, slowFramesLogged);
				slowFrames = 0;
				slowFramesLogged = 0;
				AuthorityLog("  pathfinding: %u paths found, %d waiting, %u cells refused to searches at their limit, %u searches used up their lines to the goal, %u found their goal enclosed, %u repeated a failure, %d of %d cells held, %d zones of the map",
					Pathfinder::takePathsFound(), TheAI != nullptr && TheAI->pathfinder() != nullptr ? TheAI->pathfinder()->getQueuedPathCount() : 0,
					PathfindCellInfo::takeExhaustedCount(), Pathfinder::takeSearchesCut(), Pathfinder::takeEnclosedGoals(), Pathfinder::takeRepeatedFailures(),
					PathfindCellInfo::countInUse(), PathfindCellInfo::getCellInfoCount(),
					TheAI != nullptr && TheAI->pathfinder() != nullptr ? TheAI->pathfinder()->getZoneCount() : 0);
				{
					const Pathfinder::PathSearchStats search = Pathfinder::takePathSearchStats();
					AuthorityLog("  path search: %llu cells opened by the queue; destinations taken as asked %u, on the line from the goal %u, around it %u, none %u; closest-cell searches after a failed search %u",
						static_cast<unsigned long long>(search.queueCells), search.kept, search.byLine, search.bySpiral, search.unresolved, search.closestSearches);
				}
#if RTS_ZEROHOUR && !RETAIL_COMPATIBLE_CRC
				const AI::PrioritySearchStats hunts = AI::takePrioritySearchStats();
				AuthorityLog("  target searches by priority: %u, %.1f enemies weighed in each, %u chose differently than the full search, %u than every cell",
					hunts.searches, hunts.searches > 0 ? static_cast<double>(hunts.enemiesWeighed) / hunts.searches : 0.0, hunts.disagreements,
					hunts.maskDisagreements);
				const StealthUpdate::WakeStats wakes = StealthUpdate::takeWakeStats();
				UnsignedInt staleSightEntries;
				UnsignedInt misplacedInSight;
				Object::takeSightGridRepairs(staleSightEntries, misplacedInSight);
				AuthorityLog("  reveals that woke the enemies seeing them: %u, %.1f objects weighed in each, %u woke others than the full scan; grid of their sight: %u entries of gone objects dropped, %u objects left from another place",
					wakes.reveals, wakes.reveals > 0 ? static_cast<double>(wakes.weighed) / wakes.reveals : 0.0, wakes.disagreements,
					staleSightEntries, misplacedInSight);
#endif
#if RTS_ZEROHOUR
				const Player::CensusStats census = Player::takeCensusStats();
				AuthorityLog("  counts by census: %u%s and %u searches for recruits, %u counted differently than the walk through the teams, %u objects astray",
					census.counts, Player::isCensusUsed() ? "" : " (not used)", census.recruits, census.mismatches, census.strays);
				const ScriptEngine::ScriptIndexStats scripts = ScriptEngine::takeScriptIndexStats();
				AuthorityLog("  scripts found by index: %u, %u builds of the index, %u found differently than the search through the lists; named objects found by index: %u, %u found differently than the search through them",
					scripts.lookups, scripts.rebuilds, scripts.mismatches, scripts.namedLookups, scripts.namedMismatches);
#endif
				workTotalMicroseconds = 0;
				workWorstMicroseconds = 0;
				workFrames = 0;
			}
			for (Int slot = 0; slot < server.getSlotCount(); ++slot)
			{
				const SlotStatistics& stats = server.getStatistics(slot);
				if (slot >= MAX_SLOTS || settings.joinTokens[static_cast<size_t>(slot)] != 0)
					AuthorityLog("  %s %d: %s, %u commands accepted, %u refused, %u too large, %u over the rate limit, %u malformed packets, %u moves to a new address",
						slot >= MAX_SLOTS ? "spectator" : "slot", slot >= MAX_SLOTS ? slot - MAX_SLOTS : slot,
						server.isConnected(slot) ? "connected" : "not connected", stats.acceptedCommands, stats.rejectedByPolicy,
						stats.rejectedTooLarge, stats.rejectedByRateLimit, stats.malformedPackets, stats.addressMoves);
				if (stats.snapshots > 0)
					AuthorityLog("    snapshots: %u, average %u bytes, largest %u, %u left differences for later, %u too large to send, %u frames held back for acknowledgements, %u lost, %u objects sent again",
						stats.snapshots, static_cast<unsigned>(stats.snapshotBytes / stats.snapshots), stats.largestSnapshot,
						stats.snapshotsBehind, stats.snapshotsTooLarge, stats.snapshotsHeldBack, stats.snapshotsLost, stats.objectsSentAgain);
				// TheSuperHackers @info tedovichka 08/11/2026 What a client that comes back gets anew: the view of DBTR1SE
				// held 24,865 entities on 8 Nov in a game of 5,930 objects. The ghosts are the structures out of sight
				// with their last seen state, destroyed ones too, until the player sees their place again.
				if (slot < MAX_SLOTS && TheGameLogic->isInGame() && playerOfSlot(slot) != nullptr)
				{
					const Int player = playerOfSlot(slot)->getPlayerIndex();
					if (interest.isPlayerActive(player))
						AuthorityLog("    view: %u entities, %u of them ghosts", static_cast<unsigned>(interest.getView(player).size()),
							static_cast<unsigned>(interest.getGhostCount(player)));
				}
				// The orders of the player show in its queues through the events, so their wait is the lag of the orders too.
				if (stats.eventsAcknowledged > 0)
					AuthorityLog("    events: %u acknowledged after %u ms on average, %u ms the longest; %u resends from the oldest, %u waiting at most",
						stats.eventsAcknowledged, static_cast<unsigned>(stats.eventWaitFrames * 1000 / stats.eventsAcknowledged / LOGICFRAMES_PER_SECOND),
						static_cast<unsigned>(stats.longestEventWait * 1000 / LOGICFRAMES_PER_SECOND), stats.eventResends, stats.mostPendingEvents);
				SyncStatistics& sync = syncStatistics[static_cast<size_t>(slot)];
				if (sync.reports > 0)
					AuthorityLog("    sync: %u reports, %u with differences, %u views arrived broken, %u not checked", sync.reports,
						sync.withDifferences, sync.viewsBroken, sync.viewsUnknown);
				sync = SyncStatistics();
			}
			server.resetSnapshotStatistics();
			if (broadcast != nullptr)
				broadcast->logStatistics();
		}

		if (speed > 0)
			clock.waitForNextFrame();
	}

	// A save that runs is the last of the game: the status has it once it is written. The autosave of a game that ended is of
	// no use: only a game server that crashed, which never comes here, leaves its autosave for the next one.
	if (saves.busy() && saves.poll(true))
		status.setSaves(saves.toJson());
	// A test game keeps it, which det4-save loads.
	if (settings.testFrames == 0)
	{
		saves.removeAutosave();
		status.setSaves(saves.toJson());
	}
	status.write("finished", server, settings.joinTokens, inGame, std::vector<bool>(MAX_SLOTS, false), 0);
	if (frameTimesFile != nullptr)
		std::fclose(frameTimesFile);
	// What became of the players, for the tests of the mods.
	for (Int i = 0; settings.testFrames != 0 && i < ThePlayerList->getPlayerCount(); ++i)
	{
		const Player* player = ThePlayerList->getNthPlayer(i);
		if (player == nullptr || player->getPlayerTemplate() == nullptr || !player->getPlayerTemplate()->isPlayableSide())
			continue;
		std::string sciences;
		for (ScienceType science : player->friend_getSciences())
			sciences.append(" ").append(TheScienceStore->getInternalNameForScience(science).str());
		AuthorityLog("player %d, %s: rank %d, sciences%s", i, player->getPlayerTemplate()->getName().str(), player->getRankLevel(), sciences.c_str());
	}
	AuthorityLog("game ended on logic frame %u, %u frames skipped because the server was too slow",
		static_cast<unsigned>(TheGameLogic->getFrame()), static_cast<unsigned>(clock.getSkippedFrames()));
	if (settings.memoryReport)
		LogMemoryReport();
	TheRecorder->stopLiveRecording();
	ServerReplay::stopNotes();
	playback.close();
	s_recordingAudio = false;
	s_recordedAudio.clear();
	s_recordedAudioStops.clear();
	s_loopingAudio.clear();
	TheFXListRecorder = nullptr;
	s_recordedFX.clear();
	TheLaserRecorder = nullptr;
	s_recordedLasers.clear();
	TheLaserChangeRecorder = nullptr;
	s_recordedBeams.clear();
	s_liveBeams.clear();
	TheAttachedParticleRecorder = nullptr;
	TheLogicParticleRecorder = nullptr;
	TheStealthRevealedRecorder = nullptr;
	TheScorchRecorder = nullptr;
	s_logicScorches.clear();
	TheFoliageHitRecorder = nullptr;
	TheMoneyTextRecorder = nullptr;
	TheSuperweaponHitRecorder = nullptr;
	s_recordedNotes.clear();
	s_nextMoneyText.owner = -1;
	s_logicFoliageHits.clear();
	s_newLogicParticles.clear();
	s_logicParticles.clear();
	s_recordedReveals.clear();
	TheSpecialPowerLaunchRecorder = nullptr;
	s_recordedNotices.clear();
	TheObjectBuiltRecorder = nullptr;
	s_recordedLaunches.clear();
	s_recordedAbilities.clear();
	s_recordedTexts.clear();
	s_recordedWorldAnimations.clear();
	s_recordedScriptUI.clear();
	s_shownScriptTimers.clear();
	s_scriptTimersDisplayed = TRUE;
	s_recordedParticles.clear();
	s_recordedFlashes.clear();
	s_recordedCaptures.clear();
	s_recordedLooks.clear();
	s_recordedGuns.clear();
	s_garrisonGuns.clear();
	s_recordedBeaconTexts.clear();
	s_recordedSignals.clear();
	s_recordedTransfers.clear();
	s_recordedSelections.clear();
	s_recordedLockons.clear();
	s_recordedAnimations.clear();
	s_recordedStreamProjectiles.clear();
	TheRadiusDecalStartRecorder = nullptr;
	TheRadiusDecalChangeRecorder = nullptr;
	s_liveDecals.clear();
	s_recordedDecals.clear();
	s_decalEventOfFrame.clear();
	if (broadcast != nullptr)
		broadcast->finish();
	server.disconnectAll(DISCONNECT_GAME_OVER);
	if (TheGameLogic->isInGame())
		TheGameLogic->clearGameData();
	return 0;
}

#endif // RTS_HAS_AUTHORITATIVE_SERVER
