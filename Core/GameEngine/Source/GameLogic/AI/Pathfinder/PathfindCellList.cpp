/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

#include "PreRTS.h"
#include "GameLogic/Pathfinder/PathfindCell.h"
#include "GameLogic/Pathfinder/PathfindCellList.h"

Bool PathfindCellList::canReverseSort(PathfindCell& currentCell) const
{
	if (m_head && m_tail)
		return m_head->getTotalCostDifference(currentCell) > m_tail->getTotalCostDifference(currentCell);

	return false;
}

#if !RETAIL_COMPATIBLE_PATHFINDING
#include "GameLogic/Pathfinder/PathfindCellInfo.h"

namespace
{
inline Int highestBit(UnsignedInt value)
{
#if defined(__GNUC__) || defined(__clang__)
	return 31 - __builtin_clz(value);
#else
	Int bit = 31;
	while ((value & (1u << bit)) == 0)
		--bit;
	return bit;
#endif
}

/// The bits of a word up to and including this one.
inline UnsignedInt bitsUpTo(Int bit)
{
	return bit == 31 ? 0xffffffffu : (2u << bit) - 1u;
}
}

PathfindOpenListIndex::PathfindOpenListIndex()
{
	for (Int i = 0; i < WORDS; ++i)
		m_bits[i] = 0;
	for (Int i = 0; i < SUMMARY_WORDS; ++i)
		m_summary[i] = 0;
	for (Int i = 0; i < TOP_WORDS; ++i)
		m_top[i] = 0;
}

PathfindCellInfo* PathfindOpenListIndex::findLastNotAbove(UnsignedShort cost) const
{
	// The highest cost with cells that is not above this one: first in its own word of bits, then
	// in the words below it that the summary marks, then in the summary words below that the top marks.
	const Int word = cost >> 5;
	UnsignedInt bits = m_bits[word] & bitsUpTo(cost & 31);
	if (bits != 0)
		return m_last[(word << 5) + highestBit(bits)];

	const Int summaryWord = word >> 5;
	UnsignedInt summary = (word & 31) == 0 ? 0 : m_summary[summaryWord] & bitsUpTo((word & 31) - 1);
	Int found = -1;
	if (summary != 0)
		found = (summaryWord << 5) + highestBit(summary);
	else
	{
		for (Int topWord = summaryWord >> 5; topWord >= 0 && found < 0; --topWord)
		{
			const Int below = topWord == (summaryWord >> 5) ? (summaryWord & 31) - 1 : 31;
			const UnsignedInt top = below < 0 ? 0 : m_top[topWord] & bitsUpTo(below);
			if (top != 0)
			{
				const Int summaryFound = (topWord << 5) + highestBit(top);
				found = (summaryFound << 5) + highestBit(m_summary[summaryFound]);
			}
		}
	}
	if (found < 0)
		return nullptr;
	return m_last[(found << 5) + highestBit(m_bits[found])];
}

void PathfindOpenListIndex::add(PathfindCellInfo* info, UnsignedShort cost)
{
	m_last[cost] = info;
	const Int word = cost >> 5;
	m_bits[word] |= 1u << (cost & 31);
	m_summary[word >> 5] |= 1u << (word & 31);
	m_top[word >> 10] |= 1u << ((word >> 5) & 31);
}

void PathfindOpenListIndex::remove(PathfindCellInfo* info, UnsignedShort cost)
{
	if (m_last[cost] != info)
		return; // A cell of the same cost after it stays the last
	PathfindCellInfo* previous = info->m_prevOpen;
	if (previous != nullptr && previous->m_openCost == cost)
	{
		m_last[cost] = previous;
		return;
	}
	m_last[cost] = nullptr;
	const Int word = cost >> 5;
	m_bits[word] &= ~(1u << (cost & 31));
	if (m_bits[word] != 0)
		return;
	m_summary[word >> 5] &= ~(1u << (word & 31));
	if (m_summary[word >> 5] != 0)
		return;
	m_top[word >> 10] &= ~(1u << ((word >> 5) & 31));
}

void PathfindOpenListIndex::clear()
{
	for (Int topWord = 0; topWord < TOP_WORDS; ++topWord)
	{
		for (UnsignedInt top = m_top[topWord]; top != 0; top &= top - 1)
		{
			const Int summaryWord = (topWord << 5) + highestBit(top & (~top + 1));
			for (UnsignedInt summary = m_summary[summaryWord]; summary != 0; summary &= summary - 1)
				m_bits[(summaryWord << 5) + highestBit(summary & (~summary + 1))] = 0;
			m_summary[summaryWord] = 0;
		}
		m_top[topWord] = 0;
	}
}

PathfindCellList::~PathfindCellList()
{
	delete m_index;
}

void PathfindCellList::useIndex()
{
	if (m_index == nullptr)
		m_index = new PathfindOpenListIndex;
}
#endif
