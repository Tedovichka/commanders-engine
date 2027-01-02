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

// The public state of one game object as the authoritative server replicates it to the
// players that can see the object. Values are quantized so that unchanged objects cost
// nothing and moving objects cost a few bytes per snapshot.

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

#include "ByteStream.h"

namespace NetAuthority
{

typedef uint32_t EntityId;

/// Value of EntityState::construction for objects that are not being built.
const uint8_t CONSTRUCTION_DONE = 255;

/// The fields lie from the widest to the narrowest, so that the state has no padding between them: two
/// states are equal when their bytes are, which the server compares for every object of every view.
struct EntityState
{
	uint64_t modelCondition[2] = { 0, 0 };  ///< Model condition flags that select animations and meshes
	uint64_t visionSpiedBy = 0;   ///< Bit per player index: the players that see through its eyes, like with the intelligence of the strategy center
	uint32_t templateId = 0;      ///< ThingTemplate ID
	int32_t x = 0;                ///< Quantized world position, see quantizePosition()
	int32_t y = 0;
	int32_t z = 0;
	uint32_t publicStatus = 0;    ///< Object status bits that every observer may know
	EntityId container = 0;       ///< The transport, building or tunnel the object is inside, or 0
	uint32_t detail = 0;          ///< What only some objects have, by their kind: the boxes of a supply dock, the model of a piece of debris, see ReadEntityDetail()
	/// The track of the object's motion: x, y, z, orientation and turretAngle are its values in motionFrame,
	/// and these how fast they change, in sixteenths of a position or angle step a frame. stateAt() gives
	/// them in any frame, the same on the server and the client. All zero for what stands still.
	int32_t velocityX = 0;
	int32_t velocityY = 0;
	int32_t velocityZ = 0;
	int32_t orientationRate = 0;
	int32_t turretRate = 0;
	uint32_t motionFrame = 0;
	uint16_t orientation = 0;     ///< Quantized angle, see quantizeAngle()
	uint16_t turretAngle = 0;
	uint16_t turretPitch = 0;     ///< Quantized angle, how far the main turret aims up or down
	uint16_t pitch = 0;           ///< Quantized angles of the body: nose up or down, like a missile in flight
	uint16_t roll = 0;            ///< and the side tilt, like a vehicle on a slope
	uint16_t shot = 0;            ///< The last shot, for the muzzle flash and barrel recoil: a count in the low 8 bits, the weapon slot in the next 2, the barrel in the top 6
	uint16_t shroudRange = 0;     ///< How far it clears the fog, in world units: logic changes it, like the vision of a spy drone that grows from nothing
	uint8_t owner = 0;            ///< Player index of the controlling player
	uint8_t health = 0;           ///< Current health relative to maximum health, 0 to 255
	uint8_t veterancy = 0;
	uint8_t construction = CONSTRUCTION_DONE;  ///< Build progress in percent, CONSTRUCTION_DONE when finished
	uint16_t look = 0;            ///< How the game logic made the object's drawable look: hidden, without shadows, its tint and its decal on the ground; the engine's bits (NetAuthorityEngine)

	bool operator==(const EntityState& other) const { return std::memcmp(this, &other, sizeof(EntityState)) == 0; }
	bool operator!=(const EntityState& other) const { return !(*this == other); }
};
static_assert(sizeof(EntityState) == 96, "EntityState must have no padding, its equality compares its bytes");

/// The entities of a view, by id: what a player knows, what a snapshot left the client with.
/// A sorted vector, not a std::map. The server builds a view per player every frame and keeps
/// the views of its unacknowledged snapshots, and walks them in order far more often than single
/// entities come and go: a vector copies in one piece and needs no allocation per entity. It has
/// the part of the interface of std::map that views use. Ids that come in increasing order go
/// to the end without a search.
class EntityMap
{
public:
	typedef std::pair<EntityId, EntityState> value_type;
	typedef std::vector<value_type>::iterator iterator;
	typedef std::vector<value_type>::const_iterator const_iterator;

	iterator begin() { return m_entries.begin(); }
	iterator end() { return m_entries.end(); }
	const_iterator begin() const { return m_entries.begin(); }
	const_iterator end() const { return m_entries.end(); }
	size_t size() const { return m_entries.size(); }
	bool empty() const { return m_entries.empty(); }
	void clear() { m_entries.clear(); }
	void reserve(size_t count) { m_entries.reserve(count); }
	void swap(EntityMap& other) { m_entries.swap(other.m_entries); }

