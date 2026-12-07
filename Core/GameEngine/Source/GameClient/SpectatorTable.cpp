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

// TheSuperHackers @feature tedovichka 07/11/2026 The table of the players of a spectator in the observer's panel of the
// control bar (GameClient/SpectatorTable.h).

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/SpectatorTable.h"

#include "Common/GlobalData.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/Color.h"
#include "GameClient/CommandersText.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameFont.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Mouse.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/NetworkDefs.h"
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/NetAuthorityEngine.h"
#endif

#include <algorithm>
#include <climits>

namespace
{
	const char *const TABLE_FONT = "Tahoma";
	const Bool TABLE_FONT_BOLD = TRUE;
	const Int SMALLEST_FONT = 6;
	const Int LARGEST_FONT = 72;

	const Color GOLD = GameMakeColor(255, 210, 74, 255);
	const Color LABEL = GameMakeColor(150, 152, 156, 255);
	const Color VALUE = GameMakeColor(240, 240, 240, 255);
	const Color DROP = GameMakeColor(0, 0, 0, 255);
	const Color PANEL = GameMakeColor(9, 13, 19, 235);
	const Color PANEL_EDGE = GameMakeColor(46, 58, 72, 255);
	const Color TEAM_BAND = GameMakeColor(32, 38, 46, 255);
	const Color WATCHED_BAND = GameMakeColor(64, 54, 18, 255);
	const Color HOVER_BAND = GameMakeColor(40, 46, 56, 255);
	const Color HEADER_RULE = GameMakeColor(60, 70, 82, 255);
	const Color TRACK = GameMakeColor(36, 42, 52, 255);
	const Color THUMB = GameMakeColor(140, 150, 165, 255);
	const Color BUTTON = GameMakeColor(22, 28, 38, 255);
	const Color BUTTON_HOVER = GameMakeColor(34, 42, 56, 255);
	const Color BUTTON_EDGE = GameMakeColor(70, 82, 98, 255);
	const Color ARROW = GameMakeColor(200, 205, 212, 255);
	const Color ARROW_OFF = GameMakeColor(80, 86, 96, 255);
	const Color BACK_FILL = GameMakeColor(12, 16, 26, 255);
	const Color BACK_EDGE = GameMakeColor(40, 110, 255, 255);
	const Color BACK_HOVER = GameMakeColor(186, 255, 12, 255);

	/// How many digits each column is laid out for, so that it keeps its width as the numbers grow: enough for the totals
	/// of a team in a long game. The name and the rank go by their texts.
	const Int REFERENCE_DIGITS[SPECTATOR_COLUMN_COUNT] = { 0, 6, 5, 1, 4, 4, 4, 3, 7, 6 };

	IRegion2D region(Int left, Int top, Int width, Int height)
	{
		IRegion2D r;
		r.lo.x = left;
		r.lo.y = top;
		r.hi.x = left + width;
		r.hi.y = top + height;
		return r;
	}

	Bool inside(const IRegion2D &r, Int x, Int y)
	{
		return x >= r.lo.x && x < r.hi.x && y >= r.lo.y && y < r.hi.y;
	}

	/// A word of the game in one line: the score screen's words of two lines ("Units\nDestroyed") join with a space.
	UnicodeString oneLine(const UnicodeString &word)
	{
		UnicodeString line;
		for (const WideChar *ch = word.str(); *ch; ++ch)
		{
			if (*ch == L'\r')
				continue;
			line.concat(*ch == L'\n' ? L' ' : *ch);
		}
		return line;
	}

