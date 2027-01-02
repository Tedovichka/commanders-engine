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

#include "GameNetwork/NetAuthorityEngine.h"

#include <algorithm>

#include "gitinfo.h"

#include "Common/GameRules.h"
#include "Common/AudioEventInfo.h"
#include "Common/AudioEventRTS.h"
#include "Common/DrawModule.h"
#include "Common/GlobalData.h"
#include "Common/Energy.h"
#include "Common/GameAudio.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ScoreKeeper.h"
#include "Common/SpecialPower.h"
#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "Common/Science.h"
#include "Common/Upgrade.h"
#include "GameClient/Drawable.h"
#include "GameClient/FXList.h"
#include "GameClient/ParticleSys.h"
#include "GameClient/Eva.h"
#include "GameClient/GameText.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Anim2D.h"
#include "GameLogic/ScriptEngine.h"
#include "Common/Radar.h"
#include "WWMath/matrix3d.h"
#include "GameClient/GameClient.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/ObjectCreationList.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Weapon.h"
#include "Common/PlayerTemplate.h"
#include "Common/GameLog.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/BattlePlanUpdate.h"
#include "GameLogic/Module/ChinookAIUpdate.h"
#include "GameLogic/Module/BodyModule.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/Module/DozerAIUpdate.h"
#include "GameLogic/Module/SlowDeathBehavior.h"
#include "GameLogic/Module/UpdateModule.h"
#include "GameLogic/Module/LaserUpdate.h"
#include "GameLogic/Module/OCLUpdate.h"
#include "GameLogic/Module/ProjectileStreamUpdate.h"
#include "GameLogic/Module/SpecialAbilityUpdate.h"
#include "GameLogic/Module/StickyBombUpdate.h"
#include "GameLogic/Module/SubObjectsUpgrade.h"
#include "GameLogic/Module/SpecialPowerModule.h"
#include "GameLogic/Module/SpecialPowerUpdateModule.h"
#include "GameLogic/Module/StealthUpdate.h"
#include "GameLogic/Module/SupplyWarehouseDockUpdate.h"
#include "GameLogic/Module/UpgradeModule.h"
#include "GameClient/ControlBar.h"

#include "UpgradeSync.h"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <unordered_map>

using namespace NetAuthority;

namespace
{

FILE* s_authorityLog = nullptr;
UnsignedInt s_authorityLogStart = 0;

// Object status bits that any observer of the object may know. The bit position in
// EntityState::publicStatus is the index in this list.
const ObjectStatusTypes PUBLIC_STATUS[] =
{
	OBJECT_STATUS_UNDER_CONSTRUCTION,
	OBJECT_STATUS_SOLD,
	OBJECT_STATUS_RECONSTRUCTING,
	OBJECT_STATUS_DESTROYED,
	OBJECT_STATUS_AIRBORNE_TARGET,
	OBJECT_STATUS_STEALTHED,
	OBJECT_STATUS_DETECTED,
	// TheSuperHackers @bugfix tedovichka 08/11/2026 What may not be targeted or selected, like a hijacker in the car he
	// took, a mine nobody detected or a slave of a spawner: the client chooses its targets and selections by them.
	OBJECT_STATUS_MASKED,
	OBJECT_STATUS_UNSELECTABLE,
};
const size_t PUBLIC_STATUS_COUNT = sizeof(PUBLIC_STATUS) / sizeof(PUBLIC_STATUS[0]);

// Not an object status bit: the object is dying. It stays in the world for its death animation,
// but nobody can select or command it.
const uint32_t PUBLIC_STATUS_EFFECTIVELY_DEAD = 1u << 31;
// Not an object status bit either: an EMP, a hacker, subdual or a lack of power disabled the object,
// which the game shows with a dark tint.
const uint32_t PUBLIC_STATUS_DISABLED = 1u << 30;
// Two bits for the look of a unit in a horde, the decal that HordeUpdate puts under it on the
// server: none, the horde, the horde with nationalism, or with fanaticism.
const uint32_t PUBLIC_STATUS_HORDE_SHIFT = 28;
const uint32_t PUBLIC_STATUS_HORDE = 3u << PUBLIC_STATUS_HORDE_SHIFT;
enum HordeLook { HORDE_LOOK_NONE, HORDE_LOOK_HORDE, HORDE_LOOK_NATIONALISM, HORDE_LOOK_FANATICISM };
// The same two bits of a dead object with the rule BodiesKeepMomentum, whose client draws the end of a body itself and burns it
// away or leaves it lying where the logic sinks it into the ground: the body starts to go, it is a plane that lies where it came
// down and leaves no hulk, or a helicopter that lies there until it blows up.
enum DeathLook { DEATH_LOOK_NONE, DEATH_LOOK_GOING, DEATH_LOOK_DOWN_WITHOUT_HULK, DEATH_LOOK_LYING };
// The burning takes 2.2 seconds, so that it starts that long before the body is gone.
const UnsignedInt BODY_BURN_FRAMES = 66;
// Four bits each for the projectiles that a launcher shows on its model, like the rocket of a Scorpion,
// the missile of a Tomahawk or of a SCUD launcher and the missiles of a SCUD Storm: for the primary and
// the secondary weapon, the rounds left in the clip and the size of the clip, 0 for none.
const uint32_t PUBLIC_STATUS_CLIP_SHIFT = 12;
const uint32_t PUBLIC_STATUS_CLIP = 0xFFFFu << PUBLIC_STATUS_CLIP_SHIFT;
const Int PUBLIC_STATUS_CLIP_MAX = 15;
uint32_t clipShift(WeaponSlotType slot) { return PUBLIC_STATUS_CLIP_SHIFT + 8 * static_cast<uint32_t>(slot); }
// Weapon bonuses that a propaganda tower gives the units near it, which show its icon over them, a red
// cross: enthusiastic, and subliminal with the upgrade of the tower.
const uint32_t PUBLIC_STATUS_ENTHUSIASTIC = 1u << 10;
const uint32_t PUBLIC_STATUS_SUBLIMINAL = 1u << 11;
// TheSuperHackers @bugfix tedovichka 04/11/2026 Not an object status bit: Jarmen Kell or a Neutron shell killed
// the crew of the vehicle (DISABLED_UNMANNED), and any infantry may get in and take it, which the client asks
// (ActionManager::canEnterObject) before it orders the entering. Without the bit, no infantry could be sent in.
const uint32_t PUBLIC_STATUS_UNMANNED = 1u << 9;
static_assert(PUBLIC_STATUS_COUNT <= 9, "The unmanned bit and the bonuses of a propaganda tower must not overlap the status bits");
static_assert(PUBLIC_STATUS_COUNT < PUBLIC_STATUS_CLIP_SHIFT, "The bits of the clips, the horde, the dead and the disabled must not overlap the status bits");
static_assert(PUBLIC_STATUS_CLIP_SHIFT + 16 <= PUBLIC_STATUS_HORDE_SHIFT, "The bits of the clips must not overlap those of the horde");
static_assert(PRIMARY_WEAPON == 0 && SECONDARY_WEAPON == 1, "The clips of the primary and the secondary weapon");

uint32_t publicStatusBit(ObjectStatusTypes status)
{
	for (size_t i = 0; i < PUBLIC_STATUS_COUNT; ++i)
	{
		if (PUBLIC_STATUS[i] == status)
			return 1u << i;
	}
	return 0;
}

const size_t MAX_NAME_LENGTH = 256;

void writeString(ByteWriter& writer, const AsciiString& text)
{
	const size_t length = static_cast<size_t>(text.getLength()) < MAX_NAME_LENGTH ? static_cast<size_t>(text.getLength()) : MAX_NAME_LENGTH;
	writer.writeVarU64(length);
	writer.writeBytes(reinterpret_cast<const uint8_t*>(text.str()), length);
}

bool readString(ByteReader& reader, AsciiString& out)
{
	uint64_t length;
	const uint8_t* bytes;
	if (!reader.readVarU64(length) || length > MAX_NAME_LENGTH || !reader.readBytes(static_cast<size_t>(length), bytes))
		return false;
	char buffer[MAX_NAME_LENGTH + 1];
	for (size_t i = 0; i < static_cast<size_t>(length); ++i)
	{
		// Names come from INI files. Anything else is malformed.
		if (bytes[i] < 0x20 || bytes[i] > 0x7E)
			return false;
		buffer[i] = static_cast<char>(bytes[i]);
	}
	buffer[length] = '\0';
	out.set(buffer);
	return true;
}

uint32_t readDeathLook(const Object& object)
{
	uint32_t look = DEATH_LOOK_NONE;
#if RTS_ZEROHOUR
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		const SlowDeathBehaviorInterface* death = (*module)->getSlowDeathBehaviorInterface();
		if (death == nullptr)
			continue;
		if (death->isBodyGoing(BODY_BURN_FRAMES))
			return DEATH_LOOK_GOING;
		if (death->isDownWithoutHulk())
			look = DEATH_LOOK_DOWN_WITHOUT_HULK;
	}
#endif
	if (look == DEATH_LOOK_NONE && object.isKindOf(KINDOF_AIRCRAFT) && object.isDisabledByType(DISABLED_HELD))
		look = DEATH_LOOK_LYING;
	return look;
}

uint32_t readPublicStatus(const Object& object)
{
	uint32_t bits = 0;
	for (size_t i = 0; i < PUBLIC_STATUS_COUNT; ++i)
	{
		if (object.testStatus(PUBLIC_STATUS[i]))
			bits |= 1u << i;
	}
	if (object.isEffectivelyDead())
	{
		bits |= PUBLIC_STATUS_EFFECTIVELY_DEAD;
		if (GameRules::has(GameRules::BODIES_KEEP_MOMENTUM))
			bits |= readDeathLook(object) << PUBLIC_STATUS_HORDE_SHIFT;
	}
	if (object.isDisabledByType(DISABLED_EMP) || object.isDisabledByType(DISABLED_HACKED) || object.isDisabledByType(DISABLED_SUBDUED)
		|| object.isDisabledByType(DISABLED_UNDERPOWERED))
		bits |= PUBLIC_STATUS_DISABLED;
	if (object.isDisabledByType(DISABLED_UNMANNED))
		bits |= PUBLIC_STATUS_UNMANNED;
	// HordeUpdate gives a unit in a horde the bonus of the horde and, under its drawable, the decal of
	// the horde, of nationalism or of fanaticism; not to the riders of an overlord, not when a
	// script hid the icons, and not under the dead, who keep the bonus and lose the decal.
	if (!object.isEffectivelyDead() && object.testWeaponBonusCondition(WEAPONBONUSCONDITION_HORDE) && !object.isKindOf(KINDOF_PORTABLE_STRUCTURE)
		&& TheGameLogic->getDrawIconUI())
	{
		uint32_t look = HORDE_LOOK_HORDE;
		if (object.testWeaponBonusCondition(WEAPONBONUSCONDITION_NATIONALISM))
			look = object.testWeaponBonusCondition(WEAPONBONUSCONDITION_FANATICISM) ? HORDE_LOOK_FANATICISM : HORDE_LOOK_NATIONALISM;
		bits |= look << PUBLIC_STATUS_HORDE_SHIFT;
	}
	if (object.testWeaponBonusCondition(WEAPONBONUSCONDITION_ENTHUSIASTIC))
		bits |= PUBLIC_STATUS_ENTHUSIASTIC;
	if (object.testWeaponBonusCondition(WEAPONBONUSCONDITION_SUBLIMINAL))
		bits |= PUBLIC_STATUS_SUBLIMINAL;
	// The logic of the weapon shows and hides the projectiles of the clip on the model, for the slots
	// whose model shows them; the client, which fires no weapons, gets the rounds left and the clip.
	const Drawable* drawable = object.getDrawable();
	for (Int slot = PRIMARY_WEAPON; drawable != nullptr && slot <= SECONDARY_WEAPON; ++slot)
	{
		const WeaponSlotType weaponSlot = static_cast<WeaponSlotType>(slot);
		const Weapon* weapon = drawable->showsProjectiles(weaponSlot) ? object.getWeaponInWeaponSlot(weaponSlot) : nullptr;
		if (weapon == nullptr || weapon->getClipSize() <= 0 || weapon->getClipSize() > PUBLIC_STATUS_CLIP_MAX)
			continue;
		const uint32_t clip = static_cast<uint32_t>(weapon->getClipSize());
		const uint32_t left = std::min<uint32_t>(weapon->friend_peekRemainingAmmo(), clip);
		bits |= (left | (clip << 4)) << clipShift(weaponSlot);
	}
	return bits;
}

void readModelConditions(const ModelConditionFlags& flags, uint64_t out[2])
{
	static_assert(MODELCONDITION_COUNT <= 128, "the state has room for 128 model conditions");
	UnsignedInt64 words[2];
	flags.toUnsignedInt64s(words, 2);
	out[0] = words[0];
	out[1] = words[1];
}

} // namespace

// ------------------------------------------------------------------------------------------------
void OpenAuthorityLog(const char* configPath)
{
	if (s_authorityLog != nullptr)
		std::fclose(s_authorityLog);
	std::string path = configPath != nullptr ? configPath : "authority";
	path += ".log";
	s_authorityLog = std::fopen(path.c_str(), "w");
	s_authorityLogStart = GetTickCount();
	GameLog::write("The log of the match goes to %s too", path.c_str());

	// The first line tells which build wrote the log.
	AuthorityLog("build %s%s, revision %d, commit date %s", GitShortSHA1, GitUncommittedChanges ? " with uncommitted changes" : "",
		GitRevision, GitCommitDate);
}

void AuthorityLog(const char* format, ...)
{
	char line[1024];
	va_list args;
	va_start(args, format);
	std::vsnprintf(line, sizeof(line), format, args);
	va_end(args);

	const UnsignedInt elapsed = GetTickCount() - s_authorityLogStart;
	if (s_authorityLog != nullptr)
	{
		std::fprintf(s_authorityLog, "[%6u.%03u] %s\n", elapsed / 1000, elapsed % 1000, line);
		std::fflush(s_authorityLog);
	}
	// TheSuperHackers @feature tedovichka 02/11/2026 The log of the game has the matches of its run as well.
	GameLog::writeLine(line);
	std::printf("%s\n", line);
	std::fflush(stdout);
}

// ------------------------------------------------------------------------------------------------
bool EngineCommandPolicy::isCommandAllowed(int, const CommandMessage& command) const
{
	const UnsignedInt type = command.type;
	if (type == ENGINE_COMMAND_VOTE)
		return true;
	if (type <= GameMessage::MSG_BEGIN_NETWORK_MESSAGES || type >= GameMessage::MSG_BEGIN_DEBUG_NETWORK_MESSAGES)
		return false;
	if (type == GameMessage::MSG_LOGIC_CRC || type == GameMessage::MSG_SET_REPLAY_CAMERA)
		return false;
	// TheSuperHackers @bugfix tedovichka 03/11/2026 Retaliation is the setting of the sender's own player, which the
	// server knows: one boolean and nothing else, whichever arguments the game reads (see CreateGameMessage). The
	// logic would read arguments that a shorter command lacks.
	if (type == GameMessage::MSG_ENABLE_RETALIATION_MODE)
		return command.arguments.size() == 1 && command.arguments[0].type == COMMAND_ARG_BOOLEAN;
	// Numbers that no client of the game sends: not a number, infinite, or far beyond any map, which
	// would only feed the logic values it never met.
	const float limit = 1.0e7f;
	for (size_t i = 0; i < command.arguments.size(); ++i)
	{
		const CommandArgument& argument = command.arguments[i];
		const int reals = argument.type == COMMAND_ARG_REAL ? 1 : argument.type == COMMAND_ARG_LOCATION ? 3 : 0;
		for (int j = 0; j < reals; ++j)
		{
			const float value = argument.real[j];
			if (!(value > -limit && value < limit))
				return false;
		}
	}
	// TheSuperHackers @bugfix tedovichka 05/11/2026 The replay writes the runs of arguments of one type, of 255 at most,
	// and their number in a byte (GameMessageParser): a command of more runs, which no client of the game sends, would
	// leave a replay that cannot be read.
	size_t runs = 0;
	size_t runLength = 0;
	for (size_t i = 0; i < command.arguments.size(); ++i)
	{
		if (i == 0 || command.arguments[i].type != command.arguments[i - 1].type || runLength == 255)
		{
			++runs;
			runLength = 0;
		}
		++runLength;
	}
	return runs <= 255;
}

// ------------------------------------------------------------------------------------------------
namespace
{

/// EntityInfo::oracleKind as ReadReplicatedEntity reads it for the EngineVisibilityOracle.
enum EntityVisibility
{
	VISIBILITY_UNREAD = 0,  ///< canSeeEntity asks the object itself
	VISIBILITY_HIDDEN,      ///< Hidden from all but allies: a beacon, or inside an enclosing container
	VISIBILITY_CLEAR,       ///< Seen by every player: always visible, or outside the partition manager
	VISIBILITY_SHROUD,      ///< oracleData is the PartitionData of the object, whose shroud status decides
	VISIBILITY_RIDER        ///< As VISIBILITY_SHROUD, of the container the object rides on
};

} // namespace

EngineVisibilityOracle::EngineVisibilityOracle() : m_alliesFrame(~0u), m_alliesPlayers(0), m_cellCount(0), m_firstCell(nullptr), m_cellGeneration(0),
	m_check(false), m_checkAnswers(0), m_checkDiffers(0)
{
	for (Int i = 0; i < MAX_PLAYER_COUNT; ++i)
		m_allies[i] = 0;
}

void EngineVisibilityOracle::prepareFrame()
{
	m_alliesPlayers = std::min<Int>(ThePlayerList->getPlayerCount(), MAX_PLAYER_COUNT);
	for (Int player = 0; player < m_alliesPlayers; ++player)
	{
		m_allies[player] = 0;
		for (Int other = 0; other < m_alliesPlayers; ++other)
		{
			if (areAlliesNow(player, other))
				m_allies[player] |= static_cast<UnsignedInt64>(1) << other;
		}
	}
	m_alliesFrame = TheGameLogic->getFrame();

	// A new frame for the table of the cells, which the cells of the partition manager fill when first asked.
	const Int cellCount = ThePartitionManager != nullptr ? ThePartitionManager->getCellCountX() * ThePartitionManager->getCellCountY() : 0;
	if (cellCount != m_cellCount)
	{
		m_cellVisibility.reset(cellCount > 0 ? new CellVisibility[cellCount] : nullptr);
		for (Int i = 0; i < cellCount; ++i)
		{
			m_cellVisibility[i].stamp.store(0, std::memory_order_relaxed);
			m_cellVisibility[i].clearFor.store(0, std::memory_order_relaxed);
		}
		m_cellCount = cellCount;
	}
	if (++m_cellGeneration == 0)
	{
		for (Int i = 0; i < m_cellCount; ++i)
			m_cellVisibility[i].stamp.store(0, std::memory_order_relaxed);
		m_cellGeneration = 1;
	}
	m_firstCell = m_cellCount > 0 ? ThePartitionManager->getCellAt(0, 0) : nullptr;
}

// An entity of this frame carries its object, which no logic has destroyed since.
static const Object* ObjectOf(const EntityInfo& entity)
{
	if (entity.source != nullptr)
		return static_cast<const Object*>(entity.source);
	return TheGameLogic->findObjectByID(static_cast<ObjectID>(entity.id));
}

// PartitionData::getShroudedStatus of the entity, which only computes when the status is invalid.
static ObjectShroudStatus ShroudedStatusOf(int player, const EntityInfo& entity)
{
	PartitionData* partition = static_cast<PartitionData*>(const_cast<void*>(entity.oracleData));
	const ObjectShroudStatus status = partition->peekShroudedStatus(player);
	return status != OBJECTSHROUD_INVALID ? status : partition->getShroudedStatus(player);
}

bool EngineVisibilityOracle::canSeeEntity(int player, const EntityInfo& entity) const
{
	if (isBlind(player))
		return false;
	bool seen;
	switch (entity.oracleKind)
	{
		case VISIBILITY_HIDDEN:
			seen = false;
			break;
		case VISIBILITY_CLEAR:
			seen = true;
			break;
		case VISIBILITY_SHROUD:
		case VISIBILITY_RIDER:
		{
			const ObjectShroudStatus status = ShroudedStatusOf(player, entity);
			seen = status == OBJECTSHROUD_CLEAR || status == OBJECTSHROUD_PARTIAL_CLEAR;
			break;
		}
		default:
			return canSeeObject(player, entity);
	}
	// A second getShroudedStatus() of the same object and player in a frame returns the first status.
	if (m_check)
		countCheck(seen == canSeeObject(player, entity));
	return seen;
}

void EngineVisibilityOracle::countCheck(bool same) const
{
	m_checkAnswers.fetch_add(1, std::memory_order_relaxed);
	if (!same)
		m_checkDiffers.fetch_add(1, std::memory_order_relaxed);
}

void EngineVisibilityOracle::takeCheck(UnsignedInt64& answers, UnsignedInt64& differ)
{
	answers = m_checkAnswers.exchange(0);
	differ = m_checkDiffers.exchange(0);
}

bool EngineVisibilityOracle::canSeeObject(int player, const EntityInfo& entity) const
{
	// Beacons are for the allies of their player, who get them before this check.
	if (entity.forAlliesOnly)
		return false;

	const Object* object = ObjectOf(entity);
	if (object == nullptr)
		return false;

	// An object inside a container has left the partition manager, which then calls it visible
	// to everyone. Other players see only riders on top of a container that they see themselves.
	// The owner and allies get their objects anyway, before this check.
	for (Int depth = 0; depth < 8 && object->getContainedBy() != nullptr; ++depth)
	{
		const Object* container = object->getContainedBy();
		const ContainModuleInterface* contain = container->getContain();
		if (contain == nullptr || contain->isEnclosingContainerFor(object))
			return false;
		object = container;
	}

	const ObjectShroudStatus status = object->getShroudedStatus(player);
	return status == OBJECTSHROUD_CLEAR || status == OBJECTSHROUD_PARTIAL_CLEAR;
}

bool EngineVisibilityOracle::canSeeInFog(int player, const EntityInfo& entity) const
{
	if (isBlind(player))
		return false;
	// The partition manager already decides what the fog shows: immobile neutral objects, and
	// immobile objects of other players that this player saw before. Units and mines stay hidden.
	// So do the beacons of others, which the game shows only to allies.
	// The status of an object outside containers, which is no beacon, is that of its own PartitionData.
	if (entity.oracleKind == VISIBILITY_SHROUD)
	{
		const bool fogged = ShroudedStatusOf(player, entity) == OBJECTSHROUD_FOGGED;
		if (m_check)
			countCheck(fogged == (ObjectOf(entity)->getShroudedStatus(player) == OBJECTSHROUD_FOGGED));
		return fogged;
	}
	const Object* object = ObjectOf(entity);
	return object != nullptr && object->getShroudedStatus(player) == OBJECTSHROUD_FOGGED && !entity.forAlliesOnly;
}

bool EngineVisibilityOracle::canSeeLocation(int player, int32_t x, int32_t y) const
{
	if (isBlind(player))
		return false;
	Coord3D location;
	location.x = dequantizePosition(x);
	location.y = dequantizePosition(y);
	location.z = 0.0f;
	return ThePartitionManager->getShroudStatusForPlayer(player, &location) == CELLSHROUD_CLEAR;
}

int32_t EngineVisibilityOracle::locationKey(int32_t x, int32_t y) const
{
	if (ThePartitionManager == nullptr)
		return -1;
	// The cell that canSeeLocation() asks.
	Coord3D location;
	location.x = dequantizePosition(x);
	location.y = dequantizePosition(y);
	location.z = 0.0f;
	Int cellX, cellY;
	ThePartitionManager->worldToCell(location.x, location.y, &cellX, &cellY);
	if (ThePartitionManager->getCellAt(cellX, cellY) == nullptr)
		return -1;
	return cellY * ThePartitionManager->getCellCountX() + cellX;
}

