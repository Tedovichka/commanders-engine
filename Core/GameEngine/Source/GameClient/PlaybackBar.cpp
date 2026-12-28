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


// TheSuperHackers @feature tedovichka 22/12/2026 The bar of the playback of a replay, see PlaybackBar.h.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/PlaybackBar.h"

#include "Common/GameCommon.h"
#include "Common/MessageStream.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Player.h"
#include "GameClient/Color.h"
#include "GameClient/CommandersText.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameFont.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/SpectatorTable.h"
#include "GameLogic/GameLogic.h"
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/NetAuthorityEngine.h"
#include "PlaybackControl.h"
#endif

PlaybackBar *ThePlaybackBar = nullptr;

namespace
{
	const char *const BAR_FONT = "Tahoma";
	const Color PANEL = GameMakeColor(12, 14, 18, 200);
	const Color PANEL_EDGE = GameMakeColor(120, 104, 60, 255);
	const Color BUTTON = GameMakeColor(40, 44, 52, 230);
	const Color BUTTON_HOVER = GameMakeColor(70, 76, 88, 240);
	const Color GLYPH = GameMakeColor(235, 225, 190, 255);
	const Color TRACK = GameMakeColor(50, 54, 62, 255);
	const Color PLAYED = GameMakeColor(196, 160, 72, 255);
	const Color TARGET = GameMakeColor(150, 190, 230, 255);
	const Color TEXT = GameMakeColor(235, 230, 215, 255);
	const Color LIGHT = GameMakeColor(255, 240, 200, 90);
	const Color LOST = GameMakeColor(200, 96, 84, 255);
	const Color DROP = GameMakeColor(0, 0, 0, 255);
	/// An order shows at once, and the broadcast's state again once it says the same, or after this.
	const UnsignedInt ORDER_SHOWN_MS = 3000;
	/// A seek that the server says nothing of is over after this, and one that it ended after this without its frame.
	const UnsignedInt SEEK_UNHEARD_MS = 15000;
	const UnsignedInt SEEK_FRAME_LATE_MS = 5000;
	/// The view is at the moment of a seek from a little before it (the end of the replay is a frame short) until it played
	/// on for a while at the fastest.
	const UnsignedInt SEEK_BEFORE_FRAMES = 2;
	const UnsignedInt SEEK_AFTER_FRAMES = 10 * 8 * LOGICFRAMES_PER_SECOND;

	/// m:ss, or h:mm:ss
	UnicodeString timeOf(UnsignedInt frame)
	{
		const UnsignedInt seconds = frame / LOGICFRAMES_PER_SECOND;
		UnicodeString text;
		if (seconds >= 3600)
			text.format(L"%u:%2.2u:%2.2u", seconds / 3600, (seconds / 60) % 60, seconds % 60);
		else
			text.format(L"%u:%2.2u", seconds / 60, seconds % 60);
		return text;
	}

	void drawButton(Int x, Int y, Int w, Int h, Bool hovered)
	{
		TheDisplay->drawFillRect(x, y, w, h, hovered ? BUTTON_HOVER : BUTTON);
		TheDisplay->drawOpenRect(x, y, w, h, 1.0f, PANEL_EDGE);
	}
}

PlaybackBar::PlaybackBar()
	: m_left(0), m_top(0), m_width(0), m_height(0)
	, m_playRight(0), m_speedRight(0), m_timeRight(0)
	, m_trackLeft(0), m_trackRight(0)
	, m_font(nullptr), m_fontHeight(0)
	, m_speedText(nullptr), m_timeText(nullptr), m_hoverText(nullptr)
	, m_resultFont(nullptr), m_resultFontHeight(0)
	, m_mouseX(-1), m_mouseY(-1)
	, m_dragging(FALSE)
	, m_orderPaused(FALSE), m_orderSpeed(1), m_orderedMs(0), m_orderSeek(-1)
	, m_loading(FALSE), m_loadingHeard(FALSE), m_loadingTarget(0), m_loadingFrom(0), m_loadingAt(0), m_loadingMs(0)
	, m_loadingText(nullptr), m_loadingFont(nullptr), m_loadingFontHeight(0)
{
	for (Int i = 0; i < MAX_RESULTS; ++i)
	{
		m_resultNames[i] = nullptr;
		m_resultWords[i] = nullptr;
	}
}

