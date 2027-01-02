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

#include "GameNetwork/MatchRecorder.h"

#include "Common/Energy.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/ScoreKeeper.h"
#include "Common/SpecialPower.h"
#include "Common/ThingTemplate.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/VictoryConditions.h"

using namespace NetAuthority;

namespace
{

/// The first samples are this far apart; each time the record is full they get twice as far.
const UnsignedInt SAMPLE_INTERVAL = 5 * LOGICFRAMES_PER_SECOND;
/// Promotions and defeats are looked for this often.
const UnsignedInt TURNS_INTERVAL = 5;
/// Promotions and defeats, a few of each player, come in past this many events.
const size_t EVENTS_BUT_PROMOTIONS = 512;

struct Standing
{
	const Player* player;
	Int army;
	Int buildings;
	Int armyValue;
};

void countStanding(Object* object, void* userData)
{
	Standing& standing = *static_cast<Standing*>(userData);
	if (object->isEffectivelyDead() || object->isKindOf(KINDOF_DRONE) || object->isKindOf(KINDOF_PROJECTILE) || object->isKindOf(KINDOF_MINE))
		return;
	if (object->isKindOf(KINDOF_STRUCTURE))
	{
		if (!object->testStatus(OBJECT_STATUS_UNDER_CONSTRUCTION) && !object->isKindOf(KINDOF_WALK_ON_TOP_OF_WALL))
			++standing.buildings;
		return;
	}
	standing.armyValue += object->getTemplate()->calcCostToBuild(standing.player);
	if (object->isKindOf(KINDOF_DOZER) || object->isKindOf(KINDOF_HARVESTER))
		return;
	if (object->isKindOf(KINDOF_INFANTRY) || object->isKindOf(KINDOF_VEHICLE) || object->isKindOf(KINDOF_AIRCRAFT))
		++standing.army;
}

} // namespace

MatchRecordPlayer* MatchRecorder::find(const Player& player)
{
	if (!player.isPlayableSide() || player.isPlayerObserver() || player.getPlayerIndex() < 0)
		return nullptr;
	const uint32_t index = static_cast<uint32_t>(player.getPlayerIndex());
	for (size_t i = 0; i < m_record.players.size(); ++i)
	{
		if (m_record.players[i].index == index)
			return &m_record.players[i];
	}
	if (m_record.players.size() >= MAX_MATCH_RECORD_PLAYERS || index >= MAX_MATCH_RECORD_PLAYERS)
		return nullptr;
	m_record.players.push_back(MatchRecordPlayer());
	m_record.players.back().index = index;
	m_record.players.back().values.resize(m_record.sampleFrames.size() * MATCH_RECORD_SERIES, 0);
	return &m_record.players.back();
}

void MatchRecorder::update(UnsignedInt frame, UnsignedInt endFrame)
{
	if (m_record.endFrame != 0)
		return;

	const bool ended = endFrame != 0;
	if (ended || frame % (SAMPLE_INTERVAL << m_thinned) == 0)
		sample(frame);
	for (Int i = 0; (ended || frame % TURNS_INTERVAL == 0) && i < ThePlayerList->getPlayerCount(); ++i)
	{
		const Player* player = ThePlayerList->getNthPlayer(i);
		if (player == nullptr || find(*player) == nullptr)
			continue;
		Int& rank = m_rank[i];
		if (rank != 0 && player->getRankLevel() > rank)
			addEvent(static_cast<UnsignedInt>(i), MATCH_RECORD_PROMOTION, "", "", player->getRankLevel());
		rank = player->getRankLevel();
		// A place that nobody took is out from the first frame.
		bool& defeated = m_defeated[i];
		if (!defeated && TheVictoryConditions->hasSinglePlayerBeenDefeated(const_cast<Player*>(player)))
		{
			defeated = true;
			if (frame > 1)
				addEvent(static_cast<UnsignedInt>(i), MATCH_RECORD_DEFEAT, "", "", 0);
		}
	}
	if (ended)
		m_record.endFrame = endFrame;
}

