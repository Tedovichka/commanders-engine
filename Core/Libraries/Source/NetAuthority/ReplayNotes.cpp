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

#include "ReplayNotes.h"

#include <cstdio>
#include <vector>

namespace NetAuthority
{

namespace
{

/// A number of 32 bits, all of the text and nothing else.
bool readNumber(const std::string& text, uint32_t& out)
{
	if (text.empty() || text.size() > 10)
		return false;
	uint64_t value = 0;
	for (char c : text)
	{
		if (c < '0' || c > '9')
			return false;
		value = value * 10 + static_cast<uint64_t>(c - '0');
	}
	if (value > 0xFFFFFFFFull)
		return false;
	out = static_cast<uint32_t>(value);
	return true;
}

/// The words of a line, split at single spaces.
std::vector<std::string> splitWords(const std::string& line)
{
	std::vector<std::string> words;
	size_t start = 0;
	while (true)
	{
		const size_t space = line.find(' ', start);
		words.push_back(line.substr(start, space == std::string::npos ? std::string::npos : space - start));
		if (space == std::string::npos)
			return words;
		start = space + 1;
	}
}

} // namespace

std::string ReplayNotes::header(const std::string& build, const std::string& settingLines)
{
	std::string text = "# The notes of the replay beside, for its playback on a game server of the same build\n";
	text += "build " + build + "\n";
	size_t start = 0;
	while (start < settingLines.size())
	{
		size_t end = settingLines.find('\n', start);
		if (end == std::string::npos)
			end = settingLines.size();
		const std::string line = settingLines.substr(start, end - start);
		if (!line.empty())
			text += "setting " + line + "\n";
		start = end + 1;
	}
	return text;
}

std::string ReplayNotes::stopLine(uint32_t frame, uint32_t call, uint32_t taken)
{
	char line[64];
	std::snprintf(line, sizeof(line), "stop %u %u %u\n", static_cast<unsigned>(frame), static_cast<unsigned>(call), static_cast<unsigned>(taken));
	return line;
}

bool ReplayNotes::parse(const std::string& text, std::string& error)
{
	size_t start = 0;
	int lineNumber = 0;
	while (start < text.size())
	{
		const size_t end = text.find('\n', start);
		// The last line of a server that was killed as it wrote it.
		if (end == std::string::npos)
			break;
		std::string line = text.substr(start, end - start);
		start = end + 1;
		++lineNumber;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.empty() || line[0] == '#')
			continue;
		char number[16];
		std::snprintf(number, sizeof(number), "%d", lineNumber);
		const std::vector<std::string> words = splitWords(line);
		const size_t count = words.size();
		if (words[0] == "build" && count == 2 && !words[1].empty())
		{
			m_build = words[1];
		}
		else if (words[0] == "setting" && line.size() > 8)
		{
			const std::string setting = line.substr(8);
			const size_t equals = setting.find('=');
			if (equals == 0 || equals == std::string::npos || setting.find(' ') < equals)
			{
				error = std::string("line ") + number + " has a setting without its key";
				return false;
			}
			m_settings += setting + "\n";
		}
		else if (words[0] == "stop" && count == 4)
		{
			uint32_t frame, call, taken;
			if (!readNumber(words[1], frame) || !readNumber(words[2], call) || !readNumber(words[3], taken))
			{
				error = std::string("line ") + number + " has a stop with a broken number";
				return false;
			}
			if (!m_stops.emplace(keyOf(frame, call), taken).second)
			{
				error = std::string("line ") + number + " has a stop of a frame and call noted before";
				return false;
			}
		}
		else
		{
			error = std::string("line ") + number + " is not a line of the notes";
			return false;
		}
	}
	return true;
}

int64_t ReplayNotes::stopOf(uint32_t frame, uint32_t call) const
{
	const std::map<uint64_t, uint32_t>::const_iterator it = m_stops.find(keyOf(frame, call));
	return it == m_stops.end() ? -1 : static_cast<int64_t>(it->second);
}

} // namespace NetAuthority