PlaybackBar::~PlaybackBar()
{
	if (TheDisplayStringManager != nullptr)
	{
		if (m_speedText)
			TheDisplayStringManager->freeDisplayString(m_speedText);
		if (m_timeText)
			TheDisplayStringManager->freeDisplayString(m_timeText);
		if (m_hoverText)
			TheDisplayStringManager->freeDisplayString(m_hoverText);
		if (m_loadingText)
			TheDisplayStringManager->freeDisplayString(m_loadingText);
		for (Int i = 0; i < MAX_RESULTS; ++i)
		{
			if (m_resultNames[i])
				TheDisplayStringManager->freeDisplayString(m_resultNames[i]);
			if (m_resultWords[i])
				TheDisplayStringManager->freeDisplayString(m_resultWords[i]);
		}
	}
}

Bool PlaybackBar::shown(Shown &out) const
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (TheGameLogic == nullptr || !TheGameLogic->isInGame() || TheDisplay == nullptr)
		return FALSE;
	ReplicatedPlayback playback;
	if (!AuthoritativeClient::getPlayback(playback))
		return FALSE;
	out.frame = AuthoritativeClient::getViewFrame();
	out.length = std::max(playback.length, out.frame);
	out.speed = playback.speed;
	out.paused = playback.paused;
	out.ended = playback.ended;
	out.seeking = playback.seeking;
	out.canGoBack = playback.canGoBack;
	// The last order, until the broadcast says the same.
	if (m_orderedMs != 0 && timeGetTime() - m_orderedMs < ORDER_SHOWN_MS)
	{
		out.paused = m_orderPaused;
		out.speed = m_orderSpeed;
	}
	out.viewFrame = out.frame;
	out.seekAt = playback.seeking ? playback.seekAt : 0;
	if (playback.seeking)
		out.frame = playback.seekFrame;
	else if (m_loading)
		out.frame = m_loadingTarget;
	return TRUE;
#else
	(void)out;
	return FALSE;
#endif
}

void PlaybackBar::layout()
{
	const Int screenW = TheDisplay->getWidth();
	const Int screenH = TheDisplay->getHeight();
	m_height = std::max(18, screenH / 30);
	m_width = std::min(screenW - 2 * m_height, std::max(screenW * 3 / 5, 24 * m_height));
	m_left = (screenW - m_width) / 2;
	// Just above the control bar, or at the bottom of the screen without it.
	Int bottom = screenH;
	if (TheWindowManager != nullptr)
	{
		GameWindow *bar = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:ControlBarParent"));
		if (bar != nullptr && !bar->winIsHidden())
		{
			Int x, y;
			bar->winGetScreenPosition(&x, &y);
			if (y > screenH / 3 && y < screenH)
				bottom = y;
		}
	}
	m_top = bottom - m_height - m_height / 4;
	if (m_font == nullptr || m_fontHeight != m_height)
	{
		m_font = FindFontForHeight(BAR_FONT, TRUE, std::max(8, m_height - 6));
		m_fontHeight = m_height;
		if (m_speedText)
			m_speedText->setFont(m_font);
		if (m_timeText)
			m_timeText->setFont(m_font);
		if (m_hoverText)
			m_hoverText->setFont(m_font);
	}
	const Int pad = m_height / 4;
	m_playRight = m_left + m_height;
	m_speedRight = m_playRight + pad + m_height * 3 / 2;
	const Int timeWidth = m_timeText != nullptr ? m_timeText->getWidth() : 6 * m_height;
	m_timeRight = m_speedRight + pad + std::max(timeWidth, 5 * m_height) + pad;
	m_trackLeft = m_timeRight + pad;
	m_trackRight = m_left + m_width - pad;
}

