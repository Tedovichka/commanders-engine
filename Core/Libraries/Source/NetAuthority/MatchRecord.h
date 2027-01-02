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
// TheSuperHackers @feature tedovichka 29/12/2026 How a match went, for the graphs of a score screen: the numbers of every
// player every few seconds, what each of them built when, and the turns of the match. The server writes it down as it plays
// the match and sends it at the end (ENGINE_EVENT_MATCH_RECORD), a client draws it. Names are those of the data of the game.

#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "ByteStream.h"

namespace NetAuthority
{

enum MatchRecordSeries
{
	MATCH_RECORD_EARNED,          ///< Money earned so far
	MATCH_RECORD_BANK,            ///< Money in the bank
	MATCH_RECORD_ARMY,            ///< Fighting units: infantry, vehicles and aircraft, without the workers
	MATCH_RECORD_BUILDINGS,       ///< Finished structures
	MATCH_RECORD_POWER,           ///< Power produced
	MATCH_RECORD_LOST,            ///< Units lost so far
	MATCH_RECORD_ARMY_VALUE,      ///< What everything that is no structure cost to build
	MATCH_RECORD_VALUE_DESTROYED, ///< What the units that the player destroyed cost their owners
	MATCH_RECORD_VALUE_LOST,      ///< What the units that the player lost cost him
	MATCH_RECORD_SERIES
};

enum MatchRecordEventType : uint8_t
{
	MATCH_RECORD_SUPERWEAPON_BUILT,
	MATCH_RECORD_SUPERWEAPON_FIRED,
	MATCH_RECORD_POWER_USED,      ///< A general's power, one that a science gives
	MATCH_RECORD_PROMOTION,       ///< The rank is in MatchRecordEvent::rank
	MATCH_RECORD_DEFEAT,
	MATCH_RECORD_EVENT_TYPES
};

struct MatchRecordEvent
{
	uint32_t frame = 0;
	uint32_t player = 0;          ///< Of the list of players of the server
	uint8_t type = MATCH_RECORD_SUPERWEAPON_BUILT;
	std::string thing;            ///< The superweapon, or what used the power
	std::string power;
	uint32_t rank = 0;
};

struct MatchRecordBuild
{
	uint32_t frame = 0;
	std::string thing;
};

struct MatchRecordPlayer
{
	uint32_t index = 0;
	std::vector<int32_t> values;  ///< MATCH_RECORD_SERIES of them for each sample
	std::vector<MatchRecordBuild> builds; ///< Every structure, and the first unit of each kind
};

struct MatchRecord
{
	uint32_t endFrame = 0;        ///< The match was decided on this frame, 0 while it is not
	std::vector<uint32_t> sampleFrames;
	std::vector<MatchRecordPlayer> players;
	std::vector<MatchRecordEvent> events;
};

const size_t MAX_MATCH_RECORD_SAMPLES = 360;
const size_t MAX_MATCH_RECORD_PLAYERS = 64;
const size_t MAX_MATCH_RECORD_EVENTS = 1024;
const size_t MAX_MATCH_RECORD_BUILDS = 200;
const size_t MAX_MATCH_RECORD_NAMES = 4096;
/// The most bytes of the record in one event, below MAX_EVENT_SIZE with what stands before them.
const size_t MATCH_RECORD_PART = 4000;
const size_t MAX_MATCH_RECORD_PARTS = 256;

/// Every other sample goes, so that the ones left are twice as far apart: a long match keeps as many as a short one.
inline void thinMatchRecord(MatchRecord& record)
{
	const size_t left = (record.sampleFrames.size() + 1) / 2;
	for (size_t i = 0; i < left; ++i)
		record.sampleFrames[i] = record.sampleFrames[i * 2];
	record.sampleFrames.resize(left);
	for (size_t p = 0; p < record.players.size(); ++p)
	{
		std::vector<int32_t>& values = record.players[p].values;
		for (size_t i = 0; i < left; ++i)
			for (size_t s = 0; s < MATCH_RECORD_SERIES; ++s)
				values[i * MATCH_RECORD_SERIES + s] = values[i * 2 * MATCH_RECORD_SERIES + s];
		values.resize(left * MATCH_RECORD_SERIES);
	}
}

/// The names once each, and every number as the change since the one before: a match of half an hour takes some 10 KB.
inline void writeMatchRecord(ByteWriter& writer, const MatchRecord& record)
{
	std::map<std::string, uint32_t> numbers;
	std::vector<std::string> names;
	const auto numberOf = [&](const std::string& name)
	{
		const std::map<std::string, uint32_t>::const_iterator it = numbers.find(name);
		if (it != numbers.end())
			return it->second;
		const uint32_t number = static_cast<uint32_t>(names.size());
		numbers[name] = number;
		names.push_back(name);
		return number;
	};

	ByteWriter body;
	body.writeVarU64(record.endFrame);
	body.writeVarU64(record.sampleFrames.size());
	uint32_t before = 0;
	for (size_t i = 0; i < record.sampleFrames.size(); ++i)
	{
		body.writeVarU64(record.sampleFrames[i] - before);
		before = record.sampleFrames[i];
	}
	body.writeVarU64(record.players.size());
	for (size_t p = 0; p < record.players.size(); ++p)
	{
		const MatchRecordPlayer& player = record.players[p];
		body.writeVarU64(player.index);
		for (size_t s = 0; s < MATCH_RECORD_SERIES; ++s)
		{
			int32_t last = 0;
			for (size_t i = 0; i < record.sampleFrames.size(); ++i)
			{
				const int32_t value = player.values[i * MATCH_RECORD_SERIES + s];
				body.writeVarS64(static_cast<int64_t>(value) - last);
				last = value;
			}
		}
		body.writeVarU64(player.builds.size());
		before = 0;
		for (size_t i = 0; i < player.builds.size(); ++i)
		{
			body.writeVarU64(player.builds[i].frame - before);
			before = player.builds[i].frame;
			body.writeVarU64(numberOf(player.builds[i].thing));
		}
	}
	body.writeVarU64(record.events.size());
	before = 0;
	for (size_t i = 0; i < record.events.size(); ++i)
	{
		const MatchRecordEvent& event = record.events[i];
		body.writeVarU64(event.frame - before);
		before = event.frame;
		body.writeVarU64(event.player);
		body.writeU8(event.type);
		body.writeVarU64(numberOf(event.thing));
		body.writeVarU64(numberOf(event.power));
		body.writeVarU64(event.rank);
	}

	writer.writeVarU64(names.size());
	for (size_t i = 0; i < names.size(); ++i)
	{
		writer.writeVarU64(names[i].size());
		writer.writeBytes(reinterpret_cast<const uint8_t*>(names[i].data()), names[i].size());
	}
	writer.writeBytes(body.getBytes().data(), body.getSize());
}

/// False for what no writer makes: a record cut short, more of anything than a record has, a name that is not in its list.
inline bool readMatchRecord(ByteReader& reader, MatchRecord& out)
{
	MatchRecord result;
	uint32_t count;
	if (!reader.readVarU32(count) || count > MAX_MATCH_RECORD_NAMES)
		return false;
	std::vector<std::string> names(count);
	for (size_t i = 0; i < names.size(); ++i)
	{
		uint32_t length;
		const uint8_t* text;
		if (!reader.readVarU32(length) || length > 255 || !reader.readBytes(length, text))
			return false;
		names[i].assign(reinterpret_cast<const char*>(text), length);
	}
	const auto readName = [&](std::string& name)
	{
		uint32_t number;
		if (!reader.readVarU32(number) || number >= names.size())
			return false;
		name = names[number];
		return true;
	};
	const auto readFrame = [&](uint32_t& before, uint32_t& frame)
	{
		uint32_t step;
		if (!reader.readVarU32(step) || step > UINT32_MAX - before)
			return false;
		frame = before = before + step;
		return true;
	};

	if (!reader.readVarU32(result.endFrame) || !reader.readVarU32(count) || count > MAX_MATCH_RECORD_SAMPLES)
		return false;
	result.sampleFrames.resize(count);
	uint32_t before = 0;
	for (size_t i = 0; i < result.sampleFrames.size(); ++i)
	{
		if (!readFrame(before, result.sampleFrames[i]))
			return false;
	}
	if (!reader.readVarU32(count) || count > MAX_MATCH_RECORD_PLAYERS)
		return false;
	result.players.resize(count);
	for (size_t p = 0; p < result.players.size(); ++p)
	{
		MatchRecordPlayer& player = result.players[p];
		if (!reader.readVarU32(player.index) || player.index >= MAX_MATCH_RECORD_PLAYERS)
			return false;
		player.values.resize(result.sampleFrames.size() * MATCH_RECORD_SERIES);
		for (size_t s = 0; s < MATCH_RECORD_SERIES; ++s)
		{
			int64_t value = 0;
			for (size_t i = 0; i < result.sampleFrames.size(); ++i)
			{
				int64_t step;
				if (!reader.readVarS64(step) || step > UINT32_MAX || step < -static_cast<int64_t>(UINT32_MAX))
					return false;
				value += step;
				if (value > INT32_MAX || value < INT32_MIN)
					return false;
				player.values[i * MATCH_RECORD_SERIES + s] = static_cast<int32_t>(value);
			}
		}
		if (!reader.readVarU32(count) || count > MAX_MATCH_RECORD_BUILDS)
			return false;
		player.builds.resize(count);
		before = 0;
		for (size_t i = 0; i < player.builds.size(); ++i)
		{
			if (!readFrame(before, player.builds[i].frame) || !readName(player.builds[i].thing))
				return false;
		}
	}
	if (!reader.readVarU32(count) || count > MAX_MATCH_RECORD_EVENTS)
		return false;
	result.events.resize(count);
	before = 0;
	for (size_t i = 0; i < result.events.size(); ++i)
	{
		MatchRecordEvent& event = result.events[i];
		if (!readFrame(before, event.frame) || !reader.readVarU32(event.player) || event.player >= MAX_MATCH_RECORD_PLAYERS
			|| !reader.readU8(event.type) || event.type >= MATCH_RECORD_EVENT_TYPES || !readName(event.thing) || !readName(event.power)
			|| !reader.readVarU32(event.rank))
			return false;
	}
	out = result;
	return true;
}

/// Puts the parts of a record together, which come one after the other. The first part starts afresh.
class MatchRecordParts
{
public:
	/// True once the last part came and the record is whole.
	bool add(uint32_t part, uint32_t parts, const uint8_t* data, size_t size, MatchRecord& out)
	{
		if (part == 0)
		{
			m_bytes.clear();
			m_next = 0;
			m_parts = parts;
		}
		if (part != m_next || parts != m_parts || parts > MAX_MATCH_RECORD_PARTS || part >= parts)
		{
			m_next = UINT32_MAX;
			return false;
		}
		m_bytes.insert(m_bytes.end(), data, data + size);
		++m_next;
		if (m_next != m_parts)
			return false;
		ByteReader reader(m_bytes.data(), m_bytes.size());
		return readMatchRecord(reader, out) && reader.isAtEnd();
	}

private:
	std::vector<uint8_t> m_bytes;
	uint32_t m_next = 0;
	uint32_t m_parts = 0;
};

} // namespace NetAuthority