	/// The numbers of a player for the table. The client of a spectator of the authoritative server runs the logic of no
	/// player and has them from the server (ReplicatedPlayerStats); a game that runs its own logic, as a replay, has them
	/// itself. FALSE while none came yet.
	Bool spectatorValues(Player *player, Int values[SPECTATOR_COLUMN_COUNT])
	{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		ReplicatedPlayerStats stats;
		if (AuthoritativeClient::isPuppetActive())
		{
			if (!AuthoritativeClient::getPlayerStats(player, stats))
				return FALSE;
		}
		else
		{
			CollectPlayerStats(*player, stats);
		}
		values[SPECTATOR_COLUMN_NAME] = 0;
		values[SPECTATOR_COLUMN_MONEY] = static_cast<Int>(MIN(stats.money, static_cast<UnsignedInt>(INT_MAX)));
		values[SPECTATOR_COLUMN_INCOME] = static_cast<Int>(MIN(stats.moneyPerMinute, static_cast<UnsignedInt>(INT_MAX)));
		values[SPECTATOR_COLUMN_RANK] = MAX(stats.rankLevel, 0);
		values[SPECTATOR_COLUMN_UNITS] = MAX(stats.unitsNow, 0);
		values[SPECTATOR_COLUMN_DESTROYED] = MAX(stats.unitsDestroyed, 0);
		values[SPECTATOR_COLUMN_LOST] = MAX(stats.unitsLost, 0);
		values[SPECTATOR_COLUMN_BUILDINGS] = MAX(stats.buildingsNow, 0);
		values[SPECTATOR_COLUMN_EARNED] = MAX(stats.moneyEarned, 0);
		values[SPECTATOR_COLUMN_SCORE] = MAX(stats.score, 0);
		return TRUE;
#else
		(void)player;
		(void)values;
		return FALSE;
#endif
	}

	/// The text of a number of the table, set only when it changed; a dash for one not known yet.
	void showNumber(DisplayString *string, Int &shown, Int value)
	{
		if (shown == value)
			return;
		shown = value;
		UnicodeString text;
		if (value < 0)
			text = L"-";
		else
			text.format(L"%d", value);
		string->setText(text);
	}

	/// A text that changes only now and then, as a name: set only when it changed.
	void showText(DisplayString *string, const UnicodeString &text)
	{
		if (string->getText().compare(text) != 0)
			string->setText(text);
	}

	/// A triangle pointing up or down, its tip size pixels from its base, drawn from lines of the display.
	void drawArrow(Int centerX, Int centerY, Int size, Bool up, Color color)
	{
		for (Int i = 0; i < size; ++i)
		{
			const Int y = up ? centerY - size / 2 + i : centerY + size / 2 - i;
			TheDisplay->drawFillRect(centerX - i, y, 2 * i + 1, 1, color);
		}
	}

	/// A button of the panel's column: its ground, and its edge brighter under the mouse.
	void drawButton(const IRegion2D &r, Bool hovered)
	{
		const Int width = r.hi.x - r.lo.x;
		const Int height = r.hi.y - r.lo.y;
		TheDisplay->drawFillRect(r.lo.x, r.lo.y, width, height, hovered ? BUTTON_HOVER : BUTTON);
		TheDisplay->drawOpenRect(r.lo.x, r.lo.y, width, height, 1.0f, BUTTON_EDGE);
	}
}

//-------------------------------------------------------------------------------------------------
GameFont *FindFontForHeight(const AsciiString &name, Bool bold, Int maxHeight)
{
	if (TheWindowManager == nullptr)
		return nullptr;
	// A font is about 1.6 times its size high: start there, then step to the largest that fits.
	Int size = MAX(SMALLEST_FONT, maxHeight * 5 / 8);
	GameFont *font = TheWindowManager->winFindFont(name, size, bold);
	if (font == nullptr)
		return nullptr;
	while (font->height > maxHeight && size > SMALLEST_FONT)
	{
		GameFont *smaller = TheWindowManager->winFindFont(name, size - 1, bold);
		if (smaller == nullptr)
			break;
		font = smaller;
		--size;
	}
	while (font->height <= maxHeight && size < LARGEST_FONT)
	{
		GameFont *larger = TheWindowManager->winFindFont(name, size + 1, bold);
		if (larger == nullptr || larger->height > maxHeight || larger->height < font->height)
			break;
		font = larger;
		++size;
	}
	return font;
}

//-------------------------------------------------------------------------------------------------
SpectatorTable::SpectatorTable()
	: m_font(nullptr), m_fontPicked(FALSE), m_fontLineHeight(0), m_fontStepDown(0), m_back(nullptr), m_measure(nullptr),
	  m_sortColumn(SPECTATOR_COLUMN_SCORE), m_sortReversed(FALSE), m_scroll(0), m_teamLines(FALSE), m_shown(FALSE),
	  m_backShown(FALSE), m_trackTop(0), m_trackHeight(0), m_thumbTop(0), m_thumbHeight(0), m_linesTop(0), m_lineHeight(0),
	  m_linesShown(0), m_rowsLeft(0), m_rowsRight(0), m_dragging(FALSE), m_dragOffset(0)
{
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
	{
		m_referenceWidth[c] = 0;
		m_headers[c] = nullptr;
		std::fill(m_cells[c], m_cells[c] + MAX_PLAYER_COUNT, static_cast<DisplayString *>(nullptr));
		std::fill(m_cellValues[c], m_cellValues[c] + MAX_PLAYER_COUNT, INT_MIN);
		std::fill(m_groupCells[c], m_groupCells[c] + GROUP_SLOTS, static_cast<DisplayString *>(nullptr));
		std::fill(m_groupValues[c], m_groupValues[c] + GROUP_SLOTS, INT_MIN);
	}
	std::fill(m_columnLeft, m_columnLeft + SPECTATOR_COLUMN_COUNT + 1, 0);
	m_area = m_header = m_up = m_down = m_backButton = m_track = region(0, 0, 0, 0);
}