bool EngineVisibilityOracle::canSeeLocationKey(int player, int32_t key, int32_t x, int32_t y) const
{
	if (isBlind(player))
		return false;
	if (m_check)
	{
		const bool seen = canSeeLocationKeyOf(player, key, x, y);
		countCheck(seen == canSeeLocation(player, x, y) && key == locationKey(x, y));
		return seen;
	}
	return canSeeLocationKeyOf(player, key, x, y);
}

bool EngineVisibilityOracle::canSeeLocationKeyOf(int player, int32_t key, int32_t x, int32_t y) const
{
	if (key < 0 || key >= m_cellCount || player < 0 || player >= m_alliesPlayers || m_firstCell == nullptr
		|| m_alliesFrame != TheGameLogic->getFrame())
		return canSeeLocation(player, x, y);

	// Threads that ask for the same cell at once take the same players from it.
	CellVisibility& cell = m_cellVisibility[key];
	UnsignedInt64 clearFor;
	if (cell.stamp.load(std::memory_order_acquire) == m_cellGeneration)
		clearFor = cell.clearFor.load(std::memory_order_relaxed);
	else
	{
		clearFor = m_firstCell[key].getClearPlayers(m_alliesPlayers);
		cell.clearFor.store(clearFor, std::memory_order_relaxed);
		cell.stamp.store(m_cellGeneration, std::memory_order_release);
	}
	return ((clearFor >> player) & 1) != 0;
}

bool EngineVisibilityOracle::canSeeEntityPerEntity(const EntityInfo& entity) const
{
	// The shroud status of each player of an object changes only for the object, in a headless game,
	// whose objects have no ghost objects (GameLogic makes the dummy manager of them). A rider asks for
	// the status of its container, which the container asks for too.
	if (!TheGlobalData->m_headless)
		return false;
	return entity.oracleKind == VISIBILITY_HIDDEN || entity.oracleKind == VISIBILITY_CLEAR || entity.oracleKind == VISIBILITY_SHROUD;
}

bool EngineVisibilityOracle::areAllies(int player, int otherPlayer) const
{
	if (m_alliesFrame == TheGameLogic->getFrame() && player >= 0 && player < m_alliesPlayers && otherPlayer >= 0
		&& otherPlayer < m_alliesPlayers)
		return (m_allies[player] & (static_cast<UnsignedInt64>(1) << otherPlayer)) != 0;
	return areAlliesNow(player, otherPlayer);
}

bool EngineVisibilityOracle::areAlliesNow(int player, int otherPlayer)
{
	const Player* a = ThePlayerList->getNthPlayer(player);
	const Player* b = ThePlayerList->getNthPlayer(otherPlayer);
	if (a == nullptr || b == nullptr)
		return false;
	// Generals shares vision only with mutual allies.
	return a->getRelationship(b->getDefaultTeam()) == ALLIES && b->getRelationship(a->getDefaultTeam()) == ALLIES;
}

// ------------------------------------------------------------------------------------------------
// TheSuperHackers @bugfix tedovichka 02/11/2026 The orders that name an upgrade or a science carry its
// name key, which the server read as its own. The client and the server agree on the order of the
// upgrades and the sciences of the INI files, but not on their keys: the engine hands those out in the
// order that names are first asked for, and the client with its menus asks for other names first than
// the server without them. So no upgrade was researched and no science bought. The order carries the
// index in the INI files instead, which each side turns into its own key.
namespace
{
Int upgradeIndexOfKey(Int key)
{
	Int index = 0;
	for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext(), ++index)
		if (static_cast<Int>(upgrade->getUpgradeNameKey()) == key)
			return index;
	return -1;
}

Int upgradeKeyOfIndex(Int index)
{
	Int i = 0;
	for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext(), ++i)
		if (i == index)
			return static_cast<Int>(upgrade->getUpgradeNameKey());
	return static_cast<Int>(NAMEKEY_INVALID);
}

Int scienceIndexOfType(Int type)
{
	const std::vector<AsciiString> names = TheScienceStore->friend_getScienceNames();
	for (size_t i = 0; i < names.size(); ++i)
		if (static_cast<Int>(TheScienceStore->getScienceFromInternalName(names[i])) == type)
			return static_cast<Int>(i);
	return -1;
}

Int scienceTypeOfIndex(Int index)
{
	const std::vector<AsciiString> names = TheScienceStore->friend_getScienceNames();
	if (index < 0 || static_cast<size_t>(index) >= names.size())
		return static_cast<Int>(SCIENCE_INVALID);
	return static_cast<Int>(TheScienceStore->getScienceFromInternalName(names[static_cast<size_t>(index)]));
}

// The argument of an order that names an upgrade or a science, or -1.
Int namedArgument(UnsignedInt type, Bool& science)
{
	science = type == GameMessage::MSG_PURCHASE_SCIENCE;
	switch (type)
	{
		case GameMessage::MSG_QUEUE_UPGRADE: return 1;
		case GameMessage::MSG_CANCEL_UPGRADE: return 0;
		case GameMessage::MSG_PURCHASE_SCIENCE: return 0;
		default: return -1;
	}
}
} // namespace

Int PortableOrderArgument(UnsignedInt type, Int argument, Int value)
{
	Bool science;
	if (argument != namedArgument(type, science))
		return value;
	return science ? scienceIndexOfType(value) : upgradeIndexOfKey(value);
}

Int LocalOrderArgument(UnsignedInt type, Int argument, Int value)
{
	Bool science;
	if (argument != namedArgument(type, science))
		return value;
	return science ? scienceTypeOfIndex(value) : upgradeKeyOfIndex(value);
}

void ConvertToCommandMessage(const GameMessage& message, CommandMessage& out)
{
	out.type = static_cast<uint32_t>(message.getType());
	out.arguments.clear();
	const Int count = message.getArgumentCount();
	for (Int i = 0; i < count; ++i)
	{
		const GameMessageArgumentType* data = message.getArgument(i);
		CommandArgument argument;
		switch (message.getArgumentDataType(i))
		{
			case ARGUMENTDATATYPE_INTEGER:
				argument.type = COMMAND_ARG_INTEGER;
				argument.integer[0] = data->integer;
				break;
			case ARGUMENTDATATYPE_REAL:
				argument.type = COMMAND_ARG_REAL;
				argument.real[0] = data->real;
				break;
			case ARGUMENTDATATYPE_BOOLEAN:
				argument.type = COMMAND_ARG_BOOLEAN;
				argument.integer[0] = data->boolean ? 1 : 0;
				break;
			case ARGUMENTDATATYPE_OBJECTID:
				argument.type = COMMAND_ARG_OBJECTID;
				argument.integer[0] = static_cast<int32_t>(data->objectID);
				break;
			case ARGUMENTDATATYPE_DRAWABLEID:
				argument.type = COMMAND_ARG_DRAWABLEID;
				argument.integer[0] = static_cast<int32_t>(data->drawableID);
				break;
			case ARGUMENTDATATYPE_TEAMID:
				argument.type = COMMAND_ARG_TEAMID;
				argument.integer[0] = static_cast<int32_t>(data->teamID);
				break;
			case ARGUMENTDATATYPE_LOCATION:
				argument.type = COMMAND_ARG_LOCATION;
				argument.real[0] = data->location.x;
				argument.real[1] = data->location.y;
				argument.real[2] = data->location.z;
				break;
			case ARGUMENTDATATYPE_PIXEL:
				argument.type = COMMAND_ARG_PIXEL;
				argument.integer[0] = data->pixel.x;
				argument.integer[1] = data->pixel.y;
				break;
			case ARGUMENTDATATYPE_PIXELREGION:
				argument.type = COMMAND_ARG_PIXELREGION;
				argument.integer[0] = data->pixelRegion.lo.x;
				argument.integer[1] = data->pixelRegion.lo.y;
				argument.integer[2] = data->pixelRegion.hi.x;
				argument.integer[3] = data->pixelRegion.hi.y;
				break;
			case ARGUMENTDATATYPE_TIMESTAMP:
				argument.type = COMMAND_ARG_TIMESTAMP;
				argument.integer[0] = static_cast<int32_t>(data->timestamp);
				break;
			case ARGUMENTDATATYPE_WIDECHAR:
				argument.type = COMMAND_ARG_WIDECHAR;
				argument.integer[0] = static_cast<int32_t>(data->wChar);
				break;
			default:
				continue;
		}
		out.arguments.push_back(argument);
	}
	Bool science;
	const Int named = namedArgument(out.type, science);
	if (named >= 0 && static_cast<size_t>(named) < out.arguments.size() && out.arguments[static_cast<size_t>(named)].type == COMMAND_ARG_INTEGER)
	{
		int32_t& value = out.arguments[static_cast<size_t>(named)].integer[0];
		value = science ? scienceIndexOfType(value) : upgradeIndexOfKey(value);
	}
}

GameMessage* CreateGameMessage(const CommandMessage& command, Int playerIndex)
{
	GameMessage* message = newInstance(GameMessage)(static_cast<GameMessage::Type>(command.type));
	message->friend_setPlayerIndex(playerIndex);
#if RETAIL_COMPATIBLE_CRC
	// The retail game names the player of Retaliation in the message, which the client of a server leaves to the server.
	if (command.type == GameMessage::MSG_ENABLE_RETALIATION_MODE)
		message->appendIntegerArgument(playerIndex);
#endif
	Bool science;
	const Int named = namedArgument(command.type, science);
	for (size_t i = 0; i < command.arguments.size(); ++i)
	{
		CommandArgument argument = command.arguments[i];
		if (static_cast<Int>(i) == named && argument.type == COMMAND_ARG_INTEGER)
			argument.integer[0] = science ? scienceTypeOfIndex(argument.integer[0]) : upgradeKeyOfIndex(argument.integer[0]);
		switch (argument.type)
		{
			case COMMAND_ARG_INTEGER:
				message->appendIntegerArgument(argument.integer[0]);
				break;
			case COMMAND_ARG_REAL:
				message->appendRealArgument(argument.real[0]);
				break;
			case COMMAND_ARG_BOOLEAN:
				message->appendBooleanArgument(argument.integer[0] != 0);
				break;
			case COMMAND_ARG_OBJECTID:
				message->appendObjectIDArgument(static_cast<ObjectID>(argument.integer[0]));
				break;
			case COMMAND_ARG_DRAWABLEID:
				message->appendDrawableIDArgument(static_cast<DrawableID>(argument.integer[0]));
				break;
			case COMMAND_ARG_TEAMID:
				message->appendTeamIDArgument(static_cast<UnsignedInt>(argument.integer[0]));
				break;
			case COMMAND_ARG_LOCATION:
			{
				Coord3D location;
				location.x = argument.real[0];
				location.y = argument.real[1];
				location.z = argument.real[2];
				message->appendLocationArgument(location);
				break;
			}
			case COMMAND_ARG_PIXEL:
			{
				ICoord2D pixel;
				pixel.x = argument.integer[0];
				pixel.y = argument.integer[1];
				message->appendPixelArgument(pixel);
				break;
			}
			case COMMAND_ARG_PIXELREGION:
			{
				IRegion2D region;
				region.lo.x = argument.integer[0];
				region.lo.y = argument.integer[1];
				region.hi.x = argument.integer[2];
				region.hi.y = argument.integer[3];
				message->appendPixelRegionArgument(region);
				break;
			}
			case COMMAND_ARG_TIMESTAMP:
				message->appendTimestampArgument(static_cast<UnsignedInt>(argument.integer[0]));
				break;
			case COMMAND_ARG_WIDECHAR:
				message->appendWideCharArgument(static_cast<WideChar>(argument.integer[0]));
				break;
			default:
				break;
		}
	}
	return message;
}

// ------------------------------------------------------------------------------------------------
// TheSuperHackers @performance tedovichka 01/11/2026 The last shot is kept in the object, not in a map by
// id that the state of every object looked up every frame. A shot starts from 0 in both, and the map
// only lost the shots of objects that were gone.
void RecordReplicatedShot(const Object& object, Int weaponSlot, Int barrel)
{
	const uint16_t shot = object.friend_getReplicatedShot();
	// The count goes from 1 to 255 and round again, so that a shot never looks like no shot.
	const uint16_t count = static_cast<uint16_t>((shot & 0xFF) % 255 + 1);
	object.friend_setReplicatedShot(static_cast<uint16_t>(count | ((weaponSlot & 3) << 8) | ((barrel & 63) << 10)));
}

namespace
{

SupplyWarehouseDockUpdate* findSupplyWarehouse(const Object& object)
{
	static const NameKeyType key = TheNameKeyGenerator->nameToKey("SupplyWarehouseDockUpdate");
	return static_cast<SupplyWarehouseDockUpdate*>(object.findUpdateModule(key));
}

} // namespace

void ReadReplicatedEntity(const Object& object, EntityInfo& out)
{
	out.id = static_cast<EntityId>(object.getID());

	EntityState& state = out.state;
	state.templateId = object.getTemplate()->getTemplateID();

	const Player* owner = object.getControllingPlayer();
	state.owner = static_cast<uint8_t>(owner != nullptr ? owner->getPlayerIndex() : 0);

	const Coord3D* position = object.getPosition();
	state.x = quantizePosition(position->x);
	state.y = quantizePosition(position->y);
	state.z = quantizePosition(position->z);
	state.orientation = quantizeAngle(object.getOrientation());

	// Missiles and aircraft point up or down and lean. Objects that stick to the slope of the
	// terrain get that from the same terrain on the client, and structures stand upright.
	state.pitch = 0;
	state.roll = 0;
	state.shot = object.friend_getReplicatedShot();
	if (!object.isKindOf(KINDOF_STRUCTURE) && !object.isKindOf(KINDOF_STICK_TO_TERRAIN_SLOPE))
	{
		const Matrix3D* transform = object.getTransformMatrix();
		const Vector3 forward = transform->Get_X_Vector();
		const Vector3 side = transform->Get_Y_Vector();
		const Vector3 up = transform->Get_Z_Vector();
		// Level and upright, as most are: atan2f gives 0 for both, so it is not asked.
		if (forward.Z != 0.0f)
			state.pitch = quantizeAngle(atan2f(forward.Z, sqrtf(forward.X * forward.X + forward.Y * forward.Y)));
		if (side.Z != 0.0f || up.Z <= 0.0f)
			state.roll = quantizeAngle(atan2f(side.Z, up.Z));
	}

	state.turretAngle = 0;
	state.turretPitch = 0;
	const AIUpdateInterface* ai = object.getAI();
	Real turretAngle = 0.0f;
	Real turretPitch = 0.0f;
	if (ai != nullptr && ai->getTurretRotAndPitch(TURRET_MAIN, &turretAngle, &turretPitch))
	{
		state.turretAngle = quantizeAngle(turretAngle);
		state.turretPitch = quantizeAngle(turretPitch);
	}

	const BodyModuleInterface* body = object.getBodyModule();
	state.health = body != nullptr ? quantizeHealth(body->getHealth(), body->getMaxHealth()) : 0;
	state.veterancy = static_cast<uint8_t>(object.getVeterancyLevel());

	const Drawable* drawable = object.getDrawable();
	if (drawable != nullptr)
		readModelConditions(drawable->getModelConditionFlags(), state.modelCondition);
	else
		state.modelCondition[0] = state.modelCondition[1] = 0;

	state.publicStatus = readPublicStatus(object);
	state.construction = quantizeConstruction(object.getConstructionPercent());
	const Object* container = object.getContainedBy();
	state.container = container != nullptr ? static_cast<EntityId>(container->getID()) : 0;
	state.detail = ReadEntityDetail(object);
	// The client lifts its fog from the vision of the objects, and also through the eyes it spies.
	state.visionSpiedBy = static_cast<uint64_t>(object.getVisionSpiedMask());
	// The logic changes how far some objects see, like a spy drone, whose vision grows from nothing,
	// or the battle plan of search and destroy. A structure under construction sees only itself,
	// which the client knows.
	const Real shroudRange = object.getOwnShroudClearingRange();
	state.shroudRange = shroudRange > 0.0f ? static_cast<uint16_t>(std::min(shroudRange + 0.5f, 65535.0f)) : 0;
	state.look = ReadDrawableLook(object);

	// Anything that does not move stays visible in the fog with its last seen state, like
	// structures and also trees, rocks and other props of the map.
	out.isStructure = object.isKindOf(KINDOF_STRUCTURE) || object.isKindOf(KINDOF_IMMOBILE);
	// TheSuperHackers @bugfix tedovichka 09/11/2026 Disguisers are visible to all players whatever their stealth, as
	// Object::isLogicallyVisible has it: a disguised bomb truck is stealthed so that enemies take it for one of theirs,
	// and no enemy got it at all.
	out.isStealthed = object.testStatus(OBJECT_STATUS_STEALTHED) && !object.isKindOf(KINDOF_DISGUISER);
	// Detection is not tracked per player. A detected object is visible to every player who sees it.
	out.detectedByPlayers = object.testStatus(OBJECT_STATUS_DETECTED) ? ~static_cast<uint64_t>(0) : 0u;
	out.forAlliesOnly = IsBeacon(object);
	out.source = &object;

	// TheSuperHackers @performance tedovichka 01/11/2026 What canSeeEntity() asks of the object for
	// every player that is no ally, every frame, is the same for all players: it is read once, here. An
	// object inside a container has left the partition manager, which then calls it visible to everyone.
	// Other players see only riders on top of a container that they see themselves.
	out.oracleKind = VISIBILITY_HIDDEN;
	out.oracleData = nullptr;
	if (!out.forAlliesOnly)
	{
		const Object* seen = &object;
		Bool enclosed = FALSE;
		for (Int depth = 0; depth < 8 && seen->getContainedBy() != nullptr; ++depth)
		{
			const Object* container = seen->getContainedBy();
			const ContainModuleInterface* contain = container->getContain();
			if (contain == nullptr || contain->isEnclosingContainerFor(seen))
			{
				enclosed = TRUE;
				break;
			}
			seen = container;
		}
		if (!enclosed)
		{
			// As Object::getShroudedStatus.
			PartitionData* partition = seen->friend_getPartitionData();
			if (seen->getTemplate()->isKindOf(KINDOF_ALWAYS_VISIBLE) || partition == nullptr)
				out.oracleKind = VISIBILITY_CLEAR;
			else
			{
				out.oracleKind = seen == &object ? VISIBILITY_SHROUD : VISIBILITY_RIDER;
				out.oracleData = partition;
			}
		}
	}
}

void CollectReplicatedEntities(std::vector<EntityInfo>& out, WorkerPool* workers)
{
	// The objects first, then their states, which the threads of the pool read in pieces side by
	// side, each piece into its own places of out.
	// TheSuperHackers @performance tedovichka 01/11/2026 The objects go into the order of their ids with
	// the id read during the walk, before their states are read, instead of the states of 104 bytes after.
	// ReadReplicatedEntity sets every field of an entity: the entities of the last frame in out are
	// overwritten, not cleared first.
	struct ObjectById
	{
		EntityId id;
		const Object* object;
		bool operator<(const ObjectById& other) const { return id < other.id; }
	};
	static std::vector<ObjectById> s_objects;
	s_objects.clear();
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		const ObjectById entry = { static_cast<EntityId>(object->getID()), object };
		s_objects.push_back(entry);
	}
	// In the order of the ids, as the views keep them: then every view is built by appending. New
	// objects go to the front of the list of the game, so it is mostly the reverse.
	std::reverse(s_objects.begin(), s_objects.end());
	if (!std::is_sorted(s_objects.begin(), s_objects.end()))
		std::sort(s_objects.begin(), s_objects.end());
	out.resize(s_objects.size());
	const int count = static_cast<int>(s_objects.size());
	const int PIECE = 512;
	const int pieces = (count + PIECE - 1) / PIECE;
	// Waking the threads costs more than reading a few hundred objects.
	const int PARALLEL_FROM = 2048;
	const auto readPiece = [&out, count](int piece)
	{
		const int end = std::min(count, (piece + 1) * PIECE);
		for (int i = piece * PIECE; i < end; ++i)
			ReadReplicatedEntity(*s_objects[i].object, out[i]);
	};
	if (workers != nullptr && workers->getThreadCount() > 0 && count >= PARALLEL_FROM)
		workers->parallelFor(pieces, readPiece);
	else
	{
		for (int piece = 0; piece < pieces; ++piece)
			readPiece(piece);
	}
}

// ------------------------------------------------------------------------------------------------
// TheSuperHackers @bugfix tedovichka 30/12/2026 The bits of EntityState::detail of what is no supply dock and no debris.
namespace
{
const uint32_t DETAIL_ROPES_OUT = 1u << 0;   ///< The ropes of a combat drop hang from the Chinook
const uint32_t DETAIL_PARTS_SHIFT = 1;       ///< The SubObjectsUpgrade modules that have run, in their order
const uint32_t DETAIL_PARTS_COUNT = 16;
const uint32_t DETAIL_DISGUISED = 1u << 31;  ///< Of a disguiser: the rest is the player index + 1, and from bit 8 on the template that it poses as

const DebrisDrawInterface* findDebrisDraw(const Object& object)
{
	static const ThingTemplate* const debris = TheThingFactory->findTemplate("GenericDebris");
	const Drawable* drawable = object.getTemplate() == debris ? object.getDrawable() : nullptr;
	if (drawable != nullptr)
	{
		for (const DrawModule** draw = drawable->getDrawModules(); *draw != nullptr; ++draw)
		{
			if ((*draw)->getDebrisDrawInterface() != nullptr)
				return (*draw)->getDebrisDrawInterface();
		}
	}
	return nullptr;
}

#if RTS_ZEROHOUR
ChinookAIUpdate* findChinook(const Object& object)
{
	static const NameKeyType key = TheNameKeyGenerator->nameToKey("ChinookAIUpdate");
	return static_cast<ChinookAIUpdate*>(object.findUpdateModule(key));
}
#endif
}

Bool IsSlaveWithWeapon(const Object& object)
{
	return object.isKindOf(KINDOF_INFANTRY) && (object.isKindOf(KINDOF_IGNORED_IN_GUI) || object.isKindOf(KINDOF_SPAWNS_ARE_THE_WEAPONS));
}

uint32_t ReadEntityDetail(const Object& object)
{
	if (object.isKindOf(KINDOF_SUPPLY_SOURCE))
	{
		const SupplyWarehouseDockUpdate* warehouse = findSupplyWarehouse(object);
		return warehouse != nullptr && warehouse->getBoxesStored() > 0 ? static_cast<uint32_t>(warehouse->getBoxesStored()) : 0u;
	}
	if (IsSlaveWithWeapon(object))
		return static_cast<uint32_t>(object.getProducerID());
	const DebrisDrawInterface* debris = findDebrisDraw(object);
	if (debris != nullptr)
		return debris->getLookKey();
	uint32_t detail = 0;
#if RTS_ZEROHOUR
	if (object.isKindOf(KINDOF_DISGUISER))
	{
		StealthUpdate* stealth = object.getStealth();
		const ThingTemplate* disguise = stealth != nullptr ? stealth->getDisguisedTemplate() : nullptr;
		if (disguise != nullptr && stealth->getDisguisedPlayerIndex() >= 0)
			return DETAIL_DISGUISED | static_cast<uint32_t>(disguise->getTemplateID()) << 8 | static_cast<uint32_t>(stealth->getDisguisedPlayerIndex() + 1);
	}
	// A Chinook is held while its rangers go down the ropes.
	if (object.isDisabledByType(DISABLED_HELD) && object.isKindOf(KINDOF_AIRCRAFT))
	{
		const ChinookAIUpdate* chinook = findChinook(object);
		if (chinook != nullptr && chinook->friend_areRopesOut())
			detail |= DETAIL_ROPES_OUT;
	}
#endif
	// The upgrades of the players, which every client knows, show their parts there; an upgrade that an object got for
	// itself only its owner knows.
	if (object.getObjectCompletedUpgradeMask().any())
	{
		uint32_t index = 0;
		for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr && index < DETAIL_PARTS_COUNT; ++module)
		{
			UpgradeModuleInterface* upgrade = (*module)->getUpgrade();
			if (upgrade == nullptr || !upgrade->isSubObjectsUpgrade())
				continue;
			if (upgrade->isAlreadyUpgraded())
				detail |= 1u << (DETAIL_PARTS_SHIFT + index);
			++index;
		}
	}
	return detail;
}

