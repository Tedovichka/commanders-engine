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

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/SpectatorHud.h"

#include <algorithm>
#include <climits>

Bool SpectatorColumnAddsUp(Int column)
{
	return column != SPECTATOR_COLUMN_NAME && column != SPECTATOR_COLUMN_RANK && column >= 0 && column < SPECTATOR_COLUMN_COUNT;
}

namespace
{
	/// The teams in the order of their numbers, the players without a team after them.
	Int teamOrder(Int team) { return team >= 0 ? team : INT_MAX; }

	struct RowOrder
	{
		Int column;
		Bool reversed;

		bool operator()(const SpectatorRow& a, const SpectatorRow& b) const
		{
			if (teamOrder(a.team) != teamOrder(b.team))
				return teamOrder(a.team) < teamOrder(b.team);
			if (column == SPECTATOR_COLUMN_NAME)
			{
				if (a.nameOrder != b.nameOrder)
					return reversed ? a.nameOrder > b.nameOrder : a.nameOrder < b.nameOrder;
			}
			else
			{
				const Int x = a.values[column];
				const Int y = b.values[column];
				// What is not known yet goes last, whichever way the column sorts.
				if ((x < 0) != (y < 0))
					return y < 0;
				if (x != y)
					return reversed ? x < y : x > y;
			}
			return a.slot < b.slot;
		}
	};

	struct TimerOrder
	{
		bool operator()(const SuperweaponTimerEntry& a, const SuperweaponTimerEntry& b) const
		{
			if (a.ready != b.ready)
				return a.ready;
			if (a.seconds != b.seconds)
				return a.seconds < b.seconds;
			return a.order < b.order;
		}
	};
}

void ArrangeSpectatorRows(std::vector<SpectatorRow>& rows, Int column, Bool reversed, std::vector<SpectatorGroup>& groups)
{
	if (column < 0 || column >= SPECTATOR_COLUMN_COUNT)
		column = SPECTATOR_COLUMN_SCORE;
	RowOrder order;
	order.column = column;
	order.reversed = reversed;
	std::stable_sort(rows.begin(), rows.end(), order);

	groups.clear();
	for (size_t i = 0; i < rows.size(); ++i)
	{
		if (groups.empty() || groups.back().team != rows[i].team)
		{
			SpectatorGroup group;
			group.team = rows[i].team;
			group.first = i;
			group.count = 0;
			for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
				group.totals[c] = -1;
			groups.push_back(group);
		}
		SpectatorGroup& group = groups.back();
		++group.count;
		for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
		{
			if (!SpectatorColumnAddsUp(c) || rows[i].values[c] < 0)
				continue;
			group.totals[c] = (group.totals[c] < 0 ? 0 : group.totals[c]) + rows[i].values[c];
		}
	}
}

Int NextSpectatorRow(const std::vector<SpectatorRow>& rows, Int currentKey, Int step)
{
	if (rows.empty())
		return -1;
	const Int count = static_cast<Int>(rows.size());
	for (Int i = 0; i < count; ++i)
	{
		if (rows[i].key == currentKey)
			return rows[((i + (step < 0 ? -1 : 1)) % count + count) % count].key;
	}
	return step < 0 ? rows.back().key : rows.front().key;
}

void SortSuperweaponTimers(std::vector<SuperweaponTimerEntry>& entries)
{
	std::stable_sort(entries.begin(), entries.end(), TimerOrder());
}

Int SpectatorTableLinesShown(Int textSize)
{
	if (textSize <= 0)
		return 0;
	if (textSize <= 8)
		return 7;
	if (textSize <= 10)
		return 6;
	if (textSize <= 12)
		return 5;
	return 4;
}

void SpectatorTableLines(const std::vector<SpectatorGroup>& groups, Bool teamLines, std::vector<SpectatorLine>& lines)
{
	lines.clear();
	for (size_t g = 0; g < groups.size(); ++g)
	{
		SpectatorLine line;
		line.group = static_cast<Int>(g);
		if (teamLines)
		{
			line.row = -1;
			lines.push_back(line);
		}
		for (size_t r = groups[g].first; r < groups[g].first + groups[g].count; ++r)
		{
			line.row = static_cast<Int>(r);
			lines.push_back(line);
		}
	}
}

Int ClampScroll(Int scroll, Int total, Int shown)
{
	const Int last = total - shown;
	if (last <= 0 || scroll <= 0)
		return 0;
	return scroll > last ? last : scroll;
}

Int ScrollToLine(Int scroll, Int line, Int total, Int shown)
{
	if (shown <= 0)
		return 0;
	if (line >= 0 && line < total)
	{
		if (line < scroll)
			scroll = line;
		else if (line >= scroll + shown)
			scroll = line - shown + 1;
	}
	return ClampScroll(scroll, total, shown);
}

void ScrollThumb(Int trackTop, Int trackHeight, Int total, Int shown, Int scroll, Int minHeight, Int& thumbTop, Int& thumbHeight)
{
	thumbTop = trackTop;
	thumbHeight = trackHeight;
	const Int last = total - shown;
	if (last <= 0 || shown <= 0 || trackHeight <= 0)
		return;
	thumbHeight = trackHeight * shown / total;
	if (thumbHeight < minHeight)
		thumbHeight = minHeight < trackHeight ? minHeight : trackHeight;
	const Int travel = trackHeight - thumbHeight;
	thumbTop = trackTop + (travel * ClampScroll(scroll, total, shown) * 2 + last) / (last * 2);
}

Int ScrollFromThumb(Int trackTop, Int trackHeight, Int total, Int shown, Int thumbTop, Int thumbHeight)
{
	const Int last = total - shown;
	const Int travel = trackHeight - thumbHeight;
	if (last <= 0 || travel <= 0)
		return 0;
	const Int offset = thumbTop - trackTop;
	if (offset <= 0)
		return 0;
	return ClampScroll((offset * last * 2 + travel) / (travel * 2), total, shown);
}