//-------------------------------------------------------------------------------------------------
SpectatorTable::~SpectatorTable()
{
	freeStrings();
}

//-------------------------------------------------------------------------------------------------
void SpectatorTable::freeStrings()
{
	if (TheDisplayStringManager == nullptr)
		return;
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
	{
		if (m_headers[c])
			TheDisplayStringManager->freeDisplayString(m_headers[c]);
		m_headers[c] = nullptr;
		for (Int i = 0; i < MAX_PLAYER_COUNT; ++i)
		{
			if (m_cells[c][i])
				TheDisplayStringManager->freeDisplayString(m_cells[c][i]);
			m_cells[c][i] = nullptr;
			m_cellValues[c][i] = INT_MIN;
		}
		for (Int g = 0; g < GROUP_SLOTS; ++g)
		{
			if (m_groupCells[c][g])
				TheDisplayStringManager->freeDisplayString(m_groupCells[c][g]);
			m_groupCells[c][g] = nullptr;
			m_groupValues[c][g] = INT_MIN;
		}
	}
	if (m_back)
		TheDisplayStringManager->freeDisplayString(m_back);
	m_back = nullptr;
	if (m_measure)
		TheDisplayStringManager->freeDisplayString(m_measure);
	m_measure = nullptr;
}

//-------------------------------------------------------------------------------------------------
void SpectatorTable::refresh()
{
	m_fontPicked = FALSE;
	m_fontStepDown = 0;
}

//-------------------------------------------------------------------------------------------------
void SpectatorTable::reset()
{
	m_sortColumn = SPECTATOR_COLUMN_SCORE;
	m_sortReversed = FALSE;
	m_scroll = 0;
	m_dragging = FALSE;
	m_shown = FALSE;
}

//-------------------------------------------------------------------------------------------------
/** A string of the table, made on its first use, in the font of the table. */
//-------------------------------------------------------------------------------------------------
DisplayString *SpectatorTable::stringOf(DisplayString *&slot)
{
	if (slot == nullptr)
	{
		slot = TheDisplayStringManager->newDisplayString();
		slot->setFont(m_font);
	}
	return slot;
}

//-------------------------------------------------------------------------------------------------
/** The font of the table: the largest of its face that fits the pitch of the lines, smaller by the steps it took down to
	* fit the width of the panel. Every string takes it, every value shows again in it. */