Bool ReadDisguiseOfDetail(const Object& object, uint32_t detail, const ThingTemplate*& disguise, Int& serverPlayerIndex)
{
	if (!object.isKindOf(KINDOF_DISGUISER) || (detail & DETAIL_DISGUISED) == 0)
		return FALSE;
	disguise = TheThingFactory->findByTemplateID(static_cast<UnsignedShort>((detail >> 8) & 0xFFFF));
	serverPlayerIndex = static_cast<Int>(detail & 0xFF) - 1;
	return disguise != nullptr;
}

Bool ApplyDisguise(Object& object, const ThingTemplate* disguise, Int playerIndex, Bool instantly)
{
	StealthUpdate* stealth = object.isKindOf(KINDOF_DISGUISER) ? object.getStealth() : nullptr;
	return stealth != nullptr && stealth->friend_setReplicatedDisguise(disguise, playerIndex, instantly);
}

Bool StepDisguise(Object& object)
{
	StealthUpdate* stealth = object.isKindOf(KINDOF_DISGUISER) ? object.getStealth() : nullptr;
	return stealth != nullptr && stealth->friend_stepReplicatedDisguise();
}

void ApplyEntityDetail(Object& object, uint32_t detail)
{
	if (object.isKindOf(KINDOF_SUPPLY_SOURCE))
	{
		SupplyWarehouseDockUpdate* warehouse = findSupplyWarehouse(object);
		if (warehouse != nullptr)
			warehouse->friend_setReplicatedBoxes(static_cast<Int>(detail));
		return;
	}
	if (IsSlaveWithWeapon(object))
		return;	// the client keeps the slaves of each together
	if (object.isKindOf(KINDOF_DISGUISER) && (detail & DETAIL_DISGUISED) != 0)
		return;	// see ApplyDisguise()
	DebrisDrawInterface* debris = const_cast<DebrisDrawInterface*>(findDebrisDraw(object));
	if (debris != nullptr)
	{
		const DebrisLook* look = detail != 0 ? FindDebrisLook(detail) : nullptr;
		if (look != nullptr)
		{
			debris->setModelName(look->model, look->ownersColor ? object.getIndicatorColor() : 0, look->shadow);
			if (look->initialAnim.isNotEmpty() || look->flyingAnim.isNotEmpty() || look->finalAnim.isNotEmpty())
				debris->setAnimNames(look->initialAnim, look->flyingAnim, look->finalAnim, look->finalFX);
		}
		else if (detail != 0)
			AuthorityLog("debris %u has a look that no list here has", static_cast<unsigned>(object.getID()));
		return;
	}
#if RTS_ZEROHOUR
	ChinookAIUpdate* chinook = findChinook(object);
	if (chinook != nullptr)
		chinook->friend_setRopesOnClient((detail & DETAIL_ROPES_OUT) != 0);
	uint32_t index = 0;
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr && index < DETAIL_PARTS_COUNT; ++module)
	{
		UpgradeModuleInterface* upgrade = (*module)->getUpgrade();
		if (upgrade == nullptr || !upgrade->isSubObjectsUpgrade())
			continue;
		if (detail & (1u << (DETAIL_PARTS_SHIFT + index)))
			static_cast<SubObjectsUpgrade*>(*module)->friend_showParts();
		++index;
	}
#endif
}

// ------------------------------------------------------------------------------------------------
// TheSuperHackers @bugfix tedovichka 08/11/2026 The bits of EntityState::look. The game logic sets these on the
// drawable of an object, and only there: a hijacker in a car is hidden, as is a plane that turns off the map and a
// train waiting in the wings; a dying unit casts no shadow; a unit in a frenzy is tinted. The client runs none of that
// logic, so it showed the hijacker on the car, the plane hanging at the edge, the train in its siding, the shadows of
// the dying and no frenzy (08/11). The decal of a horde, which fades in and out, the public status carries.
namespace
{
const uint16_t LOOK_HIDDEN = 1u << 0;        ///< Drawable::isDrawableHidden(): hidden by the logic, not by stealth
const uint16_t LOOK_NO_SHADOWS = 1u << 1;    ///< The logic turned its shadows off; the drawable turns those of the living on
const uint16_t LOOK_TINT_SUBDUAL = 1u << 2;  ///< TINT_STATUS_GAINING_SUBDUAL_DAMAGE
const uint16_t LOOK_TINT_FRENZY = 1u << 3;   ///< TINT_STATUS_FRENZY
const uint16_t LOOK_DECAL_SHIFT = 4;         ///< The decal on the ground plus one, 0 for none or a horde's
const uint16_t LOOK_DECAL = 0xFu << LOOK_DECAL_SHIFT;
// How far the instance matrix of the drawable lifts it, signed, in steps of LOOK_LIFT_STEP: a structure that collapses
// sinks into the ground (StructureCollapseUpdate), a jet on the deck of an airfield is lifted to it (JetAIUpdate). Only
// an instance matrix that moves the drawable without turning it counts: a sway turns it, like that of a parachute, a
// boat or a tree, and the client plays that sway itself, as it does the sideways shudder of a collapse.
const uint16_t LOOK_LIFT_SHIFT = 8;
const Real LOOK_LIFT_STEP = 2.0f;

Int liftOfLook(uint16_t look)
{
	return static_cast<Int>(static_cast<int8_t>(static_cast<uint8_t>(look >> LOOK_LIFT_SHIFT)));
}

Bool isTranslationOnly(const Matrix3D& matrix)
{
	return matrix[0][0] == 1.0f && matrix[0][1] == 0.0f && matrix[0][2] == 0.0f
		&& matrix[1][0] == 0.0f && matrix[1][1] == 1.0f && matrix[1][2] == 0.0f
		&& matrix[2][0] == 0.0f && matrix[2][1] == 0.0f && matrix[2][2] == 1.0f;
}

/// The decals that the logic puts under an object, besides a horde's: demoralized (the first of the enum, which has
/// another name without ALLOW_DEMORALIZE), the glow of a crate and the chemical suit. Not the others, like the shadow
/// texture that a drawable may use for its shadow, which the client's own drawing sets.
Bool isLogicDecal(TerrainDecalType decal)
{
	return decal == static_cast<TerrainDecalType>(0) || decal == TERRAIN_DECAL_CRATE || decal == TERRAIN_DECAL_CHEMSUIT;
}

void applyTint(Drawable& drawable, TintStatus tint, Bool on)
{
	if (on)
		drawable.setTintStatus(tint);
	else
		drawable.clearTintStatus(tint);
}
} // namespace

// ------------------------------------------------------------------------------------------------
void ReadModelConditions(const Object& object, uint64_t out[2])
{
	const Drawable* drawable = object.getDrawable();
	if (drawable != nullptr)
		readModelConditions(drawable->getModelConditionFlags(), out);
	else
		out[0] = out[1] = 0;
}

// ------------------------------------------------------------------------------------------------
uint16_t ReadDrawableLook(const Object& object)
{
	const Drawable* drawable = object.getDrawable();
	if (drawable == nullptr)
		return 0;
	uint16_t look = 0;
	if (drawable->isDrawableHidden())
		look |= LOOK_HIDDEN;
	if (!drawable->getShadowsEnabled())
		look |= LOOK_NO_SHADOWS;
	if (drawable->testTintStatus(TINT_STATUS_GAINING_SUBDUAL_DAMAGE))
		look |= LOOK_TINT_SUBDUAL;
	if (drawable->testTintStatus(TINT_STATUS_FRENZY))
		look |= LOOK_TINT_FRENZY;
	const TerrainDecalType decal = drawable->getTerrainDecalType();
	if (isLogicDecal(decal) && static_cast<Int>(decal) < 15)
		look |= static_cast<uint16_t>((static_cast<Int>(decal) + 1) << LOOK_DECAL_SHIFT);
	if (!drawable->isInstanceIdentity() && isTranslationOnly(*drawable->getInstanceMatrix()))
	{
		Int lift = REAL_TO_INT_FLOOR(drawable->getInstanceMatrix()->Get_Z_Translation() / LOOK_LIFT_STEP + 0.5f);
		lift = std::max<Int>(-128, std::min<Int>(127, lift));
		look |= static_cast<uint16_t>(static_cast<uint8_t>(static_cast<int8_t>(lift))) << LOOK_LIFT_SHIFT;
	}
	return look;
}

// ------------------------------------------------------------------------------------------------
void ApplyDrawableLook(Object& object, uint16_t look, uint16_t oldLook)
{
	Drawable* drawable = object.getDrawable();
	if (drawable == nullptr)
		return;
	// The lift, as the instance matrix of the drawable. The client shakes a collapse sideways on top, every frame.
	const Int lift = liftOfLook(look);
	if (lift != 0)
	{
		Matrix3D instance(true);
		instance.Set_Z_Translation(static_cast<Real>(lift) * LOOK_LIFT_STEP);
		drawable->setInstanceMatrix(&instance);
	}
	else if (liftOfLook(oldLook) != 0)
		drawable->setInstanceMatrix(nullptr);
	const Bool hidden = (look & LOOK_HIDDEN) != 0;
	if (drawable->isDrawableHidden() != hidden)
		drawable->setDrawableHidden(hidden);
	const Bool shadows = (look & LOOK_NO_SHADOWS) == 0;
	if (drawable->getShadowsEnabled() != shadows)
		drawable->setShadowsEnabled(shadows);
	applyTint(*drawable, TINT_STATUS_GAINING_SUBDUAL_DAMAGE, (look & LOOK_TINT_SUBDUAL) != 0);
	applyTint(*drawable, TINT_STATUS_FRENZY, (look & LOOK_TINT_FRENZY) != 0);
	const Int decal = static_cast<Int>((look & LOOK_DECAL) >> LOOK_DECAL_SHIFT);
	const TerrainDecalType current = drawable->getTerrainDecalType();
	if (decal != 0)
	{
		if (current != static_cast<TerrainDecalType>(decal - 1) && isLogicDecal(static_cast<TerrainDecalType>(decal - 1)))
			drawable->setTerrainDecal(static_cast<TerrainDecalType>(decal - 1));
	}
	else if (isLogicDecal(current))
		drawable->setTerrainDecal(TERRAIN_DECAL_NONE);
}

// ------------------------------------------------------------------------------------------------
void ApplyHordeDecalSize(Object& object, uint32_t publicStatus)
{
	// A new model state gives the decal its size of the INI again, so HordeUpdate sizes the decal of a
	// vehicle to the vehicle every frame.
	Drawable* drawable = object.getDrawable();
	if (drawable == nullptr || (publicStatus & PUBLIC_STATUS_HORDE) == 0 || object.isKindOf(KINDOF_INFANTRY))
		return;
	const Real size = 3.5f * object.getGeometryInfo().getMajorRadius();
	drawable->setTerrainDecalSize(size, size);
}

// ------------------------------------------------------------------------------------------------
void ApplyProjectileClips(Object& object, uint32_t publicStatus)
{
	// A new model state shows the projectiles of its own again, so the logic tells the model the clip
	// every frame; the client does it with each state of the object.
	Drawable* drawable = object.getDrawable();
	if (drawable == nullptr || (publicStatus & PUBLIC_STATUS_CLIP) == 0)
		return;
	for (Int slot = PRIMARY_WEAPON; slot <= SECONDARY_WEAPON; ++slot)
	{
		const WeaponSlotType weaponSlot = static_cast<WeaponSlotType>(slot);
		const uint32_t bits = (publicStatus >> clipShift(weaponSlot)) & 0xFF;
		const UnsignedInt clip = bits >> 4;
		if (clip != 0)
			drawable->updateDrawableClipStatus(std::min<UnsignedInt>(bits & 0xF, clip), clip, weaponSlot);
	}
}

// ------------------------------------------------------------------------------------------------
void ApplyPublicStatus(Object& object, uint32_t oldBits, uint32_t newBits)
{
	const uint32_t changed = oldBits ^ newBits;
	for (size_t i = 0; i < PUBLIC_STATUS_COUNT; ++i)
	{
		// The client destroys objects itself when they leave its view.
		if (PUBLIC_STATUS[i] == OBJECT_STATUS_DESTROYED)
			continue;
		if (changed & (1u << i))
			object.setStatus(MAKE_OBJECT_STATUS_MASK(PUBLIC_STATUS[i]), (newBits & (1u << i)) != 0);
	}
	Drawable* drawable = object.getDrawable();
	if (drawable != nullptr && (changed & PUBLIC_STATUS_DISABLED) != 0)
	{
		if ((newBits & PUBLIC_STATUS_DISABLED) != 0)
			drawable->setTintStatus(TINT_STATUS_DISABLED);
		else
			drawable->clearTintStatus(TINT_STATUS_DISABLED);
	}

	// The server deselects a vehicle whose crew it killed and makes it neutral; the client keeps only the flag.
	if ((changed & PUBLIC_STATUS_UNMANNED) != 0)
	{
		const Bool unmanned = (newBits & PUBLIC_STATUS_UNMANNED) != 0;
		object.friend_setReplicatedUnmanned(unmanned);
		if (unmanned)
			TheGameLogic->deselectObject(&object, PLAYERMASK_ALL, TRUE);
	}

	// The stealth look, which StealthUpdate sets on the server: friends see their stealthed units
	// see-through, detected units shimmer.
	const uint32_t stealthBits = publicStatusBit(OBJECT_STATUS_STEALTHED) | publicStatusBit(OBJECT_STATUS_DETECTED);
	if (drawable != nullptr && (changed & stealthBits) != 0)
	{
		const Bool stealthed = object.testStatus(OBJECT_STATUS_STEALTHED);
		const Bool detected = object.testStatus(OBJECT_STATUS_DETECTED);
		const Player* local = ThePlayerList->getLocalPlayer();
		// A spectator sees all stealthed units, like friends see theirs.
		const Bool friendly = local != nullptr && (object.getControllingPlayer() == local || local->getRelationship(object.getTeam()) == ALLIES
			|| local->isPlayerObserver());
		// TheSuperHackers @bugfix tedovichka 09/11/2026 A disguiser is stealthed while it poses as another unit, and
		// neither turns see-through for friends nor vanishes for enemies: StealthUpdate has its own rule for it.
		StealthUpdate* disguiser = object.isKindOf(KINDOF_DISGUISER) ? object.getStealth() : nullptr;
		StealthLookType look = STEALTHLOOK_NONE;
		if (disguiser != nullptr)
			look = disguiser->friend_calcReplicatedStealthLook();
		else if (stealthed && friendly)
			look = detected ? STEALTHLOOK_VISIBLE_FRIENDLY_DETECTED : STEALTHLOOK_VISIBLE_FRIENDLY;
		else if (stealthed)
			look = detected ? STEALTHLOOK_VISIBLE_DETECTED : STEALTHLOOK_INVISIBLE;
		drawable->setStealthLook(look);
	}

	if ((changed & PUBLIC_STATUS_CLIP) != 0)
		ApplyProjectileClips(object, newBits);

	// The bonuses of a propaganda tower, which the drawable shows with their icon.
	if ((changed & PUBLIC_STATUS_ENTHUSIASTIC) != 0)
	{
		if ((newBits & PUBLIC_STATUS_ENTHUSIASTIC) != 0)
			object.setWeaponBonusCondition(WEAPONBONUSCONDITION_ENTHUSIASTIC);
		else
			object.clearWeaponBonusCondition(WEAPONBONUSCONDITION_ENTHUSIASTIC);
	}
	if ((changed & PUBLIC_STATUS_SUBLIMINAL) != 0)
	{
		if ((newBits & PUBLIC_STATUS_SUBLIMINAL) != 0)
			object.setWeaponBonusCondition(WEAPONBONUSCONDITION_SUBLIMINAL);
		else
			object.clearWeaponBonusCondition(WEAPONBONUSCONDITION_SUBLIMINAL);
	}

	// The decal of the horde fades in and out, as HordeUpdate does it on the server.
	if (drawable != nullptr && (changed & PUBLIC_STATUS_HORDE) != 0)
	{
		const uint32_t look = (newBits & PUBLIC_STATUS_HORDE) >> PUBLIC_STATUS_HORDE_SHIFT;
		if (look != HORDE_LOOK_NONE)
		{
			TerrainDecalType decal = object.isKindOf(KINDOF_INFANTRY) ? TERRAIN_DECAL_HORDE : TERRAIN_DECAL_HORDE_VEHICLE;
			if (look == HORDE_LOOK_NATIONALISM)
				decal = TERRAIN_DECAL_HORDE_WITH_NATIONALISM_UPGRADE;
			else if (look == HORDE_LOOK_FANATICISM)
				decal = TERRAIN_DECAL_HORDE_WITH_FANATICISM_UPGRADE;
			drawable->setTerrainDecal(decal);
			ApplyHordeDecalSize(object, newBits);
			if ((oldBits & PUBLIC_STATUS_HORDE) == 0)
				drawable->setTerrainDecalFadeTarget(1.0f, 0.03f);
		}
		else
			drawable->setTerrainDecalFadeTarget(0.0f, -0.03f);
	}

	const Bool dead = (newBits & PUBLIC_STATUS_EFFECTIVELY_DEAD) != 0;
	if (dead != object.isEffectivelyDead())
	{
		object.setEffectivelyDead(dead);
		// The death logic of the server deselects a dying object. The client does not run it.
		if (dead)
			TheGameLogic->deselectObject(&object, PLAYERMASK_ALL, TRUE);
	}
}

// ------------------------------------------------------------------------------------------------
void ReadReplicatedAudioEvent(const AudioEventRTS& event, ReplicatedAudioEvent& out)
{
	// The getters of AudioEventRTS are not const.
	AudioEventRTS copy(event);
	out = ReplicatedAudioEvent();
	out.name = copy.getEventName();
	out.playerIndex = copy.getPlayerIndex();

	const Object* object = nullptr;
	switch (copy.getOwnerType())
	{
		case OT_Object:
			object = TheGameLogic->findObjectByID(copy.getObjectID());
			break;
		case OT_Drawable:
		{
			const Drawable* drawable = TheGameClient->findDrawableByID(copy.getDrawableID());
			if (drawable != nullptr)
				object = drawable->getObject();
			// a beam of the logic, which has no object
			if (drawable != nullptr && object == nullptr)
			{
				out.hasPosition = TRUE;
				out.position = *drawable->getPosition();
			}
			break;
		}
		default:
			break;
	}

	if (copy.getAudioEventInfo() == nullptr && TheAudio != nullptr)
		TheAudio->getInfoForAudioEvent(&copy);
	if (copy.getAudioEventInfo() != nullptr)
		out.restrictions = copy.getAudioEventInfo()->m_type & (ST_PLAYER | ST_ALLIES | ST_ENEMIES | ST_EVERYONE);

	if (object != nullptr)
	{
		out.hasObject = TRUE;
		out.objectID = static_cast<UnsignedInt>(object->getID());
		out.hasPosition = TRUE;
		out.position = *object->getPosition();
	}
	else if (copy.getOwnerType() == OT_Positional && copy.getPosition() != nullptr)
	{
		out.hasPosition = TRUE;
		out.position = *copy.getPosition();
	}
}

GameEventInfo GetAudioEventScope(const ReplicatedAudioEvent& event)
{
	// The sound's own restrictions decide who may hear it, like AudioManager::shouldPlayLocally() does.
	// A sound that enemies may hear is heard where it happens, so it needs a visible place.
	GameEventInfo info;
	info.owner = event.playerIndex;
	const Bool everyoneOrEnemies = (event.restrictions & (ST_EVERYONE | ST_ENEMIES)) != 0 || event.restrictions == 0;
	if (everyoneOrEnemies || event.playerIndex < 0)
	{
		if (event.hasPosition)
		{
			info.scope = EVENT_SCOPE_AT_LOCATION;
			info.x = quantizePosition(event.position.x);
			info.y = quantizePosition(event.position.y);
		}
		else
		{
			info.scope = EVENT_SCOPE_EVERYONE;
		}
	}
	else if (event.restrictions & ST_ALLIES)
	{
		info.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
	}
	else
	{
		info.scope = EVENT_SCOPE_OWNER_ONLY;
	}
	return info;
}

void WriteAudioEvent(const ReplicatedAudioEvent& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_AUDIO);
	writeString(writer, event.name);
	writer.writeU8(static_cast<uint8_t>((event.hasObject ? 1 : 0) | (event.hasPosition ? 2 : 0)));
	writer.writeVarU64(event.objectID);
	writer.writeVarS64(quantizePosition(event.position.x));
	writer.writeVarS64(quantizePosition(event.position.y));
	writer.writeVarS64(quantizePosition(event.position.z));
	writer.writeVarS64(event.playerIndex);
	writer.writeVarU64(event.handle);
	out.swap(writer.getBytes());
}

void WriteAudioStopEvent(UnsignedInt handle, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_AUDIO_STOP);
	writer.writeVarU64(handle);
	out.swap(writer.getBytes());
}

bool ReadAudioStopEvent(const std::vector<uint8_t>& event, UnsignedInt& handle)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t value;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_AUDIO_STOP || !reader.readVarU32(value) || !reader.isAtEnd())
		return false;
	handle = value;
	return true;
}

void WritePlayerStateEvent(UnsignedInt money, Bool hasRadar, Int moneyEarned, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PLAYER_STATE);
	writer.writeVarU64(money);
	writer.writeU8(hasRadar ? 1 : 0);
	writer.writeVarU64(moneyEarned > 0 ? static_cast<uint64_t>(moneyEarned) : 0);
	out.swap(writer.getBytes());
}

static uint32_t s_gameStartServerFrame = 0;

void SetGameStartServerFrame(uint32_t frame)
{
	s_gameStartServerFrame = frame;
}

void WritePlayerTableEvent(std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PLAYER_TABLE);
	const Int count = ThePlayerList->getPlayerCount();
	writer.writeVarU64(static_cast<uint64_t>(count));
	for (Int i = 0; i < count; ++i)
	{
		const Player* player = ThePlayerList->getNthPlayer(i);
		writeString(writer, player != nullptr ? TheNameKeyGenerator->keyToName(player->getPlayerNameKey()) : AsciiString::TheEmptyString);
	}
	writer.writeVarU64(s_gameStartServerFrame);
	out.swap(writer.getBytes());
}

Int GetEventKind(const std::vector<uint8_t>& event)
{
	return event.empty() ? 0 : event[0];
}

Bool IsStateEvent(const std::vector<uint8_t>& event)
{
	switch (GetEventKind(event))
	{
		case ENGINE_EVENT_PLAYER_TABLE:
		case ENGINE_EVENT_GAME_RESULT:
		case ENGINE_EVENT_PAUSE:
		case ENGINE_EVENT_SUPERWEAPON:
		case ENGINE_EVENT_AUDIO_STOP:
		case ENGINE_EVENT_BEACON_TEXT:
		case ENGINE_EVENT_SCRIPT_UI:
		case ENGINE_EVENT_PLAYER_UPGRADES:
		case ENGINE_EVENT_SCRIPT_COMMANDS:
		case ENGINE_EVENT_SELECTION:
		case ENGINE_EVENT_PLAYER_STATS:
		case ENGINE_EVENT_RADIUS_DECAL:
		case ENGINE_EVENT_MAP_BOUNDARY:
		case ENGINE_EVENT_PLAYBACK:
		case ENGINE_EVENT_FORMATION:
		case ENGINE_EVENT_EXPLORED:
		case ENGINE_EVENT_GROUP:
			return TRUE;
		default:
			return FALSE;
	}
}

