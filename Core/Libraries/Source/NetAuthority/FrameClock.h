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

// Timing and randomness for the server loop. They live in the library, so that the game code
// does not need <thread> and <random>, which clash with the min and max macros of windows.h.

#pragma once

#include <cstdint>

namespace NetAuthority
{

/// The frames of the game a second unless the server says otherwise: the server steps as many as its config
/// says, the protocol counts them, and the client learns them with its welcome. The cushions of the playouts
/// and the times of the server in frames go by them.
const uint32_t DEFAULT_GAME_FRAMES_PER_SECOND = 30;

/// Paces a loop at a fixed number of frames per second.
class FrameClock
{
public:
	explicit FrameClock(uint32_t framesPerSecond);

	/// Sleeps until the next frame is due. When the loop fell more than a second behind,
	/// it continues from now instead of running many frames at once to catch up.
	void waitForNextFrame();

	/// How many frames were skipped because the loop could not keep up.
	uint32_t getSkippedFrames() const { return m_skippedFrames; }

private:
	int64_t m_periodNanoseconds;
	int64_t m_nextFrameNanoseconds;
	uint32_t m_framesPerSecond;
	uint32_t m_skippedFrames;
};

/// The frames that are due by a steady clock for calls that do not come exactly once a frame, like the
/// frames of a client that plays the frames of the server. One a call while the calls keep up, so that
/// the calls of a client whose frames keep the pace of the server, some a millisecond early and some late,
/// take one each; more when the calls are slower, as in a browser that cannot keep up; none only once the
/// calls are a whole frame ahead, as when the client steps faster.
class PlayClock
{
public:
	explicit PlayClock(uint32_t framesPerSecond) : m_framesPerSecond(framesPerSecond), m_lastMs(0), m_owed(0) {}

	void setFramesPerSecond(uint32_t framesPerSecond) { m_framesPerSecond = framesPerSecond > 0 ? framesPerSecond : 1; }

	/// The frames due at a call at this time, in milliseconds of a steady clock. The first call takes one.
	uint32_t take(uint64_t nowMs);

private:
	uint32_t m_framesPerSecond;
	uint64_t m_lastMs;
	int64_t m_owed;               ///< In milliseconds times the frames a second
};

/// A random value from the secure generator of the system, for session tokens.
uint64_t makeSecureRandom64();

} // namespace NetAuthority
