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

// TheSuperHackers @feature tedovichka 31/10/2026
// Connects the game to the NetAuthority library: converts commands, answers visibility
// questions from the shroud data of GameLogic and reads the replicated state of objects.
// Used by the authoritative server, and later by the client that shows the server's game.

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include <map>
#include <atomic>
#include <memory>
#include <vector>

#include "GameNetwork/AuthoritativeServer.h"
#include "Common/AsciiString.h"
#include "Common/MessageStream.h"
#include "Common/Science.h"
#include "GameLogic/Module/ProductionUpdate.h"

#include "ExploredRows.h"
#include "GameServer.h"
#include "InterestManager.h"
#include "MatchRecord.h"
#include "WorkerPool.h"
#include "GameClient/ParticleSys.h"

class AudioEventRTS;
class Drawable;
class FXList;
class Matrix3D;
class Object;
class PartitionCell;
class Player;
class SpecialPowerTemplate;
class UpgradeTemplate;

/// Opens the log of the server or of a client: the config file path with ".log" appended.
/// The log does not depend on standard output, which Proton does not pass on for the game.
void OpenAuthorityLog(const char* configPath);

/// Writes one line with the seconds since the log was opened. Accepts printf formats.
void AuthorityLog(const char* format, ...);

/// The command of a player who votes about a player for whom the paused game waits: kick him or
/// wait another minute for him. Its arguments are the integers of the vote (VOTE_KICK, VOTE_WAIT)
/// and the server player index of the waiting player. The server takes it before the game logic,
/// which never sees it.
const UnsignedInt ENGINE_COMMAND_VOTE = 0x7F000001;

enum EngineVote
{
	VOTE_KICK = 0,     ///< Kick the waiting player
	VOTE_WAIT = 1,     ///< Wait another minute for the waiting player
	VOTE_PAUSE = 2,    ///< Ask for a pause of a minute, or agree to the pause another player asked for
	VOTE_RESUME = 3,   ///< Go on before the minute of the pause is over; it takes every player
	VOTE_SAVE = 4,     ///< TheSuperHackers @feature tedovichka 21/12/2026 Save the game now (ServerSaves.h); any player who plays
	VOTE_SAVE_EXIT = 5,///< Ask to save the game and end the match as saved, or agree to it; it takes every player who plays
};

/// The pause that a player asks for: how long it lasts, how long the others have to agree, and the share of them it takes.
const UnsignedInt PAUSE_SECONDS = 60;
const UnsignedInt PAUSE_REQUEST_SECONDS = 30;
/// The pause of a match of one human against computer players lasts until he goes on, at most a day: then the server
/// ends the match, as one that every player left.
const UnsignedInt SOLO_PAUSE_SECONDS = 24 * 60 * 60;

/// The waiting time that a vote to wait adds for a player, at any time while the game waits for him.
const UnsignedInt VOTE_WAIT_SECONDS = 60;



NetAuthority::CommandMessage MakeVoteCommand(EngineVote vote, Int playerIndex);
bool ReadVoteCommand(const NetAuthority::CommandMessage& command, EngineVote& vote, Int& playerIndex);

/// Only player commands and votes. Debug commands, CRC messages and replay camera messages are refused.
class EngineCommandPolicy : public NetAuthority::CommandPolicy
{
public:
	virtual bool isCommandAllowed(int slot, const NetAuthority::CommandMessage& command) const override;
};

/// Visibility as GameLogic computes it for every player.
class EngineVisibilityOracle : public NetAuthority::VisibilityOracle
{
public:
	EngineVisibilityOracle();

	/// Takes the alliances of the players of this logic frame into a table, on the main thread,
	/// before the views ask from their threads: until the logic runs again, areAllies() reads it.
	/// The shroud of the cells, which canSeeLocationKey() asks, is also taken for this frame.
	void prepareFrame();

	virtual bool canSeeEntity(int player, const NetAuthority::EntityInfo& entity) const override;
	virtual bool canSeeInFog(int player, const NetAuthority::EntityInfo& entity) const override;
	virtual bool canSeeLocation(int player, int32_t x, int32_t y) const override;
	virtual bool areAllies(int player, int otherPlayer) const override;
	/// The index of the cell of the partition manager, -1 outside the cells.
	virtual int32_t locationKey(int32_t x, int32_t y) const override;
	virtual bool canSeeLocationKey(int player, int32_t key, int32_t x, int32_t y) const override;
	virtual bool canSeeEntityPerEntity(const NetAuthority::EntityInfo& entity) const override;

	/// For tests: canSeeEntity(), canSeeInFog() and canSeeLocationKey() also answer from the object and
	/// the location themselves, as before their entities and the cells were read for the frame, and count
	/// the answers that differ.
	void setCheck(bool check) { m_check = check; }
	/// The answers checked and the ones that differed since the last call.
	void takeCheck(UnsignedInt64& answers, UnsignedInt64& differ);

	/// Players who see nothing of the world any more: defeated, whose map the game opened, who get
	/// only their own and allied objects, so as not to tell their allies what they could not see.
	void setBlindPlayers(UnsignedInt64 players) { m_blindPlayers = players; }

private:
	bool isBlind(int player) const { return player >= 0 && player < 64 && (m_blindPlayers & (1ull << player)) != 0; }
	static bool areAlliesNow(int player, int otherPlayer);
	bool canSeeObject(int player, const NetAuthority::EntityInfo& entity) const;
	bool canSeeLocationKeyOf(int player, int32_t key, int32_t x, int32_t y) const;
	void countCheck(bool same) const;

	UnsignedInt m_alliesFrame;          ///< The logic frame of the table, ~0 for none
	Int m_alliesPlayers;                ///< The players in the table
	UnsignedInt64 m_allies[MAX_PLAYER_COUNT]; ///< Bit per player index: the mutual allies of each player

	/// The players that see a cell, taken from it when a view first asks for it in a frame. The cells
	/// of 900 bytes each lie far apart in memory, and many players ask for the same few: the ghosts.
	struct CellVisibility
	{
		std::atomic<UnsignedInt> stamp;          ///< m_cellGeneration when clearFor was taken, 0 for never
		std::atomic<UnsignedInt64> clearFor;     ///< Bit per player index below m_alliesPlayers: the cell is CELLSHROUD_CLEAR for it
	};
	std::unique_ptr<CellVisibility[]> m_cellVisibility;
	Int m_cellCount;                    ///< The cells of the table, of the partition manager
	const PartitionCell* m_firstCell;   ///< The cell of key 0, of the partition manager
	UnsignedInt m_cellGeneration;       ///< Counts the frames of prepareFrame

	UnsignedInt64 m_blindPlayers = 0;
	bool m_check;
	mutable std::atomic<UnsignedInt64> m_checkAnswers;
	mutable std::atomic<UnsignedInt64> m_checkDiffers;
};

/// Converts a game message into the network form. The player is not part of it.
void ConvertToCommandMessage(const GameMessage& message, NetAuthority::CommandMessage& out);

/// Creates a game message for the given player from the network form.
GameMessage* CreateGameMessage(const NetAuthority::CommandMessage& command, Int playerIndex);

/// Reads the public state of one object.
void ReadReplicatedEntity(const Object& object, NetAuthority::EntityInfo& out);

/// The object fired from this barrel of this weapon slot: its state counts the shot, and the
/// clients show the muzzle flash and the recoil of the barrel.
void RecordReplicatedShot(const Object& object, Int weaponSlot, Int barrel);

/// Reads the public state of all objects in the world.
/// workers, if any, read the objects side by side: reading an object changes nothing.
void CollectReplicatedEntities(std::vector<NetAuthority::EntityInfo>& out, NetAuthority::WorkerPool* workers = nullptr);

/// An integer argument of an order as the client and the server both know it: an upgrade or a science
/// by its place in the INI files, not by its key, which differs; any other argument as it is. The
/// replay of the server keeps the orders so as well.
Int PortableOrderArgument(UnsignedInt type, Int argument, Int value);
/// The key of the upgrade or the science, or the type, of such an argument on this side.
Int LocalOrderArgument(UnsignedInt type, Int argument, Int value);

