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

// What a player explored of the map, from the server to his client (ExploredRows.h): the rows come back as they went, broken
// ones are refused, and the client's shroud ends as the server's, whatever its own units look at.

#include <gtest/gtest.h>

#include "ExploredRows.h"

using namespace NetAuthority;

namespace
{

/// The shroud of one player as PartitionCell keeps it: 1 is the shroud, 0 the fog, below 0 how many look at the cell.
class ShroudModel
{
public:
	explicit ShroudModel(size_t cells) : m_level(cells, 1) {}

	void look(size_t cell) { m_level[cell] = m_level[cell] == 1 ? -1 : m_level[cell] - 1; }
	void unlook(size_t cell) { ++m_level[cell]; }

	void explore(size_t cell)
	{
		if (m_level[cell] == 1)
			m_level[cell] = 0;
	}
	void show(size_t cell) { look(cell); }
	void hide(size_t cell) { unlook(cell); }
	void cover(size_t cell)
	{
		if (m_level[cell] == 0)
			m_level[cell] = 1;
	}

	bool isExplored(size_t cell) const { return !shrouded(cell); }
	bool shrouded(size_t cell) const { return m_level[cell] == 1; }
	bool fogged(size_t cell) const { return m_level[cell] == 0; }
	bool clear(size_t cell) const { return m_level[cell] < 0; }

private:
	std::vector<int> m_level;
};

ExploredRows rowsOf(uint32_t width, uint32_t firstRow, const std::vector<uint8_t>& cells)
{
	ExploredRows rows;
	rows.boundary = 3;
	rows.width = width;
	rows.firstRow = firstRow;
	rows.cells = cells;
	return rows;
}

std::vector<uint8_t> written(const ExploredRows& rows)
{
	ByteWriter writer;
	writeExploredRows(writer, rows);
	return writer.getBytes();
}

bool readBack(const std::vector<uint8_t>& bytes, ExploredRows& out)
{
	ByteReader reader(bytes.data(), bytes.size());
	return readExploredRows(reader, out) && reader.isAtEnd();
}

} // namespace

TEST(NetAuthorityExplored, RowsComeBackAsTheyWent)
{
	const ExploredRows rows = rowsOf(5, 7, { 0, 0, 1, 1, 1, 2, 2, 0, 1, 0 });
	ExploredRows read;
	ASSERT_TRUE(readBack(written(rows), read));
	EXPECT_EQ(read.boundary, 3u);
	EXPECT_EQ(read.width, 5u);
	EXPECT_EQ(read.firstRow, 7u);
	EXPECT_EQ(read.cells, rows.cells);
}

TEST(NetAuthorityExplored, TheWorstRowsFitIntoAnEvent)
{
	std::vector<uint8_t> cells(MAX_EXPLORED_CELLS);
	for (size_t i = 0; i < cells.size(); ++i)
		cells[i] = static_cast<uint8_t>(i & 1);
	ExploredRows rows = rowsOf(static_cast<uint32_t>(cells.size() / 4), 100000, cells);
	rows.boundary = 1000;
	const std::vector<uint8_t> bytes = written(rows);
	EXPECT_LT(bytes.size(), 4096u);
	ExploredRows read;
	ASSERT_TRUE(readBack(bytes, read));
	EXPECT_EQ(read.cells, cells);
	// Rows of one kind take a few bytes.
	EXPECT_LT(written(rowsOf(200, 0, std::vector<uint8_t>(MAX_EXPLORED_CELLS, 1))).size(), 12u);
}

TEST(NetAuthorityExplored, BrokenRowsAreRefused)
{
	const std::vector<uint8_t> bytes = written(rowsOf(4, 0, { 1, 1, 0, 0, 2, 2, 2, 2 }));
	ExploredRows read = rowsOf(9, 9, { 1 });
	for (size_t size = 0; size < bytes.size(); ++size)
		EXPECT_FALSE(readBack(std::vector<uint8_t>(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size)), read)) << size;
	std::vector<uint8_t> longer = bytes;
	longer.push_back(0);
	EXPECT_FALSE(readBack(longer, read));

	const auto raw = [](const std::vector<uint64_t>& values)
	{
		ByteWriter writer;
		for (uint64_t value : values)
			writer.writeVarU64(value);
		return writer.getBytes();
	};
	EXPECT_FALSE(readBack(raw({ 0, 0, 0, 4, 4 << 2 }), read));                       // rows of no cells
	EXPECT_FALSE(readBack(raw({ 0, 4, 0, 6, 6 << 2 }), read));                       // half a row
	EXPECT_FALSE(readBack(raw({ 0, 4, 0, 4, 5 << 2 }), read));                       // a run past the end
	EXPECT_FALSE(readBack(raw({ 0, 4, 0, 4, 0 }), read));                            // an empty run
	EXPECT_FALSE(readBack(raw({ 0, 4, 0, 4, (4 << 2) | 3 }), read));                 // no such cell
	EXPECT_FALSE(readBack(raw({ 0, 1, 0, MAX_EXPLORED_CELLS + 1, (MAX_EXPLORED_CELLS + 1) << 2 }), read)); // too many
	EXPECT_TRUE(readBack(raw({ 0, 4, 0, 4, 4 << 2 }), read));
}