bool ReadAudioEvent(const std::vector<uint8_t>& event, ReplicatedAudioEvent& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t flags;
	uint32_t objectID;
	int64_t x;
	int64_t y;
	int64_t z;
	int64_t playerIndex;
	uint32_t handle;
	ReplicatedAudioEvent result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_AUDIO || !readString(reader, result.name) || !reader.readU8(flags)
		|| !reader.readVarU32(objectID) || !reader.readVarS64(x) || !reader.readVarS64(y) || !reader.readVarS64(z)
		|| !reader.readVarS64(playerIndex) || !reader.readVarU32(handle) || !reader.isAtEnd())
		return false;
	result.handle = handle;
	if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX || z < INT32_MIN || z > INT32_MAX)
		return false;
	if (playerIndex < -1 || playerIndex >= MAX_PLAYER_COUNT)
		return false;
	result.hasObject = (flags & 1) != 0;
	result.hasPosition = (flags & 2) != 0;
	result.objectID = objectID;
	result.position.x = dequantizePosition(static_cast<int32_t>(x));
	result.position.y = dequantizePosition(static_cast<int32_t>(y));
	result.position.z = dequantizePosition(static_cast<int32_t>(z));
	result.playerIndex = static_cast<Int>(playerIndex);
	out = result;
	return true;
}

bool ReadPlayerStateEvent(const std::vector<uint8_t>& event, UnsignedInt& money, Bool& hasRadar, Int& moneyEarned)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t value;
	uint8_t radar;
	uint32_t earned = 0;
	// Recordings from before the server sent what the player earned end here.
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PLAYER_STATE || !reader.readVarU32(value) || !reader.readU8(radar)
		|| radar > 1 || (!reader.isAtEnd() && !reader.readVarU32(earned)) || !reader.isAtEnd())
		return false;
	money = value;
	moneyEarned = static_cast<Int>(earned);
	hasRadar = radar != 0;
	return true;
}

bool ReadPlayerTableEvent(const std::vector<uint8_t>& event, std::vector<AsciiString>& serverIndexToName, uint32_t& gameStartServerFrame)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint64_t count;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PLAYER_TABLE || !reader.readVarU64(count) || count > MAX_PLAYER_COUNT)
		return false;
	std::vector<AsciiString> names(static_cast<size_t>(count));
	for (size_t i = 0; i < names.size(); ++i)
	{
		if (!readString(reader, names[i]))
			return false;
	}
	uint32_t start;
	if (!reader.readVarU32(start) || !reader.isAtEnd())
		return false;
	serverIndexToName.swap(names);
	gameStartServerFrame = start;
	return true;
}

namespace
{

// The queue of the rule Factories has 100 entries (GameRules.h).
const size_t MAX_REPLICATED_QUEUE = 128;
const size_t MAX_REPLICATED_WAYPOINTS = 64;
const size_t MAX_REPLICATED_LIST = 256;
/// The last byte of the private state of an object, where it has any of them.
const uint8_t OWNED_QUEUE_LOCKED = 1;
const uint8_t OWNED_AGGRESSIVE = 2;
const uint8_t OWNED_REPEATS = 4;       ///< The template of the unit follows
const uint8_t OWNED_USES_ABILITY = 8;  ///< The name of the power, the target, the step and whether it got there follow
const uint8_t PRODUCTION_KIND_UNIT = 1;
const uint8_t PRODUCTION_KIND_UPGRADE = 2;

void writeUpgradeList(ByteWriter& writer, const std::vector<const UpgradeTemplate*>& upgrades)
{
	writer.writeVarU64(upgrades.size());
	for (size_t i = 0; i < upgrades.size(); ++i)
		writeString(writer, upgrades[i]->getUpgradeName());
}

// Unknown names are skipped: they can only come from a server with other INI files.
bool readUpgradeList(ByteReader& reader, std::vector<const UpgradeTemplate*>& out)
{
	uint64_t count;
	if (!reader.readVarU64(count) || count > MAX_REPLICATED_LIST)
		return false;
	out.clear();
	for (uint64_t i = 0; i < count; ++i)
	{
		AsciiString name;
		if (!readString(reader, name))
			return false;
		const UpgradeTemplate* upgrade = TheUpgradeCenter->findUpgrade(name);
		if (upgrade != nullptr)
			out.push_back(upgrade);
	}
	return true;
}

void writePosition(ByteWriter& writer, const Coord3D& position)
{
	writer.writeVarS64(quantizePosition(position.x));
	writer.writeVarS64(quantizePosition(position.y));
	writer.writeVarS64(quantizePosition(position.z));
}

bool readPosition(ByteReader& reader, Coord3D& out)
{
	int64_t x;
	int64_t y;
	int64_t z;
	if (!reader.readVarS64(x) || !reader.readVarS64(y) || !reader.readVarS64(z)
		|| x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX || z < INT32_MIN || z > INT32_MAX)
		return false;
	out.x = dequantizePosition(static_cast<int32_t>(x));
	out.y = dequantizePosition(static_cast<int32_t>(y));
	out.z = dequantizePosition(static_cast<int32_t>(z));
	return true;
}

bool readInt(ByteReader& reader, Int& out)
{
	int64_t value;
	if (!reader.readVarS64(value) || value < INT32_MIN || value > INT32_MAX)
		return false;
	out = static_cast<Int>(value);
	return true;
}

bool contains(const std::vector<const UpgradeTemplate*>& list, const UpgradeTemplate* upgrade)
{
	for (size_t i = 0; i < list.size(); ++i)
	{
		if (list[i] == upgrade)
			return true;
	}
	return false;
}

/// The client's side of applyObjectUpgrades (UpgradeSync.h) for an object of the game.
class ObjectUpgrades
{
public:
	explicit ObjectUpgrades(Object& object) : m_object(object) {}

	bool has(const UpgradeTemplate* upgrade) const { return m_object.hasUpgrade(upgrade); }
	void give(const UpgradeTemplate* upgrade) { m_object.giveUpgrade(upgrade); }
	void remove(const UpgradeTemplate* upgrade) { m_object.removeUpgrade(upgrade); }

	/// An object upgrade that triggers a CommandSetUpgrade of the object which takes this one away (RemovesUpgrades), as
	/// the GLA Worker's way back to its real buildings takes the fake ones away: what the client is the command set of.
	const UpgradeTemplate* remover(const UpgradeTemplate* upgrade, const std::vector<const UpgradeTemplate*>& wanted) const
	{
		const ModuleInfo& modules = m_object.getTemplate()->getBehaviorModuleInfo();
		for (Int i = 0; i < modules.getCount(); ++i)
		{
			if (!(modules.getNthName(static_cast<size_t>(i)) == "CommandSetUpgrade"))
				continue;
			const UpgradeMuxData& mux = static_cast<const UpgradeModuleData*>(modules.getNthData(static_cast<size_t>(i)))->m_upgradeMuxData;
			if (std::find(mux.m_removalUpgradeNames.begin(), mux.m_removalUpgradeNames.end(), upgrade->getUpgradeName()) == mux.m_removalUpgradeNames.end())
				continue;
			// Its triggers by their mask: the names of TriggeredBy are gone once the module made its masks
			// (UpgradeMuxData::getUpgradeActivationMasks), as it did when the fake buildings came.
			UpgradeMaskType activation;
			UpgradeMaskType conflicting;
			mux.getUpgradeActivationMasks(activation, conflicting);
			for (const UpgradeTemplate* trigger = TheUpgradeCenter->firstUpgradeTemplate(); trigger != nullptr; trigger = trigger->friend_getNext())
			{
				if (trigger != upgrade && trigger->getUpgradeType() == UPGRADE_TYPE_OBJECT && activation.testForAny(trigger->getUpgradeMask())
					&& !m_object.hasUpgrade(trigger) && !contains(wanted, trigger))
					return trigger;
			}
		}
		return nullptr;
	}

private:
	Object& m_object;
};

// The logic tells the player about a finished upgrade: a message, a radar event at the building that
// researched it, and the sound of the upgrade, or the general announcement for one without a sound of
// its own. The logic of the server does all that for its own local player only, so the client does it.
void announceUpgradeComplete(const UpgradeTemplate* upgrade, const Object* where)
{
	if (upgrade->getDisplayNameLabel().isEmpty())
		return;
	UnicodeString message;
	message.format(TheGameText->fetch("UPGRADE:UpgradeComplete").str(), TheGameText->fetch(upgrade->getDisplayNameLabel().str()).str());
	TheInGameUI->message(message);
	if (where != nullptr)
		TheRadar->createEvent(where->getPosition(), RADAR_EVENT_UPGRADE);
	AudioEventRTS sound = *upgrade->getResearchCompleteSound();
	if (TheAudio->isValidAudioEvent(&sound))
	{
		if (where != nullptr)
			sound.setObjectID(where->getID());
		TheAudio->addAudioEvent(&sound);
	}
	else
		TheEva->setShouldPlay(EVA_UpgradeComplete);
	// And the voice of the unit that got it, as ProductionUpdate plays it.
	AudioEventRTS unitSound = *upgrade->getUnitSpecificSound();
	if (where != nullptr)
		unitSound.setObjectID(where->getID());
	TheAudio->addAudioEvent(&unitSound);
}

BattlePlanUpdate* findBattlePlanUpdate(const Object& object)
{
	static const NameKeyType key = TheNameKeyGenerator->nameToKey("BattlePlanUpdate");
	return static_cast<BattlePlanUpdate*>(object.findUpdateModule(key));
}

// TheSuperHackers @performance tedovichka 08/11/2026 The modules of an object that its private state reads, found once
// for each object. Every third frame the server writes the private state of every object of the players: each search
// through all the modules of all the objects for the few that give production, powers, parking or a battle plan was a
// wait for the memory of every module, 5 ms more on those frames in the bench of 32 players. Which modules give these
// never changes while the object lives: its modules are made with it, and every module answers these getters with
// itself or with nothing, whatever its state. What they say is read anew each time.
struct OwnedObjectModules
{
	const Object* object = nullptr;	///< The object they were found for
	UnsignedInt usedPass = 0;	///< The last pass of WriteOwnedObjectBody over the objects that asked
	ProductionUpdateInterface* production = nullptr;
	std::vector<const SpecialPowerModuleInterface*> powers;	///< With a template, in the order of the modules, as many as are sent
	const ParkingPlaceBehaviorInterface* parking = nullptr;
	const BattlePlanUpdate* battlePlan = nullptr;
	std::vector<SpecialPowerUpdateInterface*> powerUpdates;	///< For findSpecialPowerWithOverridableDestinationActive
	const SpecialAbilityUpdate* chargeAbility = nullptr;	///< findSpecialAbilityUpdate(SPECIAL_REMOTE_CHARGES)
	std::vector<const SpecialAbilityUpdate*> abilities;	///< All of the kind
	const OCLUpdate* ocl = nullptr;
	const StickyBombUpdate* bomb = nullptr;
	// TheSuperHackers @performance tedovichka 08/11/2026 Object::getObjectExitInterface asked every behavior module of
	// every object for its rally point: 0.99% of the main thread's samples in the bench of 32 players with two teams
	// (7e313572), more than half of WriteOwnedObjectBody. A module answers getUpdateExitInterface with itself or with
	// nothing, and a contain module getContainExitInterface with itself, whatever their state.
	const ExitInterface* exit = nullptr;	///< Object::getObjectExitInterface
};

std::unordered_map<ObjectID, OwnedObjectModules> s_ownedObjectModules;
UnsignedInt s_ownedObjectPass = 0;

void findOwnedObjectModules(Object& object, OwnedObjectModules& modules);

const OwnedObjectModules& ownedObjectModules(Object& object)
{
	OwnedObjectModules& modules = s_ownedObjectModules[object.getID()];
	modules.usedPass = s_ownedObjectPass;
	if (modules.object == &object)
	{
#ifdef OWNED_OBJECT_MODULES_CHECK
		// Built with OWNED_OBJECT_MODULES_CHECK: the modules found anew, against those kept.
		static UnsignedInt s_checks = 0, s_differ = 0;
		OwnedObjectModules fresh;
		findOwnedObjectModules(object, fresh);
		++s_checks;
		if (fresh.production != modules.production || fresh.powers != modules.powers || fresh.parking != modules.parking
			|| fresh.battlePlan != modules.battlePlan || fresh.powerUpdates != modules.powerUpdates || fresh.chargeAbility != modules.chargeAbility
			|| fresh.ocl != modules.ocl || fresh.bomb != modules.bomb || fresh.exit != modules.exit)
		{
			++s_differ;
			fprintf(stderr, "owned modules check: object %u (%s) differs from its modules kept\n", (unsigned)object.getID(), object.getTemplate()->getName().str());
		}
		if ((s_checks & 0x3FFFF) == 0)
			fprintf(stderr, "owned modules check: %u objects, %u differ\n", s_checks, s_differ);
#endif
		return modules;
	}
	findOwnedObjectModules(object, modules);
	return modules;
}

void findOwnedObjectModules(Object& object, OwnedObjectModules& modules)
{
	modules.object = &object;
	modules.production = object.getProductionUpdateInterface();
	modules.powers.clear();
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr && modules.powers.size() < MAX_REPLICATED_LIST; ++module)
	{
		const SpecialPowerModuleInterface* power = (*module)->getSpecialPower();
		if (power != nullptr && power->getSpecialPowerTemplate() != nullptr)
			modules.powers.push_back(power);
	}
	modules.parking = nullptr;
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		const ParkingPlaceBehaviorInterface* parking = (*module)->getParkingPlaceBehaviorInterface();
		if (parking != nullptr)
		{
			modules.parking = parking;
			break;
		}
	}
	modules.battlePlan = findBattlePlanUpdate(object);
	modules.powerUpdates.clear();
	modules.abilities.clear();
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		SpecialPowerUpdateInterface* update = (*module)->getSpecialPowerUpdateInterface();
		if (update == nullptr)
			continue;
		modules.powerUpdates.push_back(update);
		if (update->isSpecialAbility())
			modules.abilities.push_back(static_cast<const SpecialAbilityUpdate*>(update));
	}
	modules.chargeAbility = object.findSpecialAbilityUpdate(SPECIAL_REMOTE_CHARGES);
	static const NameKeyType oclKey = TheNameKeyGenerator->nameToKey("OCLUpdate");
	modules.ocl = static_cast<const OCLUpdate*>(object.findUpdateModule(oclKey));
	static const NameKeyType bombKey = TheNameKeyGenerator->nameToKey("StickyBombUpdate");
	modules.bomb = static_cast<const StickyBombUpdate*>(object.findUpdateModule(bombKey));
	modules.exit = object.getObjectExitInterface();
}

} // namespace

void ForgetGoneOwnedObjects()
{
	// The objects of the pass that just ended asked; the others are gone, or no longer anybody's.
	for (std::unordered_map<ObjectID, OwnedObjectModules>::iterator it = s_ownedObjectModules.begin(); it != s_ownedObjectModules.end();)
	{
		if (it->second.usedPass != s_ownedObjectPass)
			it = s_ownedObjectModules.erase(it);
		else
			++it;
	}
	++s_ownedObjectPass;
}

void WriteOwnedObjectBody(Object& object, Bool includeProgress, std::vector<uint8_t>& out)
{
	const OwnedObjectModules& modules = ownedObjectModules(object);
	std::vector<const ProductionEntry*> queue;
	ProductionUpdateInterface* production = modules.production;
	if (production != nullptr)
	{
		for (const ProductionEntry* entry = production->firstProduction(); entry != nullptr && queue.size() < MAX_REPLICATED_QUEUE;
			entry = production->nextProduction(entry))
		{
			const bool known = entry->getProductionType() == PRODUCTION_UNIT ? entry->getProductionObject() != nullptr
				: entry->getProductionType() == PRODUCTION_UPGRADE && entry->getProductionUpgrade() != nullptr;
			if (known)
				queue.push_back(entry);
		}
	}

	std::vector<const UpgradeTemplate*> upgrades;
	if (object.getObjectCompletedUpgradeMask().any())
	{
		for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr && upgrades.size() < MAX_REPLICATED_LIST;
			upgrade = upgrade->friend_getNext())
		{
			if (upgrade->getUpgradeType() == UPGRADE_TYPE_OBJECT && object.hasUpgrade(upgrade))
				upgrades.push_back(upgrade);
		}
	}

	const std::vector<const SpecialPowerModuleInterface*>& powers = modules.powers;

	const Int parkingFreeSpaces = modules.parking != nullptr ? modules.parking->friend_getFreeSpaceCount() : -1;

	const ExitInterface* exit = modules.exit;
	const Coord3D* rallyPoint = exit != nullptr ? exit->getRallyPoint() : nullptr;

	std::vector<const Coord3D*> waypoints;
	const AIUpdateInterface* ai = object.getAI();
	if (ai != nullptr)
	{
		const Int size = ai->friend_getWaypointGoalPathSize();
		for (Int i = ai->friend_getCurrentGoalPathIndex(); i >= 0 && i < size && waypoints.size() < MAX_REPLICATED_WAYPOINTS; ++i)
		{
			const Coord3D* waypoint = ai->friend_getGoalPathPosition(i);
			if (waypoint != nullptr)
				waypoints.push_back(waypoint);
		}
	}

	const BattlePlanUpdate* battlePlan = modules.battlePlan;
	const UnsignedInt battlePlanOption = battlePlan != nullptr ? static_cast<UnsignedInt>(battlePlan->getCommandOption()) : 0u;

	// The dozer AI of the server keeps the list of idle workers.
	const Bool idleWorker = TheInGameUI != nullptr && object.isKindOf(KINDOF_DOZER) && TheInGameUI->isIdleWorker(&object);

	// The rounds left in a clip that the unit shows as pips, like the rockets of a helicopter. The
	// client never fires, so its weapons would always look full.
	Int ammoTotal = 0;
	Int ammoLeft = 0;
	const Int ammo = object.getAmmoPipShowingInfo(ammoTotal, ammoLeft) ? ammoLeft : -1;

	// A power the player steers while it works, like the beam of the particle cannon: a click
	// moves it only while the client knows that it works.
	Bool steerable = FALSE;
	for (size_t i = 0; i < modules.powerUpdates.size() && !steerable; ++i)
		steerable = modules.powerUpdates[i]->doesSpecialPowerHaveOverridableDestinationActive();

	// The timer of an object that makes something every while, like the drop of a supply drop zone.
	const OCLUpdate* ocl = object.isKindOf(KINDOF_STRUCTURE) ? modules.ocl : nullptr;
	const UnsignedInt oclStarted = ocl != nullptr ? ocl->friend_getTimerStartedFrame() : 0u;
	const UnsignedInt oclNext = ocl != nullptr ? ocl->friend_getNextCreationFrame() : 0u;

	// The charges that a unit like Colonel Burton placed, for its button that detonates them. The charges
	// have no model: the player sees the icon of the bomb over the target, which needs the target.
	const SpecialAbilityUpdate* chargeAbility = powers.empty() ? nullptr : modules.chargeAbility;
	const UnsignedInt charges = chargeAbility != nullptr ? chargeAbility->getSpecialObjectCount() : 0u;
	const StickyBombUpdate* bomb = object.isKindOf(KINDOF_MINE) ? modules.bomb : nullptr;
	const Object* stuckTo = bomb != nullptr ? bomb->getTargetObject() : nullptr;

	// TheSuperHackers @bugfix tedovichka 09/11/2026 The tasks of a dozer or a worker, which its AI keeps: the task it
	// attends to now and the target of each task it has to do. The control bar grays the buttons of the structures while
	// the dozer has a building to build (ControlBar::getCommandAvailability asks isTaskPending(DOZER_TASK_BUILD)), from
	// the order until the building stands or the dozer gets another order. A change goes at once, like a new order.
	static_assert(REPLICATED_DOZER_TASKS == DOZER_NUM_TASKS, "The private state carries every task of a dozer");
	Int dozerTask = DOZER_TASK_INVALID;
	UnsignedInt dozerTaskTargets[REPLICATED_DOZER_TASKS] = {};
	Bool hasDozerTasks = FALSE;
	AIUpdateInterface* dozerUpdate = object.isKindOf(KINDOF_DOZER) ? object.getAIUpdateInterface() : nullptr;
	DozerAIInterface* dozer = dozerUpdate != nullptr ? dozerUpdate->getDozerAIInterface() : nullptr;
	if (dozer != nullptr)
	{
		dozerTask = static_cast<Int>(dozer->getCurrentTask());
		hasDozerTasks = dozerTask != DOZER_TASK_INVALID;
		for (Int task = DOZER_TASK_FIRST; task < DOZER_NUM_TASKS; ++task)
		{
			dozerTaskTargets[task] = static_cast<UnsignedInt>(dozer->getTaskTarget(static_cast<DozerTask>(task)));
			if (dozerTaskTargets[task] != 0)
				hasDozerTasks = TRUE;
		}
	}

	// The lock of the queue (GUI_COMMAND_LOCK_QUEUE), for its button. It goes last and only while it is on, so a
	// game without the button sends what it always sent.
	const Bool queueLocked = production != nullptr && production->isQueueLocked();
	// The same with the stance and the unit on repeat, of the rule ExtraOrders.
	const Bool aggressive = ai != nullptr && ai->hasAggressiveStance();
	const ThingTemplate* repeatUnit = production != nullptr ? production->getRepeatUnit() : nullptr;

	// TheSuperHackers @bugfix tedovichka 30/12/2026 The ability that a unit is using, from the order until it is done. The
	// control bar grays the button of one that got to its target (SpecialAbilityUpdate::isPowerCurrentlyInUse), and a
	// client never uses one, so the button of a capture that went on looked free.
	const SpecialAbilityUpdate* ability = nullptr;
	UnsignedInt abilityTarget = 0;
	Int abilityPacking = 0;
	Bool abilityInReach = FALSE;
	for (size_t i = 0; i < modules.abilities.size() && ability == nullptr; ++i)
	{
		if (modules.abilities[i]->friend_getPower() != nullptr && modules.abilities[i]->friend_getUse(abilityTarget, abilityPacking, abilityInReach))
			ability = modules.abilities[i];
	}

	out.clear();
	if (queue.empty() && upgrades.empty() && powers.empty() && parkingFreeSpaces < 0 && rallyPoint == nullptr && waypoints.empty()
		&& battlePlanOption == 0 && !idleWorker && ammo < 0 && !steerable && oclNext == 0 && stuckTo == nullptr && !hasDozerTasks
		&& !queueLocked && !aggressive && repeatUnit == nullptr && ability == nullptr)
		return;

	ByteWriter writer;
	writer.writeVarU64(queue.size());
	for (size_t i = 0; i < queue.size(); ++i)
	{
		const ProductionEntry* entry = queue[i];
		if (entry->getProductionType() == PRODUCTION_UNIT)
		{
			writer.writeU8(PRODUCTION_KIND_UNIT);
			writer.writeVarU64(entry->getProductionObject()->getTemplateID());
		}
		else
		{
			writer.writeU8(PRODUCTION_KIND_UPGRADE);
			writeString(writer, entry->getProductionUpgrade()->getUpgradeName());
		}
		writer.writeVarS64(static_cast<int64_t>(entry->getProductionID()));
		const Real percent = includeProgress ? entry->getPercentComplete() : 0.0f;
		writer.writeU8(static_cast<uint8_t>(percent <= 0.0f ? 0 : (percent >= 100.0f ? 100 : static_cast<Int>(percent))));
		writer.writeVarS64(entry->getProductionQuantity());
		writer.writeVarS64(entry->getProductionQuantity() - entry->getProductionQuantityRemaining());
	}
	writeUpgradeList(writer, upgrades);
	writer.writeVarU64(powers.size());
	for (size_t i = 0; i < powers.size(); ++i)
	{
		writeString(writer, powers[i]->getSpecialPowerTemplate()->getName());
		// A game that is not retail compatible starts the powers of a structure at "never", and only
		// a create module starts them when it is built. The strategy center has none, so its battle
		// plans and the intelligence of the CIA would never be ready on the client. The retail game
		// starts them at frame 0: ready once the structure stands. The server does not ask.
		UnsignedInt readyFrame;
		Bool paused;
		UnsignedInt pausedOnFrame;
		Real pausedPercent;
		powers[i]->friend_getReplicatedTimer(readyFrame, paused, pausedOnFrame, pausedPercent);
		if (readyFrame == 0xFFFFFFFF && !object.testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION) && !powers[i]->getSpecialPowerTemplate()->isSharedNSync())
			readyFrame = 0;
		writer.writeVarU64(includeProgress ? readyFrame : 0u);
		// TheSuperHackers @performance tedovichka 02/11/2026 A paused countdown goes as it stood when it paused,
		// which does not change while it waits: its ready frame moved on every frame, and the red guards and
		// tank hunters of a big army, whose ability to capture buildings waits for its upgrade, sent their
		// state four times a second each, thousands of events a second that crowded out the orders.
		writer.writeU8(paused ? 1 : 0);
		writer.writeVarU64(includeProgress && paused ? pausedOnFrame : 0u);
		writer.writeU8(includeProgress && paused ? static_cast<uint8_t>(pausedPercent <= 0.0f ? 0 : (pausedPercent >= 1.0f ? 200 : static_cast<Int>(pausedPercent * 200.0f))) : 0);
	}
	writer.writeVarS64(parkingFreeSpaces);
	writer.writeU8(rallyPoint != nullptr ? 1 : 0);
	if (rallyPoint != nullptr)
		writePosition(writer, *rallyPoint);
	writer.writeVarU64(waypoints.size());
	for (size_t i = 0; i < waypoints.size(); ++i)
		writePosition(writer, *waypoints[i]);
	writer.writeVarU64(battlePlanOption);
	writer.writeU8(idleWorker ? 1 : 0);
	// The rounds change with every shot: they go with the progress, at most four times a second.
	writer.writeVarS64(includeProgress || ammo < 0 ? ammo : 0);
	writer.writeU8(steerable ? 1 : 0);
	writer.writeVarU64(oclStarted);
	writer.writeVarU64(oclNext);
	writer.writeVarU64(charges);
	writer.writeVarU64(stuckTo != nullptr ? static_cast<UnsignedInt>(stuckTo->getID()) : 0u);
	writer.writeVarU64(stuckTo != nullptr ? bomb->getDetonationFrame() : 0u);
	writer.writeU8(hasDozerTasks ? 1 : 0);
	if (hasDozerTasks)
	{
		writer.writeVarS64(dozerTask);
		for (Int task = 0; task < REPLICATED_DOZER_TASKS; ++task)
			writer.writeVarU64(dozerTaskTargets[task]);
	}
	if (queueLocked || aggressive || repeatUnit != nullptr || ability != nullptr)
	{
		writer.writeU8((queueLocked ? OWNED_QUEUE_LOCKED : 0) | (aggressive ? OWNED_AGGRESSIVE : 0) | (repeatUnit != nullptr ? OWNED_REPEATS : 0)
			| (ability != nullptr ? OWNED_USES_ABILITY : 0));
		if (repeatUnit != nullptr)
			writer.writeVarU64(repeatUnit->getTemplateID());
		if (ability != nullptr)
		{
			writeString(writer, ability->friend_getPower()->getName());
			writer.writeVarU64(abilityTarget);
			writer.writeU8(static_cast<uint8_t>(abilityPacking));
			writer.writeU8(abilityInReach ? 1 : 0);
		}
	}
	out.swap(writer.getBytes());
}