/// Sets or clears the object status bits that EntityState::publicStatus carries, except the destroyed status.
void ApplyPublicStatus(Object& object, uint32_t oldBits, uint32_t newBits);
/// Sizes the decal of a vehicle in a horde to the vehicle, again after a new model state.
void ApplyHordeDecalSize(Object& object, uint32_t publicStatus);
/// Shows the projectiles left in the clips of a launcher on its model, again after a new model state.
void ApplyProjectileClips(Object& object, uint32_t publicStatus);
/// What EntityState::detail tells of an object: the boxes a supply dock has left, for its tooltip; the model and the
/// animations of a piece of debris (FindDebrisLook); of any other whether the ropes of a combat drop hang from it and which
/// of its SubObjectsUpgrade modules have shown their parts, like the bombs under a Helix.
/// TheSuperHackers @bugfix tedovichka 30/12/2026 One of an angry mob and the soldier of a stinger site tell whom they belong to:
/// a click on one of a mob chose him alone, whom no order reaches, and a stinger site did not know that it can attack.
Bool IsSlaveWithWeapon(const Object& object);
uint32_t ReadEntityDetail(const Object& object);
void ApplyEntityDetail(Object& object, uint32_t detail);
/// TheSuperHackers @bugfix tedovichka 30/12/2026 The detail of a disguiser, like a bomb truck, tells what it poses as and as
/// one of whose units, from the order to disguise on (StealthUpdate::disguiseAsObject): TRUE when it does, with the template
/// and the server's index of that player.
Bool ReadDisguiseOfDetail(const Object& object, uint32_t detail, const ThingTemplate*& disguise, Int& serverPlayerIndex);
/// Gives the disguise to the client's object, nullptr for none, as one of the player of the client's playerIndex. Its look
/// turns over the transition of StealthUpdate, or at once when instantly. Returns TRUE while the transition runs:
/// StepDisguise() then runs it a frame at a time until it returns FALSE.
Bool ApplyDisguise(Object& object, const ThingTemplate* disguise, Int playerIndex, Bool instantly);
Bool StepDisguise(Object& object);
/// How the game logic made the drawable of an object look, which the client runs no logic for (EntityState::look):
/// hidden, like a hijacker in a car, a plane turning off the map or a train waiting in the wings; without shadows,
/// like a dying unit; tinted, like a unit in a frenzy or gaining subdual damage; and its decal on the ground, like the
/// glow of a crate or the chemical suit, but not the decal of a horde, which the public status carries; and how far it
/// is lifted or sunk, like a structure that collapses into the ground or a jet on the deck of an airfield.
uint16_t ReadDrawableLook(const Object& object);
/// The model conditions of the drawable of an object, as EntityState::modelCondition carries them; none without one.
void ReadModelConditions(const Object& object, uint64_t out[2]);
void ApplyDrawableLook(Object& object, uint16_t look, uint16_t oldLook);

// ------------------------------------------------------------------------------------------------
// Events from the server to a client. Each event starts with its kind.

enum EngineEventKind
{
	ENGINE_EVENT_AUDIO = 1,           ///< A sound that the game logic started
	ENGINE_EVENT_PLAYER_STATE = 2,    ///< Private state of the receiving player, like money
	ENGINE_EVENT_PLAYER_TABLE = 3,    ///< The names of the server's players, to map the server's player indices
	ENGINE_EVENT_FX = 4,              ///< An FXList that the game logic played: explosions, muzzle flashes, debris
	ENGINE_EVENT_OWNED_OBJECT = 5,    ///< Private state of one object of the receiving player: production, upgrades, special power timers
	ENGINE_EVENT_PLAYER_PROGRESS = 6, ///< Private progress of the receiving player: power, rank, sciences, upgrades
	ENGINE_EVENT_GAME_RESULT = 7,     ///< Which players were defeated, who won, whether the game is over
	ENGINE_EVENT_LASER = 8,           ///< The end points of a laser beam object, which exist only in its client module
	ENGINE_EVENT_PAUSE = 9,           ///< The game waits for players who lost the connection
	ENGINE_EVENT_ATTACHED_PARTICLES = 10, ///< A particle system that the game logic attached to an object, like a missile's exhaust
	ENGINE_EVENT_AUDIO_STOP = 11,     ///< The game logic stopped a looping sound
	ENGINE_EVENT_SUPERWEAPON = 12,    ///< A superweapon of any player and its timer, which everybody sees
	ENGINE_EVENT_SPECIAL_POWER_LAUNCH = 13, ///< A special power started, which EVA announces to everybody
	ENGINE_EVENT_FLOATING_TEXT = 14,  ///< Text that rises over the map, like the money of a supply drop or an oil derrick
	ENGINE_EVENT_FLASH = 15,          ///< An object flashes, like a building being captured
	ENGINE_EVENT_BEACON_TEXT = 16,    ///< The text of a beacon, for its owner and allies
	ENGINE_EVENT_SCRIPT_UI = 17,      ///< What the logic shows everybody: the texts, captions and timers of the scripts of the map, the message of a battle plan
	ENGINE_EVENT_PLAYER_UPGRADES = 18, ///< The finished player upgrades of a player, for what they show on its objects to everybody
	ENGINE_EVENT_SCRIPT_COMMANDS = 19, ///< What the scripts of the map allow to build and the buttons they put into command sets
	ENGINE_EVENT_SELECTION = 20,      ///< An object that the logic selected for its player, like a Spectre Gunship as it comes
	ENGINE_EVENT_STREAM_PROJECTILE = 21, ///< A projectile of a stream, like the flames of a Dragon Tank, that the stream draws a line through
	ENGINE_EVENT_PLAYER_STATS = 22,   ///< The numbers of every player for the list of the spectators: money, income, rank, units, score
	ENGINE_EVENT_LOCKON = 23,         ///< The lock-on of an attacker on a jet, and the marker that circles in on the jet meanwhile
	ENGINE_EVENT_ANIMATION = 24,      ///< How long the logic made an animation of an object take, or which frame it shows
	ENGINE_EVENT_BEAM = 25,           ///< A laser beam that the logic made as a drawable with no object, like the Particle Uplink Cannon's
	ENGINE_EVENT_RADIUS_DECAL = 26,  ///< A decal that the logic drew on the ground, like the mark at the target of a general's power
	ENGINE_EVENT_WORLD_ANIMATION = 27, ///< A 2D animation over a place, like the dollar that rises where a crate of money was picked up
	ENGINE_EVENT_MAP_BOUNDARY = 28,   ///< The border of the map that the scripts switched to (MAP_SWITCH_BORDER), which the camera keeps to
	ENGINE_EVENT_PLAYBACK = 29,       ///< The broadcast is the playback of a replay: its length, and how it plays (ReplicatedPlayback)
	ENGINE_EVENT_FORMATION = 30,      ///< A unit of the receiving player joined or left a formation that the player made (Ctrl+F)
	ENGINE_EVENT_EXPLORED = 31,       ///< What the receiving player explored of the map and what is shown to him for good, some rows of cells (ExploredRows.h)
	ENGINE_EVENT_GROUP = 32,          ///< The units of a group that the receiving player made with Ctrl and a number, as he connects
	ENGINE_EVENT_MATCH_RECORD = 33,   ///< How the match went, at its end or as a player leaves it: a part of MatchRecord
	ENGINE_EVENT_SIGNAL = 34,         ///< A signal that a player gave its allies (MSG_PLACE_SIGNAL)
	ENGINE_EVENT_MONEY_TRANSFER = 35, ///< Money that a player gave an ally (MSG_TRANSFER_MONEY), for the two of them
	ENGINE_EVENT_LOGIC_PARTICLES = 36, ///< Particle systems that the game logic made itself, or the end of one (ReplicatedLogicParticles)
	ENGINE_EVENT_STEALTH_REVEALED = 37, ///< A detector of the receiving player found a stealthed unit, or a unit of the player was found
	ENGINE_EVENT_SCORCH = 38,         ///< A scorch mark that the game logic made itself
	ENGINE_EVENT_CAPTURE = 39,        ///< How far the capture of a building is, with the rule CapturesShow
	ENGINE_EVENT_OBJECT_LOOK = 40,    ///< What the game logic did to the drawable of an object at one moment (ReplicatedObjectLook)
	ENGINE_EVENT_GARRISON_GUN = 41,   ///< The barrel of a soldier at the window of a building (ReplicatedGarrisonGun)
	ENGINE_EVENT_FOLIAGE_HIT = 42,    ///< A blast or a flame that trees and grass answer, with the rule ShowsMore (ReplicatedFoliageHit)
	ENGINE_EVENT_ABILITY = 43,        ///< An object uses a special power, with the rule ShowsMore (ReplicatedAbility)
	ENGINE_EVENT_MATCH_NOTE = 44,     ///< What the side of a player is told of him, with the rule ShowsMore (ReplicatedMatchNote)
	ENGINE_EVENT_NOTICE = 45          ///< What the logic tells the owner of an object (ReplicatedNotice)
};