TEST(NetAuthorityExplored, APlayerWhoComesBackSeesWhatHeExplored)
{
	ShroudModel shroud(12);
	std::vector<uint8_t> known(12, EXPLORED_CELL_NOT);
	// His unit looks at one of the cells: it stays clear, and fogged once the unit is gone.
	shroud.look(5);
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 1, { 1, 1, 0, 0, 1, 0, 0, 0 })), 3u);
	EXPECT_TRUE(shroud.shrouded(0));
	EXPECT_TRUE(shroud.fogged(4));
	EXPECT_TRUE(shroud.clear(5));
	EXPECT_TRUE(shroud.shrouded(6));
	EXPECT_TRUE(shroud.fogged(8));
	shroud.unlook(5);
	EXPECT_TRUE(shroud.fogged(5));
	// The same rows again, as after a new connection, change nothing.
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 1, { 1, 1, 0, 0, 1, 0, 0, 0 })), 0u);
}

TEST(NetAuthorityExplored, TheMapAScriptShowsStaysClearUntilTheScriptHidesIt)
{
	ShroudModel shroud(4);
	std::vector<uint8_t> known(4, EXPLORED_CELL_NOT);
	applyExploredRows(shroud, known, rowsOf(4, 0, { 2, 2, 2, 2 }));
	shroud.look(1);
	shroud.unlook(1);
	for (size_t cell = 0; cell < 4; ++cell)
		EXPECT_TRUE(shroud.clear(cell)) << cell;
	applyExploredRows(shroud, known, rowsOf(4, 0, { 1, 1, 0, 2 }));
	EXPECT_TRUE(shroud.fogged(0));
	EXPECT_TRUE(shroud.fogged(1));
	EXPECT_TRUE(shroud.shrouded(2));
	EXPECT_TRUE(shroud.clear(3));
}

TEST(NetAuthorityExplored, TheShroudThatAScriptPutsBackLeavesWhatAUnitLooksAt)
{
	ShroudModel shroud(3);
	std::vector<uint8_t> known(3, EXPLORED_CELL_NOT);
	applyExploredRows(shroud, known, rowsOf(3, 0, { 1, 1, 0 }));
	shroud.look(1);
	// The unit of the client saw a cell more than the server's, by the way it moves between the snapshots: it stays.
	shroud.look(2);
	shroud.unlook(2);
	applyExploredRows(shroud, known, rowsOf(3, 0, { 0, 0, 0 }));
	EXPECT_TRUE(shroud.shrouded(0));
	EXPECT_TRUE(shroud.clear(1));
	EXPECT_TRUE(shroud.fogged(2));
}

TEST(NetAuthorityExplored, AMapThatTheStartOfTheClientExploredGoesBackIntoTheShroud)
{
	// The client that joins again starts the game anew, which explores the map; the scripts of the server's shrouded it since.
	ShroudModel shroud(4);
	for (size_t cell = 0; cell < 4; ++cell)
		shroud.explore(cell);
	shroud.look(2);
	std::vector<uint8_t> known;
	startExplored(shroud, 4, known);
	EXPECT_EQ(known, std::vector<uint8_t>(4, EXPLORED_CELL_SEEN));
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 0, { 0, 1, 1, 0 })), 2u);
	EXPECT_TRUE(shroud.shrouded(0));
	EXPECT_TRUE(shroud.fogged(1));
	EXPECT_TRUE(shroud.clear(2));
	EXPECT_TRUE(shroud.shrouded(3));
}

TEST(NetAuthorityExplored, RowsOffTheMapChangeNothing)
{
	ShroudModel shroud(8);
	std::vector<uint8_t> known(8, EXPLORED_CELL_NOT);
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 2, { 1, 1, 1, 1 })), 0u);
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 1, std::vector<uint8_t>(8, 1))), 0u);
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 0xffffffffu, { 1, 1, 1, 1 })), 0u);
	for (size_t cell = 0; cell < 8; ++cell)
		EXPECT_TRUE(shroud.shrouded(cell)) << cell;
	EXPECT_EQ(applyExploredRows(shroud, known, rowsOf(4, 1, { 1, 1, 1, 1 })), 4u);
}
