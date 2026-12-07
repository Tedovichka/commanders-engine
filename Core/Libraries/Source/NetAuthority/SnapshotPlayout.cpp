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

#include "SnapshotPlayout.h"

#include <algorithm>
#include <utility>

namespace NetAuthority
{

namespace
{

/// A state in a frame by its track. One that does not move stays as it is, its frame too: what stands keeps
/// its bytes from frame to frame, and a client that compares them sees nothing to do.
EntityState shownAt(const EntityState& state, uint32_t frame)
{
	if (state.velocityX == 0 && state.velocityY == 0 && state.velocityZ == 0 && state.orientationRate == 0 && state.turretRate == 0)
		return state;
	return stateAt(state, frame);
}

/// The view of a frame by the tracks of its objects. Between two snapshots an object goes on the track
/// of the next one once that track started, if it is still the same object in the same place.
void viewAt(const EntityMap& view, const EntityMap* next, uint32_t frame, EntityMap& out)
{
	out.clear();
	out.reserve(view.size());
	EntityMap::const_iterator later = next != nullptr ? next->begin() : view.end();
	for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
	{
		if (next != nullptr)
		{
			while (later != next->end() && later->first < it->first)
				++later;
			if (later != next->end() && later->first == it->first && later->second.motionFrame <= frame
				&& later->second.templateId == it->second.templateId && later->second.container == it->second.container)
			{
				EntityState state = it->second;
				const EntityState& track = later->second;
				state.x = track.x;
				state.y = track.y;
				state.z = track.z;
				state.orientation = track.orientation;
				state.turretAngle = track.turretAngle;
				state.velocityX = track.velocityX;
				state.velocityY = track.velocityY;
				state.velocityZ = track.velocityZ;
				state.orientationRate = track.orientationRate;
				state.turretRate = track.turretRate;
				state.motionFrame = track.motionFrame;
				out.pushBack(it->first, shownAt(state, frame));
				continue;
			}
		}
		out.pushBack(it->first, shownAt(it->second, frame));
	}
}

} // namespace

SnapshotPlayout::SnapshotPlayout(uint32_t framesPerSecond)
	: m_enabled(true)
	, m_hasView(false)
	, m_viewFrame(0)
	, m_shownOverflow(false)
	, m_between(false)
	, m_sequence(0)
	, m_complete(false)
	, m_viewChanged(false)
	, m_playFrame(0)
	, m_newestFrame(0)
	, m_stalled(false)
	, m_spareRun(0)
	, m_surplusRun(0)
	, m_spareCalls(spareCalls(framesPerSecond))
	, m_callsSinceGiveBack(UINT32_MAX)
	, m_framesPerSecond(framesPerSecond)
	, m_clock(framesPerSecond)
	, m_stalls(0)
	, m_framesGivenBack(0)
	, m_framesSkipped(0)
{
}

void SnapshotPlayout::setFramesPerSecond(uint32_t framesPerSecond)
{
	if (framesPerSecond == 0 || framesPerSecond == m_framesPerSecond)
		return;
	m_framesPerSecond = framesPerSecond;
	m_spareCalls = spareCalls(framesPerSecond);
	m_clock.setFramesPerSecond(framesPerSecond);
}

void SnapshotPlayout::pushSnapshot(uint32_t sequence, uint32_t frame, bool complete, const EntityMap& view)
{
	Snapshot snapshot;
	snapshot.sequence = sequence;
	snapshot.frame = frame;
	snapshot.complete = complete;
	snapshot.view = view;
	m_queue.push_back(std::move(snapshot));
	m_newestFrame = std::max(m_newestFrame, frame);
}

void SnapshotPlayout::pushEvents(std::vector<std::vector<uint8_t> >& events)
{
	for (size_t i = 0; i < events.size(); ++i)
	{
		Event event;
		event.frame = m_newestFrame;
		event.bytes.swap(events[i]);
		m_waitingEvents.push_back(std::move(event));
	}
	events.clear();
}

void SnapshotPlayout::play()
{
	playFrames(1);
}

void SnapshotPlayout::play(uint64_t nowMs)
{
	playFrames(m_clock.take(nowMs));
}

void SnapshotPlayout::playFrames(uint32_t frames)
{
	if (!m_enabled)
	{
		flush();
		return;
	}

	// The first snapshot plays at once: the game starts with it.
	if (!m_hasView)
	{
		if (!m_queue.empty())
			playUpTo(m_queue.front().frame);
		releaseEvents(false);
		return;
	}

	// The frames of the call one by one, as calls of play() would take them; what they play goes at once.
	uint32_t played = 0;
	for (uint32_t call = 0; call < frames; ++call)
	{
		if (m_callsSinceGiveBack != UINT32_MAX)
			++m_callsSinceGiveBack;

		const uint32_t waiting = getWaitingFrames() - played;
		if (waiting == 0)
		{
			// The next snapshot is late, or the game waits: this frame shows the one before again.
			// Counted once: a pause of the game stalls every frame.
			if (!m_stalled)
			{
				++m_stalls;
				// The spare frame that went back was needed again: the next one stays longer.
				if (m_callsSinceGiveBack < 2 * m_spareCalls)
					m_spareCalls = std::min(2 * m_spareCalls, maxSpareCalls(m_framesPerSecond));
			}
			m_stalled = true;
			m_spareRun = 0;
			m_surplusRun = 0;
			break;
		}
		m_stalled = false;

		uint32_t steps = 1;
		if (waiting > skipAbove(m_framesPerSecond))
		{
			steps = waiting - 1;
			m_framesSkipped += steps - 1;
		}
		else if ((m_surplusRun >= surplusCalls(m_framesPerSecond) && waiting >= 3) || (m_spareRun >= m_spareCalls && waiting >= 2))
		{
			steps = 2;
			++m_framesGivenBack;
			m_callsSinceGiveBack = 0;
			m_spareRun = 0;
			m_surplusRun = 0;
		}
		played += steps;

		const uint32_t left = waiting - steps;
		m_spareRun = left >= 1 ? m_spareRun + 1 : 0;
		m_surplusRun = left >= 2 ? m_surplusRun + 1 : 0;
	}
	if (played > 0)
		playUpTo(m_playFrame + played);
	else
		releaseEvents(false);
}

void SnapshotPlayout::flush()
{
	if (!m_queue.empty())
		playUpTo(m_newestFrame);
	releaseEvents(true);
}

void SnapshotPlayout::playUpTo(uint32_t frame)
{
	// The newest snapshot up to the frame plays. A frame whose snapshot was lost shows the one before.
	bool played = false;
	while (!m_queue.empty() && m_queue.front().frame <= frame)
	{
		Snapshot& snapshot = m_queue.front();
		m_view.swap(snapshot.view);
		m_viewFrame = snapshot.frame;
		m_sequence = snapshot.sequence;
		m_complete = snapshot.complete;
		m_queue.pop_front();
		played = true;
	}
	if (played)
	{
		m_hasView = true;
		m_viewChanged = true;
		m_between = false;
	}
	m_playFrame = std::max(m_playFrame, std::min(frame, m_newestFrame));
	// A frame that the server sent no snapshot for, or whose snapshot was lost, plays between the snapshot
	// before and the next one, which came already.
	if (m_hasView && !m_queue.empty() && m_playFrame > m_viewFrame && m_queue.front().frame > m_playFrame)
	{
		showAt(&m_queue.front().view, m_playFrame);
		m_between = true;
		m_viewChanged = true;
	}
	else if (played)
	{
		showAt(nullptr, m_viewFrame);
	}
	releaseEvents(false);
}

void SnapshotPlayout::releaseEvents(bool all)
{
	while (!m_waitingEvents.empty() && (all || m_waitingEvents.front().frame <= m_playFrame))
	{
		m_events.push_back(std::vector<uint8_t>());
		m_events.back().swap(m_waitingEvents.front().bytes);
		m_waitingEvents.pop_front();
	}
}

void SnapshotPlayout::showAt(const EntityMap* next, uint32_t frame)
{
	m_shownBefore.swap(m_shown);
	viewAt(m_view, next, frame, m_shown);
	// One walk over both in the order of the ids.
	EntityMap::const_iterator before = m_shownBefore.begin();
	for (EntityMap::const_iterator it = m_shown.begin(); it != m_shown.end(); ++it)
	{
		for (; before != m_shownBefore.end() && before->first < it->first; ++before)
			m_shownRemoved.push_back(before->first);
		if (before != m_shownBefore.end() && before->first == it->first)
		{
			if (before->second != it->second)
				m_shownChanged.push_back(it->first);
			++before;
		}
		else
			m_shownChanged.push_back(it->first);
	}
	for (; before != m_shownBefore.end(); ++before)
		m_shownRemoved.push_back(before->first);
	// Nobody took them for long: the client has to look at all once anyway.
	const size_t most = std::max<size_t>(4096, 4 * m_shown.size());
	if (m_shownChanged.size() + m_shownRemoved.size() > most)
	{
		m_shownChanged.clear();
		m_shownRemoved.clear();
		m_shownOverflow = true;
	}
}

bool SnapshotPlayout::takeShownChanges(std::vector<EntityId>& changed, std::vector<EntityId>& removed)
{
	// Several frames may have played since the last call: each noted its changes in order.
	changed.clear();
	removed.clear();
	changed.swap(m_shownChanged);
	removed.swap(m_shownRemoved);
	std::sort(changed.begin(), changed.end());
	changed.erase(std::unique(changed.begin(), changed.end()), changed.end());
	std::sort(removed.begin(), removed.end());
	removed.erase(std::unique(removed.begin(), removed.end()), removed.end());
	const bool complete = !m_shownOverflow;
	m_shownOverflow = false;
	return complete;
}

bool SnapshotPlayout::takeViewChanged()
{
	const bool changed = m_viewChanged;
	m_viewChanged = false;
	return changed;
}

EventList SnapshotPlayout::takeEvents()
{
	EventList events;
	events.swap(m_events);
	return events;
}

} // namespace NetAuthority