/// What a script of the map shows on the screen. The scripts run on the server only.
enum ScriptUIAction
{
	SCRIPT_UI_TEXT = 1,           ///< A message of a label of the strings, of a script or of a battle plan
	SCRIPT_UI_CAPTION = 2,        ///< The military caption of a label, value: its duration in milliseconds
	SCRIPT_UI_TIMER_SHOW = 3,     ///< A counter or countdown timer of the scripts on the screen, with the label of its text
	SCRIPT_UI_TIMER_HIDE = 4,
	SCRIPT_UI_TIMER_DISPLAY = 5,  ///< flag: the timers on the screen show or not
	SCRIPT_UI_COUNTER = 6,        ///< The value of a counter of the scripts, flag: it counts down by itself
	SCRIPT_UI_POPUP = 7           ///< A popup message of a label, at x, y with a width
};

struct ReplicatedScriptUI
{
	uint8_t action;
	AsciiString name;   ///< The counter
	AsciiString label;  ///< The label of the text
	Int value;
	Int x;
	Int y;
	Int width;
	Bool flag;

	ReplicatedScriptUI() : action(0), value(0), x(0), y(0), width(0), flag(FALSE) {}
};

struct ReplicatedAudioEvent
{
	AsciiString name;
	Bool hasObject;
	UnsignedInt objectID;
	Bool hasPosition;
	Coord3D position;
	Int playerIndex;                  ///< Server player index of the player who owns the sound, or -1
	UnsignedInt restrictions;         ///< ST_PLAYER, ST_ALLIES, ST_ENEMIES and ST_EVERYONE of the sound. Server only.
	UnsignedInt handle;               ///< The server's handle of a looping sound, which a later stop names, or 0

	ReplicatedAudioEvent() : hasObject(FALSE), objectID(0), hasPosition(FALSE), playerIndex(-1), restrictions(0), handle(0) { position.zero(); }
};

struct ReplicatedFXEvent
{
	AsciiString name;
	Bool hasPrimary;
	Coord3D primary;
	Bool hasMatrix;
	Real matrix[12];                  ///< Rows of the 3x4 primary matrix
	Real primarySpeed;
	Bool hasSecondary;
	Coord3D secondary;
	Real overrideRadius;
	UnsignedInt primaryObjectID;      ///< 0 if the effect was played at a position
	UnsignedInt secondaryObjectID;
	Int primaryOwner;                 ///< Server player index of the primary object's owner, or -1
	Bool friendsOnly;                 ///< On the server: a shot of a stealthed shooter, which primaryOwner and its allies see only

	ReplicatedFXEvent();
};

/// Reads an effect on the server.
void ReadReplicatedFXEvent(const FXList& fx, const Coord3D* primary, const Matrix3D* primaryMtx, Real primarySpeed,
	const Coord3D* secondary, Real overrideRadius, const Object* primaryObject, const Object* secondaryObject, ReplicatedFXEvent& out);

/// Who may see the effect: everyone who sees its place. Effects of fogged places are not sent.
NetAuthority::GameEventInfo GetFXEventScope(const ReplicatedFXEvent& event);

void WriteFXEvent(const ReplicatedFXEvent& event, std::vector<uint8_t>& out);
bool ReadFXEvent(const std::vector<uint8_t>& event, ReplicatedFXEvent& out);

/// Plays an effect on the client, on the local objects when it has them.
void PlayReplicatedFXEvent(const ReplicatedFXEvent& event);

/// Reads a sound on the server. Attached sounds get the position of their object.
void ReadReplicatedAudioEvent(const AudioEventRTS& event, ReplicatedAudioEvent& out);

/// Who may hear the sound.
NetAuthority::GameEventInfo GetAudioEventScope(const ReplicatedAudioEvent& event);

void WriteAudioEvent(const ReplicatedAudioEvent& event, std::vector<uint8_t>& out);
void WritePlayerStateEvent(UnsignedInt money, Bool hasRadar, Int moneyEarned, std::vector<uint8_t>& out);
void WritePlayerTableEvent(std::vector<uint8_t>& out);
/// The server frame of the first frame of the game, after the wait for the players, which the player
/// table tells every connection: a client that joins again counts the time of the match from it.
void SetGameStartServerFrame(uint32_t frame);

/// Returns the kind of an event, or 0 when it is empty.
Int GetEventKind(const std::vector<uint8_t>& event);
/// Events that make up the state of the game, not a moment of it like a sound or an explosion: those of frames that a
/// spectator played at once to catch up still count, and a broadcast that runs the logic ahead keeps them.
Bool IsStateEvent(const std::vector<uint8_t>& event);

bool ReadAudioEvent(const std::vector<uint8_t>& event, ReplicatedAudioEvent& out);
bool ReadPlayerStateEvent(const std::vector<uint8_t>& event, UnsignedInt& money, Bool& hasRadar, Int& moneyEarned);

/// Fills serverIndexToName with the player names, indexed by the server's player index, and the server
/// frame the game started on, 0 while it waits for the players.
bool ReadPlayerTableEvent(const std::vector<uint8_t>& event, std::vector<AsciiString>& serverIndexToName, uint32_t& gameStartServerFrame);

// ------------------------------------------------------------------------------------------------
// Private state of the objects and of the player, sent to the owner only.

struct ReplicatedSpecialPowerTimer
{
	const SpecialPowerTemplate* power;
	UnsignedInt readyFrame;           ///< Server frame, or 0xFFFFFFFF when the power is not available yet
	Bool paused;                      ///< The countdown waits, as for a missing upgrade or a disabled object
	UnsignedInt pausedOnFrame;        ///< Server frame it waits since, while paused
	Real pausedPercent;               ///< The part of the countdown done, while paused
};

/// The tasks of a dozer or a worker, as DozerTask counts them: build, repair, fortify (DOZER_NUM_TASKS).
const Int REPLICATED_DOZER_TASKS = 3;

