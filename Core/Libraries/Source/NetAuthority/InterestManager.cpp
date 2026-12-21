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

#include "InterestManager.h"

#include <algorithm>

namespace NetAuthority
{

namespace
{

bool isOwnOrAllied(int player, int owner, const VisibilityOracle& oracle)
{
	return owner == player || oracle.areAllies(player, owner);
}

} // namespace

InterestManager::InterestManager(int playerCount)
{
	if (playerCount < 0)
		playerCount = 0;
	if (playerCount > MAX_REPLICATION_PLAYERS)
		playerCount = MAX_REPLICATION_PLAYERS;
	m_players.resize(static_cast<size_t>(playerCount));
	m_active.assign(static_cast<size_t>(playerCount), true);
}

void InterestManager::setPlayerActive(int player, bool active)
{
	if (player < 0 || player >= getPlayerCount())
		return;
	m_active[static_cast<size_t>(player)] = active;
	if (!active)
		m_players[static_cast<size_t>(player)] = PlayerKnowledge();
}

bool InterestManager::isPlayerActive(int player) const
{
	return player >= 0 && player < getPlayerCount() && m_active[static_cast<size_t>(player)];
}

bool InterestManager::isOwnOrAlliedNow(int player, int owner, const VisibilityOracle& oracle) const
{
	if (owner < m_alliedOwners)
		return (m_ownOrAllied[static_cast<size_t>(player)] >> owner) & 1;
	return isOwnOrAllied(player, owner, oracle);
}

/// Whether the player asks the oracle whether it sees the entity: an entity of the player or of an
/// ally is known anyway, a stealthed one only when detected.
bool InterestManager::isAskedEntity(int player, const EntityInfo& entity, const VisibilityOracle& oracle) const
{
	if (isOwnOrAlliedNow(player, entity.state.owner, oracle))
		return false;
	return !entity.isStealthed || (entity.detectedByPlayers & (static_cast<uint64_t>(1) << player)) != 0;
}

bool InterestManager::isKnownLive(int player, size_t index, const VisibilityOracle& oracle) const
{
	const EntityInfo& entity = *m_ordered[index];
	if (isOwnOrAlliedNow(player, entity.state.owner, oracle))
		return true;

	if (entity.isStealthed && (entity.detectedByPlayers & (static_cast<uint64_t>(1) << player)) == 0)
		return false;

	if (m_seenAsked[index] != 0)
		return (m_seenBy[index] >> player) & 1;
	return oracle.canSeeEntity(player, entity);
}

// TheSuperHackers @performance tedovichka 01/11/2026 For every entity that the oracle allows, all players
// ask whether they see it at once, before the views: what the oracle reads of the entity, like the shroud
// status of each player of an object, is then read once for all of them, not once per player as the
// view of each walks past. The same players ask for the same entities as in the walk.
void InterestManager::seeEntities(size_t begin, size_t end, const VisibilityOracle& oracle)
{
	for (size_t i = begin; i < end; ++i)
	{
		const EntityInfo& entity = *m_ordered[i];
		if (!oracle.canSeeEntityPerEntity(entity))
		{
			m_seenAsked[i] = 0;
			continue;
		}
		uint64_t seenBy = 0;
		for (size_t p = 0; p < m_activePlayers.size(); ++p)
		{
			const int player = m_activePlayers[p];
			if (isAskedEntity(player, entity, oracle) && oracle.canSeeEntity(player, entity))
				seenBy |= static_cast<uint64_t>(1) << player;
		}
		m_seenBy[i] = seenBy;
		m_seenAsked[i] = 1;
	}
}

void InterestManager::update(const std::vector<EntityInfo>& entities, const VisibilityOracle& oracle, WorkerPool* pool)
{
	// The views are sorted by id, and one walk over the entities and the old view of a player in
	// that order builds the new one.
	m_ordered.clear();
	m_ordered.reserve(entities.size());
	bool sorted = true;
	int maxOwner = -1;
	for (size_t i = 0; i < entities.size(); ++i)
	{
		m_ordered.push_back(&entities[i]);
		if (i > 0 && entities[i - 1].id >= entities[i].id)
			sorted = false;
		maxOwner = std::max<int>(maxOwner, entities[i].state.owner);
	}
	if (!sorted)
		std::sort(m_ordered.begin(), m_ordered.end(), [](const EntityInfo* a, const EntityInfo* b) { return a->id < b->id; });

	m_activePlayers.clear();
	for (int player = 0; player < getPlayerCount(); ++player)
	{
		if (m_active[static_cast<size_t>(player)])
			m_activePlayers.push_back(player);
	}

	// The alliances do not change during the update: a table of them for every active player, for the
	// owners up to the highest of an entity, all of them players.
	m_alliedOwners = std::min(maxOwner + 1, getPlayerCount());
	m_ownOrAllied.assign(static_cast<size_t>(getPlayerCount()), 0);
	for (size_t i = 0; i < m_activePlayers.size(); ++i)
	{
		const int player = m_activePlayers[i];
		uint64_t owners = 0;
		for (int owner = 0; owner < m_alliedOwners; ++owner)
		{
			if (isOwnOrAllied(player, owner, oracle))
				owners |= static_cast<uint64_t>(1) << owner;
		}
		m_ownOrAllied[static_cast<size_t>(player)] = owners;
	}

	// Waking the threads costs more than the views of a small game.
	const bool parallel = pool != nullptr && m_activePlayers.size() > 1 && m_ordered.size() * m_activePlayers.size() >= PARALLEL_ENTITIES;
	m_seenAsked.assign(m_ordered.size(), 0);
	m_seenBy.resize(m_ordered.size());
	if (m_activePlayers.size() > 1)
	{
		const size_t PIECE = 256;
		const int pieces = static_cast<int>((m_ordered.size() + PIECE - 1) / PIECE);
		const auto seePiece = [this, &oracle](int piece)
		{
			const size_t begin = static_cast<size_t>(piece) * PIECE;
			seeEntities(begin, std::min(m_ordered.size(), begin + PIECE), oracle);
		};
		if (parallel)
			pool->parallelFor(pieces, seePiece);
		else
		{
			for (int piece = 0; piece < pieces; ++piece)
				seePiece(piece);
		}
	}

	if (parallel)
		pool->parallelFor(static_cast<int>(m_activePlayers.size()), [this, &oracle](int i) { updatePlayer(m_activePlayers[static_cast<size_t>(i)], oracle); });
	else
	{
		for (size_t i = 0; i < m_activePlayers.size(); ++i)
			updatePlayer(m_activePlayers[i], oracle);
	}
}

void InterestManager::updatePlayer(int player, const VisibilityOracle& oracle)
{
	PlayerKnowledge& old = m_players[static_cast<size_t>(player)];
	EntityMap& nextView = old.nextView;
	std::vector<uint8_t>& nextFlags = old.nextFlags;
	std::vector<int32_t>& nextKeys = old.nextKeys;
	nextView.clear();
	nextFlags.clear();
	nextKeys.clear();
	nextView.reserve(old.view.size() + 64);
	nextFlags.reserve(old.view.size() + 64);
	nextKeys.reserve(old.view.size() + 64);

	// What the player knew before and does not see now, including destroyed entities: a structure
	// stays a ghost with its last seen state, until the player sees its location again.
	// TheSuperHackers @performance tedovichka 01/11/2026 The location of a ghost stays the same, and so
	// does its key, which the oracle answers for without finding the place of the location every frame.
	// TheSuperHackers @bugfix tedovichka 18/12/2026 With now, the state the ghost takes instead of the last seen one.
	const auto keepGhost = [&](size_t index, const EntityState* now = nullptr)
	{
		if ((old.flags[index] & KNOWN_STRUCTURE) == 0)
			return;
		const EntityMap::value_type& entry = *(old.view.begin() + static_cast<std::ptrdiff_t>(index));
		int32_t key = old.keys[index];
		if (key == LOCATION_KEY_UNKNOWN)
			key = oracle.locationKey(entry.second.x, entry.second.y);
		if (oracle.canSeeLocationKey(player, key, entry.second.x, entry.second.y))
			return;
		nextView.pushBack(entry.first, now != nullptr ? *now : entry.second);
		nextFlags.push_back(KNOWN_STRUCTURE | KNOWN_GHOST);
		nextKeys.push_back(key);
	};

	size_t o = 0;
	const size_t oldCount = old.view.size();
	EntityMap::const_iterator oldIt = old.view.begin();
	for (size_t i = 0; i < m_ordered.size(); ++i)
	{
		const EntityInfo& entity = *m_ordered[i];
		while (o < oldCount && oldIt->first < entity.id)
		{
			keepGhost(o);
			++o;
			++oldIt;
		}
		const bool knownBefore = o < oldCount && oldIt->first == entity.id;

		if (isKnownLive(player, i, oracle))
		{
			nextView.pushBack(entity.id, entity.state);
			nextFlags.push_back(entity.isStructure ? KNOWN_STRUCTURE : 0);
			nextKeys.push_back(LOCATION_KEY_UNKNOWN);
		}
		else if (entity.isStructure && !knownBefore && oracle.canSeeInFog(player, entity))
		{
			// First knowledge of a structure the game shows in the fog. Its state freezes from now on.
			nextView.pushBack(entity.id, entity.state);
			nextFlags.push_back(KNOWN_STRUCTURE | KNOWN_GHOST);
			nextKeys.push_back(LOCATION_KEY_UNKNOWN);
		}
		else if (knownBefore)
		{
			// TheSuperHackers @bugfix tedovichka 18/12/2026 A structure of the player or of an ally that another
			// player captured, like an oil derrick that an enemy's infantry took: the structure gave the player its
			// sight, which the capture took away in the same frame, so the ghost kept the last seen state, the
			// player's own. The client went on showing it as the player's, which its infantry would not capture,
			// until the player saw the place again. The game tells the victim of the loss (EVA's building stolen): the
			// ghost takes the state of the structure as it went out of sight.
			const EntityState& last = oldIt->second;
			const bool lostToOther = (old.flags[o] & KNOWN_GHOST) == 0 && isOwnOrAlliedNow(player, last.owner, oracle)
				&& !isOwnOrAlliedNow(player, entity.state.owner, oracle);
			keepGhost(o, lostToOther ? &entity.state : nullptr);
		}

		if (knownBefore)
		{
			++o;
			++oldIt;
		}
	}
	for (; o < oldCount; ++o)
		keepGhost(o);

	old.view.swap(nextView);
	old.flags.swap(nextFlags);
	old.keys.swap(nextKeys);
}

const EntityMap& InterestManager::getView(int player) const
{
	static const EntityMap empty;
	if (player < 0 || player >= getPlayerCount())
		return empty;
	return m_players[static_cast<size_t>(player)].view;
}

bool InterestManager::isGhost(int player, EntityId id) const
{
	if (player < 0 || player >= getPlayerCount())
		return false;
	const PlayerKnowledge& knowledge = m_players[static_cast<size_t>(player)];
	const EntityMap::const_iterator it = knowledge.view.find(id);
	return it != knowledge.view.end() && (knowledge.flags[static_cast<size_t>(it - knowledge.view.begin())] & KNOWN_GHOST) != 0;
}

size_t InterestManager::getGhostCount(int player) const
{
	if (player < 0 || player >= getPlayerCount())
		return 0;
	const std::vector<uint8_t>& flags = m_players[static_cast<size_t>(player)].flags;
	size_t ghosts = 0;
	for (size_t i = 0; i < flags.size(); ++i)
		ghosts += (flags[i] & KNOWN_GHOST) != 0 ? 1 : 0;
	return ghosts;
}

namespace
{

/// FNV-1a over the bytes of a value.
template <typename T>
void hashValue(uint32_t& hash, const T& value)
{
	const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
	for (size_t i = 0; i < sizeof(T); ++i)
		hash = (hash ^ bytes[i]) * 16777619u;
}

} // namespace

std::vector<InterestManager::KnownStructure> InterestManager::getKnownStructures(int player) const
{
	std::vector<KnownStructure> known;
	if (player < 0 || player >= getPlayerCount())
		return known;
	const PlayerKnowledge& knowledge = m_players[static_cast<size_t>(player)];
	size_t index = 0;
	for (EntityMap::const_iterator it = knowledge.view.begin(); it != knowledge.view.end(); ++it, ++index)
	{
		const uint8_t flags = knowledge.flags[index];
		if ((flags & KNOWN_STRUCTURE) == 0)
			continue;
		KnownStructure structure;
		structure.id = it->first;
		structure.state = it->second;
		structure.ghost = (flags & KNOWN_GHOST) != 0;
		known.push_back(structure);
	}
	return known;
}

void InterestManager::setKnownStructures(int player, std::vector<KnownStructure> known)
{
	if (player < 0 || player >= getPlayerCount())
		return;
	std::stable_sort(known.begin(), known.end(), [](const KnownStructure& a, const KnownStructure& b) { return a.id < b.id; });
	PlayerKnowledge& knowledge = m_players[static_cast<size_t>(player)];
	knowledge = PlayerKnowledge();
	knowledge.view.reserve(known.size());
	for (size_t i = 0; i < known.size(); ++i)
	{
		if (i > 0 && known[i].id == known[i - 1].id)
			continue;
		knowledge.view.pushBack(known[i].id, known[i].state);
		knowledge.flags.push_back(static_cast<uint8_t>(KNOWN_STRUCTURE | (known[i].ghost ? KNOWN_GHOST : 0)));
		knowledge.keys.push_back(LOCATION_KEY_UNKNOWN);
	}
}

uint32_t InterestManager::hashViews() const
{
	uint32_t hash = 2166136261u;
	for (int player = 0; player < getPlayerCount(); ++player)
	{
		if (!m_active[static_cast<size_t>(player)])
			continue;
		const PlayerKnowledge& knowledge = m_players[static_cast<size_t>(player)];
		hashValue(hash, player);
		hashValue(hash, knowledge.view.size());
		size_t index = 0;
		for (EntityMap::const_iterator it = knowledge.view.begin(); it != knowledge.view.end(); ++it, ++index)
		{
			// Field by field: the padding of the state holds no data.
			const EntityState& state = it->second;
			hashValue(hash, it->first);
			hashValue(hash, knowledge.flags[index]);
			hashValue(hash, state.templateId);
			hashValue(hash, state.owner);
			hashValue(hash, state.x);
			hashValue(hash, state.y);
			hashValue(hash, state.z);
			hashValue(hash, state.orientation);
			hashValue(hash, state.turretAngle);
			hashValue(hash, state.health);
			hashValue(hash, state.veterancy);
			hashValue(hash, state.modelCondition[0]);
			hashValue(hash, state.modelCondition[1]);
			hashValue(hash, state.publicStatus);
			hashValue(hash, state.construction);
			hashValue(hash, state.container);
			hashValue(hash, state.turretPitch);
			hashValue(hash, state.pitch);
			hashValue(hash, state.roll);
			hashValue(hash, state.shot);
			hashValue(hash, state.supply);
			hashValue(hash, state.visionSpiedBy);
		}
	}
	return hash;
}

bool shouldReceiveEvent(int player, const GameEventInfo& event, const VisibilityOracle& oracle)
{
	switch (event.scope)
	{
		case EVENT_SCOPE_EVERYONE:
			return true;

		case EVENT_SCOPE_OWNER_AND_ALLIES:
			return event.owner >= 0 && isOwnOrAllied(player, event.owner, oracle);

		case EVENT_SCOPE_OWNER_ONLY:
			return event.owner >= 0 && event.owner == player;

		case EVENT_SCOPE_AT_LOCATION:
			if (event.owner >= 0 && isOwnOrAllied(player, event.owner, oracle))
				return true;
			return oracle.canSeeLocation(player, event.x, event.y);
	}
	return false;
}

} // namespace NetAuthority