void WriteOwnedObjectEvent(UnsignedInt objectID, UnsignedInt serverFrame, const std::vector<uint8_t>& body, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_OWNED_OBJECT);
	writer.writeVarU64(objectID);
	writer.writeVarU64(serverFrame);
	if (!body.empty())
		writer.writeBytes(body.data(), body.size());
	out.swap(writer.getBytes());
}

bool ReadOwnedObjectEvent(const std::vector<uint8_t>& event, ReplicatedOwnedObject& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	ReplicatedOwnedObject result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_OWNED_OBJECT || !reader.readVarU32(result.objectID) || !reader.readVarU32(result.serverFrame))
		return false;
	if (reader.isAtEnd())
	{
		// The object has no private state any more.
		out = result;
		return true;
	}

	uint64_t count;
	if (!reader.readVarU64(count) || count > MAX_REPLICATED_QUEUE)
		return false;
	for (uint64_t i = 0; i < count; ++i)
	{
		uint8_t productionKind;
		ReplicatedProductionEntry entry;
		entry.unit = nullptr;
		entry.upgrade = nullptr;
		if (!reader.readU8(productionKind))
			return false;
		if (productionKind == PRODUCTION_KIND_UNIT)
		{
			uint32_t templateID;
			if (!reader.readVarU32(templateID))
				return false;
			entry.type = PRODUCTION_UNIT;
			entry.unit = TheThingFactory->findByTemplateID(templateID);
		}
		else if (productionKind == PRODUCTION_KIND_UPGRADE)
		{
			AsciiString name;
			if (!readString(reader, name))
				return false;
			entry.type = PRODUCTION_UPGRADE;
			entry.upgrade = TheUpgradeCenter->findUpgrade(name);
		}
		else
			return false;
		Int productionID;
		uint8_t percent;
		if (!readInt(reader, productionID) || !reader.readU8(percent) || percent > 100
			|| !readInt(reader, entry.quantityTotal) || !readInt(reader, entry.quantityProduced))
			return false;
		entry.productionID = static_cast<ProductionID>(productionID);
		entry.percentComplete = static_cast<Real>(percent);
		if (entry.unit != nullptr || entry.upgrade != nullptr)
			result.queue.push_back(entry);
	}

	if (!readUpgradeList(reader, result.upgrades) || !reader.readVarU64(count) || count > MAX_REPLICATED_LIST)
		return false;
	for (uint64_t i = 0; i < count; ++i)
	{
		AsciiString name;
		ReplicatedSpecialPowerTimer timer;
		uint8_t paused;
		uint8_t pausedPercent;
		if (!readString(reader, name) || !reader.readVarU32(timer.readyFrame) || !reader.readU8(paused) || paused > 1
			|| !reader.readVarU32(timer.pausedOnFrame) || !reader.readU8(pausedPercent) || pausedPercent > 200)
			return false;
		timer.paused = paused != 0;
		timer.pausedPercent = pausedPercent / 200.0f;
		timer.power = TheSpecialPowerStore->findSpecialPowerTemplate(name);
		if (timer.power != nullptr)
			result.powers.push_back(timer);
	}
	uint8_t hasRallyPoint;
	if (!readInt(reader, result.parkingFreeSpaces) || result.parkingFreeSpaces < -1 || !reader.readU8(hasRallyPoint) || hasRallyPoint > 1)
		return false;
	result.hasRallyPoint = hasRallyPoint != 0;
	if (result.hasRallyPoint && !readPosition(reader, result.rallyPoint))
		return false;
	if (!reader.readVarU64(count) || count > MAX_REPLICATED_WAYPOINTS)
		return false;
	result.waypoints.resize(static_cast<size_t>(count));
	for (size_t i = 0; i < result.waypoints.size(); ++i)
	{
		if (!readPosition(reader, result.waypoints[i]))
			return false;
	}
	uint8_t idleWorker;
	if (!reader.readVarU32(result.battlePlan) || !reader.readU8(idleWorker) || idleWorker > 1)
		return false;
	result.idleWorker = idleWorker != 0;
	uint8_t steerable;
	if (!readInt(reader, result.ammo) || result.ammo < -1 || !reader.readU8(steerable) || steerable > 1)
		return false;
	result.steerable = steerable != 0;
	if (!reader.readVarU32(result.oclStarted) || !reader.readVarU32(result.oclNext))
		return false;
	if (!reader.readVarU32(result.charges) || !reader.readVarU32(result.stuckTo) || !reader.readVarU32(result.detonationFrame))
		return false;
	uint8_t hasDozerTasks;
	if (!reader.readU8(hasDozerTasks) || hasDozerTasks > 1)
		return false;
	if (hasDozerTasks != 0)
	{
		if (!readInt(reader, result.dozerTask) || result.dozerTask < -1 || result.dozerTask >= REPLICATED_DOZER_TASKS)
			return false;
		for (Int task = 0; task < REPLICATED_DOZER_TASKS; ++task)
		{
			if (!reader.readVarU32(result.dozerTaskTargets[task]))
				return false;
		}
	}
	if (!reader.isAtEnd())
	{
		uint8_t flags;
		if (!reader.readU8(flags) || flags == 0 || (flags & ~(OWNED_QUEUE_LOCKED | OWNED_AGGRESSIVE | OWNED_REPEATS | OWNED_USES_ABILITY)) != 0)
			return false;
		result.queueLocked = (flags & OWNED_QUEUE_LOCKED) != 0;
		result.aggressive = (flags & OWNED_AGGRESSIVE) != 0;
		if ((flags & OWNED_REPEATS) != 0)
		{
			uint32_t templateID;
			if (!reader.readVarU32(templateID) || templateID > 0xFFFF)
				return false;
			result.repeatUnit = TheThingFactory->findByTemplateID(static_cast<UnsignedShort>(templateID));
		}
		if ((flags & OWNED_USES_ABILITY) != 0)
		{
			AsciiString power;
			uint8_t packing;
			uint8_t inReach;
			if (!readString(reader, power) || !reader.readVarU32(result.abilityTarget) || !reader.readU8(packing)
				|| packing > SpecialAbilityUpdate::LAST_REPLICATED_STEP || !reader.readU8(inReach) || inReach > 1)
				return false;
			result.ability = TheSpecialPowerStore->findSpecialPowerTemplate(power);
			result.abilityPacking = packing;
			result.abilityInReach = inReach != 0;
		}
	}
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

Bool ApplyOwnedObject(Object& object, const ReplicatedOwnedObject& state, Bool announce)
{
	Bool rebuildControlBar = FALSE;

	ProductionUpdateInterface* production = object.getProductionUpdateInterface();
	if (production != nullptr)
	{
		const ReplicatedProductionEntry* entries = state.queue.empty() ? nullptr : &state.queue[0];
		if (production->friend_setReplicatedQueue(entries, static_cast<Int>(state.queue.size())))
			rebuildControlBar = TRUE;
		if (production->isQueueLocked() != state.queueLocked)
		{
			production->setQueueLocked(state.queueLocked);
			rebuildControlBar = TRUE;
		}
		if (production->getRepeatUnit() != state.repeatUnit)
		{
			production->setRepeatUnit(state.repeatUnit);
			rebuildControlBar = TRUE;
		}
	}
	if (object.getAI() != nullptr && object.getAI()->hasAggressiveStance() != state.aggressive)
	{
		object.getAI()->setAggressiveStance(state.aggressive);
		rebuildControlBar = TRUE;
	}

	// TheSuperHackers @bugfix tedovichka 05/11/2026 Through the module that took an upgrade away on the server, where one
	// did: the GLA Worker's way back to its real buildings never reaches the client otherwise (UpgradeSync.h).
	if (object.getObjectCompletedUpgradeMask().any() || !state.upgrades.empty())
	{
		std::vector<const UpgradeTemplate*> objectUpgrades;
		for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext())
		{
			if (upgrade->getUpgradeType() == UPGRADE_TYPE_OBJECT)
				objectUpgrades.push_back(upgrade);
		}
		ObjectUpgrades upgrades(object);
		std::vector<const UpgradeTemplate*> given;
		if (applyObjectUpgrades(upgrades, objectUpgrades, state.upgrades, &given))
			rebuildControlBar = TRUE;
		for (size_t i = 0; i < given.size(); ++i)
		{
			if (announce && object.isLocallyViewed())
				announceUpgradeComplete(given[i], &object);
		}
	}

	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		ParkingPlaceBehaviorInterface* parking = (*module)->getParkingPlaceBehaviorInterface();
		if (parking != nullptr)
			parking->friend_setReplicatedFreeSpaces(state.parkingFreeSpaces);
	}

	ExitInterface* exit = object.getObjectExitInterface();
	if (exit != nullptr && state.hasRallyPoint)
	{
		const Coord3D* current = exit->getRallyPoint();
		if (current == nullptr || current->x != state.rallyPoint.x || current->y != state.rallyPoint.y || current->z != state.rallyPoint.z)
		{
			exit->setRallyPoint(&state.rallyPoint);
			rebuildControlBar = TRUE; // shows the rally point marker
		}
	}

	// The idle worker button picks from the workers that the server's AI found idle.
	if (TheInGameUI != nullptr && object.isKindOf(KINDOF_DOZER) && object.getControllingPlayer() != nullptr)
	{
		if (state.idleWorker && !object.isEffectivelyDead())
			TheInGameUI->addIdleWorker(&object);
		else
			TheInGameUI->removeIdleWorker(&object, object.getControllingPlayer()->getPlayerIndex());
	}

	// TheSuperHackers @bugfix tedovichka 09/11/2026 The tasks of a dozer or a worker, from its AI on the server. The
	// control bar asks the dozer AI, which does not run here, whether it has a building to build: the buttons of the
	// structures stayed active while it built, and a second building placed with it took it from the first one
	// (DozerAIUpdate::newTask cancels the build it had).
	AIUpdateInterface* dozerUpdate = object.isKindOf(KINDOF_DOZER) ? object.getAIUpdateInterface() : nullptr;
	DozerAIInterface* dozer = dozerUpdate != nullptr ? dozerUpdate->getDozerAIInterface() : nullptr;
	if (dozer != nullptr)
	{
		ObjectID targets[DOZER_NUM_TASKS];
		for (Int task = DOZER_TASK_FIRST; task < DOZER_NUM_TASKS; ++task)
			targets[task] = static_cast<ObjectID>(state.dozerTaskTargets[task]);
		dozer->friend_setReplicatedTasks(static_cast<DozerTask>(state.dozerTask), targets);
	}

	if (state.ammo >= 0)
		object.friend_setReplicatedAmmo(static_cast<UnsignedInt>(state.ammo));
	if (state.oclNext != 0)
	{
		static const NameKeyType oclKey = TheNameKeyGenerator->nameToKey("OCLUpdate");
		OCLUpdate* ocl = static_cast<OCLUpdate*>(object.findUpdateModule(oclKey));
		if (ocl != nullptr)
		{
			// The client counts its own frames: what carries over is how long ago it started and how long is left.
			const int64_t shift = static_cast<int64_t>(state.localFrame) - static_cast<int64_t>(state.serverFrame);
			const int64_t started = static_cast<int64_t>(state.oclStarted) + shift;
			const int64_t next = static_cast<int64_t>(state.oclNext) + shift;
			ocl->friend_setReplicatedTimer(started < 0 ? 0u : static_cast<UnsignedInt>(started), next < 0 ? 0u : static_cast<UnsignedInt>(next));
		}
	}
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		SpecialPowerUpdateInterface* update = (*module)->getSpecialPowerUpdateInterface();
		if (update != nullptr && update->doesSpecialPowerHaveOverridableDestination())
			update->friend_setReplicatedDestinationActive(state.steerable);
	}

	// The button that detonates the charges of a unit like Colonel Burton is gray while it has placed none.
	SpecialAbilityUpdate* chargeAbility = object.findSpecialAbilityUpdate(SPECIAL_REMOTE_CHARGES);
	if (chargeAbility != nullptr && chargeAbility->getSpecialObjectCount() != state.charges)
	{
		chargeAbility->friend_setReplicatedSpecialObjectCount(state.charges);
		rebuildControlBar = TRUE;
	}
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		SpecialPowerUpdateInterface* update = (*module)->getSpecialPowerUpdateInterface();
		if (update == nullptr || !update->isSpecialAbility())
			continue;
		SpecialAbilityUpdate* ability = static_cast<SpecialAbilityUpdate*>(update);
		const Bool inUse = state.ability != nullptr && ability->friend_getPower() == state.ability;
		if (ability->friend_setReplicatedUse(inUse, state.abilityTarget, state.abilityPacking, state.abilityInReach))
			rebuildControlBar = TRUE;
	}
	// The icon of the bomb over its target, with the seconds left of a timed one.
	static const NameKeyType bombKey = TheNameKeyGenerator->nameToKey("StickyBombUpdate");
	StickyBombUpdate* bomb = object.isKindOf(KINDOF_MINE) ? static_cast<StickyBombUpdate*>(object.findUpdateModule(bombKey)) : nullptr;
	if (bomb != nullptr)
	{
		UnsignedInt dieFrame = 0;
		if (state.detonationFrame != 0)
		{
			const int64_t local = static_cast<int64_t>(state.localFrame) + (static_cast<int64_t>(state.detonationFrame) - static_cast<int64_t>(state.serverFrame));
			dieFrame = local < 1 ? 1u : static_cast<UnsignedInt>(local);
		}
		bomb->friend_setReplicatedTarget(static_cast<ObjectID>(state.stuckTo), dieFrame);
	}

	// The strategy center shows the plan the player chose as a pressed button.
	BattlePlanUpdate* battlePlan = findBattlePlanUpdate(object);
	if (battlePlan != nullptr && battlePlan->friend_setReplicatedPlan(state.battlePlan))
		rebuildControlBar = TRUE;

	Player* owner = object.getControllingPlayer();
	for (BehaviorModule** module = object.getBehaviorModules(); *module != nullptr; ++module)
	{
		SpecialPowerModuleInterface* power = (*module)->getSpecialPower();
		if (power == nullptr)
			continue;
		for (size_t i = 0; i < state.powers.size(); ++i)
		{
			if (state.powers[i].power != power->getSpecialPowerTemplate())
				continue;
			// The client counts its own frames, so the time from the state on is what carries over.
			const auto toLocal = [&state](UnsignedInt serverFrame)
			{
				const int64_t local = static_cast<int64_t>(state.localFrame) + (static_cast<int64_t>(serverFrame) - static_cast<int64_t>(state.serverFrame));
				return local < 0 ? 0u : static_cast<UnsignedInt>(local);
			};
			UnsignedInt readyFrame = state.powers[i].readyFrame;
			if (readyFrame != 0xFFFFFFFF)
				readyFrame = toLocal(readyFrame);
			power->friend_setReplicatedTimer(readyFrame, state.powers[i].paused,
				state.powers[i].paused ? toLocal(state.powers[i].pausedOnFrame) : 0u, state.powers[i].pausedPercent);
			if (owner != nullptr && state.powers[i].power->isSharedNSync())
				owner->expressSpecialPowerReadyFrame(state.powers[i].power, readyFrame);
			break;
		}
	}

	return rebuildControlBar;
}

void WritePlayerProgressEvent(Player& player, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PLAYER_PROGRESS);
	writer.writeVarS64(player.getEnergy()->getProduction());
	writer.writeVarS64(player.getEnergy()->getConsumption());
	writer.writeVarS64(player.getRankLevel());
	writer.writeVarS64(player.getSkillPoints());
	writer.writeVarS64(player.getSciencePurchasePoints());

	const ScienceVec& sciences = player.friend_getSciences();
	const size_t scienceCount = sciences.size() < MAX_REPLICATED_LIST ? sciences.size() : MAX_REPLICATED_LIST;
	writer.writeVarU64(scienceCount);
	for (size_t i = 0; i < scienceCount; ++i)
		writeString(writer, TheScienceStore->getInternalNameForScience(sciences[i]));

	std::vector<const UpgradeTemplate*> complete;
	std::vector<const UpgradeTemplate*> inProduction;
	for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext())
	{
		if (upgrade->getUpgradeType() != UPGRADE_TYPE_PLAYER)
			continue;
		if (player.hasUpgradeComplete(upgrade))
			complete.push_back(upgrade);
		else if (player.hasUpgradeInProduction(upgrade))
			inProduction.push_back(upgrade);
	}
	if (complete.size() > MAX_REPLICATED_LIST)
		complete.resize(MAX_REPLICATED_LIST);
	if (inProduction.size() > MAX_REPLICATED_LIST)
		inProduction.resize(MAX_REPLICATED_LIST);
	writeUpgradeList(writer, complete);
	writeUpgradeList(writer, inProduction);
	out.swap(writer.getBytes());
}

void WritePlayerUpgradesEvent(Player& player, std::vector<uint8_t>& out)
{
	std::vector<const UpgradeTemplate*> complete;
	for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext())
	{
		if (upgrade->getUpgradeType() == UPGRADE_TYPE_PLAYER && player.hasUpgradeComplete(upgrade))
			complete.push_back(upgrade);
	}
	if (complete.size() > MAX_REPLICATED_LIST)
		complete.resize(MAX_REPLICATED_LIST);
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PLAYER_UPGRADES);
	writer.writeVarU64(static_cast<uint64_t>(player.getPlayerIndex()));
	writeUpgradeList(writer, complete);
	out.swap(writer.getBytes());
}

bool ReadPlayerUpgradesEvent(const std::vector<uint8_t>& event, Int& serverPlayerIndex, std::vector<const UpgradeTemplate*>& complete)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint64_t index;
	std::vector<const UpgradeTemplate*> result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PLAYER_UPGRADES || !reader.readVarU64(index) || index >= MAX_PLAYER_COUNT
		|| !readUpgradeList(reader, result) || !reader.isAtEnd())
		return false;
	serverPlayerIndex = static_cast<Int>(index);
	complete.swap(result);
	return true;
}

void ApplyPlayerUpgrades(Player& player, const std::vector<const UpgradeTemplate*>& complete)
{
	for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext())
	{
		if (upgrade->getUpgradeType() != UPGRADE_TYPE_PLAYER)
			continue;
		const Bool wanted = contains(complete, upgrade);
		const Bool has = player.hasUpgradeComplete(upgrade);
		if (wanted && !has)
			player.addUpgrade(upgrade, UPGRADE_STATUS_COMPLETE);
		else if (!wanted && has)
			player.removeUpgrade(upgrade);
	}
}

void CollectPlayerStats(Player& player, ReplicatedPlayerStats& out)
{
	out = ReplicatedPlayerStats();
	out.playerIndex = player.getPlayerIndex();
	out.money = player.getMoney()->countMoney();
	out.moneyPerMinute = player.getMoney()->getCashPerMinute();
	out.rankLevel = player.getRankLevel();
	// Counted as the observer's panel of the control bar counts them (ControlBar::populateObserverInfoWindow).
	KindOfMaskType mask;
	KindOfMaskType clearMask;
	mask.set(KINDOF_SCORE);
	clearMask.set(KINDOF_STRUCTURE);
	out.unitsNow = player.countObjects(mask, clearMask);
	clearMask.clear();
	const KindOfType structureKinds[] = { KINDOF_SCORE, KINDOF_SCORE_CREATE, KINDOF_SCORE_DESTROY };
	for (size_t i = 0; i < ARRAY_SIZE(structureKinds); ++i)
	{
		mask.clear();
		mask.set(structureKinds[i]);
		mask.set(KINDOF_STRUCTURE);
		out.buildingsNow += player.countObjects(mask, clearMask);
	}
	ScoreKeeper* score = player.getScoreKeeper();
	out.unitsBuilt = score->getTotalUnitsBuilt();
	out.unitsLost = score->getTotalUnitsLost();
	out.unitsDestroyed = score->getTotalUnitsDestroyed();
	out.buildingsBuilt = score->getTotalBuildingsBuilt();
	out.buildingsLost = score->getTotalBuildingsLost();
	out.buildingsDestroyed = score->getTotalBuildingsDestroyed();
	out.moneyEarned = score->getTotalMoneyEarned();
	out.score = score->calculateScore();
	out.moneySpent = score->getTotalMoneySpent();
	out.energyProduction = player.getEnergy()->getProduction();
	out.energyConsumption = player.getEnergy()->getConsumption();
}