struct ReplicatedOwnedObject
{
	UnsignedInt objectID;
	UnsignedInt serverFrame;          ///< Server frame when the state was read
	UnsignedInt localFrame;           ///< Client frame when the state arrived, set by the client
	std::vector<ReplicatedProductionEntry> queue;
	std::vector<const UpgradeTemplate*> upgrades;   ///< Completed object upgrades
	std::vector<ReplicatedSpecialPowerTimer> powers;
	Int parkingFreeSpaces;            ///< Free spaces of an airfield, or -1
	Bool hasRallyPoint;
	Coord3D rallyPoint;
	std::vector<Coord3D> waypoints;   ///< The rest of the waypoint path the unit follows
	UnsignedInt battlePlan;           ///< The command option of the chosen battle plan of a strategy center, or 0
	Bool idleWorker;                  ///< A worker with nothing to do, for the idle worker button
	Int ammo;                         ///< The rounds left in the clip that the unit shows as pips, or -1
	UnsignedInt oclStarted;           ///< The timer of an OCLUpdate, like that of a supply drop zone, in server frames
	UnsignedInt oclNext;              ///< When it creates next, 0 for no timer
	Bool steerable;                   ///< A power the player steers works now, like the beam of the particle cannon
	UnsignedInt charges;              ///< The charges a unit like Colonel Burton placed, which it can detonate
	UnsignedInt stuckTo;              ///< The object a bomb sticks to, or 0
	UnsignedInt detonationFrame;      ///< When a timed bomb goes off, in server frames, 0 for one that waits to be detonated
	Int dozerTask;                    ///< The task a dozer or a worker attends to now, a DozerTask, -1 for none
	UnsignedInt dozerTaskTargets[REPLICATED_DOZER_TASKS]; ///< The object of each task it has to do, by DozerTask, 0 for none
	Bool queueLocked;                 ///< The lock of the production queue is on (GUI_COMMAND_LOCK_QUEUE)
	Bool aggressive;                  ///< The stance of a unit (MSG_SET_STANCE)
	const ThingTemplate* repeatUnit;  ///< The unit that the producer builds again and again (MSG_SET_REPEAT_UNIT), or null
	const SpecialPowerTemplate* ability; ///< The special ability that the unit is using, like the capture of a building, or null
	UnsignedInt abilityTarget;        ///< The object it uses it on, or 0
	Int abilityPacking;               ///< The step of it, SpecialAbilityUpdate::PackingState
	Bool abilityInReach;              ///< It got to the target: from then on its button is gray

	ReplicatedOwnedObject() : objectID(0), serverFrame(0), localFrame(0), parkingFreeSpaces(-1), hasRallyPoint(FALSE), battlePlan(0), idleWorker(FALSE),
		ammo(-1), oclStarted(0), oclNext(0), steerable(FALSE), charges(0), stuckTo(0), detonationFrame(0), dozerTask(-1), dozerTaskTargets(), queueLocked(FALSE),
		aggressive(FALSE), repeatUnit(nullptr), ability(nullptr), abilityTarget(0), abilityPacking(0), abilityInReach(FALSE) { rallyPoint.zero(); }
};

/// Writes the private state of an object without the event header. Writes nothing for objects without it.
/// The progress of production and of special power timers is left out when includeProgress is FALSE,
/// so the server can tell new orders, which it sends at once, from progress, which it sends less often.
void WriteOwnedObjectBody(Object& object, Bool includeProgress, std::vector<uint8_t>& out);
/// After a pass of WriteOwnedObjectBody over all the objects: forgets the modules of the objects it did not see.
void ForgetGoneOwnedObjects();
void WriteOwnedObjectEvent(UnsignedInt objectID, UnsignedInt serverFrame, const std::vector<uint8_t>& body, std::vector<uint8_t>& out);
bool ReadOwnedObjectEvent(const std::vector<uint8_t>& event, ReplicatedOwnedObject& out);

/// Shows the state on the client's object. Returns TRUE when the control bar has to be rebuilt.
/// announce tells the player about upgrades that finished meanwhile, as the logic does.
Bool ApplyOwnedObject(Object& object, const ReplicatedOwnedObject& state, Bool announce);

struct ReplicatedPlayerProgress
{
	Int energyProduction;
	Int energyConsumption;
	Int rankLevel;
	Int skillPoints;
	Int sciencePurchasePoints;
	std::vector<ScienceType> sciences;
	std::vector<const UpgradeTemplate*> upgradesComplete;
	std::vector<const UpgradeTemplate*> upgradesInProduction;

	ReplicatedPlayerProgress() : energyProduction(0), energyConsumption(0), rankLevel(1), skillPoints(0), sciencePurchasePoints(0) {}
};

void WritePlayerProgressEvent(Player& player, std::vector<uint8_t>& out);
bool ReadPlayerProgressEvent(const std::vector<uint8_t>& event, ReplicatedPlayerProgress& out);

/// TheSuperHackers @feature tedovichka 06/11/2026 The numbers of a player that the list of the spectators shows (InGameUI):
/// what the player has now, and what the score screen shows after the game. The client of a player has those of its own
/// player alone, so the server sends those of every player to its spectators, and only to them, with their delay.
struct ReplicatedPlayerStats
{
	Int playerIndex;           ///< The index of the player in the server's list of players
	UnsignedInt money;
	UnsignedInt moneyPerMinute;
	Int rankLevel;
	Int unitsNow;              ///< As the observer's panel counts them: what scores, but structures
	Int buildingsNow;          ///< The structures that score, are built or are destroyed for the score
	Int unitsBuilt;
	Int unitsLost;
	Int unitsDestroyed;
	Int buildingsBuilt;
	Int buildingsLost;
	Int buildingsDestroyed;
	Int moneyEarned;
	Int score;
	Int moneySpent;
	Int energyProduction;
	Int energyConsumption;

	ReplicatedPlayerStats() : playerIndex(-1), money(0), moneyPerMinute(0), rankLevel(1), unitsNow(0), buildingsNow(0), unitsBuilt(0),
		unitsLost(0), unitsDestroyed(0), buildingsBuilt(0), buildingsLost(0), buildingsDestroyed(0), moneyEarned(0), score(0),
		moneySpent(0), energyProduction(0), energyConsumption(0) {}
	bool operator==(const ReplicatedPlayerStats& o) const
	{
		return playerIndex == o.playerIndex && money == o.money && moneyPerMinute == o.moneyPerMinute && rankLevel == o.rankLevel
			&& unitsNow == o.unitsNow && buildingsNow == o.buildingsNow && unitsBuilt == o.unitsBuilt && unitsLost == o.unitsLost
			&& unitsDestroyed == o.unitsDestroyed && buildingsBuilt == o.buildingsBuilt && buildingsLost == o.buildingsLost
			&& buildingsDestroyed == o.buildingsDestroyed && moneyEarned == o.moneyEarned && score == o.score
			&& moneySpent == o.moneySpent && energyProduction == o.energyProduction && energyConsumption == o.energyConsumption;
	}
};

/// The numbers of a player as the game that runs its logic has them now.
void CollectPlayerStats(Player& player, ReplicatedPlayerStats& out);
void WritePlayerStatsEvent(const std::vector<ReplicatedPlayerStats>& players, std::vector<uint8_t>& out);
bool ReadPlayerStatsEvent(const std::vector<uint8_t>& event, std::vector<ReplicatedPlayerStats>& out);

/// The finished player upgrades of any player. Everybody sees what their upgrade modules show on the
/// objects of the player, like the decal of the chemical suits or the parts of a model.
void WritePlayerUpgradesEvent(Player& player, std::vector<uint8_t>& out);
bool ReadPlayerUpgradesEvent(const std::vector<uint8_t>& event, Int& serverPlayerIndex, std::vector<const UpgradeTemplate*>& complete);
/// On the client: gives another player the finished upgrades, without announcing them, and takes away
/// those it no longer has. The objects of the player run their upgrade modules.
void ApplyPlayerUpgrades(Player& player, const std::vector<const UpgradeTemplate*>& complete);

/// Shows the progress on the client's player. Rank, sciences and upgrades change only when they differ.
/// announce tells the player about upgrades that finished meanwhile, as the logic does.
void ApplyPlayerProgress(Player& player, const ReplicatedPlayerProgress& progress, Bool announce);

/// The client's own objects add and remove power as the puppet world changes, so the client
/// restores the server's power every frame.
void ApplyPlayerPower(Player& player, const ReplicatedPlayerProgress& progress);

// ------------------------------------------------------------------------------------------------
// Public events.

void WriteAudioStopEvent(UnsignedInt handle, std::vector<uint8_t>& out);
bool ReadAudioStopEvent(const std::vector<uint8_t>& event, UnsignedInt& handle);

