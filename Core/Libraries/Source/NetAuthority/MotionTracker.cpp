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

#include "MotionTracker.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>

namespace NetAuthority
{

namespace
{

int32_t angleStep(int32_t from, int32_t to)
{
	return static_cast<int16_t>(static_cast<uint16_t>(to - from));
}

bool beyond(int64_t difference, int32_t tolerance)
{
	return difference > tolerance || -difference > tolerance;
}

} // namespace

void MotionTracker::setLooseKinds(const std::vector<uint32_t>& templateIds, const Tolerances& tolerances)
{
	m_looseKinds = templateIds;
	std::sort(m_looseKinds.begin(), m_looseKinds.end());
	m_looseTolerances = tolerances;
}

MotionTracker::Tolerances MotionTracker::looseTolerances()
{
	Tolerances tolerances;
	tolerances.position = 32;
	tolerances.angle = 2048;
	tolerances.tilt = 2048;
	return tolerances;
}

namespace
{

uint32_t slotHash(EntityId id, uint32_t mask)
{
	return static_cast<uint32_t>((static_cast<uint64_t>(id) * 0x9E3779B97F4A7C15ull) >> 32) & mask;
}

/// Asks for memory that a loop needs a few objects later: the slots and the tracks of the objects of a
/// frame lie in no order of their list, and each would wait for its cache miss.
inline void prefetch(const void* address)
{
#if defined(__GNUC__) || defined(__clang__)
	__builtin_prefetch(address);
#else
	(void)address;
#endif
}

const size_t AHEAD = 8;

} // namespace

uint32_t MotionTracker::slotOf(EntityId id) const
{
	if (m_slots.empty())
		return NONE;
	const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
	for (uint32_t slot = slotHash(id, mask);; slot = (slot + 1) & mask)
	{
		if (m_slots[slot].key == 0)
			return NONE;
		if (m_slots[slot].key == id + 1)
			return slot;
	}
}

uint32_t MotionTracker::find(EntityId id) const
{
	const uint32_t slot = slotOf(id);
	return slot == NONE ? NONE : m_slots[slot].track;
}

void MotionTracker::place(EntityId id, uint32_t index)
{
	// At most half full, so that a search ends soon.
	if ((m_slotsUsed + 1) * 2 > m_slots.size())
	{
		m_slots.assign(m_slots.empty() ? 1024 : m_slots.size() * 2, Slot());
		m_slotsUsed = 0;
		for (uint32_t i = 0; i < m_tracks.size(); ++i)
			if (m_tracks[i].id != id)
				place(m_tracks[i].id, i);
	}
	const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
	uint32_t slot = slotHash(id, mask);
	while (m_slots[slot].key != 0 && m_slots[slot].key != id + 1)
		slot = (slot + 1) & mask;
	if (m_slots[slot].key == 0)
		++m_slotsUsed;
	m_slots[slot].key = id + 1;
	m_slots[slot].track = index;
}

void MotionTracker::unplace(EntityId id)
{
	uint32_t hole = slotOf(id);
	if (hole == NONE)
		return;
	// The ids after it that belong at or before the hole move back into it, as linear probing needs.
	const uint32_t mask = static_cast<uint32_t>(m_slots.size() - 1);
	for (uint32_t next = (hole + 1) & mask; m_slots[next].key != 0; next = (next + 1) & mask)
	{
		const uint32_t home = slotHash(m_slots[next].key - 1, mask);
		const bool between = hole <= next ? (hole < home && home <= next) : (hole < home || home <= next);
		if (between)
			continue;
		m_slots[hole] = m_slots[next];
		hole = next;
	}
	m_slots[hole].key = 0;
	--m_slotsUsed;
}

uint32_t MotionTracker::trackOf(EntityId id)
{
	uint32_t index = find(id);
	if (index == NONE)
	{
		index = static_cast<uint32_t>(m_tracks.size());
		m_tracks.emplace_back();
		m_tracks.back().id = id;
		place(id, index);
	}
	return index;
}

void MotionTracker::track(uint32_t frame, EntityId id, EntityState& state)
{
	update(frame, m_tracks[trackOf(id)], state, m_counts);
}

void MotionTracker::trackAll(uint32_t frame, std::vector<EntityInfo>& entities, WorkerPool* pool)
{
	// The places first, here, where new objects get theirs; then the tracks, which share nothing.
	m_places.resize(entities.size());
	for (size_t i = 0; i < entities.size(); ++i)
	{
		if (i + AHEAD < entities.size() && !m_slots.empty())
			prefetch(&m_slots[slotHash(entities[i + AHEAD].id, static_cast<uint32_t>(m_slots.size() - 1))]);
		m_places[i] = trackOf(entities[i].id);
	}
	const int threads = pool != nullptr ? pool->getThreadCount() + 1 : 1;
	if (threads > 1 && entities.size() >= PARALLEL_ENTITIES)
	{
		// Pieces of the same size in the order of the list, a few for every thread, each with its counts
		// on a cache line of its own.
		struct alignas(64) PieceCounts
		{
			Counts counts;
		};
		const int pieces = threads * 4;
		std::vector<PieceCounts> counts(static_cast<size_t>(pieces));
		pool->parallelFor(pieces, [this, frame, &entities, &counts, pieces](int piece)
		{
			const size_t begin = entities.size() * static_cast<size_t>(piece) / static_cast<size_t>(pieces);
			const size_t end = entities.size() * static_cast<size_t>(piece + 1) / static_cast<size_t>(pieces);
			updateRange(frame, entities, begin, end, counts[static_cast<size_t>(piece)].counts);
		});
		for (size_t piece = 0; piece < counts.size(); ++piece)
		{
			m_counts.newTracks += counts[piece].counts.newTracks;
			for (int r = 0; r < REASON_COUNT; ++r)
				m_counts.reasons[r] += counts[piece].counts.reasons[r];
		}
	}
	else
		updateRange(frame, entities, 0, entities.size(), m_counts);
	forgetOthers(frame);
}

void MotionTracker::updateRange(uint32_t frame, std::vector<EntityInfo>& entities, size_t begin, size_t end, Counts& counts)
{
	for (size_t i = begin; i < end; ++i)
	{
		if (i + AHEAD < end)
		{
			// All of it: the ring row of the frame lies anywhere in it.
			const char* ahead = reinterpret_cast<const char*>(&m_tracks[m_places[i + AHEAD]]);
			for (size_t line = 0; line < sizeof(Track); line += 64)
				prefetch(ahead + line);
			prefetch(ahead + sizeof(Track) - 1);
		}
		update(frame, m_tracks[m_places[i]], entities[i].state, counts);
	}
}

void MotionTracker::update(uint32_t frame, Track& t, EntityState& state, Counts& counts) const
{
	const Tolerances& tolerance = !m_looseKinds.empty() && std::binary_search(m_looseKinds.begin(), m_looseKinds.end(), state.templateId)
		? m_looseTolerances : m_tolerances;
	const int32_t now[5] = { state.x, state.y, state.z, state.orientation, state.turretAngle };
	const bool known = t.seen != 0;

	// What came before a jump or a change of kind says nothing of the motion now.
	bool rebase = !known || t.state.templateId != state.templateId || t.state.container != state.container;
	if (known && t.count > 0)
	{
		const int32_t* last = t.values[t.newest];
		const int64_t jump = static_cast<int64_t>(JUMP_UNITS * POSITION_STEPS_PER_UNIT) * (frame - t.frames[t.newest]);
		if (beyond(static_cast<int64_t>(now[0]) - last[0], static_cast<int32_t>(jump)) || beyond(static_cast<int64_t>(now[1]) - last[1], static_cast<int32_t>(jump))
			|| beyond(static_cast<int64_t>(now[2]) - last[2], static_cast<int32_t>(jump)))
		{
			t.count = 0;
			rebase = true;
		}
	}
	if (rebase && (!known || t.state.templateId != state.templateId))
		t.count = 0;
	t.newest = (t.newest + 1) % (RATE_FRAMES + 1);
	for (int a = 0; a < 5; ++a)
		t.values[t.newest][a] = now[a];
	t.frames[t.newest] = frame;
	if (t.count < RATE_FRAMES + 1)
		++t.count;

	if (rebase)
		++counts.reasons[REASON_NEW];
	else
	{
		const EntityState& s = t.state;
		const bool strayed[5] = {
			beyond(static_cast<int64_t>(now[0]) - motionAt(s.x, s.velocityX, s.motionFrame, frame), tolerance.position),
			beyond(static_cast<int64_t>(now[1]) - motionAt(s.y, s.velocityY, s.motionFrame, frame), tolerance.position),
			beyond(static_cast<int64_t>(now[2]) - motionAt(s.z, s.velocityZ, s.motionFrame, frame), tolerance.position),
			beyond(angleStep(angleAt(s.orientation, s.orientationRate, s.motionFrame, frame), now[3]), tolerance.angle),
			beyond(angleStep(angleAt(s.turretAngle, s.turretRate, s.motionFrame, frame), now[4]), tolerance.angle) };
		if (strayed[0] || strayed[1])
			++counts.reasons[REASON_GROUND];
		else if (strayed[2])
			++counts.reasons[REASON_HEIGHT];
		else if (strayed[3])
			++counts.reasons[REASON_ORIENTATION];
		else if (strayed[4])
			++counts.reasons[REASON_TURRET];
		rebase = strayed[0] || strayed[1] || strayed[2] || strayed[3] || strayed[4];
	}

	EntityState out = state;
	if (rebase)
	{
		// Where it is now, at the rates that best explain where it was in the frames kept.
		out.motionFrame = frame;
		int32_t rates[5] = {};
		if (t.count > 1)
		{
			const auto at = [&t](uint32_t back) { return (t.newest + RATE_FRAMES + 1 - back) % (RATE_FRAMES + 1); };
			const uint32_t kept = t.count - 1;  // frames back that the ring holds
			for (int a = 0; a < 5; ++a)
			{
				const bool angle = a >= 3;
				const auto step = [angle](int64_t from, int64_t to) { return angle ? static_cast<int64_t>(angleStep(static_cast<int32_t>(from), static_cast<int32_t>(to))) : to - from; };
				// Longest first: the rates since the old track began, over the last eight frames, the last four.
				int64_t candidates[3];
				int count = 0;
				if (tolerance.longRates && known && t.state.templateId == state.templateId && frame > t.state.motionFrame + RATE_FRAMES)
				{
					const int32_t base[5] = { t.state.x, t.state.y, t.state.z, t.state.orientation, t.state.turretAngle };
					candidates[count++] = step(base[a], now[a]) * MOTION_RATE_STEPS / static_cast<int64_t>(frame - t.state.motionFrame);
				}
				const uint32_t shortBack = kept < 4 ? kept : 4;
				const uint32_t longIndex = at(kept);
				if (kept > shortBack && frame > t.frames[longIndex])
					candidates[count++] = step(t.values[longIndex][a], now[a]) * MOTION_RATE_STEPS / static_cast<int64_t>(frame - t.frames[longIndex]);
				const uint32_t shortIndex = at(shortBack);
				if (frame > t.frames[shortIndex])
					candidates[count++] = step(t.values[shortIndex][a], now[a]) * MOTION_RATE_STEPS / static_cast<int64_t>(frame - t.frames[shortIndex]);
				// The first whose line back from now passes near the frames kept, within a quarter of the
				// tolerance; else the one that passes nearest.
				const int64_t near = std::max<int64_t>(2, (angle ? tolerance.angle : tolerance.position) / 4);
				int64_t bestError = INT64_MAX;
				for (int c = 0; c < count; ++c)
				{
					int64_t error = 0;
					for (uint32_t back = 1; back <= kept; ++back)
					{
						const uint32_t index = at(back);
						const int64_t predicted = static_cast<int64_t>(now[a]) - candidates[c] * static_cast<int64_t>(frame - t.frames[index]) / MOTION_RATE_STEPS;
						const int64_t miss = angle ? static_cast<int64_t>(angleStep(static_cast<int32_t>(predicted), t.values[index][a])) : t.values[index][a] - predicted;
						error = std::max(error, miss < 0 ? -miss : miss);
					}
					if (error <= near)
					{
						rates[a] = static_cast<int32_t>(candidates[c]);
						break;
					}
					if (error < bestError)
					{
						bestError = error;
						rates[a] = static_cast<int32_t>(candidates[c]);
					}
				}
			}
		}
		out.velocityX = rates[0];
		out.velocityY = rates[1];
		out.velocityZ = rates[2];
		out.orientationRate = rates[3];
		out.turretRate = rates[4];
		++counts.newTracks;
	}
	else
	{
		out.x = t.state.x;
		out.y = t.state.y;
		out.z = t.state.z;
		out.orientation = t.state.orientation;
		out.turretAngle = t.state.turretAngle;
		out.velocityX = t.state.velocityX;
		out.velocityY = t.state.velocityY;
		out.velocityZ = t.state.velocityZ;
		out.orientationRate = t.state.orientationRate;
		out.turretRate = t.state.turretRate;
		out.motionFrame = t.state.motionFrame;
	}
	if (known && t.state.templateId == state.templateId)
	{
		if (!beyond(angleStep(t.state.pitch, state.pitch), tolerance.tilt))
			out.pitch = t.state.pitch;
		if (!beyond(angleStep(t.state.roll, state.roll), tolerance.tilt))
			out.roll = t.state.roll;
		if (!beyond(angleStep(t.state.turretPitch, state.turretPitch), tolerance.tilt))
			out.turretPitch = t.state.turretPitch;
	}
	t.state = out;
	t.seen = frame + 1;
	state = out;
}

void MotionTracker::forgetOthers(uint32_t frame)
{
	for (uint32_t i = 0; i < m_tracks.size();)
	{
		if (m_tracks[i].seen == frame + 1)
		{
			++i;
			continue;
		}
		// The last track takes its place.
		unplace(m_tracks[i].id);
		if (i + 1 != m_tracks.size())
		{
			m_tracks[i] = m_tracks.back();
			m_slots[slotOf(m_tracks[i].id)].track = i;
		}
		m_tracks.pop_back();
	}
}

uint64_t MotionTracker::takeNewTracks()
{
	const uint64_t tracks = m_counts.newTracks;
	m_counts.newTracks = 0;
	return tracks;
}

void MotionTracker::takeReasons(uint64_t (&reasons)[REASON_COUNT])
{
	for (int r = 0; r < REASON_COUNT; ++r)
	{
		reasons[r] = m_counts.reasons[r];
		m_counts.reasons[r] = 0;
	}
}

} // namespace NetAuthority
