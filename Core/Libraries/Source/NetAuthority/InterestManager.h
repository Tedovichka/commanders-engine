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

// Decides what each player may know about the game, so that the authoritative server
// never sends objects that are hidden by the fog of war.
//
// The rules follow what a regular client shows today:
// - Objects of the player and of allies are always known.
// - Enemy objects are known while the player can see them.
// - Stealthed enemy objects are known only while the player detects them.
// - A structure that leaves the player's sight stays known as a ghost with the state from the
//   moment it was last seen, like the GhostObject system of the client. Its destruction or any
//   other change stays unknown until the player sees its location again.
// - A structure that the game shows in the fog without the player ever having it in sight, like
//   the supply docks and civilian buildings of the map, becomes known as a ghost with its state
//   from the moment the game first shows it.
// - Units that leave the player's sight are forgotten.

#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "EntityState.h"
#include "WorkerPool.h"

namespace NetAuthority
{

const int MAX_REPLICATION_PLAYERS = 64;

struct EntityInfo
{
	EntityId id = 0;
	EntityState state;
	bool isStructure = false;          ///< Leaves a ghost in the fog of war
	bool isStealthed = false;          ///< Hidden from enemies that do not detect it
	bool forAlliesOnly = false;        ///< Only the owner and allies know it, like a beacon
	uint8_t oracleKind = 0;            ///< With oracleData, what the oracle needs of the entity for every player, read with it; 0 for not read
	uint64_t detectedByPlayers = 0;    ///< Bit per player index
	const void* source = nullptr;      ///< The object of the game it was read from, for the oracle in the same frame
	const void* oracleData = nullptr;  ///< See oracleKind, only for the oracle in the same frame
};

/// Answers visibility questions from the game state. The game adapter implements it on top of
/// the shroud data that GameLogic already keeps for every player.
class VisibilityOracle
{
public:
	virtual ~VisibilityOracle() {}

	virtual bool canSeeEntity(int player, const EntityInfo& entity) const = 0;

	/// Whether the game shows this structure in the fog to the player. Only asked for structures that canSeeEntity() hides.
	virtual bool canSeeInFog(int player, const EntityInfo& entity) const { (void)player; (void)entity; return false; }
	virtual bool canSeeLocation(int player, int32_t x, int32_t y) const = 0;
	virtual bool areAllies(int player, int otherPlayer) const = 0;

	/// A key of the place of a location, for canSeeLocationKey(): the same for the whole game, or -1
	/// for none. The views ask once for the place of each ghost, then every frame whether it is seen.
	virtual int32_t locationKey(int32_t x, int32_t y) const { (void)x; (void)y; return -1; }
	/// canSeeLocation() of a location with the key that locationKey() gave for it.
	virtual bool canSeeLocationKey(int player, int32_t key, int32_t x, int32_t y) const { (void)key; return canSeeLocation(player, x, y); }

	/// Whether canSeeEntity() of this entity may be asked for all players at once on one thread,
	/// while other threads ask the same of other such entities, before the views are built: what
	/// it reads and changes for the entity is its own. Then what it reads stays in the cache for all
	/// players. Otherwise it is asked while the view of each player is built, as the entity comes.
	virtual bool canSeeEntityPerEntity(const EntityInfo& entity) const { (void)entity; return false; }
};

class InterestManager
{
public:
	explicit InterestManager(int playerCount);

	/// Recomputes what every player knows. Call once per server logic frame with all living entities,
	/// best in the order of their ids (they are sorted here otherwise). With a pool the players are
	/// computed on its threads at once: the oracle must then answer for different players at the
	/// same time.
	void update(const std::vector<EntityInfo>& entities, const VisibilityOracle& oracle, WorkerPool* pool = nullptr);

	int getPlayerCount() const { return static_cast<int>(m_players.size()); }

	/// Only active players get a view: the ones a client plays. Computer players and players of
	/// the map need none. Every player starts active.
	void setPlayerActive(int player, bool active);
	bool isPlayerActive(int player) const;