struct ReplicatedLaserEvent
{
	UnsignedInt laserID;              ///< The beam object
	UnsignedInt parentID;             ///< The object that fires, or 0
	UnsignedInt targetID;             ///< The object that the beam follows, or 0
	Coord3D start;
	Coord3D end;
	Bool endFollowsTarget;
	AsciiString parentBoneName;
	Int sizeDeltaFrames;
	UnsignedInt localFrame;           ///< Client frame when the event arrived, set by the client

	ReplicatedLaserEvent() : laserID(0), parentID(0), targetID(0), endFollowsTarget(FALSE), sizeDeltaFrames(0), localFrame(0) { start.zero(); end.zero(); }
};

void ReadReplicatedLaserEvent(const Drawable& laser, const Object* parent, const Object* target, const Coord3D& start,
	const Coord3D& end, Bool endFollowsTarget, const AsciiString& parentBoneName, Int sizeDeltaFrames, ReplicatedLaserEvent& out);
/// Who may see the beam: everyone who sees where it starts or ends.
NetAuthority::GameEventInfo GetLaserEventScope(const ReplicatedLaserEvent& event, Bool atEnd);
void WriteLaserEvent(const ReplicatedLaserEvent& event, std::vector<uint8_t>& out);
bool ReadLaserEvent(const std::vector<uint8_t>& event, ReplicatedLaserEvent& out);

/// Starts the beam on the client. Returns FALSE when the beam object does not exist yet.
Bool PlayReplicatedLaserEvent(const ReplicatedLaserEvent& event);

// TheSuperHackers @bugfix tedovichka 09/11/2026 The beams of the Particle Uplink Cannon (the one from the sky to the
// target that the player steers, the one from the cannon up, the lasers between its nodes) are drawables that the logic
// makes and moves itself, with no object: the clients never saw them. The server sends their lives instead.
struct ReplicatedBeamEvent
{
	enum Action
	{
		BEAM_START = 0,   ///< The beam starts, or starts to widen again: the drawable's template, its ends, the frames it widens over
		BEAM_MOVE = 1,    ///< Its ends moved
		BEAM_DECAY = 2,   ///< It narrows over the frames
		BEAM_END = 3      ///< Its drawable is gone
	};
	UnsignedInt beamID;               ///< The drawable of the beam on the server
	UnsignedByte action;
	AsciiString templateName;         ///< BEAM_START
	Coord3D start;                    ///< BEAM_START and BEAM_MOVE
	Coord3D end;
	Int frames;                       ///< BEAM_START: the frames it widens over; BEAM_DECAY: those it narrows over

	ReplicatedBeamEvent() : beamID(0), action(BEAM_START), frames(0) { start.zero(); end.zero(); }
};

void WriteBeamEvent(const ReplicatedBeamEvent& event, std::vector<uint8_t>& out);
bool ReadBeamEvent(const std::vector<uint8_t>& event, ReplicatedBeamEvent& out);

struct ReplicatedAttachedParticles
{
	UnsignedInt objectID;
	AsciiString templateName;
	Coord3D position;                 ///< Where the object was, to tell who may see it
	UnsignedInt localFrame;           ///< Client frame when the event arrived, set by the client

	ReplicatedAttachedParticles() : objectID(0), localFrame(0) { position.zero(); }
};

/// Who may see the particles: everyone who sees the object.
NetAuthority::GameEventInfo GetAttachedParticlesScope(const ReplicatedAttachedParticles& event);
void WriteAttachedParticlesEvent(const ReplicatedAttachedParticles& event, std::vector<uint8_t>& out);
bool ReadAttachedParticlesEvent(const std::vector<uint8_t>& event, ReplicatedAttachedParticles& out);

/// Attaches the particle system to the client's object. Returns FALSE when the object does not exist yet.
Bool PlayReplicatedAttachedParticles(const ReplicatedAttachedParticles& event);

/// Masks of server player indices.
void WriteGameResultEvent(UnsignedInt64 defeatedPlayers, UnsignedInt64 victoriousPlayers, Bool gameOver, std::vector<uint8_t>& out);
bool ReadGameResultEvent(const std::vector<uint8_t>& event, UnsignedInt64& defeatedPlayers, UnsignedInt64& victoriousPlayers, Bool& gameOver);

/// The game waits for players who lost the connection, each for his own time, and the players vote
/// about each of them: kick him, or wait another minute. Player indices and masks are those of the server.
struct ReplicatedPause
{
	struct Waiting
	{
		Int playerIndex = -1;
		UnsignedInt secondsLeft = 0;
		UnsignedInt64 kickVoters = 0;    ///< The players who voted to kick him
		UnsignedInt64 waitVoters = 0;    ///< The players who voted to wait another minute for him
		UnsignedInt votesNeeded = 0;     ///< The vote to kick passes with this many; 0: nobody can vote
		UnsignedInt waitNeeded = 0;      ///< The vote to wait: most of the players the first time, every one of them after
		UnsignedInt waitedSeconds = 0;   ///< How long the game waited for him in all, this time and every time before

		bool operator==(const Waiting& other) const;
	};
	std::vector<Waiting> waiting;        ///< Players who lost the connection

	// The pause that a player asked for, while the others agree to it.
	Int requestedBy = -1;                ///< The player who asked, -1: nobody asks
	UnsignedInt requestSecondsLeft = 0;  ///< The time left to agree
	UnsignedInt64 requestVoters = 0;     ///< The players who agreed, he who asked too
	UnsignedInt requestNeeded = 0;       ///< Two thirds of the players

	// The pause that the players agreed to.
	Int pausedBy = -1;                   ///< The player who asked for it, -1: none
	UnsignedInt pauseSecondsLeft = 0;
	UnsignedInt64 resumeVoters = 0;      ///< The players who want to go on before its end
	UnsignedInt resumeNeeded = 0;        ///< Every player

	// TheSuperHackers @feature tedovichka 21/12/2026 To save the game and end the match as saved, which a player asked for:
	// it takes every player who plays. The event has it only while it is asked for, so that its form is as before otherwise.
	Int saveExitBy = -1;                 ///< The player who asked, -1: nobody asks
	UnsignedInt saveExitSecondsLeft = 0; ///< The time left to agree
	UnsignedInt64 saveExitVoters = 0;    ///< The players who agreed, he who asked too
	UnsignedInt saveExitNeeded = 0;      ///< Every player who plays

	/// The world stands still: for players who lost the connection, or for a pause that the players agreed to.
	Bool isPaused() const { return !waiting.empty() || pauseSecondsLeft > 0; }

	/// Anything for the players to see: a pause, a pause asked for, or a save and exit asked for.
	Bool isShown() const { return isPaused() || requestedBy >= 0 || saveExitBy >= 0; }
	bool operator==(const ReplicatedPause& other) const;
	bool operator!=(const ReplicatedPause& other) const { return !(*this == other); }
};

void WritePauseEvent(const ReplicatedPause& pause, std::vector<uint8_t>& out);
bool ReadPauseEvent(const std::vector<uint8_t>& event, ReplicatedPause& pause);

/// TheSuperHackers @feature tedovichka 22/12/2026 The game server plays a replay for its spectator (ServerReplay.h), who
/// pauses it, plays it faster, and goes to another moment of it: its length and how it plays now.
struct ReplicatedPlayback
{
	uint32_t length = 0;      ///< The logic frames of the replay
	uint32_t speed = 1;       ///< The logic frames of each frame of the broadcast
	bool paused = false;
	bool ended = false;       ///< It stands at its end, where the spectator may go back from
	bool seeking = false;     ///< The server runs the logic to seekFrame, and the broadcast stands meanwhile
	bool canGoBack = false;   ///< It goes to a moment before the one it plays, not only after it
	uint32_t seekFrame = 0;
	uint32_t seekAt = 0;      ///< How far the seek is, the logic frame it steps; 0 from a server of before 28/12/2026

	bool operator==(const ReplicatedPlayback& other) const
	{
		return length == other.length && speed == other.speed && paused == other.paused && ended == other.ended
			&& seeking == other.seeking && canGoBack == other.canGoBack && seekFrame == other.seekFrame && seekAt == other.seekAt;
	}
	bool operator!=(const ReplicatedPlayback& other) const { return !(*this == other); }
};