void PlaybackBar::setText(DisplayString *&string, const UnicodeString &text, GameFont *font)
{
	if (string == nullptr)
	{
		string = TheDisplayStringManager->newDisplayString();
		if (string == nullptr)
			return;
		string->setFont(font != nullptr ? font : m_font);
	}
	if (string->getText().compare(text) != 0)
		string->setText(text);
}

Bool PlaybackBar::inside(Int x, Int y) const
{
	return m_width > 0 && x >= m_left && x < m_left + m_width && y >= m_top && y < m_top + m_height;
}

UnsignedInt PlaybackBar::frameAt(Int x, const Shown &state) const
{
	const Int span = std::max(1, m_trackRight - m_trackLeft);
	const Int at = std::min(std::max(x - m_trackLeft, 0), span);
	return static_cast<UnsignedInt>(static_cast<double>(state.length) * at / span);
}

void PlaybackBar::draw()
{
	Shown state;
	if (!shown(state))
	{
		m_width = 0;
		m_dragging = FALSE;
		m_loading = FALSE;
		return;
	}
	followSeek(state);
	layout();
	if (m_font == nullptr)
		return;
	const Int pad = m_height / 4;
	TheDisplay->drawFillRect(m_left, m_top, m_width, m_height, PANEL);
	TheDisplay->drawOpenRect(m_left, m_top, m_width, m_height, 1.0f, PANEL_EDGE);

	// Pause and play: two bars while it plays, a triangle while it stands.
	const Bool overPlay = inside(m_mouseX, m_mouseY) && m_mouseX < m_playRight;
	drawButton(m_left, m_top, m_height, m_height, overPlay);
	const Int glyph = m_height / 2;
	const Int gx = m_left + (m_height - glyph) / 2;
	const Int gy = m_top + (m_height - glyph) / 2;
	if (state.paused || state.ended)
	{
		for (Int i = 0; i < glyph; ++i)
		{
			const Int half = glyph / 2;
			const Int reach = i <= half ? i : glyph - 1 - i;
			TheDisplay->drawFillRect(gx + glyph / 6, gy + i, std::max(1, reach * 2), 1, GLYPH);
		}
	}
	else
	{
		TheDisplay->drawFillRect(gx + glyph / 6, gy, std::max(2, glyph / 4), glyph, GLYPH);
		TheDisplay->drawFillRect(gx + glyph - glyph / 6 - std::max(2, glyph / 4), gy, std::max(2, glyph / 4), glyph, GLYPH);
	}

	// The speed, which a click makes the next one.
	const Bool overSpeed = inside(m_mouseX, m_mouseY) && m_mouseX >= m_playRight + pad && m_mouseX < m_speedRight;
	drawButton(m_playRight + pad, m_top, m_speedRight - m_playRight - pad, m_height, overSpeed);
	UnicodeString speed;
	speed.format(L"%ux", state.speed);
	setText(m_speedText, speed);
	if (m_speedText)
	{
		Int w, h;
		m_speedText->getSize(&w, &h);
		m_speedText->draw(m_playRight + pad + (m_speedRight - m_playRight - pad - w) / 2, m_top + (m_height - h) / 2, TEXT, DROP);
	}

	// The time and the length.
	UnicodeString time = timeOf(state.frame);
	time.concat(L" / ");
	time.concat(timeOf(state.length));
	setText(m_timeText, time);
	if (m_timeText)
	{
		Int w, h;
		m_timeText->getSize(&w, &h);
		m_timeText->draw(m_speedRight + pad, m_top + (m_height - h) / 2, TEXT, DROP);
	}

	// The line of the replay: what played, where it seeks, and the moment under the mouse.
	const Int trackH = std::max(4, m_height / 4);
	const Int trackY = m_top + (m_height - trackH) / 2;
	const Int span = std::max(1, m_trackRight - m_trackLeft);
	TheDisplay->drawFillRect(m_trackLeft, trackY, span, trackH, TRACK);
	const Int played = state.length > 0 ? static_cast<Int>(static_cast<double>(span) * std::min(state.frame, state.length) / state.length) : 0;
	TheDisplay->drawFillRect(m_trackLeft, trackY, played, trackH, state.seeking ? TARGET : PLAYED);
	const Int knob = std::max(6, m_height / 2);
	TheDisplay->drawFillRect(m_trackLeft + played - knob / 4, m_top + (m_height - knob) / 2, std::max(2, knob / 2), knob, state.seeking ? TARGET : GLYPH);
	const Bool overTrack = (m_dragging || inside(m_mouseX, m_mouseY)) && m_mouseX >= m_trackLeft - pad && state.length > 0;
	if (overTrack)
	{
		const UnsignedInt at = frameAt(m_mouseX, state);
		const Bool reachable = state.canGoBack || at >= state.frame;
		const Int x = m_trackLeft + static_cast<Int>(static_cast<double>(span) * at / std::max(1u, state.length));
		TheDisplay->drawFillRect(x, m_top + 2, 1, m_height - 4, reachable ? TARGET : TRACK);
		setText(m_hoverText, timeOf(at));
		if (m_hoverText && reachable)
		{
			Int w, h;
			m_hoverText->getSize(&w, &h);
			const Int tx = std::min(std::max(x - w / 2, m_left), m_left + m_width - w);
			TheDisplay->drawFillRect(tx - 3, m_top - h - 4, w + 6, h + 2, PANEL);
			m_hoverText->draw(tx, m_top - h - 3, TEXT, DROP);
		}
	}
	if (m_loading)
		drawSeek(state);
	else
		drawResult(state);
}