	/// The entities to replicate to this player, ghosts included.
	const EntityMap& getView(int player) const;

	bool isGhost(int player, EntityId id) const;
	/// For the log: the ghosts in the view of this player, structures out of its sight with their last seen state.
	size_t getGhostCount(int player) const;

	/// For tests: a hash of the views of all active players, every field of every entity and its
	/// flags, to show that two builds send the same.
	uint32_t hashViews() const;

	/// TheSuperHackers @feature tedovichka 21/12/2026 What a player knows of the structures: each with its last known state,
	/// and whether it is a ghost, out of the player's sight. A saved game of the server keeps it, as the rest of a view comes
	/// anew from the world, and a loaded game gives it back before its first update: the player still sees in the fog what
	/// he had seen there.
	struct KnownStructure
	{
		EntityId id = 0;
		EntityState state;
		bool ghost = false;
	};
	std::vector<KnownStructure> getKnownStructures(int player) const;
	/// The view of the player becomes these structures, by id; one id given twice counts once.
	void setKnownStructures(int player, std::vector<KnownStructure> known);

private:
	enum KnownFlags
	{
		KNOWN_STRUCTURE = 1,
		KNOWN_GHOST = 2
	};

	/// A ghost whose location key was not asked yet.
	static constexpr int32_t LOCATION_KEY_UNKNOWN = INT32_MIN;

	struct PlayerKnowledge
	{
		EntityMap view;
		std::vector<uint8_t> flags;    ///< KnownFlags of each entity of view, at the same index
		std::vector<int32_t> keys;     ///< The location key of each ghost of view, at the same index, or LOCATION_KEY_UNKNOWN
		// The view being built, kept from frame to frame so that its memory is too.
		EntityMap nextView;
		std::vector<uint8_t> nextFlags;
		std::vector<int32_t> nextKeys;
	};

	bool isOwnOrAlliedNow(int player, int owner, const VisibilityOracle& oracle) const;
	bool isAskedEntity(int player, const EntityInfo& entity, const VisibilityOracle& oracle) const;
	bool isKnownLive(int player, size_t index, const VisibilityOracle& oracle) const;
	void seeEntities(size_t begin, size_t end, const VisibilityOracle& oracle);
	void updatePlayer(int player, const VisibilityOracle& oracle);

	std::vector<PlayerKnowledge> m_players;
	std::vector<bool> m_active;
	std::vector<const EntityInfo*> m_ordered;   ///< The entities of this update by id
	std::vector<int> m_activePlayers;
	/// Per player, bit per owner below m_alliedOwners: the owner is the player or an ally, in this update.
	std::vector<uint64_t> m_ownOrAllied;
	int m_alliedOwners = 0;
	/// Per entity of m_ordered: whether canSeeEntity() was asked entity by entity in this update, and
	/// then bit per player: what it answered for the players that are no allies and see past its stealth.
	std::vector<uint8_t> m_seenAsked;
	std::vector<uint64_t> m_seenBy;
};

/// Who may learn about an effect, a sound or a message that GameLogic triggers.
enum EventScope
{
	EVENT_SCOPE_EVERYONE,          ///< Announced to every player by the rules of the game, like a superweapon launch
	EVENT_SCOPE_OWNER_AND_ALLIES,  ///< Private information, like a finished upgrade
	EVENT_SCOPE_OWNER_ONLY,        ///< Meant for one player, like a sound the game plays only for its owner
	EVENT_SCOPE_AT_LOCATION        ///< Seen and heard only by players who can see the location
};

struct GameEventInfo
{
	EventScope scope = EVENT_SCOPE_AT_LOCATION;
	int owner = -1;     ///< Player index, or -1 for none
	int32_t x = 0;      ///< Quantized location for EVENT_SCOPE_AT_LOCATION
	int32_t y = 0;
};

bool shouldReceiveEvent(int player, const GameEventInfo& event, const VisibilityOracle& oracle);

} // namespace NetAuthority