//-------------------------------------------------------------------------------------------------
void SpectatorTable::pickFont(Int lineHeight)
{
	m_font = FindFontForHeight(TABLE_FONT, TABLE_FONT_BOLD, MAX(SMALLEST_FONT, lineHeight - m_fontStepDown));
	m_fontLineHeight = lineHeight;
	m_fontPicked = TRUE;
	if (m_font == nullptr)
		return;
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
	{
		if (m_headers[c])
			m_headers[c]->setFont(m_font);
		for (Int i = 0; i < MAX_PLAYER_COUNT; ++i)
		{
			if (m_cells[c][i])
				m_cells[c][i]->setFont(m_font);
			m_cellValues[c][i] = INT_MIN;
		}
		for (Int g = 0; g < GROUP_SLOTS; ++g)
		{
			if (m_groupCells[c][g])
				m_groupCells[c][g]->setFont(m_font);
			m_groupValues[c][g] = INT_MIN;
		}
	}
	if (m_back)
		m_back->setFont(m_font);
	if (m_measure)
		m_measure->setFont(m_font);

	// The words of the game's own score screen where it has them in one line, in its language; short ones of our own for
	// the columns whose words of the game take two lines.
	const UnicodeString words[SPECTATOR_COLUMN_COUNT] =
	{
		oneLine(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Player", L"Player")),
		UnicodeString(L"$"),
		UnicodeString(commandersText(CT_STATS_INCOME)),
		oneLine(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Rank", L"Rank")),
		oneLine(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Units", L"Units")),
		UnicodeString(commandersText(CT_STATS_KILLS)),
		UnicodeString(commandersText(CT_STATS_LOST)),
		oneLine(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Buildings", L"Buildings")),
		UnicodeString(commandersText(CT_STATS_SUPPLIES)),
		oneLine(TheGameText->FETCH_OR_SUBSTITUTE("GUI:Score", L"Score")),
	};
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
		stringOf(m_headers[c])->setText(words[c]);
	stringOf(m_back)->setText(oneLine(TheGameText->FETCH_OR_SUBSTITUTE("GUI:ControlBarBack", L"BACK")));

	// The widths the numbers are laid out for.
	DisplayString *measure = stringOf(m_measure);
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
	{
		m_referenceWidth[c] = 0;
		if (REFERENCE_DIGITS[c] <= 0)
			continue;
		UnicodeString digits;
		for (Int d = 0; d < REFERENCE_DIGITS[c]; ++d)
			digits.concat(L'0');
		measure->setText(digits);
		m_referenceWidth[c] = measure->getWidth();
	}
}

//-------------------------------------------------------------------------------------------------
/** The players of the table, as the game has them, in groups by team and sorted as the table is; and its lines. */
//-------------------------------------------------------------------------------------------------
void SpectatorTable::arrange()
{
	m_rows.clear();
	std::vector<std::pair<UnicodeString, size_t> > names;
	for (Int slotIndex = 0; slotIndex < MAX_SLOTS && ThePlayerList; ++slotIndex)
	{
		Player *player = ThePlayerList->getPlayerFromSlotIndex(slotIndex);
		if (!player || player->isPlayerObserver())
			continue;
		const Int index = player->getPlayerIndex();
		if (index < 0 || index >= MAX_PLAYER_COUNT)
			continue;
		const GameSlot *slot = TheGameInfo ? TheGameInfo->getConstSlot(slotIndex) : nullptr;
		SpectatorRow row;
		row.key = index;
		row.slot = slotIndex;
		row.team = slot ? slot->getTeamNumber() : -1;
		if (row.team < 0 || row.team >= GROUP_SLOTS - 1)
			row.team = -1;
		if (!spectatorValues(player, row.values))
		{
			for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
				row.values[c] = -1;
		}
		names.push_back(std::make_pair(player->getPlayerDisplayName(), m_rows.size()));
		m_rows.push_back(row);
	}
	// The place of each name among the names, for the order by name.
	struct ByName
	{
		bool operator()(const std::pair<UnicodeString, size_t> &a, const std::pair<UnicodeString, size_t> &b) const
		{
			return a.first.compareNoCase(b.first) < 0;
		}
	};
	std::stable_sort(names.begin(), names.end(), ByName());
	for (size_t i = 0; i < names.size(); ++i)
		m_rows[names[i].second].nameOrder = static_cast<Int>(i);
	ArrangeSpectatorRows(m_rows, m_sortColumn, m_sortReversed, m_groups);
	// A game of teams shows each team with its name and totals; one of everybody against everybody its players alone.
	m_teamLines = m_groups.size() > 1 || (m_groups.size() == 1 && m_groups[0].team >= 0);
	SpectatorTableLines(m_groups, m_teamLines, m_lines);
}

//-------------------------------------------------------------------------------------------------
void SpectatorTable::scrollTo(Int scroll)
{
	m_scroll = ClampScroll(scroll, static_cast<Int>(m_lines.size()), SpectatorTableLinesShown(TheGlobalData->m_playerInfoListFontSize));
}

//-------------------------------------------------------------------------------------------------
/** The line of the table at a height of the screen, as the last draw put them; -1 for none. */
//-------------------------------------------------------------------------------------------------
Int SpectatorTable::lineAt(Int y) const
{
	if (m_lineHeight <= 0 || y < m_linesTop || y >= m_linesTop + m_linesShown * m_lineHeight)
		return -1;
	const Int line = m_scroll + (y - m_linesTop) / m_lineHeight;
	return line < static_cast<Int>(m_lines.size()) ? line : -1;
}

//-------------------------------------------------------------------------------------------------
/** The table in the panel: the header of the columns at its top, the lines below it, the scroll bar right of them and the
	* column of the panel's buttons at its right: up, BACK while a player is watched, and down. Its parts scale with the
	* height of the panel; the size of the text in the settings sets how many lines show, and the font fits them. */
//-------------------------------------------------------------------------------------------------
void SpectatorTable::draw(const IRegion2D &panel)
{
	m_shown = FALSE;
	const Int linesShown = SpectatorTableLinesShown(TheGlobalData->m_playerInfoListFontSize);
	const Int panelW = panel.hi.x - panel.lo.x;
	const Int panelH = panel.hi.y - panel.lo.y;
	if (linesShown <= 0 || panelW < 120 || panelH < 40 || TheDisplay == nullptr || TheDisplayStringManager == nullptr)
		return;
	arrange();
	if (m_rows.empty())
		return;

	const Int pad = MAX(2, panelH / 40);
	const Int lineH = MAX(8, (panelH - 2 * pad - 3) / (linesShown + 1));
	if (!m_fontPicked || m_fontLineHeight != lineH)
		pickFont(lineH);
	if (m_font == nullptr)
		return;

	// The column of the panel's buttons.
	const Int margin = MAX(3, panelH / 20);
	const Int buttonW = MAX(24, panelH * 43 / 100);
	const Int buttonsLeft = panel.hi.x - margin - buttonW;
	const Int arrowH = MAX(12, panelH * 18 / 100);
	const Int backH = MAX(14, panelH * 22 / 100);
	m_up = region(buttonsLeft, panel.lo.y + margin, buttonW, arrowH);
	m_down = region(buttonsLeft, panel.hi.y - margin - arrowH, buttonW, arrowH);
	m_backButton = region(buttonsLeft, (panel.lo.y + panel.hi.y - backH) / 2, buttonW, backH);

	// The texts, set only when they change, and the widths of the columns: each as wide as its header and the number it is
	// laid out for, the names up to eight lines' worth.
	Int width[SPECTATOR_COLUMN_COUNT];
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
		width[c] = MAX(stringOf(m_headers[c])->getWidth(), m_referenceWidth[c]);
	const Int nameCap = lineH * 8;
	for (size_t r = 0; r < m_rows.size(); ++r)
	{
		const SpectatorRow &row = m_rows[r];
		Player *player = ThePlayerList->getNthPlayer(row.key);
		if (!player)
			continue;
		DisplayString *name = stringOf(m_cells[SPECTATOR_COLUMN_NAME][row.key]);
		showText(name, player->getPlayerDisplayName());
		width[SPECTATOR_COLUMN_NAME] = MAX(width[SPECTATOR_COLUMN_NAME], MIN(name->getWidth(), nameCap));
		for (Int c = 1; c < SPECTATOR_COLUMN_COUNT; ++c)
		{
			DisplayString *cell = stringOf(m_cells[c][row.key]);
			showNumber(cell, m_cellValues[c][row.key], row.values[c]);
			width[c] = MAX(width[c], cell->getWidth());
		}
	}
	if (m_teamLines)
	{
		for (size_t g = 0; g < m_groups.size(); ++g)
		{
			const Int slot = m_groups[g].team + 1;
			DisplayString *name = stringOf(m_groupCells[SPECTATOR_COLUMN_NAME][slot]);
			UnicodeString title;
			if (m_groups[g].team >= 0)
				title.format(L"%ls %d", TheGameText->FETCH_OR_SUBSTITUTE("GUI:Team", L"Team").str(), m_groups[g].team + 1);
			else
				title = TheGameText->FETCH_OR_SUBSTITUTE("GUI:Players", L"Players");
			showText(name, oneLine(title));
			width[SPECTATOR_COLUMN_NAME] = MAX(width[SPECTATOR_COLUMN_NAME], MIN(name->getWidth(), nameCap));
			for (Int c = 1; c < SPECTATOR_COLUMN_COUNT; ++c)
			{
				if (!SpectatorColumnAddsUp(c))
					continue;
				DisplayString *cell = stringOf(m_groupCells[c][slot]);
				showNumber(cell, m_groupValues[c][slot], m_groups[g].totals[c]);
				width[c] = MAX(width[c], cell->getWidth());
			}
		}
	}

	// The columns take the width left of the scroll bar, their gaps between a quarter of a line and a line. Past that the
	// names give way, down to their header; past them, the font goes down a size from the next draw.
	const Int barW = MAX(3, panelH / 30);
	const Int columnsLeft = panel.lo.x + 2 * pad + 2;
	const Int columnsLimit = buttonsLeft - 3 * margin - barW;
	Int sum = 0;
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
		sum += width[c];
	const Int gaps = SPECTATOR_COLUMN_COUNT - 1;
	Int gap = (columnsLimit - columnsLeft - sum) / gaps;
	gap = MIN(MAX(gap, MAX(3, lineH / 4)), lineH);
	Int over = columnsLeft + sum + gap * gaps - columnsLimit;
	if (over > 0)
	{
		const Int nameMin = MAX(m_headers[SPECTATOR_COLUMN_NAME]->getWidth(), lineH * 3);
		const Int give = MIN(over, MAX(0, width[SPECTATOR_COLUMN_NAME] - nameMin));
		width[SPECTATOR_COLUMN_NAME] -= give;
		over -= give;
		if (over > 0 && lineH - m_fontStepDown > SMALLEST_FONT)
		{
			++m_fontStepDown;
			m_fontPicked = FALSE;
		}
	}
	Int left[SPECTATOR_COLUMN_COUNT];
	Int x = columnsLeft;
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
	{
		left[c] = x;
		x += width[c] + gap;
	}
	const Int columnsRight = x - gap;
	m_rowsLeft = panel.lo.x + pad;
	m_rowsRight = columnsRight + pad + 2;

	const ICoord2D mouse = TheMouse ? TheMouse->getMouseStatus()->pos : ICoord2D();
	const Bool hasMouse = TheMouse != nullptr;
	const Player *watched = TheControlBar ? TheControlBar->getObserverLookAtPlayer() : nullptr;

	// The ground of the panel.
	TheDisplay->drawFillRect(panel.lo.x, panel.lo.y, panelW, panelH, PANEL);
	TheDisplay->drawOpenRect(panel.lo.x, panel.lo.y, panelW, panelH, 1.0f, PANEL_EDGE);

	// The header: the column of the order in gold and underlined; numbers to the right of their columns.
	const Int headerTop = panel.lo.y + pad;
	for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
	{
		DisplayString *header = m_headers[c];
		const Int w = MIN(header->getWidth(), width[c]);
		const Int hx = c == SPECTATOR_COLUMN_NAME ? left[c] : left[c] + width[c] - w;
		const Bool sorted = c == m_sortColumn;
		header->draw(hx, headerTop, sorted ? GOLD : LABEL, DROP);
		if (sorted)
			TheDisplay->drawFillRect(hx, headerTop + lineH - 1, w, MAX(1, lineH / 12), GOLD);
	}
	const Int ruleY = headerTop + lineH + 1;
	TheDisplay->drawFillRect(m_rowsLeft, ruleY, m_rowsRight - m_rowsLeft, 1, HEADER_RULE);
	m_header = region(panel.lo.x, panel.lo.y, m_rowsRight - panel.lo.x, ruleY + 1 - panel.lo.y);
	m_columnLeft[0] = panel.lo.x;
	for (Int c = 1; c < SPECTATOR_COLUMN_COUNT; ++c)
		m_columnLeft[c] = left[c] - gap / 2;
	m_columnLeft[SPECTATOR_COLUMN_COUNT] = m_rowsRight;

	// The lines in view.
	const Int total = static_cast<Int>(m_lines.size());
	m_scroll = ClampScroll(m_scroll, total, linesShown);
	m_linesTop = ruleY + 2;
	m_lineHeight = lineH;
	m_linesShown = MIN(linesShown, total);
	const Int bandW = m_rowsRight - m_rowsLeft;
	for (Int i = 0; i < m_linesShown; ++i)
	{
		const SpectatorLine &line = m_lines[m_scroll + i];
		const Int y = m_linesTop + i * lineH;
		IRegion2D clip = region(left[0], y, width[0], lineH);
		if (line.row < 0)
		{
			const SpectatorGroup &group = m_groups[line.group];
			const Int slot = group.team + 1;
			TheDisplay->drawFillRect(m_rowsLeft, y, bandW, lineH, TEAM_BAND);
			DisplayString *name = m_groupCells[SPECTATOR_COLUMN_NAME][slot];
			if (name)
			{
				name->setClipRegion(&clip);
				name->draw(left[0], y, LABEL, DROP);
			}
			for (Int c = 1; c < SPECTATOR_COLUMN_COUNT; ++c)
			{
				DisplayString *cell = m_groupCells[c][slot];
				if (SpectatorColumnAddsUp(c) && cell)
					cell->draw(left[c] + width[c] - cell->getWidth(), y, LABEL, DROP);
			}
			continue;
		}
		const SpectatorRow &row = m_rows[line.row];
		Player *player = ThePlayerList->getNthPlayer(row.key);
		if (!player)
			continue;
		const Bool hovered = hasMouse && mouse.x >= m_rowsLeft && mouse.x < m_rowsRight && mouse.y >= y && mouse.y < y + lineH;
		if (player == watched)
		{
			TheDisplay->drawFillRect(m_rowsLeft, y, bandW, lineH, WATCHED_BAND);
			TheDisplay->drawOpenRect(m_rowsLeft, y, bandW, lineH, 1.0f, GOLD);
		}
		else if (hovered)
		{
			TheDisplay->drawFillRect(m_rowsLeft, y, bandW, lineH, HOVER_BAND);
		}
		DisplayString *name = m_cells[SPECTATOR_COLUMN_NAME][row.key];
		name->setClipRegion(&clip);
		name->draw(left[0], y, player->getPlayerColor(), DROP);
		for (Int c = 1; c < SPECTATOR_COLUMN_COUNT; ++c)
		{
			DisplayString *cell = m_cells[c][row.key];
			cell->draw(left[c] + width[c] - cell->getWidth(), y, c == SPECTATOR_COLUMN_RANK ? GOLD : VALUE, DROP);
		}
	}

	// The scroll bar, while not all lines fit; a click takes it a little wider than it shows.
	m_trackTop = m_linesTop;
	m_trackHeight = linesShown * lineH;
	if (total > linesShown)
	{
		const Int barLeft = m_rowsRight + 2 * margin;
		TheDisplay->drawFillRect(barLeft, m_trackTop, barW, m_trackHeight, TRACK);
		ScrollThumb(m_trackTop, m_trackHeight, total, linesShown, m_scroll, MAX(6, lineH / 2), m_thumbTop, m_thumbHeight);
		TheDisplay->drawFillRect(barLeft, m_thumbTop, barW, m_thumbHeight, THUMB);
		m_track = region(barLeft - margin, m_trackTop, barW + 2 * margin, m_trackHeight);
	}
	else
	{
		m_track = region(0, 0, 0, 0);
	}

	// The buttons: the arrows dim when there is nothing to scroll that way; BACK while a player is watched.
	const Int arrowSize = MAX(3, MIN(arrowH / 3, buttonW / 4));
	drawButton(m_up, hasMouse && inside(m_up, mouse.x, mouse.y));
	drawArrow((m_up.lo.x + m_up.hi.x) / 2, (m_up.lo.y + m_up.hi.y) / 2, arrowSize, TRUE, m_scroll > 0 ? ARROW : ARROW_OFF);
	drawButton(m_down, hasMouse && inside(m_down, mouse.x, mouse.y));
	drawArrow((m_down.lo.x + m_down.hi.x) / 2, (m_down.lo.y + m_down.hi.y) / 2, arrowSize, FALSE,
		m_scroll < total - linesShown ? ARROW : ARROW_OFF);
	m_backShown = watched != nullptr;
	if (m_backShown)
	{
		const Int w = m_backButton.hi.x - m_backButton.lo.x;
		const Int h = m_backButton.hi.y - m_backButton.lo.y;
		TheDisplay->drawFillRect(m_backButton.lo.x, m_backButton.lo.y, w, h, BACK_FILL);
		TheDisplay->drawOpenRect(m_backButton.lo.x, m_backButton.lo.y, w, h, 2.0f, BACK_EDGE);
		const Bool hovered = hasMouse && inside(m_backButton, mouse.x, mouse.y);
		IRegion2D backClip = region(m_backButton.lo.x + 2, m_backButton.lo.y, w - 4, h);
		m_back->setClipRegion(&backClip);
		m_back->draw(m_backButton.lo.x + MAX(2, (w - m_back->getWidth()) / 2), m_backButton.lo.y + (h - m_font->height) / 2,
			hovered ? BACK_HOVER : VALUE, DROP);
	}

	m_area = panel;
	m_shown = TRUE;
}

//-------------------------------------------------------------------------------------------------
/** The mouse on the panel, by where the last draw put the parts of the table. The wheel scrolls it; a click on an arrow
	* scrolls a line, on the bar a page or drags its thumb, on BACK stops watching, on a column sorts by it (again: the
	* other way round), on a player watches him. Any message of the mouse on the panel is the table's. */
//-------------------------------------------------------------------------------------------------
Bool SpectatorTable::input(UnsignedInt msg, Int x, Int y)
{
	if (!m_shown)
		return FALSE;
	const Int total = static_cast<Int>(m_lines.size());
	const Int linesShown = SpectatorTableLinesShown(TheGlobalData->m_playerInfoListFontSize);
	switch (msg)
	{
		case GWM_WHEEL_UP:
		case GWM_WHEEL_DOWN:
		{
			if (!inside(m_area, x, y))
				return FALSE;
			scrollTo(m_scroll + (msg == GWM_WHEEL_UP ? -1 : 1));
			return TRUE;
		}
		case GWM_LEFT_DOWN:
		{
			if (!inside(m_area, x, y))
				return FALSE;
			m_dragging = FALSE;
			if (inside(m_up, x, y))
			{
				scrollTo(m_scroll - 1);
				return TRUE;
			}
			if (inside(m_down, x, y))
			{
				scrollTo(m_scroll + 1);
				return TRUE;
			}
			if (m_backShown && inside(m_backButton, x, y))
			{
				if (TheControlBar)
					TheControlBar->observePlayer(nullptr);
				return TRUE;
			}
			if (m_track.hi.y > m_track.lo.y && inside(m_track, x, y))
			{
				if (y >= m_thumbTop && y < m_thumbTop + m_thumbHeight)
				{
					m_dragging = TRUE;
					m_dragOffset = y - m_thumbTop;
				}
				else
				{
					scrollTo(m_scroll + (y < m_thumbTop ? -m_linesShown : m_linesShown));
				}
				return TRUE;
			}
			if (inside(m_header, x, y))
			{
				for (Int c = 0; c < SPECTATOR_COLUMN_COUNT; ++c)
				{
					if (x >= m_columnLeft[c] && x < m_columnLeft[c + 1])
					{
						if (m_sortColumn == c)
							m_sortReversed = !m_sortReversed;
						else
						{
							m_sortColumn = c;
							m_sortReversed = FALSE;
						}
						m_scroll = 0;
						break;
					}
				}
				return TRUE;
			}
			const Int line = lineAt(y);
			if (line >= 0 && x >= m_rowsLeft && x < m_rowsRight && m_lines[line].row >= 0)
			{
				Player *player = ThePlayerList->getNthPlayer(m_rows[m_lines[line].row].key);
				if (player && TheControlBar)
					TheControlBar->observePlayer(player);
			}
			return TRUE;
		}
		case GWM_LEFT_DRAG:
		{
			if (m_dragging)
			{
				scrollTo(ScrollFromThumb(m_trackTop, m_trackHeight, total, linesShown, y - m_dragOffset, m_thumbHeight));
				return TRUE;
			}
			return inside(m_area, x, y);
		}
		case GWM_LEFT_UP:
		{
			if (m_dragging)
			{
				m_dragging = FALSE;
				return TRUE;
			}
			return inside(m_area, x, y);
		}
		default:
			return FALSE;
	}
}

//-------------------------------------------------------------------------------------------------
Player *SpectatorTable::nextPlayer(const Player *watched, Int step)
{
	arrange();
	const Int next = NextSpectatorRow(m_rows, watched ? watched->getPlayerIndex() : -1, step);
	return next < 0 || ThePlayerList == nullptr ? nullptr : ThePlayerList->getNthPlayer(next);
}

//-------------------------------------------------------------------------------------------------
void SpectatorTable::showPlayer(const Player *player)
{
	if (player == nullptr)
		return;
	arrange();
	const Int total = static_cast<Int>(m_lines.size());
	for (Int i = 0; i < total; ++i)
	{
		if (m_lines[i].row >= 0 && m_rows[m_lines[i].row].key == player->getPlayerIndex())
		{
			m_scroll = ScrollToLine(m_scroll, i, total, SpectatorTableLinesShown(TheGlobalData->m_playerInfoListFontSize));
			return;
		}
	}
}