void WritePlaybackEvent(const ReplicatedPlayback& playback, std::vector<uint8_t>& out);
bool ReadPlaybackEvent(const std::vector<uint8_t>& event, ReplicatedPlayback& playback);

/// A structure with a superweapon, whose timer everybody sees in the game, also in the fog.
struct ReplicatedSuperweapon
{
	UnsignedInt objectID;
	Int playerIndex;             ///< Server player index of the owner
	AsciiString powerName;       ///< The special power template
	UnsignedInt serverFrame;     ///< Server frame when the state was read
	UnsignedInt readyFrame;      ///< Server frame when it is ready
	Bool ready;
	Bool removed;                ///< Destroyed, sold or no longer a superweapon of this player
	Bool built;                  ///< Construction just finished: EVA announces it
	AsciiString buildingName;    ///< The template of one that was built, with the rule ShowsMore

	ReplicatedSuperweapon() : objectID(0), playerIndex(-1), serverFrame(0), readyFrame(0), ready(FALSE), removed(FALSE), built(FALSE) {}
};

void WriteSuperweaponEvent(const ReplicatedSuperweapon& state, std::vector<uint8_t>& out);
bool ReadSuperweaponEvent(const std::vector<uint8_t>& event, ReplicatedSuperweapon& out);

/// A special power that started, for the EVA announcement of superweapons and a few general's powers.
void WriteSpecialPowerLaunchEvent(Int playerIndex, const AsciiString& powerName, std::vector<uint8_t>& out);
bool ReadSpecialPowerLaunchEvent(const std::vector<uint8_t>& event, Int& playerIndex, AsciiString& powerName);

/// Text that the game logic floats over the map for the players who see the place.
struct ReplicatedFloatingText
{
	UnicodeString text;
	Coord3D position;
	UnsignedInt color;
	UnsignedInt sourceID;             ///< The object the text is about, or 0. Server only.
	Int moneyOwner;                   ///< With the rule ShowsMore the server player whose money it is, or -1
	Int money;                        ///< Less than none for what he lost
	Bool isBounty;

	ReplicatedFloatingText() : color(0), sourceID(0), moneyOwner(-1), money(0), isBounty(FALSE) { position.zero(); }
};

/// TheSuperHackers @bugfix tedovichka 30/12/2026 EVA never said that a building is being captured or was captured or sabotaged,
/// that money or a vehicle was stolen, and the warning of an infiltration never came.
struct ReplicatedNotice
{
	uint8_t notice;                   ///< EngineNotice
	Int playerIndex;                  ///< Server player index
	AsciiString text;
	Coord3D position;
	Bool isStructure;
	Int radarEvent;                   ///< RadarEventType of NOTICE_PLAYER_RADAR

	ReplicatedNotice() : notice(NOTICE_EVA), playerIndex(-1), isStructure(FALSE), radarEvent(0) { position.zero(); }
};

void WriteNoticeEvent(const ReplicatedNotice& notice, std::vector<uint8_t>& out);
bool ReadNoticeEvent(const std::vector<uint8_t>& event, ReplicatedNotice& out);

/// What the side of a player is told of him, and the spectators.
struct ReplicatedMatchNote
{
	enum Kind { RANK = 0, SUPERWEAPON_HIT = 1, SUPERWEAPON_BEAM = 2, LAST_KIND = SUPERWEAPON_BEAM };
	uint8_t kind;
	Int playerIndex;                  ///< Server player index
	Int number;                       ///< The new rank
	Coord3D position;                 ///< Of a hit

	ReplicatedMatchNote() : kind(RANK), playerIndex(-1), number(0) { position.zero(); }
};

void WriteMatchNoteEvent(const ReplicatedMatchNote& note, std::vector<uint8_t>& out);
bool ReadMatchNoteEvent(const std::vector<uint8_t>& event, ReplicatedMatchNote& out);

/// A marker that a player puts on the map for the allies. Enemies never see it.
Bool IsBeacon(const Object& object);

void WriteBeaconTextEvent(UnsignedInt objectID, const UnicodeString& text, std::vector<uint8_t>& out);
bool ReadBeaconTextEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID, UnicodeString& text);

struct ReplicatedFlash
{
	UnsignedInt objectID;
	Bool hasColor;                    ///< Without a color the drawable flashes in its own
	RGBColor color;
	Coord3D position;                 ///< Where the object is, for who sees it. Server only.

	ReplicatedFlash() : objectID(0), hasColor(FALSE) { color.red = color.green = color.blue = 0.0f; position.zero(); }
};

void WriteFlashEvent(const ReplicatedFlash& flash, std::vector<uint8_t>& out);
bool ReadFlashEvent(const std::vector<uint8_t>& event, ReplicatedFlash& out);

/// The server tells how far a capture is once in so many frames; without news of it a client takes it for broken off.
const UnsignedInt CAPTURE_REPORT_FRAMES = 5;

struct ReplicatedCapture
{
	UnsignedInt objectID;             ///< The building
	UnsignedInt color;                ///< Of the unit that captures it, with the alpha on top like Color
	UnsignedInt captorID;             ///< That unit
	Real progress;                    ///< 0 to 1
	Real progressPerFrame;
	Bool won;                         ///< It has just changed hands
	Coord3D position;                 ///< Where the building is, for who sees it. Server only.

	ReplicatedCapture() : objectID(0), color(0), captorID(0), progress(0.0f), progressPerFrame(0.0f), won(FALSE) { position.zero(); }
};

void WriteCaptureEvent(const ReplicatedCapture& capture, std::vector<uint8_t>& out);
bool ReadCaptureEvent(const std::vector<uint8_t>& event, ReplicatedCapture& out);

/// An object that fades in, like the rebels of an ambush, or out, or a part of its model that is shown or hidden, like a
/// missile that an A-10 lets go. The object may come with the next snapshot only.
struct ReplicatedObjectLook
{
	enum Kind { LOOK_FADE_IN, LOOK_FADE_OUT, LOOK_PART_SHOWN, LOOK_PART_HIDDEN, LOOK_KIND_COUNT };
	Int kind;
	UnsignedInt objectID;
	UnsignedInt frames;               ///< Of a fade
	AsciiString part;                 ///< The sub-object of the model
	UnsignedInt localFrame;           ///< Client frame when the event came

	ReplicatedObjectLook() : kind(LOOK_FADE_IN), objectID(0), frames(0), localFrame(0) {}
};

void WriteObjectLookEvent(const ReplicatedObjectLook& look, std::vector<uint8_t>& out);
bool ReadObjectLookEvent(const std::vector<uint8_t>& event, ReplicatedObjectLook& out);
/// False while the object is not there.
bool PlayReplicatedObjectLook(const ReplicatedObjectLook& look);

/// The barrel at a window of a garrisoned building, a drawable with no object that shows that somebody shoots from there:
/// where it points, whether it fires, or that it is gone.
struct ReplicatedGarrisonGun
{
	UnsignedInt gunID;                ///< The id of the server's drawable
	UnsignedInt buildingID;
	Coord3D position;
	Real angle;
	Bool firing;
	Bool gone;

	ReplicatedGarrisonGun() : gunID(0), buildingID(0), angle(0.0f), firing(FALSE), gone(FALSE) { position.zero(); }
};

void WriteGarrisonGunEvent(const ReplicatedGarrisonGun& gun, std::vector<uint8_t>& out);
bool ReadGarrisonGunEvent(const std::vector<uint8_t>& event, ReplicatedGarrisonGun& out);

void WriteSelectionEvent(UnsignedInt objectID, std::vector<uint8_t>& out);
bool ReadSelectionEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID);

/// TheSuperHackers @bugfix tedovichka 26/12/2026 Whether a unit is in a formation of its player, for the letter that its
/// drawable shows beside it while it is selected (Drawable::drawUIText). The logic that keeps formations runs on the server.
void WriteFormationEvent(UnsignedInt objectID, Bool formed, std::vector<uint8_t>& out);
bool ReadFormationEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID, Bool& formed);