/// Whether the world of the last seek is still to come, and how far the server is with it.
void PlaybackBar::followSeek(const Shown &state)
{
	const UnsignedInt now = timeGetTime();
	if (state.seeking)
	{
		// A seek of this click, of one before it whose order went out first, or of a spectator who came during it.
		if (!m_loading || !m_loadingHeard || m_loadingTarget != state.frame)
		{
			const UnsignedInt since = m_loading ? m_loadingMs : now;
			m_loading = TRUE;
			m_loadingHeard = TRUE;
			m_loadingTarget = state.frame;
			m_loadingFrom = state.seekAt;
			m_loadingAt = state.seekAt;
			m_loadingMs = since;
		}
		// A server that hands over to one with a nearer save goes on from there.
		if (state.seekAt < m_loadingAt)
			m_loadingFrom = state.seekAt;
		m_loadingAt = state.seekAt;
		m_loadingMs = now;
		return;
	}
	if (!m_loading)
		return;
	const Bool there = state.viewFrame + SEEK_BEFORE_FRAMES >= m_loadingTarget && state.viewFrame <= m_loadingTarget + SEEK_AFTER_FRAMES;
	if (there || now - m_loadingMs >= (m_loadingHeard ? SEEK_FRAME_LATE_MS : SEEK_UNHEARD_MS))
	{
		m_loading = FALSE;
		m_orderSeek = -1;
	}
}

