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

// The record of a match for the score screen (MatchRecord.h): it comes back as it went, whole or in the parts of its events,
// broken ones are refused, and a long match keeps its shape with half of its samples.

#include <gtest/gtest.h>

#include "MatchRecord.h"

using namespace NetAuthority;

namespace
{

MatchRecord makeRecord(size_t samples, size_t players)
{
	MatchRecord record;
	record.endFrame = static_cast<uint32_t>(samples * 150 + 7);
	for (size_t i = 0; i < samples; ++i)
		record.sampleFrames.push_back(static_cast<uint32_t>(i * 150));
	for (size_t p = 0; p < players; ++p)
	{
		MatchRecordPlayer player;
		player.index = static_cast<uint32_t>(p + 2);
		for (size_t i = 0; i < samples; ++i)
			for (size_t s = 0; s < MATCH_RECORD_SERIES; ++s)
				player.values.push_back(static_cast<int32_t>((i * 7919 * (s + 1) + p * 31) % 200000) - 50000);
		for (size_t b = 0; b < 20; ++b)
		{
			MatchRecordBuild build;
			build.frame = static_cast<uint32_t>(b * 40);
			build.thing = "Thing" + std::to_string((b + p) % 9);
			player.builds.push_back(build);
		}
		record.players.push_back(player);
	}
	for (size_t e = 0; e < 12; ++e)
	{
		MatchRecordEvent event;
		event.frame = static_cast<uint32_t>(e * 400);
		event.player = 2;
		event.type = static_cast<uint8_t>(e % MATCH_RECORD_EVENT_TYPES);
		event.thing = e % 2 != 0 ? "Thing1" : "";
		event.power = e % 3 != 0 ? "SuperweaponNeutronMissile" : "";
		event.rank = static_cast<uint32_t>(e);
		record.events.push_back(event);
	}
	return record;
}

void expectSame(const MatchRecord& a, const MatchRecord& b)
{
	EXPECT_EQ(a.endFrame, b.endFrame);
	EXPECT_EQ(a.sampleFrames, b.sampleFrames);
	ASSERT_EQ(a.players.size(), b.players.size());
	for (size_t p = 0; p < a.players.size(); ++p)
	{
		EXPECT_EQ(a.players[p].index, b.players[p].index);
		EXPECT_EQ(a.players[p].values, b.players[p].values);
		ASSERT_EQ(a.players[p].builds.size(), b.players[p].builds.size());
		for (size_t i = 0; i < a.players[p].builds.size(); ++i)
		{
			EXPECT_EQ(a.players[p].builds[i].frame, b.players[p].builds[i].frame);
			EXPECT_EQ(a.players[p].builds[i].thing, b.players[p].builds[i].thing);
		}
	}
	ASSERT_EQ(a.events.size(), b.events.size());
	for (size_t i = 0; i < a.events.size(); ++i)
	{
		EXPECT_EQ(a.events[i].frame, b.events[i].frame);
		EXPECT_EQ(a.events[i].player, b.events[i].player);
		EXPECT_EQ(a.events[i].type, b.events[i].type);
		EXPECT_EQ(a.events[i].thing, b.events[i].thing);
		EXPECT_EQ(a.events[i].power, b.events[i].power);
		EXPECT_EQ(a.events[i].rank, b.events[i].rank);
	}
}

std::vector<uint8_t> bytesOf(const MatchRecord& record)
{
	ByteWriter writer;
	writeMatchRecord(writer, record);
	return writer.getBytes();
}

} // namespace

TEST(MatchRecord, ComesBackAsItWent)
{
	const MatchRecord records[] = { MatchRecord(), makeRecord(1, 2), makeRecord(MAX_MATCH_RECORD_SAMPLES, 8) };
	for (const MatchRecord& record : records)
	{
		const std::vector<uint8_t> bytes = bytesOf(record);
		ByteReader reader(bytes.data(), bytes.size());
		MatchRecord back;
		ASSERT_TRUE(readMatchRecord(reader, back));
		EXPECT_TRUE(reader.isAtEnd());
		expectSame(record, back);
	}
}

TEST(MatchRecord, RefusesWhatIsCutShort)
{
	const std::vector<uint8_t> bytes = bytesOf(makeRecord(5, 2));
	for (size_t size = 0; size < bytes.size(); ++size)
	{
		ByteReader reader(bytes.data(), size);
		MatchRecord back;
		EXPECT_FALSE(readMatchRecord(reader, back)) << size;
	}
}

TEST(MatchRecord, SurvivesBrokenBytes)
{
	const std::vector<uint8_t> good = bytesOf(makeRecord(6, 3));
	for (size_t at = 0; at < good.size(); ++at)
	{
		std::vector<uint8_t> bytes = good;
		bytes[at] ^= 0xFF;
		ByteReader reader(bytes.data(), bytes.size());
		MatchRecord back;
		readMatchRecord(reader, back);
	}
}

TEST(MatchRecord, PartsMakeTheWhole)
{
	const MatchRecord record = makeRecord(200, 6);
	const std::vector<uint8_t> bytes = bytesOf(record);
	const size_t size = 1000;
	const uint32_t count = static_cast<uint32_t>((bytes.size() + size - 1) / size);
	MatchRecordParts parts;
	MatchRecord back;
	const auto add = [&](uint32_t part)
	{
		const size_t start = part * size;
		return parts.add(part, count, bytes.data() + start, bytes.size() - start < size ? bytes.size() - start : size, back);
	};
	// The server stopped in the middle, as the queue of the client was full, and starts anew.
	EXPECT_FALSE(add(0));
	EXPECT_FALSE(add(1));
	for (uint32_t part = 0; part + 1 < count; ++part)
		EXPECT_FALSE(add(part));
	EXPECT_TRUE(add(count - 1));
	expectSame(record, back);
	// One of them is missing.
	EXPECT_FALSE(add(0));
	for (uint32_t part = 2; part < count; ++part)
		EXPECT_FALSE(add(part));
}

TEST(MatchRecord, ThinningKeepsEveryOtherSample)
{
	for (size_t samples : { size_t(MAX_MATCH_RECORD_SAMPLES), size_t(7) })
	{
		const MatchRecord whole = makeRecord(samples, 2);
		MatchRecord record = whole;
		thinMatchRecord(record);
		ASSERT_EQ((samples + 1) / 2, record.sampleFrames.size());
		for (size_t i = 0; i < record.sampleFrames.size(); ++i)
		{
			EXPECT_EQ(whole.sampleFrames[i * 2], record.sampleFrames[i]);
			for (size_t s = 0; s < MATCH_RECORD_SERIES; ++s)
				EXPECT_EQ(whole.players[1].values[i * 2 * MATCH_RECORD_SERIES + s], record.players[1].values[i * MATCH_RECORD_SERIES + s]);
		}
	}
}