void WritePlayerStatsEvent(const std::vector<ReplicatedPlayerStats>& players, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PLAYER_STATS);
	const size_t count = players.size() < static_cast<size_t>(MAX_PLAYER_COUNT) ? players.size() : static_cast<size_t>(MAX_PLAYER_COUNT);
	writer.writeVarU64(static_cast<uint64_t>(count));
	for (size_t i = 0; i < count; ++i)
	{
		const ReplicatedPlayerStats& p = players[i];
		writer.writeVarU64(static_cast<uint64_t>(p.playerIndex < 0 ? 0 : p.playerIndex));
		writer.writeVarU64(p.money);
		writer.writeVarU64(p.moneyPerMinute);
		const Int numbers[] = { p.rankLevel, p.unitsNow, p.buildingsNow, p.unitsBuilt, p.unitsLost, p.unitsDestroyed, p.buildingsBuilt,
			p.buildingsLost, p.buildingsDestroyed, p.moneyEarned, p.score };
		for (size_t n = 0; n < ARRAY_SIZE(numbers); ++n)
			writer.writeVarS64(numbers[n]);
	}
	// After the list: recordings from before these numbers end there.
	for (size_t i = 0; i < count; ++i)
	{
		writer.writeVarS64(players[i].moneySpent);
		writer.writeVarS64(players[i].energyProduction);
		writer.writeVarS64(players[i].energyConsumption);
	}
	out.swap(writer.getBytes());
}

bool ReadPlayerStatsEvent(const std::vector<uint8_t>& event, std::vector<ReplicatedPlayerStats>& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint64_t count;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PLAYER_STATS || !reader.readVarU64(count) || count > static_cast<uint64_t>(MAX_PLAYER_COUNT))
		return false;
	std::vector<ReplicatedPlayerStats> result(static_cast<size_t>(count));
	for (size_t i = 0; i < result.size(); ++i)
	{
		ReplicatedPlayerStats& p = result[i];
		uint64_t index;
		uint64_t money;
		uint64_t moneyPerMinute;
		if (!reader.readVarU64(index) || index >= static_cast<uint64_t>(MAX_PLAYER_COUNT) || !reader.readVarU64(money) || money > 0xFFFFFFFFull
			|| !reader.readVarU64(moneyPerMinute) || moneyPerMinute > 0xFFFFFFFFull)
			return false;
		p.playerIndex = static_cast<Int>(index);
		p.money = static_cast<UnsignedInt>(money);
		p.moneyPerMinute = static_cast<UnsignedInt>(moneyPerMinute);
		Int* numbers[] = { &p.rankLevel, &p.unitsNow, &p.buildingsNow, &p.unitsBuilt, &p.unitsLost, &p.unitsDestroyed, &p.buildingsBuilt,
			&p.buildingsLost, &p.buildingsDestroyed, &p.moneyEarned, &p.score };
		for (size_t n = 0; n < ARRAY_SIZE(numbers); ++n)
		{
			if (!readInt(reader, *numbers[n]))
				return false;
		}
	}
	const bool more = !reader.isAtEnd();
	for (size_t i = 0; more && i < result.size(); ++i)
	{
		if (!readInt(reader, result[i].moneySpent) || !readInt(reader, result[i].energyProduction) || !readInt(reader, result[i].energyConsumption))
			return false;
	}
	if (!reader.isAtEnd())
		return false;
	out.swap(result);
	return true;
}

bool ReadPlayerProgressEvent(const std::vector<uint8_t>& event, ReplicatedPlayerProgress& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	ReplicatedPlayerProgress result;
	uint64_t count;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PLAYER_PROGRESS || !readInt(reader, result.energyProduction)
		|| !readInt(reader, result.energyConsumption) || !readInt(reader, result.rankLevel) || !readInt(reader, result.skillPoints)
		|| !readInt(reader, result.sciencePurchasePoints) || !reader.readVarU64(count) || count > MAX_REPLICATED_LIST)
		return false;
	for (uint64_t i = 0; i < count; ++i)
	{
		AsciiString name;
		if (!readString(reader, name))
			return false;
		const ScienceType science = TheScienceStore->getScienceFromInternalName(name);
		if (science != SCIENCE_INVALID)
			result.sciences.push_back(science);
	}
	if (!readUpgradeList(reader, result.upgradesComplete) || !readUpgradeList(reader, result.upgradesInProduction) || !reader.isAtEnd())
		return false;
	out = result;
	return true;
}

void ApplyPlayerProgress(Player& player, const ReplicatedPlayerProgress& progress, Bool announce)
{
	// A new rank grants its sciences and purchase points, and the control bar shows the promotion.
	if (progress.rankLevel != player.getRankLevel())
		player.setRankLevel(progress.rankLevel);
	for (size_t i = 0; i < progress.sciences.size(); ++i)
	{
		if (!player.hasScience(progress.sciences[i]))
			player.friend_addReplicatedScience(progress.sciences[i]);
	}
	if (progress.sciencePurchasePoints != player.getSciencePurchasePoints())
		player.addSciencePurchasePoints(progress.sciencePurchasePoints - player.getSciencePurchasePoints());
	player.friend_setReplicatedSkillPoints(progress.skillPoints);

	for (const UpgradeTemplate* upgrade = TheUpgradeCenter->firstUpgradeTemplate(); upgrade != nullptr; upgrade = upgrade->friend_getNext())
	{
		if (upgrade->getUpgradeType() != UPGRADE_TYPE_PLAYER)
			continue;
		const Bool complete = contains(progress.upgradesComplete, upgrade);
		const Bool inProduction = !complete && contains(progress.upgradesInProduction, upgrade);
		const Bool hasComplete = player.hasUpgradeComplete(upgrade);
		const Bool hasInProduction = !hasComplete && player.hasUpgradeInProduction(upgrade);
		if (complete && !hasComplete)
		{
			player.addUpgrade(upgrade, UPGRADE_STATUS_COMPLETE);
			if (announce && player.isLocalPlayer())
				announceUpgradeComplete(upgrade, nullptr);
		}
		else if (inProduction && !hasInProduction)
			player.addUpgrade(upgrade, UPGRADE_STATUS_IN_PRODUCTION);
		else if (!complete && !inProduction && (hasComplete || hasInProduction))
		{
			player.removeUpgrade(upgrade);
			TheControlBar->markUIDirty();
		}
	}

	ApplyPlayerPower(player, progress);
}

void ApplyPlayerPower(Player& player, const ReplicatedPlayerProgress& progress)
{
	player.getEnergy()->friend_setReplicated(progress.energyProduction, progress.energyConsumption);
}

// ------------------------------------------------------------------------------------------------
ReplicatedFXEvent::ReplicatedFXEvent()
	: hasPrimary(FALSE)
	, hasMatrix(FALSE)
	, primarySpeed(0.0f)
	, hasSecondary(FALSE)
	, overrideRadius(0.0f)
	, primaryObjectID(0)
	, secondaryObjectID(0)
	, primaryOwner(-1)
	, friendsOnly(FALSE)
{
	primary.zero();
	secondary.zero();
	for (Int i = 0; i < 12; ++i)
		matrix[i] = 0.0f;
}

void ReadReplicatedFXEvent(const FXList& fx, const Coord3D* primary, const Matrix3D* primaryMtx, Real primarySpeed,
	const Coord3D* secondary, Real overrideRadius, const Object* primaryObject, const Object* secondaryObject, ReplicatedFXEvent& out)
{
	out = ReplicatedFXEvent();
	out.name = fx.getName();
	if (primary != nullptr)
	{
		out.hasPrimary = TRUE;
		out.primary = *primary;
	}
	if (primaryMtx != nullptr)
	{
		out.hasMatrix = TRUE;
		for (Int row = 0; row < 3; ++row)
			for (Int column = 0; column < 4; ++column)
				out.matrix[row * 4 + column] = (*primaryMtx)[row][column];
	}
	out.primarySpeed = primarySpeed;
	if (secondary != nullptr)
	{
		out.hasSecondary = TRUE;
		out.secondary = *secondary;
	}
	out.overrideRadius = overrideRadius;
	if (primaryObject != nullptr)
	{
		out.primaryObjectID = static_cast<UnsignedInt>(primaryObject->getID());
		const Player* owner = primaryObject->getControllingPlayer();
		out.primaryOwner = owner != nullptr ? owner->getPlayerIndex() : -1;
	}
	if (secondaryObject != nullptr)
		out.secondaryObjectID = static_cast<UnsignedInt>(secondaryObject->getID());
}

GameEventInfo GetFXEventScope(const ReplicatedFXEvent& event)
{
	GameEventInfo info;
	info.owner = event.primaryOwner;
	if (event.friendsOnly)
	{
		info.scope = EVENT_SCOPE_OWNER_AND_ALLIES;
	}
	else if (event.hasPrimary)
	{
		info.scope = EVENT_SCOPE_AT_LOCATION;
		info.x = quantizePosition(event.primary.x);
		info.y = quantizePosition(event.primary.y);
	}
	else
	{
		info.scope = EVENT_SCOPE_OWNER_ONLY;
	}
	return info;
}

void WriteFXEvent(const ReplicatedFXEvent& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_FX);
	writeString(writer, event.name);
	writer.writeU8(static_cast<uint8_t>((event.hasPrimary ? 1 : 0) | (event.hasMatrix ? 2 : 0) | (event.hasSecondary ? 4 : 0)));
	if (event.hasPrimary)
	{
		writer.writeF32(event.primary.x);
		writer.writeF32(event.primary.y);
		writer.writeF32(event.primary.z);
	}
	if (event.hasMatrix)
	{
		for (Int i = 0; i < 12; ++i)
			writer.writeF32(event.matrix[i]);
	}
	writer.writeF32(event.primarySpeed);
	if (event.hasSecondary)
	{
		writer.writeF32(event.secondary.x);
		writer.writeF32(event.secondary.y);
		writer.writeF32(event.secondary.z);
	}
	writer.writeF32(event.overrideRadius);
	writer.writeVarU64(event.primaryObjectID);
	writer.writeVarU64(event.secondaryObjectID);
	out.swap(writer.getBytes());
}

bool ReadFXEvent(const std::vector<uint8_t>& event, ReplicatedFXEvent& out)
{
	ByteReader reader(event.data(), event.size());
	ReplicatedFXEvent result;
	uint8_t kind;
	uint8_t flags;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_FX || !readString(reader, result.name) || !reader.readU8(flags) || flags > 7)
		return false;
	result.hasPrimary = (flags & 1) != 0;
	result.hasMatrix = (flags & 2) != 0;
	result.hasSecondary = (flags & 4) != 0;
	if (result.hasPrimary && (!reader.readF32(result.primary.x) || !reader.readF32(result.primary.y) || !reader.readF32(result.primary.z)))
		return false;
	if (result.hasMatrix)
	{
		for (Int i = 0; i < 12; ++i)
		{
			if (!reader.readF32(result.matrix[i]))
				return false;
		}
	}
	if (!reader.readF32(result.primarySpeed))
		return false;
	if (result.hasSecondary && (!reader.readF32(result.secondary.x) || !reader.readF32(result.secondary.y) || !reader.readF32(result.secondary.z)))
		return false;
	if (!reader.readF32(result.overrideRadius) || !reader.readVarU32(result.primaryObjectID) || !reader.readVarU32(result.secondaryObjectID)
		|| !reader.isAtEnd())
		return false;
	out = result;
	return true;
}

void PlayReplicatedFXEvent(const ReplicatedFXEvent& event)
{
	const FXList* fx = TheFXListStore->findFXList(event.name.str());
	if (fx == nullptr)
		return;

	const Object* primaryObject = event.primaryObjectID != 0 ? TheGameLogic->findObjectByID(static_cast<ObjectID>(event.primaryObjectID)) : nullptr;
	const Object* secondaryObject = event.secondaryObjectID != 0 ? TheGameLogic->findObjectByID(static_cast<ObjectID>(event.secondaryObjectID)) : nullptr;
	if (primaryObject != nullptr)
	{
		FXList::doFXObj(fx, primaryObject, secondaryObject);
		return;
	}
	if (!event.hasPrimary)
		return;

	Matrix3D matrix;
	if (event.hasMatrix)
	{
		for (Int row = 0; row < 3; ++row)
			for (Int column = 0; column < 4; ++column)
				matrix[row][column] = event.matrix[row * 4 + column];
	}
	FXList::doFXPos(fx, &event.primary, event.hasMatrix ? &matrix : nullptr, event.primarySpeed,
		event.hasSecondary ? &event.secondary : nullptr, event.overrideRadius);
}

// ------------------------------------------------------------------------------------------------
void ReadReplicatedLaserEvent(const Drawable& laser, const Object* parent, const Object* target, const Coord3D& start,
	const Coord3D& end, Bool endFollowsTarget, const AsciiString& parentBoneName, Int sizeDeltaFrames, ReplicatedLaserEvent& out)
{
	const Object* beam = laser.getObject();
	out = ReplicatedLaserEvent();
	out.laserID = beam != nullptr ? static_cast<UnsignedInt>(beam->getID()) : 0;
	out.parentID = parent != nullptr ? static_cast<UnsignedInt>(parent->getID()) : 0;
	out.targetID = target != nullptr ? static_cast<UnsignedInt>(target->getID()) : 0;
	out.start = start;
	out.end = end;
	out.endFollowsTarget = endFollowsTarget;
	out.parentBoneName = parentBoneName;
	out.sizeDeltaFrames = sizeDeltaFrames;
}

GameEventInfo GetLaserEventScope(const ReplicatedLaserEvent& event, Bool atEnd)
{
	GameEventInfo info;
	info.scope = EVENT_SCOPE_AT_LOCATION;
	const Coord3D& place = atEnd ? event.end : event.start;
	info.x = quantizePosition(place.x);
	info.y = quantizePosition(place.y);
	return info;
}

void WriteLaserEvent(const ReplicatedLaserEvent& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_LASER);
	writer.writeVarU64(event.laserID);
	writer.writeVarU64(event.parentID);
	writer.writeVarU64(event.targetID);
	writePosition(writer, event.start);
	writePosition(writer, event.end);
	writer.writeU8(event.endFollowsTarget ? 1 : 0);
	writeString(writer, event.parentBoneName);
	writer.writeVarS64(event.sizeDeltaFrames);
	out.swap(writer.getBytes());
}

bool ReadLaserEvent(const std::vector<uint8_t>& event, ReplicatedLaserEvent& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t follows;
	ReplicatedLaserEvent result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_LASER || !reader.readVarU32(result.laserID) || !reader.readVarU32(result.parentID)
		|| !reader.readVarU32(result.targetID) || !readPosition(reader, result.start) || !readPosition(reader, result.end)
		|| !reader.readU8(follows) || follows > 1 || !readString(reader, result.parentBoneName)
		|| !readInt(reader, result.sizeDeltaFrames) || !reader.isAtEnd())
		return false;
	result.endFollowsTarget = follows != 0;
	out = result;
	return true;
}

Bool PlayReplicatedLaserEvent(const ReplicatedLaserEvent& event)
{
	Object* beam = TheGameLogic->findObjectByID(static_cast<ObjectID>(event.laserID));
	if (beam == nullptr || beam->getDrawable() == nullptr)
		return FALSE;
	static NameKeyType key_LaserUpdate = NAMEKEY("LaserUpdate");
	LaserUpdate* update = static_cast<LaserUpdate*>(beam->getDrawable()->findClientUpdateModule(key_LaserUpdate));
	if (update == nullptr)
		return TRUE; // nothing to start
	const Object* parent = event.parentID != 0 ? TheGameLogic->findObjectByID(static_cast<ObjectID>(event.parentID)) : nullptr;
	const Object* target = event.targetID != 0 ? TheGameLogic->findObjectByID(static_cast<ObjectID>(event.targetID)) : nullptr;
	update->friend_initReplicated(parent, target, event.start, event.end, event.endFollowsTarget, event.parentBoneName, event.sizeDeltaFrames);
	return TRUE;
}

void WriteBeamEvent(const ReplicatedBeamEvent& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_BEAM);
	writer.writeVarU64(event.beamID);
	writer.writeU8(event.action);
	switch (event.action)
	{
	case ReplicatedBeamEvent::BEAM_START:
		writeString(writer, event.templateName);
		writePosition(writer, event.start);
		writePosition(writer, event.end);
		writer.writeVarS64(event.frames);
		break;
	case ReplicatedBeamEvent::BEAM_MOVE:
		writePosition(writer, event.start);
		writePosition(writer, event.end);
		break;
	case ReplicatedBeamEvent::BEAM_DECAY:
		writer.writeVarS64(event.frames);
		break;
	default:
		break;
	}
	out.swap(writer.getBytes());
}

bool ReadBeamEvent(const std::vector<uint8_t>& event, ReplicatedBeamEvent& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t action;
	ReplicatedBeamEvent result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_BEAM || !reader.readVarU32(result.beamID) || !reader.readU8(action)
		|| action > ReplicatedBeamEvent::BEAM_END)
		return false;
	result.action = action;
	switch (action)
	{
	case ReplicatedBeamEvent::BEAM_START:
		if (!readString(reader, result.templateName) || !readPosition(reader, result.start) || !readPosition(reader, result.end)
			|| !readInt(reader, result.frames))
			return false;
		break;
	case ReplicatedBeamEvent::BEAM_MOVE:
		if (!readPosition(reader, result.start) || !readPosition(reader, result.end))
			return false;
		break;
	case ReplicatedBeamEvent::BEAM_DECAY:
		if (!readInt(reader, result.frames))
			return false;
		break;
	default:
		break;
	}
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

GameEventInfo GetAttachedParticlesScope(const ReplicatedAttachedParticles& event)
{
	GameEventInfo info;
	info.scope = EVENT_SCOPE_AT_LOCATION;
	info.x = quantizePosition(event.position.x);
	info.y = quantizePosition(event.position.y);
	return info;
}

void WriteAttachedParticlesEvent(const ReplicatedAttachedParticles& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_ATTACHED_PARTICLES);
	writer.writeVarU64(event.objectID);
	writeString(writer, event.templateName);
	out.swap(writer.getBytes());
}

bool ReadAttachedParticlesEvent(const std::vector<uint8_t>& event, ReplicatedAttachedParticles& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	ReplicatedAttachedParticles result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_ATTACHED_PARTICLES || !reader.readVarU32(result.objectID)
		|| !readString(reader, result.templateName) || !reader.isAtEnd())
		return false;
	out = result;
	return true;
}

Bool PlayReplicatedAttachedParticles(const ReplicatedAttachedParticles& event)
{
	Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(event.objectID));
	if (object == nullptr)
		return FALSE;
	const ParticleSystemTemplate* tmpl = TheParticleSystemManager->findTemplate(event.templateName);
	if (tmpl != nullptr)
		TheParticleSystemManager->createAttachedParticleSystemID(tmpl, object);
	return TRUE;
}

void WriteGameResultEvent(UnsignedInt64 defeatedPlayers, UnsignedInt64 victoriousPlayers, Bool gameOver, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_GAME_RESULT);
	writer.writeVarU64(defeatedPlayers);
	writer.writeVarU64(victoriousPlayers);
	writer.writeU8(gameOver ? 1 : 0);
	out.swap(writer.getBytes());
}

bool ReadGameResultEvent(const std::vector<uint8_t>& event, UnsignedInt64& defeatedPlayers, UnsignedInt64& victoriousPlayers, Bool& gameOver)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint64_t defeated;
	uint64_t victorious;
	uint8_t over;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_GAME_RESULT || !reader.readVarU64(defeated) || !reader.readVarU64(victorious)
		|| !reader.readU8(over) || over > 1 || !reader.isAtEnd())
		return false;
	defeatedPlayers = defeated;
	victoriousPlayers = victorious;
	gameOver = over != 0;
	return true;
}

bool ReplicatedPause::Waiting::operator==(const Waiting& other) const
{
	return playerIndex == other.playerIndex && secondsLeft == other.secondsLeft && kickVoters == other.kickVoters
		&& waitVoters == other.waitVoters && votesNeeded == other.votesNeeded && waitNeeded == other.waitNeeded
		&& waitedSeconds == other.waitedSeconds;
}

bool ReplicatedPause::operator==(const ReplicatedPause& other) const
{
	return waiting == other.waiting && requestedBy == other.requestedBy && requestSecondsLeft == other.requestSecondsLeft
		&& requestVoters == other.requestVoters && requestNeeded == other.requestNeeded && pausedBy == other.pausedBy
		&& pauseSecondsLeft == other.pauseSecondsLeft && resumeVoters == other.resumeVoters && resumeNeeded == other.resumeNeeded
		&& saveExitBy == other.saveExitBy && saveExitSecondsLeft == other.saveExitSecondsLeft && saveExitVoters == other.saveExitVoters
		&& saveExitNeeded == other.saveExitNeeded;
}

void WritePauseEvent(const ReplicatedPause& pause, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PAUSE);
	writer.writeVarU64(static_cast<uint32_t>(pause.waiting.size()));
	for (size_t i = 0; i < pause.waiting.size(); ++i)
	{
		const ReplicatedPause::Waiting& waiting = pause.waiting[i];
		writer.writeU8(static_cast<uint8_t>(waiting.playerIndex));
		writer.writeVarU64(waiting.secondsLeft);
		writer.writeVarU64(waiting.kickVoters);
		writer.writeVarU64(waiting.waitVoters);
		writer.writeVarU64(waiting.votesNeeded);
		writer.writeVarU64(waiting.waitNeeded);
		writer.writeVarU64(waiting.waitedSeconds);
	}
	writer.writeVarS64(pause.requestedBy);
	writer.writeVarU64(pause.requestSecondsLeft);
	writer.writeVarU64(pause.requestVoters);
	writer.writeVarU64(pause.requestNeeded);
	writer.writeVarS64(pause.pausedBy);
	writer.writeVarU64(pause.pauseSecondsLeft);
	writer.writeVarU64(pause.resumeVoters);
	writer.writeVarU64(pause.resumeNeeded);
	if (pause.saveExitBy >= 0)
	{
		writer.writeVarS64(pause.saveExitBy);
		writer.writeVarU64(pause.saveExitSecondsLeft);
		writer.writeVarU64(pause.saveExitVoters);
		writer.writeVarU64(pause.saveExitNeeded);
	}
	out.swap(writer.getBytes());
}

void WritePlaybackEvent(const ReplicatedPlayback& playback, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_PLAYBACK);
	writer.writeVarU64(playback.length);
	writer.writeVarU64(playback.speed);
	writer.writeVarU64((playback.paused ? 1u : 0u) | (playback.ended ? 2u : 0u) | (playback.seeking ? 4u : 0u) | (playback.canGoBack ? 8u : 0u));
	writer.writeVarU64(playback.seekFrame);
	writer.writeVarU64(playback.seekAt);
	out.swap(writer.getBytes());
}

bool ReadPlaybackEvent(const std::vector<uint8_t>& event, ReplicatedPlayback& playback)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t flags;
	ReplicatedPlayback read;
	// A later version may add more after these.
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PLAYBACK || !reader.readVarU32(read.length) || !reader.readVarU32(read.speed)
		|| !reader.readVarU32(flags) || !reader.readVarU32(read.seekFrame) || read.speed == 0)
		return false;
	read.paused = (flags & 1u) != 0;
	read.ended = (flags & 2u) != 0;
	read.seeking = (flags & 4u) != 0;
	read.canGoBack = (flags & 8u) != 0;
	if (!reader.readVarU32(read.seekAt))
		read.seekAt = 0;
	playback = read;
	return true;
}