void PlaybackBar::drawSeek(const Shown &state)
{
	const Int rowHeight = m_height * 5 / 4;
	if (m_loadingFont == nullptr || m_loadingFontHeight != rowHeight)
	{
		m_loadingFont = FindFontForHeight(BAR_FONT, TRUE, std::max(8, rowHeight - 6));
		m_loadingFontHeight = rowHeight;
		if (m_loadingText)
			m_loadingText->setFont(m_loadingFont);
	}
	if (m_loadingFont == nullptr)
		return;
	UnicodeString text(commandersText(CT_PLAYBACK_LOADING));
	text.concat(L"  ");
	text.concat(timeOf(m_loadingTarget));
	setText(m_loadingText, text, m_loadingFont);
	Int textW = 0, textH = 0;
	if (m_loadingText)
		m_loadingText->getSize(&textW, &textH);
	const Int pad = rowHeight / 2;
	const Int barH = std::max(6, rowHeight / 3);
	const Int width = std::max(textW, 12 * rowHeight) + 2 * pad;
	const Int height = pad + rowHeight + barH + pad;
	const Int left = (TheDisplay->getWidth() - width) / 2;
	const Int top = std::max(0, (m_top - height) / 2);
	TheDisplay->drawFillRect(left, top, width, height, PANEL);
	TheDisplay->drawOpenRect(left, top, width, height, 1.0f, PANEL_EDGE);
	if (m_loadingText)
		m_loadingText->draw(left + (width - textW) / 2, top + pad / 2 + (rowHeight - textH) / 2, TEXT, DROP);
	const Int barX = left + pad;
	const Int barY = top + pad / 2 + rowHeight + pad / 4;
	const Int span = width - 2 * pad;
	TheDisplay->drawFillRect(barX, barY, span, barH, TRACK);
	// How far it is, once the server said it; with every frame a light runs along the bar, which shows that it goes on.
	if (m_loadingHeard && m_loadingTarget > m_loadingFrom)
	{
		const double part = static_cast<double>(std::min(m_loadingAt, m_loadingTarget) - m_loadingFrom) / (m_loadingTarget - m_loadingFrom);
		TheDisplay->drawFillRect(barX, barY, std::max(1, static_cast<Int>(span * part)), barH, PLAYED);
	}
	const Int light = std::max(4, span / 8);
	const UnsignedInt ROUND_MS = 1200;
	const Int at = static_cast<Int>(static_cast<double>(span + light) * (timeGetTime() % ROUND_MS) / ROUND_MS) - light;
	const Int from = std::max(0, at);
	const Int until = std::min(span, at + light);
	if (until > from)
		TheDisplay->drawFillRect(barX + from, barY, until - from, barH, LIGHT);
	TheDisplay->drawOpenRect(barX, barY, span, barH, 1.0f, PANEL_EDGE);
	(void)state;
}

/// The click on a moment: the panel shows at once.
void PlaybackBar::beginSeek(UnsignedInt frame)
{
	m_loading = TRUE;
	m_loadingHeard = FALSE;
	m_loadingTarget = frame;
	m_loadingFrom = 0;
	m_loadingAt = 0;
	m_loadingMs = timeGetTime();
}

void PlaybackBar::drawResult(const Shown &state)
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// A playback that cannot go back ends as the game did, with the windows of its end (AuthoritativeClient.cpp).
	Player *players[MAX_RESULTS];
	Bool won[MAX_RESULTS];
	const Int count = state.canGoBack ? AuthoritativeClient::getGameResult(players, won, MAX_RESULTS) : 0;
	if (count <= 0)
		return;
	const Int rowHeight = m_height * 5 / 4;
	if (m_resultFont == nullptr || m_resultFontHeight != rowHeight)
	{
		m_resultFont = FindFontForHeight(BAR_FONT, TRUE, std::max(8, rowHeight - 6));
		m_resultFontHeight = rowHeight;
		for (Int i = 0; i < MAX_RESULTS; ++i)
		{
			if (m_resultNames[i])
				m_resultNames[i]->setFont(m_resultFont);
			if (m_resultWords[i])
				m_resultWords[i]->setFont(m_resultFont);
		}
	}
	if (m_resultFont == nullptr)
		return;
	Int nameWidth = 0;
	Int wordWidth = 0;
	for (Int i = 0; i < count; ++i)
	{
		setText(m_resultNames[i], players[i]->getPlayerDisplayName(), m_resultFont);
		setText(m_resultWords[i], UnicodeString(commandersText(won[i] ? CT_PLAYBACK_VICTORY : CT_PLAYBACK_DEFEAT)), m_resultFont);
		if (m_resultNames[i])
			nameWidth = std::max(nameWidth, m_resultNames[i]->getWidth());
		if (m_resultWords[i])
			wordWidth = std::max(wordWidth, m_resultWords[i]->getWidth());
	}
	// Above the bar and the time under the mouse, in the middle of the screen.
	const Int pad = rowHeight / 2;
	const Int width = pad + nameWidth + 2 * pad + wordWidth + pad;
	const Int height = pad + count * rowHeight;
	const Int left = (TheDisplay->getWidth() - width) / 2;
	const Int top = std::max(0, m_top - m_height - height);
	TheDisplay->drawFillRect(left, top, width, height, PANEL);
	TheDisplay->drawOpenRect(left, top, width, height, 1.0f, PANEL_EDGE);
	for (Int i = 0; i < count; ++i)
	{
		const Int y = top + pad / 2 + i * rowHeight;
		Int w, h;
		if (m_resultNames[i])
		{
			m_resultNames[i]->getSize(&w, &h);
			m_resultNames[i]->draw(left + pad, y + (rowHeight - h) / 2, players[i]->getPlayerColor(), DROP);
		}
		if (m_resultWords[i])
		{
			m_resultWords[i]->getSize(&w, &h);
			m_resultWords[i]->draw(left + width - pad - w, y + (rowHeight - h) / 2, won[i] ? PLAYED : LOST, DROP);
		}
	}
