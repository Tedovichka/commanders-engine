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

#include "FrameClock.h"

#include <algorithm>
#include <chrono>
#include <random>
#include <thread>

namespace NetAuthority
{

namespace
{

int64_t nowNanoseconds()
{
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

FrameClock::FrameClock(uint32_t framesPerSecond)
	: m_framesPerSecond(framesPerSecond > 0 ? framesPerSecond : 1)
	, m_skippedFrames(0)
{
	m_periodNanoseconds = 1000000000LL / m_framesPerSecond;
	m_nextFrameNanoseconds = nowNanoseconds();
}

void FrameClock::waitForNextFrame()
{
	m_nextFrameNanoseconds += m_periodNanoseconds;
	const int64_t now = nowNanoseconds();
	if (m_nextFrameNanoseconds > now)
	{
		std::this_thread::sleep_for(std::chrono::nanoseconds(m_nextFrameNanoseconds - now));
		return;
	}

	const int64_t behind = now - m_nextFrameNanoseconds;
	if (behind > m_periodNanoseconds * m_framesPerSecond)
	{
		m_skippedFrames += static_cast<uint32_t>(behind / m_periodNanoseconds);
		m_nextFrameNanoseconds = now;
	}
}

uint32_t PlayClock::take(uint64_t nowMs)
{
	if (m_lastMs == 0 || nowMs < m_lastMs)
	{
		m_lastMs = nowMs;
		return 1;
	}
	// After a long pause, as of a tab in the background, the frames beyond two seconds would only be skipped.
	const int64_t frame = 1000;
	m_owed += static_cast<int64_t>(std::min<uint64_t>(nowMs - m_lastMs, 2000)) * m_framesPerSecond;
	m_lastMs = nowMs;
	const int64_t frames = m_owed <= -frame ? 0 : std::max<int64_t>(1, m_owed / frame);
	m_owed = std::max(m_owed - frames * frame, -2 * frame);
	return static_cast<uint32_t>(frames);
}

uint64_t makeSecureRandom64()
{
	// std::random_device draws from the secure generator of the system with MSVC, libc++ and
	// current libstdc++. The clock is mixed in as a last resort against a weak implementation.
	std::random_device device;
	uint64_t value = (static_cast<uint64_t>(device()) << 32) ^ static_cast<uint64_t>(device());
	value ^= static_cast<uint64_t>(nowNanoseconds()) * 0x9E3779B97F4A7C15ull;
	return value;
}

} // namespace NetAuthority
