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


#include "PlaybackControl.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace NetAuthority
{

namespace
{

/// A number of the line at position, as far as its digits go; false without one.
bool readNumber(const std::string& line, size_t& position, uint32_t& out)
{
	while (position < line.size() && line[position] == ' ')
		++position;
	const size_t start = position;
	uint64_t value = 0;
	while (position < line.size() && line[position] >= '0' && line[position] <= '9')
	{
		value = value * 10 + static_cast<uint64_t>(line[position] - '0');
		if (value > 0xFFFFFFFFull)
			return false;
		++position;
	}
	out = static_cast<uint32_t>(value);
	return position > start;
}

} // namespace

uint32_t playbackSpeedOf(uint32_t speed)
{
	uint32_t result = 1;
	while (result * 2 <= speed && result < PlaybackControl::MAX_SPEED)
		result *= 2;
	return result;
}

uint32_t nextPlaybackSpeed(uint32_t speed)
{
	const uint32_t now = playbackSpeedOf(speed);
	return now >= PlaybackControl::MAX_SPEED ? 1 : now * 2;
}

void PlaybackControl::parse(const std::string& text)
{
	size_t start = 0;
	while (start < text.size())
	{
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		start = end + 1;
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);
		const size_t space = line.find(' ');
		if (space == std::string::npos)
			continue;
		const std::string key = line.substr(0, space);
		size_t position = space;
		uint32_t first;
		if (!readNumber(line, position, first))
			continue;
		if (key == "paused" && first <= 1)
			paused = first == 1;
		else if (key == "speed")
			speed = playbackSpeedOf(first);
		else if (key == "seek")
		{
			uint32_t count;
			if (readNumber(line, position, count))
			{
				seekFrame = first;
				seekCount = count;
			}
		}
	}
}

void PlaybackOrders::play(bool paused, uint32_t speed)
{
	m_paused = paused;
	m_speed = playbackSpeedOf(speed);
	m_waiting = true;
}

void PlaybackOrders::seek(uint32_t frame, bool paused, uint32_t speed)
{
	play(paused, speed);
	m_hasSeek = true;
	m_seekFrame = frame;
}

std::string PlaybackOrders::take()
{
	if (!m_waiting)
		return std::string();
	char query[80];
	if (m_hasSeek)
		std::snprintf(query, sizeof(query), "paused=%u&speed=%u&seek=%u", m_paused ? 1u : 0u, static_cast<unsigned>(m_speed), static_cast<unsigned>(m_seekFrame));
	else
		std::snprintf(query, sizeof(query), "paused=%u&speed=%u", m_paused ? 1u : 0u, static_cast<unsigned>(m_speed));
	m_waiting = false;
	m_hasSeek = false;
	return query;
}

std::string playbackControlPath(const std::string& watchPath, const std::string& query)
{
	static const char WATCH[] = "/watch/";
	const size_t at = watchPath.rfind(WATCH);
	if (at == std::string::npos || watchPath.find("/relay/") == std::string::npos)
		return std::string();
	return watchPath.substr(0, at) + "/control/" + watchPath.substr(at + sizeof(WATCH) - 1) + "?" + query;
}

std::string PlaybackControl::toText() const
{
	char text[96];
	std::snprintf(text, sizeof(text), "paused %u\nspeed %u\nseek %u %u\n", paused ? 1u : 0u, static_cast<unsigned>(speed),
		static_cast<unsigned>(seekFrame), static_cast<unsigned>(seekCount));
	return text;
}

} // namespace NetAuthority
