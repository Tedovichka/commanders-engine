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

/// Whether something that went at one rate has slowed to less than a share of it, in hundredths, or turned back.
bool slowed(int64_t rate, int64_t recent, int64_t share)
{
	return rate > 0 ? recent * 100 < rate * share : rate < 0 && recent * 100 > rate * share;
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

int64_t MotionTracker::recentRate(const Track& t, uint32_t frame, int axis)
{
	const uint32_t index = (t.newest + RATE_FRAMES + 1 - SLOWING_FRAMES) % (RATE_FRAMES + 1);
	const int64_t step = axis >= 3 ? static_cast<int64_t>(angleStep(t.values[index][axis], t.values[t.newest][axis]))
		: static_cast<int64_t>(t.values[t.newest][axis]) - t.values[index][axis];
	return frame > t.frames[index] ? step * MOTION_RATE_STEPS / static_cast<int64_t>(frame - t.frames[index]) : 0;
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
		// What brakes leaves its track before that is ahead of it by more than half of a frame's way, not a whole tolerance
		// later: the client would show it drive on and jump back.
		if (!rebase && t.count > SLOWING_FRAMES)
		{
			const int32_t rates[2] = { s.velocityX, s.velocityY }, from[2] = { s.x, s.y };
			for (int a = 0; a < 2 && !rebase; ++a)
			{
				if (std::abs(rates[a]) < SLOWING_RATE)
					continue;
				// How far the track is ahead of it, and how far it goes in a frame, along the track.
				const int64_t direction = rates[a] > 0 ? 1 : -1;
				const int64_t ahead = (motionAt(from[a], rates[a], s.motionFrame, frame) - static_cast<int64_t>(now[a])) * direction;
				if (ahead > tolerance.position / 4)
					rebase = ahead * 2 * MOTION_RATE_STEPS > recentRate(t, frame, a) * direction;
			}
			const bool slowing = rebase;
			// Nor is a turn that ends shown going on past its heading and back.
			const int32_t turnRates[2] = { s.orientationRate, s.turretRate }, turnFrom[2] = { s.orientation, s.turretAngle };
			for (int a = 0; a < 2 && !rebase; ++a)
			{
				if (std::abs(turnRates[a]) < SLOWING_TURN_RATE)
					continue;
				const int64_t direction = turnRates[a] > 0 ? 1 : -1;
				const int64_t ahead = static_cast<int64_t>(angleStep(now[3 + a], angleAt(turnFrom[a], turnRates[a], s.motionFrame, frame))) * direction;
				if (ahead > tolerance.angle / 4 && ahead * 2 * MOTION_RATE_STEPS > recentRate(t, frame, 3 + a) * direction)
				{
					rebase = true;
					++counts.reasons[a == 0 ? REASON_ORIENTATION : REASON_TURRET];
				}
			}
			bool turned = rebase && !slowing;
			// Nor does what stood through all the frames kept creep on, or up: what landed after a hop would rise for seconds
			// and drop back.
			if (!rebase && t.count > RATE_FRAMES && (rates[0] != 0 || rates[1] != 0 || s.velocityZ != 0))
			{
				const int32_t* first = t.values[(t.newest + 1) % (RATE_FRAMES + 1)];
				rebase = first[0] == now[0] && first[1] == now[1] && first[2] == now[2]
					&& (motionAt(from[0], rates[0], s.motionFrame, frame) != now[0] || motionAt(from[1], rates[1], s.motionFrame, frame) != now[1]
						|| motionAt(s.z, s.velocityZ, s.motionFrame, frame) != now[2]);
			}
			// Nor turn on, by more than the eye forgives, what keeps its heading.
			for (int a = 0; a < 2 && !rebase && t.count > RATE_FRAMES; ++a)
			{
				const int32_t* first = t.values[(t.newest + 1) % (RATE_FRAMES + 1)];
				if (turnRates[a] != 0 && first[3 + a] == now[3 + a]
					&& beyond(angleStep(now[3 + a], angleAt(turnFrom[a], turnRates[a], s.motionFrame, frame)), tolerance.angle / 8))
				{
					rebase = turned = true;
					++counts.reasons[a == 0 ? REASON_ORIENTATION : REASON_TURRET];
				}
			}
			if (rebase && !turned)
				++counts.reasons[REASON_GROUND];
		}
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
				// All of these are of the past. What brakes goes on at the rate of its last frames.
				if (a != 2 && t.count > SLOWING_FRAMES && std::abs(rates[a]) >= (angle ? SLOWING_TURN_RATE : SLOWING_RATE))
				{
					const int64_t recent = recentRate(t, frame, a);
					if (slowed(rates[a], recent, 85))
						rates[a] = t.values[at(1)][a] == now[a] ? 0 : static_cast<int32_t>(recent);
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