void MatchRecorder::sample(UnsignedInt frame)
{
	if (!m_record.sampleFrames.empty() && m_record.sampleFrames.back() >= frame)
		return;
	if (m_record.sampleFrames.size() >= MAX_MATCH_RECORD_SAMPLES)
	{
		// The samples left are those of the frames that the doubled interval has.
		thinMatchRecord(m_record);
		++m_thinned;
	}
	for (Int i = 0; i < ThePlayerList->getPlayerCount(); ++i)
	{
		const Player* player = ThePlayerList->getNthPlayer(i);
		if (player != nullptr)
			find(*player);
	}

	m_record.sampleFrames.push_back(frame);
	for (size_t p = 0; p < m_record.players.size(); ++p)
	{
		Player* player = ThePlayerList->getNthPlayer(static_cast<Int>(m_record.players[p].index));
		Standing standing = { player, 0, 0, 0 };
		player->iterateObjects(countStanding, &standing);
		ScoreKeeper* score = player->getScoreKeeper();
		const Int values[MATCH_RECORD_SERIES] = { score->getTotalMoneyEarned(), static_cast<Int>(player->getMoney()->countMoney()), standing.army,
			standing.buildings, player->getEnergy()->getProduction(), score->getTotalUnitsLost(), standing.armyValue, score->getUnitValueDestroyed(),
			score->getUnitValueLost() };
		m_record.players[p].values.insert(m_record.players[p].values.end(), values, values + MATCH_RECORD_SERIES);
	}
}

void MatchRecorder::noteBuilt(const Player& player, const Object& object)
{
	const ThingTemplate* thing = object.getTemplate();
	if (m_record.endFrame != 0 || thing->isKindOf(KINDOF_DRONE) || thing->isKindOf(KINDOF_PROJECTILE) || thing->isKindOf(KINDOF_MINE))
		return;
	MatchRecordPlayer* recorded = find(player);
	if (recorded == nullptr)
		return;
	if (thing->isKindOf(KINDOF_FS_SUPERWEAPON))
		addEvent(recorded->index, MATCH_RECORD_SUPERWEAPON_BUILT, thing->getName().str(), "", 0);

	if (recorded->builds.size() >= MAX_MATCH_RECORD_BUILDS)
		return;
	const std::string name = thing->getName().str();
	if (!thing->isKindOf(KINDOF_STRUCTURE))
	{
		for (size_t i = 0; i < recorded->builds.size(); ++i)
		{
			if (recorded->builds[i].thing == name)
				return;
		}
	}
	MatchRecordBuild build;
	build.frame = TheGameLogic->getFrame();
	build.thing = name;
	recorded->builds.push_back(build);
}

void MatchRecorder::notePower(const Object& source, const SpecialPowerTemplate& power)
{
	const Player* player = source.getControllingPlayer();
	const MatchRecordPlayer* recorded = m_record.endFrame == 0 && player != nullptr ? find(*player) : nullptr;
	if (recorded == nullptr)
		return;
	const bool superweapon = source.isKindOf(KINDOF_FS_SUPERWEAPON);
	// Not what a unit can by itself, like the shot of a sniper.
	if (superweapon || power.getRequiredScience() != SCIENCE_INVALID)
		addEvent(recorded->index, superweapon ? MATCH_RECORD_SUPERWEAPON_FIRED : MATCH_RECORD_POWER_USED, source.getTemplate()->getName().str(),
			power.getName().str(), 0);
}

void MatchRecorder::addEvent(UnsignedInt player, MatchRecordEventType type, const char* thing, const char* power, Int rank)
{
	const size_t most = type == MATCH_RECORD_PROMOTION || type == MATCH_RECORD_DEFEAT ? MAX_MATCH_RECORD_EVENTS : EVENTS_BUT_PROMOTIONS;
	if (m_record.events.size() >= most)
		return;
	MatchRecordEvent event;
	event.frame = TheGameLogic->getFrame();
	event.player = player;
	event.type = type;
	event.thing = thing;
	event.power = power;
	event.rank = static_cast<uint32_t>(rank);
	m_record.events.push_back(event);
}

#endif // RTS_HAS_AUTHORITATIVE_SERVER