#else
	(void)state;
#endif
}

Bool PlaybackBar::translate(const GameMessage *msg)
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	const GameMessage::Type type = msg->getType();
	if (type < GameMessage::MSG_RAW_MOUSE_BEGIN || type > GameMessage::MSG_RAW_MOUSE_END || type == GameMessage::MSG_RAW_MOUSE_WHEEL)
		return FALSE;
	Shown state;
	if (!shown(state) || m_width == 0)
		return FALSE;
	if (type == GameMessage::MSG_RAW_MOUSE_POSITION)
	{
		m_mouseX = msg->getArgument(0)->pixel.x;
		m_mouseY = msg->getArgument(0)->pixel.y;
		return FALSE;
	}
	if (type == GameMessage::MSG_RAW_MOUSE_LEFT_DRAG || type == GameMessage::MSG_RAW_MOUSE_RIGHT_DRAG || type == GameMessage::MSG_RAW_MOUSE_MIDDLE_DRAG)
		return m_dragging;
	const Int x = msg->getArgument(0)->pixel.x;
	const Int y = msg->getArgument(0)->pixel.y;
	m_mouseX = x;
	m_mouseY = y;
	if (type == GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP && m_dragging)
	{
		m_dragging = FALSE;
		const UnsignedInt at = frameAt(x, state);
		if (state.canGoBack || at >= state.frame)
		{
			m_orderSeek = static_cast<Int>(at);
			m_orderPaused = state.paused;
			m_orderSpeed = state.speed;
			m_orderedMs = timeGetTime();
			beginSeek(at);
			AuthoritativeClient::orderPlayback(state.paused, state.speed, static_cast<Int>(at));
		}
		return TRUE;
	}
	if (!inside(x, y))
		return FALSE;
	if (type != GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN)
		return TRUE;
	const Int pad = m_height / 4;
	if (x < m_playRight)
	{
		// From the end, play goes back to the start.
		const Bool paused = !(state.paused || state.ended);
		m_orderPaused = paused;
		m_orderSpeed = state.speed;
		m_orderSeek = -1;
		m_orderedMs = timeGetTime();
		if (state.ended && !paused && state.canGoBack)
		{
			m_orderSeek = 0;
			beginSeek(0);
			AuthoritativeClient::orderPlayback(FALSE, state.speed, 0);
		}
		else
			AuthoritativeClient::orderPlayback(paused, state.speed, -1);
	}
	else if (x >= m_playRight + pad && x < m_speedRight)
	{
		m_orderSpeed = NetAuthority::nextPlaybackSpeed(state.speed);
		m_orderPaused = state.paused;
		m_orderSeek = -1;
		m_orderedMs = timeGetTime();
		AuthoritativeClient::orderPlayback(state.paused, m_orderSpeed, -1);
	}
	else if (x >= m_trackLeft - pad)
	{
		m_dragging = TRUE;
	}
	return TRUE;
#else
	(void)msg;
	return FALSE;
#endif
}
