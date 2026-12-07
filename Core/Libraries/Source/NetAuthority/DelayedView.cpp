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

#include "DelayedView.h"

namespace NetAuthority
{

DelayedView::DelayedView(uint32_t delayFrames)
	: m_delayFrames(delayFrames)
	, m_recorded(false)
	, m_frontLogicFrame(0)
	, m_frontSince(0)
	, m_shownLate(0)
	, m_shownLogicFrame(0)
{
	// Before the game the view is empty, and for its delay after the first frame of the game too.
	m_seen.push_back(Seen());
}

void DelayedView::record(uint32_t logicFrame, uint32_t serverFrame, const std::vector<EntityInfo>& entities)
{
	// The same logic frame again: the game is paused, or has not begun (its frames count from 1).
	if (m_seen.back().logicFrame == logicFrame)
		return;
	m_recorded = true;
	m_seen.push_back(Seen());
	Seen& seen = m_seen.back();
	seen.logicFrame = logicFrame;
	seen.serverFrame = serverFrame;
	seen.view.reserve(entities.size());
	for (size_t i = 0; i < entities.size(); ++i)
		seen.view[entities[i].id] = entities[i].state;
	while (m_seen.size() > 1 && m_seen[1].logicFrame + m_delayFrames <= logicFrame)
		m_seen.pop_front();
}

const EntityMap& DelayedView::viewFor(uint32_t serverFrame)
{
	const Seen& front = m_seen.front();
	if (front.view.empty())
		return front.view;
	if (front.logicFrame != m_frontLogicFrame)
	{
		m_frontLogicFrame = front.logicFrame;
		m_frontSince = serverFrame;
	}
	// The frame of the game that shows on a later frame of the server than the first it showed on stands: the game did
	// not go on, it is paused. So does what moved in it, where the frame was seen; on its track it would go on between
	// two snapshots and jump back at the next.
	const bool stands = serverFrame > m_frontSince;
	const int32_t late = serverFrame > front.serverFrame ? static_cast<int32_t>(serverFrame - front.serverFrame) : 0;
	if (!stands && late == 0)
		return front.view;
	// A delay that stays the same begins the tracks of every view as many frames later, and a frame that stands keeps
	// its states: what keeps to its track keeps its bytes from one view to the next.
	const int32_t shown = stands ? -1 : late;
	if (shown != m_shownLate || front.logicFrame != m_shownLogicFrame)
	{
		m_shown.clear();
		m_shown.reserve(front.view.size());
		for (EntityMap::const_iterator it = front.view.begin(); it != front.view.end(); ++it)
			m_shown.pushBack(it->first, stands ? standingAt(it->second, front.serverFrame) : shiftTrack(it->second, late));
		m_shownLate = shown;
		m_shownLogicFrame = front.logicFrame;
	}
	return m_shown;
}

} // namespace NetAuthority