bool ReadPauseEvent(const std::vector<uint8_t>& event, ReplicatedPause& pause)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t count;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_PAUSE || !reader.readVarU32(count) || count > 64)
		return false;
	pause.waiting.clear();
	for (uint32_t i = 0; i < count; ++i)
	{
		uint8_t player;
		uint32_t seconds;
		uint64_t kick;
		uint64_t wait;
		uint32_t needed;
		uint32_t waitNeeded;
		uint32_t waited;
		if (!reader.readU8(player) || player >= 64 || !reader.readVarU32(seconds) || !reader.readVarU64(kick)
			|| !reader.readVarU64(wait) || !reader.readVarU32(needed) || !reader.readVarU32(waitNeeded) || !reader.readVarU32(waited))
			return false;
		ReplicatedPause::Waiting waiting;
		waiting.playerIndex = player;
		waiting.secondsLeft = seconds;
		waiting.kickVoters = kick;
		waiting.waitVoters = wait;
		waiting.votesNeeded = needed;
		waiting.waitNeeded = waitNeeded;
		waiting.waitedSeconds = waited;
		pause.waiting.push_back(waiting);
	}
	int64_t requestedBy;
	uint32_t requestSeconds;
	uint64_t requestVoters;
	uint32_t requestNeeded;
	int64_t pausedBy;
	uint32_t pauseSeconds;
	uint64_t resumeVoters;
	uint32_t resumeNeeded;
	if (!reader.readVarS64(requestedBy) || requestedBy < -1 || requestedBy >= 64 || !reader.readVarU32(requestSeconds) || !reader.readVarU64(requestVoters)
		|| !reader.readVarU32(requestNeeded) || !reader.readVarS64(pausedBy) || pausedBy < -1 || pausedBy >= 64 || !reader.readVarU32(pauseSeconds)
		|| !reader.readVarU64(resumeVoters) || !reader.readVarU32(resumeNeeded))
		return false;
	pause.requestedBy = static_cast<Int>(requestedBy);
	pause.requestSecondsLeft = requestSeconds;
	pause.requestVoters = requestVoters;
	pause.requestNeeded = requestNeeded;
	pause.pausedBy = static_cast<Int>(pausedBy);
	pause.pauseSecondsLeft = pauseSeconds;
	pause.resumeVoters = resumeVoters;
	pause.resumeNeeded = resumeNeeded;
	pause.saveExitBy = -1;
	pause.saveExitSecondsLeft = 0;
	pause.saveExitVoters = 0;
	pause.saveExitNeeded = 0;
	if (!reader.isAtEnd())
	{
		int64_t saveExitBy;
		uint32_t saveExitSeconds;
		uint64_t saveExitVoters;
		uint32_t saveExitNeeded;
		if (!reader.readVarS64(saveExitBy) || saveExitBy < 0 || saveExitBy >= 64 || !reader.readVarU32(saveExitSeconds)
			|| !reader.readVarU64(saveExitVoters) || !reader.readVarU32(saveExitNeeded))
			return false;
		pause.saveExitBy = static_cast<Int>(saveExitBy);
		pause.saveExitSecondsLeft = saveExitSeconds;
		pause.saveExitVoters = saveExitVoters;
		pause.saveExitNeeded = saveExitNeeded;
	}
	return reader.isAtEnd();
}

NetAuthority::CommandMessage MakeVoteCommand(EngineVote vote, Int playerIndex)
{
	NetAuthority::CommandMessage command;
	command.type = ENGINE_COMMAND_VOTE;
	NetAuthority::CommandArgument argument;
	argument.type = NetAuthority::COMMAND_ARG_INTEGER;
	argument.integer[0] = static_cast<int32_t>(vote);
	command.arguments.push_back(argument);
	argument.integer[0] = playerIndex;
	command.arguments.push_back(argument);
	return command;
}

bool ReadVoteCommand(const NetAuthority::CommandMessage& command, EngineVote& vote, Int& playerIndex)
{
	if (command.type != ENGINE_COMMAND_VOTE || command.arguments.size() != 2
		|| command.arguments[0].type != NetAuthority::COMMAND_ARG_INTEGER || command.arguments[1].type != NetAuthority::COMMAND_ARG_INTEGER)
		return false;
	const int32_t kind = command.arguments[0].integer[0];
	if (kind < VOTE_KICK || kind > VOTE_SAVE_EXIT)
		return false;
	vote = static_cast<EngineVote>(kind);
	playerIndex = command.arguments[1].integer[0];
	// A pause, its end, a save and a save and exit are about the game, not about a player.
	return vote == VOTE_PAUSE || vote == VOTE_RESUME || vote == VOTE_SAVE || vote == VOTE_SAVE_EXIT || (playerIndex >= 0 && playerIndex < 64);
}

void WriteSuperweaponEvent(const ReplicatedSuperweapon& state, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SUPERWEAPON);
	writer.writeVarU64(state.objectID);
	writer.writeVarS64(state.playerIndex);
	writeString(writer, state.powerName);
	writer.writeVarU64(state.serverFrame);
	writer.writeVarU64(state.readyFrame);
	writer.writeU8(static_cast<uint8_t>((state.ready ? 1 : 0) | (state.removed ? 2 : 0) | (state.built ? 4 : 0) | (state.buildingName.isEmpty() ? 0 : 8)));
	if (!state.buildingName.isEmpty())
		writeString(writer, state.buildingName);
	out.swap(writer.getBytes());
}

bool ReadSuperweaponEvent(const std::vector<uint8_t>& event, ReplicatedSuperweapon& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	int64_t player;
	uint8_t flags;
	ReplicatedSuperweapon result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SUPERWEAPON || !reader.readVarU32(result.objectID) || !reader.readVarS64(player)
		|| player < -1 || player >= 64 || !readString(reader, result.powerName) || !reader.readVarU32(result.serverFrame)
		|| !reader.readVarU32(result.readyFrame) || !reader.readU8(flags) || flags > 15
		|| ((flags & 8) != 0 && !readString(reader, result.buildingName)) || !reader.isAtEnd())
		return false;
	result.playerIndex = static_cast<Int>(player);
	result.ready = (flags & 1) != 0;
	result.removed = (flags & 2) != 0;
	result.built = (flags & 4) != 0;
	out = result;
	return true;
}

void WriteSpecialPowerLaunchEvent(Int playerIndex, const AsciiString& powerName, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SPECIAL_POWER_LAUNCH);
	writer.writeVarS64(playerIndex);
	writeString(writer, powerName);
	out.swap(writer.getBytes());
}

bool ReadSpecialPowerLaunchEvent(const std::vector<uint8_t>& event, Int& playerIndex, AsciiString& powerName)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	int64_t player;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SPECIAL_POWER_LAUNCH || !reader.readVarS64(player) || player < 0 || player >= 64
		|| !readString(reader, powerName) || !reader.isAtEnd())
		return false;
	playerIndex = static_cast<Int>(player);
	return true;
}

Bool IsBeacon(const Object& object)
{
	const Player* owner = object.getControllingPlayer();
	const PlayerTemplate* side = owner != nullptr ? owner->getPlayerTemplate() : nullptr;
	return side != nullptr && !side->getBeaconTemplate().isEmpty() && object.getTemplate()->getName() == side->getBeaconTemplate();
}

void WriteBeaconTextEvent(UnsignedInt objectID, const UnicodeString& text, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_BEACON_TEXT);
	writer.writeVarU64(objectID);
	const Int length = text.getLength() < 200 ? text.getLength() : 200;
	writer.writeVarU64(static_cast<uint64_t>(length));
	for (Int i = 0; i < length; ++i)
		writer.writeVarU64(static_cast<uint16_t>(text.getCharAt(i)));
	out.swap(writer.getBytes());
}

bool ReadBeaconTextEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID, UnicodeString& text)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t id;
	uint64_t length;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_BEACON_TEXT || !reader.readVarU32(id) || !reader.readVarU64(length) || length > 200)
		return false;
	WideChar units[201];
	for (uint64_t i = 0; i < length; ++i)
	{
		uint64_t unit;
		if (!reader.readVarU64(unit) || unit > 0xFFFF || unit == 0)
			return false;
		units[i] = static_cast<WideChar>(unit);
	}
	units[length] = 0;
	if (!reader.isAtEnd())
		return false;
	objectID = id;
	text.set(units);
	return true;
}

void WriteFlashEvent(const ReplicatedFlash& flash, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_FLASH);
	writer.writeVarU64(flash.objectID);
	writer.writeU8(flash.hasColor ? 1 : 0);
	if (flash.hasColor)
	{
		writer.writeF32(flash.color.red);
		writer.writeF32(flash.color.green);
		writer.writeF32(flash.color.blue);
	}
	out.swap(writer.getBytes());
}

bool ReadFlashEvent(const std::vector<uint8_t>& event, ReplicatedFlash& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t hasColor;
	ReplicatedFlash result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_FLASH || !reader.readVarU32(result.objectID) || !reader.readU8(hasColor) || hasColor > 1)
		return false;
	result.hasColor = hasColor != 0;
	if (result.hasColor && (!reader.readF32(result.color.red) || !reader.readF32(result.color.green) || !reader.readF32(result.color.blue)))
		return false;
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

void WriteCaptureEvent(const ReplicatedCapture& capture, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_CAPTURE);
	writer.writeVarU64(capture.objectID);
	writer.writeVarU64(capture.color);
	writer.writeVarU64(capture.captorID);
	writer.writeF32(capture.progress);
	writer.writeF32(capture.progressPerFrame);
	writer.writeU8(capture.won ? 1 : 0);
	out.swap(writer.getBytes());
}

bool ReadCaptureEvent(const std::vector<uint8_t>& event, ReplicatedCapture& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t won;
	ReplicatedCapture result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_CAPTURE || !reader.readVarU32(result.objectID) || !reader.readVarU32(result.color)
		|| !reader.readVarU32(result.captorID)
		|| !reader.readF32(result.progress) || !(result.progress >= 0.0f && result.progress <= 1.0f)
		|| !reader.readF32(result.progressPerFrame) || !(result.progressPerFrame >= 0.0f && result.progressPerFrame <= 1.0f)
		|| !reader.readU8(won) || won > 1 || !reader.isAtEnd())
		return false;
	result.won = won != 0;
	out = result;
	return true;
}

void WriteObjectLookEvent(const ReplicatedObjectLook& look, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_OBJECT_LOOK);
	writer.writeU8(static_cast<uint8_t>(look.kind));
	writer.writeVarU64(look.objectID);
	writer.writeVarU64(look.frames);
	writeString(writer, look.part);
	out.swap(writer.getBytes());
}

bool ReadObjectLookEvent(const std::vector<uint8_t>& event, ReplicatedObjectLook& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t look;
	ReplicatedObjectLook result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_OBJECT_LOOK || !reader.readU8(look) || look >= ReplicatedObjectLook::LOOK_KIND_COUNT
		|| !reader.readVarU32(result.objectID) || !reader.readVarU32(result.frames) || !readString(reader, result.part) || !reader.isAtEnd())
		return false;
	result.kind = look;
	out = result;
	return true;
}

bool PlayReplicatedObjectLook(const ReplicatedObjectLook& look)
{
	const Object* object = TheGameLogic->findObjectByID(static_cast<ObjectID>(look.objectID));
	Drawable* drawable = object != nullptr ? object->getDrawable() : nullptr;
	if (drawable == nullptr)
		return false;
	switch (look.kind)
	{
		case ReplicatedObjectLook::LOOK_FADE_IN:
			drawable->fadeIn(look.frames);
			break;
		case ReplicatedObjectLook::LOOK_FADE_OUT:
			drawable->fadeOut(look.frames);
			break;
		default:
			drawable->showSubObject(look.part, look.kind == ReplicatedObjectLook::LOOK_PART_SHOWN);
			drawable->updateSubObjects();
			break;
	}
	return true;
}

void WriteGarrisonGunEvent(const ReplicatedGarrisonGun& gun, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_GARRISON_GUN);
	writer.writeVarU64(gun.gunID);
	writer.writeU8(gun.gone ? 2 : gun.firing ? 1 : 0);
	if (!gun.gone)
	{
		writer.writeVarU64(gun.buildingID);
		writePosition(writer, gun.position);
		writer.writeF32(gun.angle);
	}
	out.swap(writer.getBytes());
}

bool ReadGarrisonGunEvent(const std::vector<uint8_t>& event, ReplicatedGarrisonGun& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t state;
	ReplicatedGarrisonGun result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_GARRISON_GUN || !reader.readVarU32(result.gunID) || !reader.readU8(state) || state > 2)
		return false;
	result.firing = state == 1;
	result.gone = state == 2;
	if (!result.gone && (!reader.readVarU32(result.buildingID) || !readPosition(reader, result.position)
		|| !reader.readF32(result.angle) || !(result.angle >= -7.0f && result.angle <= 7.0f)))
		return false;
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

void WriteSelectionEvent(UnsignedInt objectID, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SELECTION);
	writer.writeVarU64(objectID);
	out.swap(writer.getBytes());
}

bool ReadSelectionEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t id;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SELECTION || !reader.readVarU32(id) || !reader.isAtEnd())
		return false;
	objectID = id;
	return true;
}

void WriteFormationEvent(UnsignedInt objectID, Bool formed, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_FORMATION);
	writer.writeVarU64(objectID);
	writer.writeU8(formed ? 1 : 0);
	out.swap(writer.getBytes());
}

bool ReadFormationEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID, Bool& formed)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t id;
	uint8_t state;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_FORMATION || !reader.readVarU32(id) || !reader.readU8(state) || state > 1 || !reader.isAtEnd())
		return false;
	objectID = id;
	formed = state != 0;
	return true;
}

void WriteMatchRecordEvents(const MatchRecord& record, std::vector<std::vector<uint8_t> >& out)
{
	ByteWriter whole;
	writeMatchRecord(whole, record);
	out.clear();
	const size_t parts = (whole.getSize() + MATCH_RECORD_PART - 1) / MATCH_RECORD_PART;
	if (parts > MAX_MATCH_RECORD_PARTS)
		return;
	for (size_t i = 0; i < parts; ++i)
	{
		const size_t start = i * MATCH_RECORD_PART;
		const size_t size = whole.getSize() - start < MATCH_RECORD_PART ? whole.getSize() - start : MATCH_RECORD_PART;
		ByteWriter writer;
		writer.writeU8(ENGINE_EVENT_MATCH_RECORD);
		writer.writeVarU64(i);
		writer.writeVarU64(parts);
		writer.writeBytes(whole.getBytes().data() + start, size);
		out.push_back(std::vector<uint8_t>());
		out.back().swap(writer.getBytes());
	}
}

bool ReadMatchRecordEvent(const std::vector<uint8_t>& event, MatchRecordParts& parts, MatchRecord& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t part;
	uint32_t count;
	const uint8_t* bytes;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_MATCH_RECORD || !reader.readVarU32(part) || !reader.readVarU32(count))
		return false;
	const size_t size = reader.getRemaining();
	return reader.readBytes(size, bytes) && parts.add(part, count, bytes, size, out);
}

void WriteExploredEvent(const ExploredRows& rows, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_EXPLORED);
	writeExploredRows(writer, rows);
	out.swap(writer.getBytes());
}

bool ReadExploredEvent(const std::vector<uint8_t>& event, ExploredRows& rows)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	ExploredRows result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_EXPLORED || !readExploredRows(reader, result) || !reader.isAtEnd())
		return false;
	rows = result;
	return true;
}

void WriteGroupEvent(const ReplicatedGroup& group, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_GROUP);
	writer.writeU8(static_cast<uint8_t>(group.group));
	writer.writeU8(group.first ? 1 : 0);
	writer.writeVarU64(group.objects.size());
	for (size_t i = 0; i < group.objects.size(); ++i)
		writer.writeVarU64(group.objects[i]);
	out.swap(writer.getBytes());
}

bool ReadGroupEvent(const std::vector<uint8_t>& event, ReplicatedGroup& group)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t number;
	uint8_t first;
	uint32_t count;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_GROUP || !reader.readU8(number) || number >= NUM_HOTKEY_SQUADS
		|| !reader.readU8(first) || first > 1 || !reader.readVarU32(count) || count > MAX_GROUP_EVENT_UNITS)
		return false;
	ReplicatedGroup result;
	result.group = number;
	result.first = first != 0;
	result.objects.resize(count);
	for (size_t i = 0; i < result.objects.size(); ++i)
	{
		uint32_t id;
		if (!reader.readVarU32(id))
			return false;
		result.objects[i] = id;
	}
	if (!reader.isAtEnd())
		return false;
	group = result;
	return true;
}

void WriteAnimationEvent(const ReplicatedAnimation& animation, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_ANIMATION);
	writer.writeVarU64(animation.objectID);
	writer.writeU8(animation.timing);
	writer.writeVarU64(animation.frames);
	writer.writeVarU64(animation.modelCondition[0]);
	writer.writeVarU64(animation.modelCondition[1]);
	out.swap(writer.getBytes());
}

bool ReadAnimationEvent(const std::vector<uint8_t>& event, ReplicatedAnimation& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	ReplicatedAnimation result;
	uint32_t id;
	uint32_t frames;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_ANIMATION || !reader.readVarU32(id) || !reader.readU8(result.timing)
		|| result.timing >= ANIMATION_TIMING_COUNT || !reader.readVarU32(frames) || !reader.readVarU64(result.modelCondition[0])
		|| !reader.readVarU64(result.modelCondition[1]) || !reader.isAtEnd())
		return false;
	result.objectID = id;
	result.frames = frames;
	out = result;
	return true;
}

void WriteRadiusDecalEvent(const ReplicatedRadiusDecal& decal, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_RADIUS_DECAL);
	writer.writeVarU64(decal.decalID);
	writer.writeU8(decal.action);
	if (decal.action == ReplicatedRadiusDecal::DECAL_START)
	{
		writer.writeVarS64(decal.ownerIndex);
		writer.writeU8(static_cast<uint8_t>((decal.onlyOwner ? 1 : 0) | (decal.hasOpacity ? 2 : 0)));
		writeString(writer, decal.texture);
		writer.writeVarU64(decal.shadowType);
		writer.writeF32(decal.minOpacity);
		writer.writeF32(decal.maxOpacity);
		writer.writeVarU64(decal.throbFrames);
		writer.writeU32(decal.color);
		writer.writeF32(decal.radius);
	}
	else if (decal.action == ReplicatedRadiusDecal::DECAL_CHANGE)
	{
		writer.writeU8(decal.hasOpacity ? 2 : 0);
	}
	if (decal.action != ReplicatedRadiusDecal::DECAL_END)
	{
		writePosition(writer, decal.position);
		if (decal.hasOpacity)
			writer.writeF32(decal.opacity);
	}
	out.swap(writer.getBytes());
}

bool ReadRadiusDecalEvent(const std::vector<uint8_t>& event, ReplicatedRadiusDecal& out)
{
	// A number the decal can use: the shadow manager divides by the size, and update() interpolates the opacities.
	const auto usable = [](float value) { return value == value && value > -1.0e9f && value < 1.0e9f; };
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t action;
	uint8_t flags = 0;
	ReplicatedRadiusDecal result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_RADIUS_DECAL || !reader.readVarU32(result.decalID) || result.decalID == 0
		|| !reader.readU8(action) || action > ReplicatedRadiusDecal::DECAL_END)
		return false;
	result.action = action;
	if (action == ReplicatedRadiusDecal::DECAL_START)
	{
		uint32_t color;
		// The flags of ShadowType go up to SHADOW_ADDITIVE_DECAL.
		if (!readInt(reader, result.ownerIndex) || result.ownerIndex < 0 || !reader.readU8(flags) || flags > 3
			|| !readString(reader, result.texture) || result.texture.isEmpty() || !reader.readVarU32(result.shadowType) || result.shadowType > 0x7F
			|| !reader.readF32(result.minOpacity) || !reader.readF32(result.maxOpacity) || !reader.readVarU32(result.throbFrames)
			|| !reader.readU32(color) || !reader.readF32(result.radius)
			|| !usable(result.minOpacity) || !usable(result.maxOpacity) || !usable(result.radius) || result.radius <= 0.0f)
			return false;
		result.color = color;
		result.onlyOwner = (flags & 1) != 0;
	}
	else if (action == ReplicatedRadiusDecal::DECAL_CHANGE)
	{
		if (!reader.readU8(flags) || (flags & ~2) != 0)
			return false;
	}
	result.hasOpacity = (flags & 2) != 0;
	if (action != ReplicatedRadiusDecal::DECAL_END)
	{
		if (!readPosition(reader, result.position))
			return false;
		if (result.hasOpacity && (!reader.readF32(result.opacity) || !usable(result.opacity)))
			return false;
	}
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

void WriteLockonEvent(UnsignedInt objectID, UnsignedInt frames, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_LOCKON);
	writer.writeVarU64(objectID);
	writer.writeVarU64(frames);
	out.swap(writer.getBytes());
}

bool ReadLockonEvent(const std::vector<uint8_t>& event, UnsignedInt& objectID, UnsignedInt& frames)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t id;
	uint32_t length;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_LOCKON || !reader.readVarU32(id) || !reader.readVarU32(length) || !reader.isAtEnd())
		return false;
	objectID = id;
	frames = length;
	return true;
}

void WriteStreamProjectileEvent(const ReplicatedStreamProjectile& shot, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_STREAM_PROJECTILE);
	writer.writeVarU64(shot.streamID);
	writer.writeVarU64(shot.sourceID);
	writer.writeVarU64(shot.projectileID);
	writer.writeVarU64(shot.victimID);
	writer.writeU8(shot.hasVictimPosition ? 1 : 0);
	if (shot.hasVictimPosition)
	{
		writer.writeF32(shot.victimPosition.x);
		writer.writeF32(shot.victimPosition.y);
		writer.writeF32(shot.victimPosition.z);
	}
	out.swap(writer.getBytes());
}

bool ReadStreamProjectileEvent(const std::vector<uint8_t>& event, ReplicatedStreamProjectile& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t hasPosition;
	ReplicatedStreamProjectile result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_STREAM_PROJECTILE || !reader.readVarU32(result.streamID) || !reader.readVarU32(result.sourceID)
		|| !reader.readVarU32(result.projectileID) || !reader.readVarU32(result.victimID) || !reader.readU8(hasPosition) || hasPosition > 1)
		return false;
	result.hasVictimPosition = hasPosition != 0;
	if (result.hasVictimPosition && (!reader.readF32(result.victimPosition.x) || !reader.readF32(result.victimPosition.y)
		|| !reader.readF32(result.victimPosition.z)))
		return false;
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

Bool PlayReplicatedStreamProjectile(const ReplicatedStreamProjectile& shot)
{
	Object* stream = TheGameLogic->findObjectByID(static_cast<ObjectID>(shot.streamID));
	if (stream == nullptr || TheGameLogic->findObjectByID(static_cast<ObjectID>(shot.projectileID)) == nullptr)
		return FALSE;
	static const NameKeyType key = TheNameKeyGenerator->nameToKey("ProjectileStreamUpdate");
	ProjectileStreamUpdate* update = static_cast<ProjectileStreamUpdate*>(stream->findUpdateModule(key));
	if (update != nullptr)
		update->addProjectile(static_cast<ObjectID>(shot.sourceID), static_cast<ObjectID>(shot.projectileID),
			static_cast<ObjectID>(shot.victimID), shot.hasVictimPosition ? &shot.victimPosition : nullptr);
	return TRUE;
}

