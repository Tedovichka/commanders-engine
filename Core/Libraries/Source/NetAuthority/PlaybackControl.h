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


// TheSuperHackers @feature tedovichka 22/12/2026 What the spectator of the playback of a replay asks of its game server
// (ServerReplay.h of the engine): to pause, to play faster, or to go to another moment of the match. The spectator's client
// asks the relay of the lobby, and the lobby, or the game node that runs the game server, writes the whole state into
// <config>.control each time, lines of:
//   paused 0|1
//   speed <n>                the logic frames that each frame of the server steps: 1, 2, 4 or 8
//   seek <frame> <count>     the logic frame to go to; a new count is a new seek, as one to the same frame again
// A line it cannot read, and one of a later version, change nothing.

#pragma once

#include <cstdint>
#include <string>

namespace NetAuthority
{

struct PlaybackControl
{
	static const uint32_t MAX_SPEED = 8;

	bool paused = false;
	uint32_t speed = 1;
	uint32_t seekFrame = 0;
	uint32_t seekCount = 0;   ///< 0 before the first seek

	/// Takes the lines of a control file into this state.
	void parse(const std::string& text);
	std::string toText() const;

	bool operator==(const PlaybackControl& other) const
	{
		return paused == other.paused && speed == other.speed && seekFrame == other.seekFrame && seekCount == other.seekCount;
	}
	bool operator!=(const PlaybackControl& other) const { return !(*this == other); }
};

/// A speed the playback plays at: 1, 2, 4 or 8. Another one gives the nearest below it, and 1 below 1.
uint32_t playbackSpeedOf(uint32_t speed);

/// The speed after this one, from 8 back to 1.
uint32_t nextPlaybackSpeed(uint32_t speed);

/// The spectator's side: what he asks the relay of the lobby, GET <path of the orders>?paused=0&speed=2[&seek=<frame>], one
/// request at a time. Each request carries the whole state he wants; orders that come while a request is under way wait,
/// and the next request carries the newest of them, with the newest seek among them.
class PlaybackOrders
{
public:
	void play(bool paused, uint32_t speed);
	void seek(uint32_t frame, bool paused, uint32_t speed);
	bool isWaiting() const { return m_waiting; }
	/// The query of the next request, and nothing waits after it; empty when nothing waits.
	std::string take();

private:
	bool m_paused = false;
	uint32_t m_speed = 1;
	bool m_waiting = false;
	bool m_hasSeek = false;
	uint32_t m_seekFrame = 0;
};

/// The path of the orders beside the broadcast's, the path of a URL or a whole URL: .../relay/<match>/watch/<user> gives
/// .../relay/<match>/control/<user>?<query>; empty for a path of no broadcast.
std::string playbackControlPath(const std::string& watchPath, const std::string& query);

} // namespace NetAuthority