/// TheSuperHackers @bugfix tedovichka 29/12/2026 What a player explored of the map. His client lifts the shroud where it sees his
/// units look: one that joins again or goes on with a saved game knew nothing of what they saw before, nor of the map that
/// a script or a crate reveals.
void WriteExploredEvent(const NetAuthority::ExploredRows& rows, std::vector<uint8_t>& out);
bool ReadExploredEvent(const std::vector<uint8_t>& event, NetAuthority::ExploredRows& rows);

/// TheSuperHackers @bugfix tedovichka 29/12/2026 A group of Ctrl and a number of the receiving player (Player::getHotkeySquad). The
/// client makes them as the player does; one that joins again or goes on with a saved game had none. A group of more units
/// than MAX_GROUP_EVENT_UNITS comes in parts, of which the first one replaces the group.
const size_t MAX_GROUP_EVENT_UNITS = 700;
struct ReplicatedGroup
{
	Int group = 0;
	Bool first = TRUE;
	std::vector<UnsignedInt> objects;
};
void WriteGroupEvent(const ReplicatedGroup& group, std::vector<uint8_t>& out);
bool ReadGroupEvent(const std::vector<uint8_t>& event, ReplicatedGroup& group);

/// TheSuperHackers @feature tedovichka 29/12/2026 How the match went, for the score screen of a client that has one. The record
/// takes several events, which go one after the other; what a client put together of them is in MatchRecordParts.
void WriteMatchRecordEvents(const NetAuthority::MatchRecord& record, std::vector<std::vector<uint8_t> >& out);
/// True once the event was the last part of a record, which is in out then.
bool ReadMatchRecordEvent(const std::vector<uint8_t>& event, NetAuthority::MatchRecordParts& parts, NetAuthority::MatchRecord& out);

/// The lock-on of a jet (JetAIUpdate, LockonTime): the frames it lasts from now, or 0 when it ended early.
void WriteLockonEvent(UnsignedInt objectID, UnsignedInt frames, std::vector<uint8_t>& out);
bool ReadLockonEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID, UnsignedInt& frames);

/// How the logic timed an animation of the drawable of an object: the frames its loop takes, as the door of a missile
/// silo that opens in the time the silo waits, or a hacker who unpacks; the frames until it completes, as a special
/// ability that packs up; or the frame it shows, as a Nuke Cannon that deploys (Drawable::setAnimationLoopDuration,
/// setAnimationCompletionTime, setAnimationFrame). The draw module times the animation of its model conditions then,
/// so the event names the model conditions it is for: those of the object at the end of the frame on the server,
/// which the snapshot of that frame carries.
enum AnimationTiming
{
	ANIMATION_LOOP_DURATION = 0,
	ANIMATION_COMPLETION_TIME = 1,
	ANIMATION_FRAME = 2,
	ANIMATION_TIMING_COUNT
};

struct ReplicatedAnimation
{
	UnsignedInt objectID;
	uint8_t timing;                   ///< AnimationTiming
	UnsignedInt frames;               ///< The frames it takes, or the frame it shows
	uint64_t modelCondition[2];       ///< The model conditions it is for
	UnsignedInt localFrame;           ///< Client frame it came in. Client only.

	ReplicatedAnimation() : objectID(0), timing(0), frames(0), localFrame(0) { modelCondition[0] = modelCondition[1] = 0; }
};

void WriteAnimationEvent(const ReplicatedAnimation& animation, std::vector<uint8_t>& out);
bool ReadAnimationEvent(const std::vector<uint8_t>& event, ReplicatedAnimation& out);

/// TheSuperHackers @bugfix tedovichka 09/11/2026 A decal that the logic draws on the ground itself (RadiusDecal), like the
/// mark that shows its owner where a general's power will strike until it struck, which no client of the authoritative
/// server drew. The server sends the life of each: what it is made of and where, its moves, the opacity the logic gives it,
/// its end. A decal that throbs, as most do, throbs on the client by itself (RadiusDecal::update()).
struct ReplicatedRadiusDecal
{
	enum Action
	{
		DECAL_START = 0,   ///< The decal is made: its template, owner, radius, place and opacity
		DECAL_CHANGE = 1,  ///< It moved, or the logic gave it an opacity: its place and opacity now
		DECAL_END = 2      ///< It is gone
	};
	UnsignedInt decalID;              ///< The id of the server
	UnsignedByte action;
	Int ownerIndex;                   ///< Server player index of the owning player, whose color a template without one takes
	Bool onlyOwner;                   ///< Only the owning player sees it, as every decal of the logic in the data of the game
	AsciiString texture;              ///< DECAL_START: the template (RadiusDecalTemplate)
	UnsignedInt shadowType;
	Real minOpacity;
	Real maxOpacity;
	UnsignedInt throbFrames;
	UnsignedInt color;                ///< 0: the color of the owner
	Real radius;
	Coord3D position;                 ///< DECAL_START and DECAL_CHANGE
	Bool hasOpacity;                  ///< The logic gave it this opacity, which it keeps instead of throbbing
	Real opacity;

	ReplicatedRadiusDecal() : decalID(0), action(DECAL_START), ownerIndex(-1), onlyOwner(TRUE), shadowType(0), minOpacity(1.0f),
		maxOpacity(1.0f), throbFrames(1), color(0), radius(0.0f), hasOpacity(FALSE), opacity(1.0f) { position.zero(); }
};

/// The owner and onlyOwner of a change or an end are not written: the server keeps them to know who gets it.
void WriteRadiusDecalEvent(const ReplicatedRadiusDecal& decal, std::vector<uint8_t>& out);
bool ReadRadiusDecalEvent(const std::vector<uint8_t>& event, ReplicatedRadiusDecal& out);

/// A projectile that a weapon of a stream fired, as Weapon::newProjectileFired() tells the stream: the
/// line of the stream goes through its projectiles, and breaks where the target changes.
struct ReplicatedStreamProjectile
{
	UnsignedInt streamID;
	UnsignedInt sourceID;
	UnsignedInt projectileID;
	UnsignedInt victimID;             ///< 0 for a shot at a position
	Bool hasVictimPosition;
	Coord3D victimPosition;
	Coord3D position;                 ///< Where the source was, to tell who may see it. Server only.
	UnsignedInt localFrame;           ///< Client frame when the event arrived, set by the client

	ReplicatedStreamProjectile() : streamID(0), sourceID(0), projectileID(0), victimID(0), hasVictimPosition(FALSE), localFrame(0) { victimPosition.zero(); position.zero(); }
};

void WriteStreamProjectileEvent(const ReplicatedStreamProjectile& shot, std::vector<uint8_t>& out);
bool ReadStreamProjectileEvent(const std::vector<uint8_t>& event, ReplicatedStreamProjectile& out);
/// Adds the projectile to the client's stream. Returns FALSE while the stream or the projectile has not come yet.
Bool PlayReplicatedStreamProjectile(const ReplicatedStreamProjectile& shot);

/// TheSuperHackers @feature tedovichka 29/12/2026 A signal of a player to its allies, and money that it gave one of them:
/// the orders of the rule ExtraOrders (GameRules.h). The players are numbers of the server's list.
struct ReplicatedSignal
{
	Int playerIndex;
	Int kind;
	Coord3D position;
	Coord3D origin;                   ///< Where the units of the player are, for "on my way"; elsewhere the position
	UnsignedInt targetID;             ///< The object that it was put on, or 0

	ReplicatedSignal() : playerIndex(-1), kind(0), targetID(0) { position.zero(); origin.zero(); }
};

struct ReplicatedMoneyTransfer
{
	Int fromIndex;
	Int toIndex;
	UnsignedInt amount;

	ReplicatedMoneyTransfer() : fromIndex(-1), toIndex(-1), amount(0) {}
};