void WriteMapBoundaryEvent(Int boundary, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_MAP_BOUNDARY);
	writer.writeVarU64(static_cast<uint64_t>(boundary < 0 ? 0 : boundary));
	out.swap(writer.getBytes());
}

bool ReadMapBoundaryEvent(const std::vector<uint8_t>& event, Int& boundary)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint64_t index;
	// A map has a few borders; more than a thousand is no map's.
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_MAP_BOUNDARY || !reader.readVarU64(index) || index > 1000 || !reader.isAtEnd())
		return false;
	boundary = static_cast<Int>(index);
	return true;
}

void WriteScriptUIEvent(const ReplicatedScriptUI& ui, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SCRIPT_UI);
	writer.writeU8(ui.action);
	writeString(writer, ui.name);
	writeString(writer, ui.label);
	writer.writeVarS64(ui.value);
	writer.writeVarS64(ui.x);
	writer.writeVarS64(ui.y);
	writer.writeVarS64(ui.width);
	writer.writeU8(ui.flag ? 1 : 0);
	out.swap(writer.getBytes());
}

bool ReadScriptUIEvent(const std::vector<uint8_t>& event, ReplicatedScriptUI& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind, flag;
	ReplicatedScriptUI result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SCRIPT_UI || !reader.readU8(result.action) || !readString(reader, result.name)
		|| !readString(reader, result.label) || !readInt(reader, result.value) || !readInt(reader, result.x) || !readInt(reader, result.y)
		|| !readInt(reader, result.width) || !reader.readU8(flag) || !reader.isAtEnd())
		return false;
	result.flag = flag != 0;
	out = result;
	return true;
}

void WriteScriptCommandsEvent(std::vector<uint8_t>& out)
{
	std::vector<std::pair<AsciiString, Int> > buildable;
	std::vector<std::pair<AsciiString, AsciiString> > buttons;
	TheGameLogic->friend_getScriptOverrides(buildable, buttons);
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SCRIPT_COMMANDS);
	writer.writeVarU64(buildable.size());
	for (size_t i = 0; i < buildable.size(); ++i)
	{
		writeString(writer, buildable[i].first);
		writer.writeVarS64(buildable[i].second);
	}
	writer.writeVarU64(buttons.size());
	for (size_t i = 0; i < buttons.size(); ++i)
	{
		writeString(writer, buttons[i].first);
		writeString(writer, buttons[i].second);
	}
	out.swap(writer.getBytes());
}

bool ApplyScriptCommandsEvent(const std::vector<uint8_t>& event)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint64_t count;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SCRIPT_COMMANDS || !reader.readVarU64(count) || count > MAX_REPLICATED_LIST * 16)
		return false;
	std::vector<std::pair<AsciiString, Int> > buildable(static_cast<size_t>(count));
	for (size_t i = 0; i < buildable.size(); ++i)
	{
		if (!readString(reader, buildable[i].first) || !readInt(reader, buildable[i].second))
			return false;
	}
	if (!reader.readVarU64(count) || count > MAX_REPLICATED_LIST * 16)
		return false;
	std::vector<std::pair<AsciiString, AsciiString> > buttons(static_cast<size_t>(count));
	for (size_t i = 0; i < buttons.size(); ++i)
	{
		if (!readString(reader, buttons[i].first) || !readString(reader, buttons[i].second))
			return false;
	}
	if (!reader.isAtEnd())
		return false;
	TheGameLogic->friend_setScriptOverrides(buildable, buttons);
	if (TheControlBar != nullptr)
		TheControlBar->markUIDirty();
	return true;
}

void ApplyScriptUI(const ReplicatedScriptUI& ui)
{
	if (TheInGameUI == nullptr)
		return;
	switch (ui.action)
	{
		case SCRIPT_UI_TEXT:
			TheInGameUI->message(ui.label);
			break;
		case SCRIPT_UI_CAPTION:
			TheInGameUI->militarySubtitle(ui.label, ui.value);
			break;
		case SCRIPT_UI_TIMER_SHOW:
			// The screen reads the value of the counter, which must be there first.
			TheScriptEngine->friend_setReplicatedCounter(ui.name, ui.value, ui.flag);
			TheInGameUI->addNamedTimer(ui.name, TheGameText->fetch(ui.label), ui.flag);
			break;
		case SCRIPT_UI_TIMER_HIDE:
			TheInGameUI->removeNamedTimer(ui.name);
			break;
		case SCRIPT_UI_TIMER_DISPLAY:
			TheInGameUI->showNamedTimerDisplay(ui.flag);
			break;
		case SCRIPT_UI_COUNTER:
			TheScriptEngine->friend_setReplicatedCounter(ui.name, ui.value, ui.flag);
			break;
		case SCRIPT_UI_POPUP:
			TheInGameUI->popupMessage(ui.label, ui.x, ui.y, ui.width, FALSE, FALSE);
			break;
		default:
			break;
	}
}

void WriteSignalEvent(const ReplicatedSignal& signal, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SIGNAL);
	writer.writeVarU64(static_cast<uint64_t>(signal.playerIndex));
	writer.writeVarU64(static_cast<uint64_t>(signal.kind));
	writePosition(writer, signal.position);
	writePosition(writer, signal.origin);
	writer.writeVarU64(signal.targetID);
	out.swap(writer.getBytes());
}

bool ReadSignalEvent(const std::vector<uint8_t>& event, ReplicatedSignal& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t player;
	uint32_t signalKind;
	ReplicatedSignal result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SIGNAL || !reader.readVarU32(player) || player >= MAX_PLAYER_COUNT
		|| !reader.readVarU32(signalKind) || signalKind > 0xFF || !readPosition(reader, result.position) || !readPosition(reader, result.origin)
		|| !reader.readVarU32(result.targetID) || !reader.isAtEnd())
		return false;
	result.playerIndex = static_cast<Int>(player);
	result.kind = static_cast<Int>(signalKind);
	out = result;
	return true;
}

void WriteMoneyTransferEvent(const ReplicatedMoneyTransfer& transfer, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_MONEY_TRANSFER);
	writer.writeVarU64(static_cast<uint64_t>(transfer.fromIndex));
	writer.writeVarU64(static_cast<uint64_t>(transfer.toIndex));
	writer.writeVarU64(transfer.amount);
	out.swap(writer.getBytes());
}

bool ReadMoneyTransferEvent(const std::vector<uint8_t>& event, ReplicatedMoneyTransfer& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint32_t from;
	uint32_t to;
	ReplicatedMoneyTransfer result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_MONEY_TRANSFER || !reader.readVarU32(from) || from >= MAX_PLAYER_COUNT
		|| !reader.readVarU32(to) || to >= MAX_PLAYER_COUNT || !reader.readVarU32(result.amount) || !reader.isAtEnd())
		return false;
	result.fromIndex = static_cast<Int>(from);
	result.toIndex = static_cast<Int>(to);
	out = result;
	return true;
}

// ------------------------------------------------------------------------------------------------
UnsignedInt HashParticleTemplateName(const AsciiString& name)
{
	UnsignedInt hash = 2166136261u;
	for (const char* c = name.str(); *c != 0; ++c)
		hash = (hash ^ static_cast<UnsignedByte>(*c)) * 16777619u;
	return hash;
}

namespace
{
enum LogicParticlesFlag
{
	LOGIC_PARTICLES_ENDED = 1,
	LOGIC_PARTICLES_LIFETIME = 2,
	LOGIC_PARTICLES_PARTICLE_LIFETIME = 4,
	LOGIC_PARTICLES_ROTATION = 8,
	LOGIC_PARTICLES_FLAGS = 15
};

/// The template of a hash: the names are the same on both sides, the order of the templates is not.
const ParticleSystemTemplate* findParticleTemplateByHash(UnsignedInt hash)
{
	static std::map<UnsignedInt, AsciiString> names;
	std::map<UnsignedInt, AsciiString>::const_iterator found = names.find(hash);
	if (found == names.end())
	{
		names.clear();
		for (ParticleSystemManager::TemplateMap::iterator it = TheParticleSystemManager->beginParticleSystemTemplate();
			it != TheParticleSystemManager->endParticleSystemTemplate(); ++it)
			names[HashParticleTemplateName(it->first)] = it->first;
		found = names.find(hash);
		if (found == names.end())
		{
			names[hash] = AsciiString::TheEmptyString;
			return nullptr;
		}
	}
	return found->second.isEmpty() ? nullptr : TheParticleSystemManager->findTemplate(found->second);
}
} // namespace

void WriteLogicParticlesEvent(const ReplicatedLogicParticles& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_LOGIC_PARTICLES);
	writer.writeU8(static_cast<uint8_t>((event.ended ? LOGIC_PARTICLES_ENDED : 0) | (event.hasLifetime ? LOGIC_PARTICLES_LIFETIME : 0)
		| (event.hasParticleLifetime ? LOGIC_PARTICLES_PARTICLE_LIFETIME : 0) | (event.hasRotation ? LOGIC_PARTICLES_ROTATION : 0)));
	writer.writeVarU64(event.firstID);
	if (!event.ended)
	{
		writer.writeU32(event.templateHash);
		writer.writeVarU64(event.objectID);
		if (event.hasLifetime)
			writer.writeVarU64(event.lifetime);
		if (event.hasParticleLifetime)
		{
			writer.writeF32(event.minParticleLifetime);
			writer.writeF32(event.maxParticleLifetime);
		}
		if (event.hasRotation)
		{
			for (Int i = 0; i < 9; ++i)
				writer.writeF32(event.rotation[i]);
		}
		writer.writeVarU64(event.systems.size());
		for (size_t i = 0; i < event.systems.size(); ++i)
		{
			writePosition(writer, event.systems[i].position);
			writer.writeVarU64(event.systems[i].delay);
		}
	}
	out.swap(writer.getBytes());
}

bool ReadLogicParticlesEvent(const std::vector<uint8_t>& event, ReplicatedLogicParticles& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t flags;
	ReplicatedLogicParticles result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_LOGIC_PARTICLES || !reader.readU8(flags) || (flags & ~LOGIC_PARTICLES_FLAGS) != 0
		|| !reader.readVarU32(result.firstID))
		return false;
	result.ended = (flags & LOGIC_PARTICLES_ENDED) != 0;
	if (!result.ended)
	{
		result.hasLifetime = (flags & LOGIC_PARTICLES_LIFETIME) != 0;
		result.hasParticleLifetime = (flags & LOGIC_PARTICLES_PARTICLE_LIFETIME) != 0;
		result.hasRotation = (flags & LOGIC_PARTICLES_ROTATION) != 0;
		if (!reader.readU32(result.templateHash) || !reader.readVarU32(result.objectID))
			return false;
		if (result.hasLifetime && !reader.readVarU32(result.lifetime))
			return false;
		if (result.hasParticleLifetime && (!reader.readF32(result.minParticleLifetime) || !reader.readF32(result.maxParticleLifetime)))
			return false;
		if (result.hasRotation)
		{
			for (Int i = 0; i < 9; ++i)
			{
				if (!reader.readF32(result.rotation[i]))
					return false;
			}
		}
		uint32_t count;
		if (!reader.readVarU32(count) || count > MAX_LOGIC_PARTICLES_OF_EVENT)
			return false;
		result.systems.resize(count);
		for (uint32_t i = 0; i < count; ++i)
		{
			if (!readPosition(reader, result.systems[i].position) || !reader.readVarU32(result.systems[i].delay))
				return false;
		}
	}
	if (!reader.isAtEnd())
		return false;
	out = result;
	return true;
}

Bool PlayReplicatedLogicParticles(const ReplicatedLogicParticles& event, LogicParticleMap& live)
{
	if (event.ended)
	{
		const LogicParticleMap::iterator it = live.find(event.firstID);
		if (it != live.end())
		{
			TheParticleSystemManager->destroyParticleSystemByID(it->second);
			live.erase(it);
		}
		return TRUE;
	}
	const Object* object = nullptr;
	if (event.objectID != 0)
	{
		object = TheGameLogic->findObjectByID(static_cast<ObjectID>(event.objectID));
		if (object == nullptr)
			return FALSE;
	}
	const ParticleSystemTemplate* tmpl = findParticleTemplateByHash(event.templateHash);
	if (tmpl == nullptr)
		return TRUE;
	// Only what is not attached is ended by an event, the rest ends with its object or its lifetime.
	if (live.size() > 256)
	{
		for (LogicParticleMap::iterator it = live.begin(); it != live.end();)
		{
			if (TheParticleSystemManager->findParticleSystem(it->second) == nullptr)
				live.erase(it++);
			else
				++it;
		}
	}
	for (size_t i = 0; i < event.systems.size(); ++i)
	{
		ParticleSystem* system = TheParticleSystemManager->createParticleSystem(tmpl);
		if (system == nullptr)
			continue;
		const Coord3D& position = event.systems[i].position;
		if (object != nullptr)
			system->attachToObject(object);
		if (event.hasRotation)
		{
			const Real* r = event.rotation;
			const Matrix3D transform(r[0], r[1], r[2], position.x, r[3], r[4], r[5], position.y, r[6], r[7], r[8], position.z);
			system->setLocalTransform(&transform);
		}
		else if (object == nullptr || position.x != 0.0f || position.y != 0.0f || position.z != 0.0f)
			system->setPosition(&position);
		if (event.hasLifetime)
			system->setSystemLifetime(event.lifetime);
		if (event.hasParticleLifetime)
			system->setLifetimeRange(event.minParticleLifetime, event.maxParticleLifetime);
		if (event.systems[i].delay != 0)
			system->setInitialDelay(event.systems[i].delay);
		if (object == nullptr)
			live[event.firstID + static_cast<UnsignedInt>(i)] = system->getSystemID();
	}
	return TRUE;
}

// ------------------------------------------------------------------------------------------------
void WriteStealthRevealedEvent(const ReplicatedStealthRevealed& event, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_STEALTH_REVEALED);
	writer.writeU8(static_cast<uint8_t>((event.own ? 1 : 0) | (event.trap ? 2 : 0)));
	writePosition(writer, event.position);
	writeString(writer, event.evaMessage);
	out.swap(writer.getBytes());
}

bool ReadStealthRevealedEvent(const std::vector<uint8_t>& event, ReplicatedStealthRevealed& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t flags;
	ReplicatedStealthRevealed result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_STEALTH_REVEALED || !reader.readU8(flags) || flags > 3
		|| !readPosition(reader, result.position) || !readString(reader, result.evaMessage) || !reader.isAtEnd())
		return false;
	result.own = (flags & 1) != 0;
	result.trap = (flags & 2) != 0;
	out = result;
	return true;
}

void WriteScorchEvent(const ReplicatedScorch& scorch, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_SCORCH);
	writer.writeU8(static_cast<uint8_t>(scorch.type));
	writePosition(writer, scorch.position);
	writer.writeF32(scorch.radius);
	out.swap(writer.getBytes());
}

bool ReadScorchEvent(const std::vector<uint8_t>& event, ReplicatedScorch& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t type;
	ReplicatedScorch result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_SCORCH || !reader.readU8(type) || type >= SCORCH_COUNT
		|| !readPosition(reader, result.position) || !reader.readF32(result.radius) || !(result.radius >= 0.0f) || !reader.isAtEnd())
		return false;
	result.type = type;
	out = result;
	return true;
}

void WriteFoliageHitEvent(const ReplicatedFoliageHit& hit, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_FOLIAGE_HIT);
	writer.writeU8(hit.fire ? 1 : 0);
	writePosition(writer, hit.position);
	writer.writeF32(hit.radius);
	writer.writeVarU64(hit.ago);
	out.swap(writer.getBytes());
}

bool ReadFoliageHitEvent(const std::vector<uint8_t>& event, ReplicatedFoliageHit& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t fire;
	uint32_t ago;
	ReplicatedFoliageHit result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_FOLIAGE_HIT || !reader.readU8(fire) || fire > 1 || !readPosition(reader, result.position)
		|| !reader.readF32(result.radius) || !(result.radius >= 0.0f && result.radius < 1.0e6f) || !reader.readVarU32(ago) || !reader.isAtEnd())
		return false;
	result.fire = fire != 0;
	result.ago = ago;
	out = result;
	return true;
}

void WriteAbilityEvent(const ReplicatedAbility& ability, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_ABILITY);
	writer.writeVarU64(ability.objectID);
	writer.writeVarS64(ability.ownerIndex);
	writeString(writer, ability.power);
	writePosition(writer, ability.position);
	writer.writeU8(ability.hasTarget ? 1 : 0);
	if (ability.hasTarget)
		writePosition(writer, ability.target);
	out.swap(writer.getBytes());
}

bool ReadAbilityEvent(const std::vector<uint8_t>& event, ReplicatedAbility& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t hasTarget;
	uint32_t objectID;
	ReplicatedAbility result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_ABILITY || !reader.readVarU32(objectID) || !readInt(reader, result.ownerIndex)
		|| !readString(reader, result.power) || !readPosition(reader, result.position) || !reader.readU8(hasTarget) || hasTarget > 1
		|| (hasTarget != 0 && !readPosition(reader, result.target)) || !reader.isAtEnd())
		return false;
	result.objectID = objectID;
	result.hasTarget = hasTarget != 0;
	out = result;
	return true;
}

void WriteNoticeEvent(const ReplicatedNotice& notice, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_NOTICE);
	writer.writeU8(notice.notice);
	writer.writeVarS64(notice.playerIndex);
	writeString(writer, notice.text);
	writePosition(writer, notice.position);
	writer.writeU8(notice.isStructure ? 1 : 0);
	writer.writeVarS64(notice.radarEvent);
	out.swap(writer.getBytes());
}

bool ReadNoticeEvent(const std::vector<uint8_t>& event, ReplicatedNotice& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	uint8_t isStructure;
	ReplicatedNotice result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_NOTICE || !reader.readU8(result.notice) || result.notice > LAST_NOTICE
		|| !readInt(reader, result.playerIndex) || !readString(reader, result.text) || !readPosition(reader, result.position)
		|| !reader.readU8(isStructure) || isStructure > 1 || !readInt(reader, result.radarEvent)
		|| result.radarEvent < RADAR_EVENT_INVALID || result.radarEvent >= RADAR_EVENT_NUM_EVENTS || !reader.isAtEnd())
		return false;
	result.isStructure = isStructure != 0;
	out = result;
	return true;
}

void WriteMatchNoteEvent(const ReplicatedMatchNote& note, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_MATCH_NOTE);
	writer.writeU8(note.kind);
	writer.writeVarS64(note.playerIndex);
	if (note.kind == ReplicatedMatchNote::RANK)
		writer.writeVarS64(note.number);
	else
		writePosition(writer, note.position);
	out.swap(writer.getBytes());
}

bool ReadMatchNoteEvent(const std::vector<uint8_t>& event, ReplicatedMatchNote& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	ReplicatedMatchNote result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_MATCH_NOTE || !reader.readU8(result.kind) || result.kind > ReplicatedMatchNote::LAST_KIND
		|| !readInt(reader, result.playerIndex))
		return false;
	if (!(result.kind == ReplicatedMatchNote::RANK ? readInt(reader, result.number) : readPosition(reader, result.position)) || !reader.isAtEnd())
		return false;
	out = result;
	return true;
}

void WriteFloatingTextEvent(const ReplicatedFloatingText& text, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_FLOATING_TEXT);
	writer.writeVarS64(quantizePosition(text.position.x));
	writer.writeVarS64(quantizePosition(text.position.y));
	writer.writeVarS64(quantizePosition(text.position.z));
	writer.writeVarU64(text.color);
	const Int length = text.text.getLength() < 200 ? text.text.getLength() : 200;
	writer.writeVarU64(static_cast<uint64_t>(length));
	for (Int i = 0; i < length; ++i)
		writer.writeVarU64(static_cast<uint16_t>(text.text.getCharAt(i)));
	if (text.moneyOwner >= 0)
	{
		writer.writeVarS64(text.moneyOwner);
		writer.writeVarS64(text.money);
		writer.writeU8(text.isBounty ? 1 : 0);
	}
	out.swap(writer.getBytes());
}

bool ReadFloatingTextEvent(const std::vector<uint8_t>& event, ReplicatedFloatingText& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	int64_t x, y, z;
	uint64_t color, length;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_FLOATING_TEXT || !reader.readVarS64(x) || !reader.readVarS64(y) || !reader.readVarS64(z)
		|| !reader.readVarU64(color) || color > 0xFFFFFFFFull || !reader.readVarU64(length) || length > 200)
		return false;
	if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX || z < INT32_MIN || z > INT32_MAX)
		return false;
	ReplicatedFloatingText result;
	WideChar units[201];
	for (uint64_t i = 0; i < length; ++i)
	{
		uint64_t unit;
		if (!reader.readVarU64(unit) || unit > 0xFFFF || unit == 0)
			return false;
		units[i] = static_cast<WideChar>(unit);
	}
	units[length] = 0;
	if (!reader.isAtEnd())
	{
		uint8_t isBounty;
		if (!readInt(reader, result.moneyOwner) || !readInt(reader, result.money) || !reader.readU8(isBounty) || isBounty > 1 || !reader.isAtEnd())
			return false;
		result.isBounty = isBounty != 0;
	}
	result.text = UnicodeString(units);
	result.position.x = dequantizePosition(static_cast<int32_t>(x));
	result.position.y = dequantizePosition(static_cast<int32_t>(y));
	result.position.z = dequantizePosition(static_cast<int32_t>(z));
	result.color = static_cast<UnsignedInt>(color);
	out = result;
	return true;
}

void WriteWorldAnimationEvent(const ReplicatedWorldAnimation& animation, std::vector<uint8_t>& out)
{
	ByteWriter writer;
	writer.writeU8(ENGINE_EVENT_WORLD_ANIMATION);
	writeString(writer, animation.animation);
	writePosition(writer, animation.position);
	writer.writeVarU64(animation.options);
	writer.writeF32(animation.durationInSeconds);
	writer.writeF32(animation.zRisePerSecond);
	out.swap(writer.getBytes());
}

bool ReadWorldAnimationEvent(const std::vector<uint8_t>& event, ReplicatedWorldAnimation& out)
{
	ByteReader reader(event.data(), event.size());
	uint8_t kind;
	float duration;
	float zRise;
	ReplicatedWorldAnimation result;
	if (!reader.readU8(kind) || kind != ENGINE_EVENT_WORLD_ANIMATION || !readString(reader, result.animation) || result.animation.isEmpty()
		|| !readPosition(reader, result.position) || !reader.readVarU32(result.options)
		|| (result.options & ~static_cast<UnsignedInt>(WORLD_ANIM_FADE_ON_EXPIRE | WORLD_ANIM_PLAY_ONCE_AND_DESTROY)) != 0
		|| !reader.readF32(duration) || !reader.readF32(zRise) || !reader.isAtEnd())
		return false;
	// Numbers the animation can use: it lasts at most an hour, which its last frame counts in frames of the logic, and
	// rises by a sane height a second. The comparisons are false for a NaN.
	if (!(duration > 0.0f && duration <= 3600.0f) || !(zRise > -10000.0f && zRise < 10000.0f))
		return false;
	result.durationInSeconds = duration;
	result.zRisePerSecond = zRise;
	out = result;
	return true;
}

void PlayReplicatedWorldAnimation(const ReplicatedWorldAnimation& animation)
{
	Anim2DTemplate* animTemplate = TheAnim2DCollection != nullptr ? TheAnim2DCollection->findTemplate(animation.animation) : nullptr;
	if (animTemplate != nullptr && TheInGameUI != nullptr)
		TheInGameUI->addWorldAnimation(animTemplate, &animation.position, static_cast<WorldAnimationOptions>(animation.options),
			animation.durationInSeconds, animation.zRisePerSecond);
}

#endif // RTS_HAS_AUTHORITATIVE_SERVER
