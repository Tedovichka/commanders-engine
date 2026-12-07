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

// What the spectators who connect to a game server see: the whole map, a number of logic frames behind the game, so
// that a spectator cannot scout for a player.
//
// The snapshots of the spectators carry the frames of the server they go out on, as those of the players do, and
// their clients play them the same way: every object where its track has it in the frame of the snapshot. So the
// tracks of their view count the frames of the server too, and a view seen some frames before it goes out (by the
// delay, and by the frames the game stood since, in a pause) begins its tracks as many frames later: the client
// shows each object where it was when the view was seen. With the frames of the game, fewer by the frames the
// server waited for the players and by the pauses, the clients drew whatever moved that far ahead on its track,
// and jumped back at every new one. The broadcast is not this: it carries the frames of the game, and its tracks
// count them.

#pragma once

#include "EntityState.h"
#include "InterestManager.h"

#include <cstdint>
#include <deque>
#include <vector>

namespace NetAuthority
{

class DelayedView
{
public:
	/// delayFrames: the logic frames the view is behind the game.
	explicit DelayedView(uint32_t delayFrames);

	/// The world of a logic frame, seen on a frame of the server, its tracks in the frames of the server. The frames
	/// of the game count from 1; a logic frame seen again changes nothing: the game is paused.
	void record(uint32_t logicFrame, uint32_t serverFrame, const std::vector<EntityInfo>& entities);

	/// Whether a frame of the game was recorded: the game has begun, its players are there. The view itself stays
	/// empty for the delay after the first frame.
	bool hasFrame() const { return m_recorded; }

	/// The view that goes out in the snapshots of a frame of the server: the frame of the game the delay shows, its
	/// tracks begun later by the frames since it was seen; one that shows again on a later frame of the server stands
	/// (a pause), and so does everything in it. It holds until the next call. Call it on every frame of the server.
	const EntityMap& viewFor(uint32_t serverFrame);

	/// The logic frame of the view that viewFor() gives, 0 while it is empty.
	uint32_t getLogicFrame() const { return m_seen.front().logicFrame; }

private:
	struct Seen
	{
		uint32_t logicFrame = 0;
		uint32_t serverFrame = 0;
		EntityMap view;
	};

	uint32_t m_delayFrames;
	std::deque<Seen> m_seen;   ///< From the frame the delay shows to the newest; first an empty one before the game
	bool m_recorded;
	uint32_t m_frontLogicFrame;   ///< The frame of the game that shows, and the frame of the server it first showed on
	uint32_t m_frontSince;
	EntityMap m_shown;         ///< The view of the front, its tracks begun m_shownLate frames later, -1 standing
	int32_t m_shownLate;
	uint32_t m_shownLogicFrame;
};

} // namespace NetAuthority