void WriteSignalEvent(const ReplicatedSignal& signal, std::vector<uint8_t>& out);
bool ReadSignalEvent(const std::vector<uint8_t>& event, ReplicatedSignal& out);
void WriteMoneyTransferEvent(const ReplicatedMoneyTransfer& transfer, std::vector<uint8_t>& out);
bool ReadMoneyTransferEvent(const std::vector<uint8_t>& event, ReplicatedMoneyTransfer& out);

/// TheSuperHackers @bugfix tedovichka 29/12/2026 Particle systems that the game logic makes itself, not through an FXList:
/// the sparks of a vehicle that an EMP hit, the trail of a piece of debris, the smoke of a helicopter that falls, the
/// sparks of a repair drone, the flares of a Particle Uplink Cannon. The headless server shows none of them, and the
/// clients never made them. Those of one template on one object go in one event, with consecutive IDs.
struct ReplicatedLogicParticles
{
	struct System
	{
		Coord3D position;               ///< On the object, or in the world without one
		UnsignedInt delay;              ///< Frames until it starts
	};

	Bool ended;                       ///< The logic ended the system firstID: nothing else is set
	UnsignedInt firstID;
	UnsignedInt templateHash;         ///< HashParticleTemplateName of its name
	UnsignedInt objectID;             ///< What the systems are attached to, 0 for nothing
	Bool hasLifetime;
	UnsignedInt lifetime;             ///< Frames that the systems last, with hasLifetime, instead of the template's
	Bool hasParticleLifetime;
	Real minParticleLifetime;
	Real maxParticleLifetime;
	Bool hasRotation;
	Real rotation[9];                 ///< Row by row
	std::vector<System> systems;
	UnsignedInt localFrame;           ///< Client frame when the event arrived, set by the client

	ReplicatedLogicParticles() : ended(FALSE), firstID(0), templateHash(0), objectID(0), hasLifetime(FALSE), lifetime(0),
		hasParticleLifetime(FALSE), minParticleLifetime(0.0f), maxParticleLifetime(0.0f), hasRotation(FALSE), localFrame(0) {}
};

const size_t MAX_LOGIC_PARTICLES_OF_EVENT = 128;

UnsignedInt HashParticleTemplateName(const AsciiString& name);
void WriteLogicParticlesEvent(const ReplicatedLogicParticles& event, std::vector<uint8_t>& out);
bool ReadLogicParticlesEvent(const std::vector<uint8_t>& event, ReplicatedLogicParticles& out);

/// The client's systems, by the server's ID.
typedef std::map<UnsignedInt, ParticleSystemID> LogicParticleMap;

/// Makes or ends the client's systems. Returns FALSE when the object does not exist yet.
Bool PlayReplicatedLogicParticles(const ReplicatedLogicParticles& event, LogicParticleMap& live);

/// TheSuperHackers @bugfix tedovichka 29/12/2026 StealthDetectorUpdate tells the local player that its detector found a
/// stealthed unit, or that its unit was found: on the server no player is local, so no player was ever told.
struct ReplicatedStealthRevealed
{
	Int playerIndex;                  ///< Whom it is for, not sent
	Bool own;                         ///< The player's own unit was found
	Bool trap;                        ///< A mine or a booby trap: no more than one event for many near each other
	Coord3D position;
	AsciiString evaMessage;           ///< What EVA says, or empty

	ReplicatedStealthRevealed() : playerIndex(-1), own(FALSE), trap(FALSE) { position.zero(); }
};

void WriteStealthRevealedEvent(const ReplicatedStealthRevealed& event, std::vector<uint8_t>& out);
bool ReadStealthRevealedEvent(const std::vector<uint8_t>& event, ReplicatedStealthRevealed& out);

/// TheSuperHackers @bugfix tedovichka 29/12/2026 The scorch marks that the game logic makes itself, not through an FXList:
/// those of a Particle Uplink Cannon, a nuclear missile and a firestorm never came to the clients.
struct ReplicatedScorch
{
	Coord3D position;
	Real radius;
	Int type;                         ///< Scorches

	ReplicatedScorch() : radius(0.0f), type(0) { position.zero(); }
};

void WriteScorchEvent(const ReplicatedScorch& scorch, std::vector<uint8_t>& out);
bool ReadScorchEvent(const std::vector<uint8_t>& event, ReplicatedScorch& out);

/// With the rule ShowsMore: the blast or the flame of a weapon, which throws down or lights the trees and the grass that
/// only the clients draw.
struct ReplicatedFoliageHit
{
	Coord3D position;
	Real radius;
	Bool fire;
	UnsignedInt ago;                  ///< Logic frames since it happened: a player learns of it as he sees the place

	ReplicatedFoliageHit() : radius(0.0f), fire(FALSE), ago(0) { position.zero(); }
};

void WriteFoliageHitEvent(const ReplicatedFoliageHit& hit, std::vector<uint8_t>& out);
bool ReadFoliageHitEvent(const std::vector<uint8_t>& event, ReplicatedFoliageHit& out);

/// With the rule ShowsMore: an object uses a special power, whose name rises over it.
struct ReplicatedAbility
{
	UnsignedInt objectID;
	Int ownerIndex;
	AsciiString power;
	Coord3D position;                 ///< Of the object
	Bool hasTarget;                   ///< Only for those who watch: the camera of the match goes to see it
	Coord3D target;

	ReplicatedAbility() : objectID(0), ownerIndex(-1), hasTarget(FALSE) { position.zero(); target.zero(); }
};

void WriteAbilityEvent(const ReplicatedAbility& ability, std::vector<uint8_t>& out);
bool ReadAbilityEvent(const std::vector<uint8_t>& event, ReplicatedAbility& out);

void WriteFloatingTextEvent(const ReplicatedFloatingText& text, std::vector<uint8_t>& out);
bool ReadFloatingTextEvent(const std::vector<uint8_t>& event, ReplicatedFloatingText& out);

/// TheSuperHackers @bugfix tedovichka 09/11/2026 A 2D animation that the game logic shows over a place for a while
/// (InGameUI::addWorldAnimation), like the dollar that rises where a crate of money was picked up, as on a supply drop
/// zone, or the icon over each vehicle that an Emergency Repair heals. The players who see the place get it.
struct ReplicatedWorldAnimation
{
	AsciiString animation;            ///< The name of its Anim2DTemplate
	Coord3D position;
	UnsignedInt options;              ///< WorldAnimationOptions
	Real durationInSeconds;
	Real zRisePerSecond;

	ReplicatedWorldAnimation() : options(0), durationInSeconds(0.0f), zRisePerSecond(0.0f) { position.zero(); }
};

void WriteWorldAnimationEvent(const ReplicatedWorldAnimation& animation, std::vector<uint8_t>& out);
bool ReadWorldAnimationEvent(const std::vector<uint8_t>& event, ReplicatedWorldAnimation& out);
/// Shows the animation on the client, as the logic of a game would have.
void PlayReplicatedWorldAnimation(const ReplicatedWorldAnimation& animation);

/// The border of the map in use, an index of the boundaries of the map file: a script may switch to another one
/// (ScriptActions::doBorderSwitch), and the camera and the radar of the client keep to it as those of the server do.
void WriteMapBoundaryEvent(Int boundary, std::vector<uint8_t>& out);
bool ReadMapBoundaryEvent(const std::vector<uint8_t>& event, Int& boundary);

void WriteScriptUIEvent(const ReplicatedScriptUI& ui, std::vector<uint8_t>& out);
/// What the scripts of the map allow to build and the buttons they put into command sets, all of it: the command
/// bar of the client shows what that of the server would, as in the original game, where every client ran the scripts.
void WriteScriptCommandsEvent(std::vector<uint8_t>& out);
bool ApplyScriptCommandsEvent(const std::vector<uint8_t>& event);
bool ReadScriptUIEvent(const std::vector<uint8_t>& event, ReplicatedScriptUI& out);
/// On the client: shows what the script showed on the server.
void ApplyScriptUI(const ReplicatedScriptUI& ui);

#endif // RTS_HAS_AUTHORITATIVE_SERVER
