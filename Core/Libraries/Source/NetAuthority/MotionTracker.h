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

// The tracks of the motion of the objects (EntityState.h), which the server makes from where the
// objects truly are each frame. A track goes on while the object keeps to it within the tolerances;
// then a new one starts where the object is. Its rates are the best of those over the last four frames,
// the last eight, and since the old track began: the one that puts the object nearest to where it was
// in the last frames. On a straight line the last is the most exact, and the track lasts the longest.
// So a unit on a straight stretch of its path, or a turret that turns evenly, keeps one state from frame
// to frame, and the snapshots need not carry it. Checked every frame, the track is never further from the object
// than the tolerance in any frame the clients show. What brakes gets a new track before the old one is far
// ahead of it, at the rate of its last two frames: it drove past its place and was set back; so does a turn that ends. Tilts and the pitch of the turret, which have no
// rates, change only by more than their tolerance.

#pragma once

#include <cstdint>
#include <vector>

#include "EntityState.h"
#include "InterestManager.h"
#include "WorkerPool.h"

namespace NetAuthority
{

class MotionTracker
{
public:
	struct Tolerances
	{
		int32_t position = 8;      ///< Position steps: one world unit
		int32_t angle = 512;       ///< Of the 65536 steps of a turn: 2.8 degrees
		int32_t tilt = 512;        ///< The same for the tilts of the body and the pitch of the turret
		bool longRates = true;     ///< Rates also from the start of the old track, not only from the last frames
	};

	/// The last frames the tracker keeps of an object, for the rates of a new track.
	static constexpr uint32_t RATE_FRAMES = 8;
	/// A step further than this a frame, in world units, is a jump, like out of a tunnel, not motion.
	static constexpr int32_t JUMP_UNITS = 100;

	MotionTracker() = default;
	explicit MotionTracker(const Tolerances& tolerances) : m_tolerances(tolerances) {}

	/// Kinds of objects that only look, as the debris that tumbles from what blew up, keep to their tracks
	/// within these wider tolerances.
	void setLooseKinds(const std::vector<uint32_t>& templateIds, const Tolerances& tolerances);
	/// Wide enough for debris: four world units, 11 degrees.
	static Tolerances looseTolerances();

	/// Replaces the true position and angles of the state of an object in this frame with its track.
	/// Call once a frame for every object, then forgetOthers().
	void track(uint32_t frame, EntityId id, EntityState& state);
	/// Forgets the objects that did not come this frame.
	void forgetOthers(uint32_t frame);
	/// Both for all the objects of a frame, each once, on the threads of the pool if there is one: every
	/// track goes on by itself, and the result is the same.
	void trackAll(uint32_t frame, std::vector<EntityInfo>& entities, WorkerPool* pool);

	size_t getTrackCount() const { return m_tracks.size(); }
	/// New tracks since the last call, for the log.
	uint64_t takeNewTracks();

	/// Why new tracks started: a new object, a jump or another kind or transport; the object strayed on the
	/// ground, in height, in its orientation or with its turret.
	enum Reason { REASON_NEW, REASON_GROUND, REASON_HEIGHT, REASON_ORIENTATION, REASON_TURRET, REASON_COUNT };
	void takeReasons(uint64_t (&reasons)[REASON_COUNT]);

private:
	/// What every frame reads comes first, on the first two cache lines.
	struct Track
	{
		EntityId id = 0;
		uint32_t seen = 0;                     ///< The frame it came last, plus one
		uint32_t count = 0;                    ///< Frames in the ring
		uint32_t newest = 0;                   ///< Index of the newest frame in the ring
		EntityState state;                     ///< The tracked state given out the last time
		int32_t values[RATE_FRAMES + 1][5];    ///< True x, y, z, orientation and turret of the last frames, a ring
		uint32_t frames[RATE_FRAMES + 1];
	};

	/// What the tracks of some objects counted, for the log.
	struct Counts
	{
		uint64_t newTracks = 0;
		uint64_t reasons[REASON_COUNT] = {};
	};

	/// The place of the track of an object in m_tracks; a new object gets one.
	uint32_t trackOf(EntityId id);
	/// The track of one object goes on: it touches nothing else, the threads of trackAll() share the rest.
	void update(uint32_t frame, Track& t, EntityState& state, Counts& counts) const;
	/// The same for some of the objects of trackAll().
	void updateRange(uint32_t frame, std::vector<EntityInfo>& entities, size_t begin, size_t end, Counts& counts);
	/// The rate of an axis over the last SLOWING_FRAMES, of a track that holds more frames than that.
	static int64_t recentRate(const Track& t, uint32_t frame, int axis);
	static constexpr uint32_t SLOWING_FRAMES = 2;
	/// Half a position step a frame, a sixteenth of a world unit: what goes slower stops within a step or two.
	static constexpr int32_t SLOWING_RATE = MOTION_RATE_STEPS / 2;
	/// The same for a turn: seven tenths of a degree a frame.
	static constexpr int32_t SLOWING_TURN_RATE = 128 * MOTION_RATE_STEPS;

	Tolerances m_tolerances;
	Tolerances m_looseTolerances;
	std::vector<uint32_t> m_looseKinds;   ///< Sorted
	// The tracks lie side by side, and an open hash table of ids finds them: a map of nodes cost a cache
	// miss for every object of every frame.
	static constexpr uint32_t NONE = UINT32_MAX;
	uint32_t find(EntityId id) const;
	void place(EntityId id, uint32_t index);
	void unplace(EntityId id);
	uint32_t slotOf(EntityId id) const;

	struct Slot
	{
		uint32_t key = 0;                  ///< The id plus one, 0 for an empty slot
		uint32_t track = 0;                ///< The place of its track in m_tracks
	};

	std::vector<Track> m_tracks;
	std::vector<Slot> m_slots;
	uint32_t m_slotsUsed = 0;
	std::vector<uint32_t> m_places;        ///< trackAll(): the place of the track of each object
	Counts m_counts;
};

} // namespace NetAuthority