	iterator find(EntityId id)
	{
		const iterator it = lowerBound(id);
		return it != m_entries.end() && it->first == id ? it : m_entries.end();
	}
	const_iterator find(EntityId id) const
	{
		const const_iterator it = std::lower_bound(m_entries.begin(), m_entries.end(), id, &keyBelow);
		return it != m_entries.end() && it->first == id ? it : m_entries.end();
	}
	size_t count(EntityId id) const { return find(id) != end() ? 1 : 0; }

	EntityState& operator[](EntityId id)
	{
		if (m_entries.empty() || m_entries.back().first < id)
		{
			m_entries.push_back(value_type(id, EntityState()));
			return m_entries.back().second;
		}
		iterator it = lowerBound(id);
		if (it == m_entries.end() || it->first != id)
			it = m_entries.insert(it, value_type(id, EntityState()));
		return it->second;
	}

	std::pair<iterator, bool> insert(const value_type& value)
	{
		if (m_entries.empty() || m_entries.back().first < value.first)
		{
			m_entries.push_back(value);
			return std::make_pair(m_entries.end() - 1, true);
		}
		const iterator it = lowerBound(value.first);
		if (it != m_entries.end() && it->first == value.first)
			return std::make_pair(it, false);
		return std::make_pair(m_entries.insert(it, value), true);
	}

	/// Appends an entity whose id is above every id of the map.
	void pushBack(EntityId id, const EntityState& state) { m_entries.push_back(value_type(id, state)); }

	void erase(iterator it) { m_entries.erase(it); }
	size_t erase(EntityId id)
	{
		const iterator it = find(id);
		if (it == m_entries.end())
			return 0;
		m_entries.erase(it);
		return 1;
	}

	bool operator==(const EntityMap& other) const { return m_entries == other.m_entries; }
	bool operator!=(const EntityMap& other) const { return !(*this == other); }

private:
	static bool keyBelow(const value_type& entry, EntityId id) { return entry.first < id; }
	iterator lowerBound(EntityId id) { return std::lower_bound(m_entries.begin(), m_entries.end(), id, &keyBelow); }

	std::vector<value_type> m_entries;
};

/// The bits of the fields of a delta. The ones that change most come first: an update of the motion,
/// the position, the angles, the health, the model and a shot fits a mask of one byte.
enum EntityField
{
	ENTITY_FIELD_MOTION          = 1 << 0,   ///< A new track: its frame and rates. Position and angles then go against the old track.
	ENTITY_FIELD_POSITION        = 1 << 1,
	ENTITY_FIELD_ORIENTATION     = 1 << 2,
	ENTITY_FIELD_TURRET          = 1 << 3,
	ENTITY_FIELD_HEALTH          = 1 << 4,
	ENTITY_FIELD_MODEL_CONDITION = 1 << 5,
	ENTITY_FIELD_SHOT            = 1 << 6,
	ENTITY_FIELD_TILT            = 1 << 7,
	ENTITY_FIELD_STATUS          = 1 << 8,
	ENTITY_FIELD_TURRET_PITCH    = 1 << 9,
	ENTITY_FIELD_OWNER           = 1 << 10,
	ENTITY_FIELD_VETERANCY       = 1 << 11,
	ENTITY_FIELD_CONSTRUCTION    = 1 << 12,
	ENTITY_FIELD_CONTAINER       = 1 << 13,
	ENTITY_FIELD_DETAIL          = 1 << 14,
	ENTITY_FIELD_VISION_SPIED    = 1 << 15,
	ENTITY_FIELD_SHROUD_RANGE    = 1 << 16,
	ENTITY_FIELD_TEMPLATE        = 1 << 17,
	ENTITY_FIELD_LOOK            = 1 << 18,

	ENTITY_FIELD_ALL             = (1 << 19) - 1
};

/// Rates of a track count sixteenths of a step a frame.
const int32_t MOTION_RATE_STEPS = 16;

/// A value of a track in a frame: its value in the frame of the track, moved on by its rate. Frames before
/// the track count back.
inline int32_t motionAt(int32_t value, int32_t rate, uint32_t motionFrame, uint32_t frame)
{
	const int64_t frames = static_cast<int32_t>(frame - motionFrame);
	return static_cast<int32_t>(value + static_cast<int64_t>(rate) * frames / MOTION_RATE_STEPS);
}

/// The same for an angle, which goes round.
inline uint16_t angleAt(uint16_t angle, int32_t rate, uint32_t motionFrame, uint32_t frame)
{
	const int64_t frames = static_cast<int32_t>(frame - motionFrame);
	return static_cast<uint16_t>(angle + static_cast<uint16_t>(static_cast<int64_t>(rate) * frames / MOTION_RATE_STEPS));
}

/// The state with the position and angles of the frame by its track: what the game shows in that frame.
/// The track itself stays, now counted from that frame.
EntityState stateAt(const EntityState& state, uint32_t frame);

/// The same track begun that many frames later: a client that plays a frame that many frames after another shows
/// on it the place the state had in that other frame. What stands still keeps its bytes, so that a view shown later
/// and later, as one that stands while the game waits, sends nothing again for it.
EntityState shiftTrack(const EntityState& state, int32_t frames);

/// The state where its track has it in the frame, standing there: no rates. What stands still is left as it is.
EntityState standingAt(const EntityState& state, uint32_t frame);

/// One world unit is stored as 8 steps, which is finer than a pixel at any camera zoom.
const float POSITION_STEPS_PER_UNIT = 8.0f;

/// The full circle in radians, as a float.
const float FULL_TURN_RADIANS = 6.28318530717958647692f;

// TheSuperHackers @performance tedovichka 01/11/2026 The server quantizes every object every frame: the
// quantizers are inline, with the same operations in the same types as before.

/// std::floor is a call into the runtime. Within the range of int32 the truncation corrected for
/// negative numbers gives the same.
inline double quantizeFloor(double value)
{
	if (value > -2147483648.0 && value < 2147483647.0)
	{
		const double truncated = static_cast<double>(static_cast<int32_t>(value));
		// A whole number stays itself, -0 included.
		return truncated > value ? truncated - 1.0 : truncated == value ? value : truncated;
	}
	return std::floor(value);
}

inline int32_t quantizePosition(float worldUnits)
{
	const double steps = quantizeFloor(static_cast<double>(worldUnits) * POSITION_STEPS_PER_UNIT + 0.5);
	if (steps <= INT32_MIN)
		return INT32_MIN;
	if (steps >= INT32_MAX)
		return INT32_MAX;
	return static_cast<int32_t>(steps);
}

inline float dequantizePosition(int32_t quantized)
{
	return static_cast<float>(quantized) / POSITION_STEPS_PER_UNIT;
}

/// The full circle is stored as 65536 steps. Any angle in radians is accepted.
inline uint16_t quantizeAngle(float radians)
{
	double turns = static_cast<double>(radians) / FULL_TURN_RADIANS;
	turns -= quantizeFloor(turns);
	const uint32_t steps = static_cast<uint32_t>(quantizeFloor(turns * 65536.0 + 0.5));
	return static_cast<uint16_t>(steps & 0xFFFF);
}

float dequantizeAngle(uint16_t quantized);

inline uint8_t quantizeHealth(float current, float maximum)
{
	if (!(maximum > 0.0f) || !(current > 0.0f))
		return 0;
	if (current >= maximum)
		return UINT8_MAX;
	// A living object never shows zero health.
	const float scaled = std::ceil(current / maximum * UINT8_MAX);
	return static_cast<uint8_t>(scaled < 1.0f ? 1.0f : scaled);
}

/// Converts the engine's construction percent, where a negative value means finished.
inline uint8_t quantizeConstruction(float percent)
{
	if (!(percent >= 0.0f))
		return CONSTRUCTION_DONE;
	if (percent >= 100.0f)
		return 100;
	return static_cast<uint8_t>(std::floor(percent));
}

/// Returns the ENTITY_FIELD_* bits whose values differ between the two states.
uint32_t getChangedFields(const EntityState& baseline, const EntityState& state);

/// Writes the fields that differ from the baseline. Writes a single zero byte when nothing changed.
void writeEntityDelta(ByteWriter& writer, const EntityState& baseline, const EntityState& state);

/// Reads a delta written by writeEntityDelta() and applies it to the baseline.
bool readEntityDelta(ByteReader& reader, const EntityState& baseline, EntityState& out);

/// Reads past a delta whose baseline is not there.
bool skipEntityDelta(ByteReader& reader);

/// A hash of every id and field, the same on every platform. Server and client compare the
/// hashes of a snapshot's view to know that it arrived as it was sent.
uint64_t hashView(const EntityMap& view);

} // namespace NetAuthority
