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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: ControlBarObserver.cpp /////////////////////////////////////////////////
//-----------------------------------------------------------------------------
//
//                       Electronic Arts Pacific.
//
//                       Confidential Information
//                Copyright (C) 2002 - All Rights Reserved
//
//-----------------------------------------------------------------------------
//
//	created:	Aug 2002
//
//	Filename: 	ControlBarObserver.cpp
//
//	author:		Chris Huybregts
//
//	purpose:	All things related to the Observer Control bar, are in here.
//
//-----------------------------------------------------------------------------
///////////////////////////////////////////////////////////////////////////////

//-----------------------------------------------------------------------------
// SYSTEM INCLUDES ////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// USER INCLUDES //////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/GameUtility.h"
#include "Common/NameKeyGenerator.h"
#include "Common/PlayerList.h"
#include "Common/Player.h"
#include "Common/PlayerTemplate.h"
#include "Common/KindOf.h"
#include "Common/Recorder.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameText.h"
#include "GameClient/CommandersText.h"
#include "GameClient/SpectatorTable.h"
#include "Common/GlobalData.h"
#include "GameNetwork/NetworkDefs.h"
//-----------------------------------------------------------------------------
// DEFINES ////////////////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------
enum { MAX_BUTTONS = 8};
static NameKeyType buttonPlayerID[MAX_BUTTONS] = { NAMEKEY_INVALID,NAMEKEY_INVALID,
																										NAMEKEY_INVALID,NAMEKEY_INVALID,
																										NAMEKEY_INVALID,NAMEKEY_INVALID,
																										NAMEKEY_INVALID,NAMEKEY_INVALID };
static NameKeyType staticTextPlayerID[MAX_BUTTONS] = { NAMEKEY_INVALID,NAMEKEY_INVALID,
																										NAMEKEY_INVALID,NAMEKEY_INVALID,
																										NAMEKEY_INVALID,NAMEKEY_INVALID,
																										NAMEKEY_INVALID,NAMEKEY_INVALID };
static GameWindow *ObserverPlayerInfoWindow = nullptr;
static GameWindow *ObserverPlayerListWindow = nullptr;

static GameWindow *buttonPlayer[MAX_BUTTONS] = {0};
static GameWindow *staticTextPlayer[MAX_BUTTONS] = {0};


static NameKeyType buttonCancelID = NAMEKEY_INVALID;

static GameWindow *winFlag = nullptr;
static GameWindow *winGeneralPortrait = nullptr;
// TheSuperHackers @tweak Allow idle worker selection for observers.
static GameWindow *buttonIdleWorker = nullptr;
static GameWindow *staticTextNumberOfUnits = nullptr;
static GameWindow *staticTextNumberOfBuildings = nullptr;
static GameWindow *staticTextNumberOfUnitsKilled = nullptr;
static GameWindow *staticTextNumberOfUnitsLost = nullptr;
static GameWindow *staticTextPlayerName = nullptr;

static NameKeyType s_replayObserverNameKey = NAMEKEY_INVALID;
// TheSuperHackers @feature tedovichka 06/11/2026 A game of more players than the panel has buttons shows a hint across the
// panel in the place of the first name: to choose a player in the list of the players, or with Tab.
static Int s_playerTextWidth = 0;
static Int s_playerTextHeight = 0;
static Int s_hintWidth = 0;
static Int s_hintHeight = 0;
// TheSuperHackers @feature tedovichka 07/11/2026 The panel's own buttons at its left (options, beacon, chat) stand over the
// left edge of the window of its list: the table of the players starts right of them.
static GameWindow *s_panelButtons = nullptr;
// TheSuperHackers @bugfix tedovichka 10/11/2026 Control Bar Pro lays the window of the panel's list out as a column of its
// eight buttons beside the radar, too narrow for the table of the players: the table drew nothing there and hid the
// buttons, and a spectator saw no list. While the table is on, the window takes a panel of its own at the bottom of the
// bar, centered between the bar's parts left and right of it (placeObserverList); the window's layout, kept here, gives
// its place back when the table is off.
static ICoord2D s_listPosition = { 0, 0 };   ///< The window of the panel's list as its layout has it, in its parent
static ICoord2D s_listSize = { 0, 0 };
static GameWinInputFunc s_listInput = nullptr;   ///< The input of that window in its layout
static GameWindow *s_barRightPart = nullptr;   ///< The bar's part right of that panel, from its left edge

/// The draw of the window of the panel's list: the table of the players when it is on, nothing otherwise (as W3DNoDraw).
static void SpectatorTableDraw(GameWindow *window, WinInstanceData *instData)
{
	if (TheControlBar)
		TheControlBar->drawSpectatorTable(window);
}

/// The mouse on the window of the panel's list: the table's when it is on; otherwise the input of the window's layout: none
/// in the game's own ControlBar.wnd, so its parent's as before, and a wall in Control Bar Pro's, as for its other panels
/// over the world, which also keeps the clicks on the table's panel there from the world under it. The button let go on
/// the table goes to the layout's input too: the wall ends a drag selection that began in the world.
static WindowMsgHandledType SpectatorTableInput(GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2)
{
	const Int x = static_cast<Int>(LOLONGTOSHORT(mData1));
	const Int y = static_cast<Int>(HILONGTOSHORT(mData1));
	const Bool layoutInput = s_listInput != nullptr && s_listInput != SpectatorTableInput;
	if (TheControlBar && TheControlBar->spectatorTableInput(msg, x, y))
	{
		if (msg == GWM_LEFT_UP && layoutInput)
			s_listInput(window, msg, mData1, mData2);
		return MSG_HANDLED;
	}
	if (layoutInput)
		return s_listInput(window, msg, mData1, mData2);
	return MSG_IGNORED;
}

/// The window of the panel's list where its layout has it; or, while the table of the players is on and the layout makes
/// the window a column of buttons (taller than wide: Control Bar Pro's, where the table has no room), a panel of its own
/// for the table, down to the bottom of the bar and as large as the list of the game's own ControlBar.wnd (408 x 100 of
/// its 800 x 600), so that the table looks as it does there. The panel is centered between the bar's parts left and right
/// of it: the column, and the part from the left edge of s_barRightPart (in Pro's image of the bar, 394 and 1625 of its
/// 1920); it is never wider than the room between them. The buttons of the list, hidden while the table is on, move with
/// the window and come back with it.
static void placeObserverList(Bool table)
{
	if (ObserverPlayerListWindow == nullptr || s_listSize.x <= 0 || s_listSize.y <= 0)
		return;
	ICoord2D position = s_listPosition;
	ICoord2D size = s_listSize;
	if (table && s_listSize.x < s_listSize.y && TheDisplay != nullptr)
	{
		const Int screenWidth = TheDisplay->getWidth();
		const Int screenHeight = TheDisplay->getHeight();
		// The window's place is in its parent: the bottom of the bar is the parent's.
		ICoord2D parentPosition = { 0, 0 };
		ICoord2D parentSize = { screenWidth, screenHeight };
		if (GameWindow *parent = ObserverPlayerListWindow->winGetParent())
		{
			parent->winGetScreenPosition(&parentPosition.x, &parentPosition.y);
			parent->winGetSize(&parentSize.x, &parentSize.y);
		}
		size.x = screenWidth * 408 / 800;
		size.y = screenHeight * 100 / 600;
		// The room between the column and the bar's right part, on the screen.
		const Int left = parentPosition.x + s_listPosition.x + s_listSize.x;
		Int right = screenWidth;
		if (s_barRightPart != nullptr)
		{
			Int rightPartX, rightPartY;
			s_barRightPart->winGetScreenPosition(&rightPartX, &rightPartY);
			if (rightPartX > left && rightPartX < right)
				right = rightPartX;
		}
		size.x = MAX(0, MIN(size.x, right - left));
		position.x = left + (right - left - size.x) / 2 - parentPosition.x;
		position.y = parentSize.y - size.y;
	}
	ICoord2D now;
	ICoord2D nowSize;
	ObserverPlayerListWindow->winGetPosition(&now.x, &now.y);
	ObserverPlayerListWindow->winGetSize(&nowSize.x, &nowSize.y);
	if (now.x != position.x || now.y != position.y)
		ObserverPlayerListWindow->winSetPosition(position.x, position.y);
	if (nowSize.x != size.x || nowSize.y != size.y)
		ObserverPlayerListWindow->winSetSize(size.x, size.y);
}

//-----------------------------------------------------------------------------
// PUBLIC FUNCTIONS ///////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------


void ControlBar::initObserverControls()
{
	ObserverPlayerInfoWindow = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:ObserverPlayerInfoWindow"));
	ObserverPlayerListWindow = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:ObserverPlayerListWindow"));

	for (Int i = 0; i < MAX_BUTTONS; i++)
	{
		AsciiString tmpString;
		tmpString.format("ControlBar.wnd:ButtonPlayer%d", i);
		buttonPlayerID[i] = TheNameKeyGenerator->nameToKey( tmpString );
		buttonPlayer[i] = TheWindowManager->winGetWindowFromId( ObserverPlayerListWindow, buttonPlayerID[i] );
		tmpString.format("ControlBar.wnd:StaticTextPlayer%d", i);
		staticTextPlayerID[i] = TheNameKeyGenerator->nameToKey( tmpString );
		staticTextPlayer[i] = TheWindowManager->winGetWindowFromId( ObserverPlayerListWindow, staticTextPlayerID[i] );
	}

	staticTextNumberOfUnits = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:StaticTextNumberOfUnits"));
	staticTextNumberOfBuildings = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:StaticTextNumberOfBuildings"));
	staticTextNumberOfUnitsKilled = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:StaticTextNumberOfUnitsKilled"));
	staticTextNumberOfUnitsLost = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:StaticTextNumberOfUnitsLost"));
	staticTextPlayerName = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:StaticTextPlayerName"));
	winFlag = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:WinFlag"));
	winGeneralPortrait = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:WinGeneralPortrait"));
	buttonIdleWorker = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:ButtonIdleWorker"));

	buttonCancelID = TheNameKeyGenerator->nameToKey("ControlBar.wnd:ButtonCancel");

	s_replayObserverNameKey = TheNameKeyGenerator->nameToKey("ReplayObserver");

	// The table of the players draws into the window of the panel's list and takes its mouse. The window is see-through
	// in ControlBar.wnd, and the window manager calls no draw of a see-through window: it stops being one, and its draw
	// draws nothing while the table is off, as its W3DNoDraw did.
	if (m_spectatorTable == nullptr)
		m_spectatorTable = NEW SpectatorTable;
	s_listPosition.x = s_listPosition.y = 0;
	s_listSize.x = s_listSize.y = 0;
	if (ObserverPlayerListWindow)
	{
		ObserverPlayerListWindow->winGetPosition(&s_listPosition.x, &s_listPosition.y);
		ObserverPlayerListWindow->winGetSize(&s_listSize.x, &s_listSize.y);
		if (ObserverPlayerListWindow->winGetInputFunc() != SpectatorTableInput)
			s_listInput = ObserverPlayerListWindow->winGetInputFunc();
		ObserverPlayerListWindow->winSetDrawFunc(SpectatorTableDraw);
		ObserverPlayerListWindow->winSetInputFunc(SpectatorTableInput);
		ObserverPlayerListWindow->winClearStatus(WIN_STATUS_SEE_THRU);
	}
	s_panelButtons = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:ButtonOptions"));
	// Control Bar Pro's wall over the right part of its bar spans that part as the bar's image draws it; the right HUD,
	// inside such a part, stands for it in other layouts.
	s_barRightPart = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:ControlBarProBlockInputUpgrades"));
	if (s_barRightPart == nullptr)
		s_barRightPart = TheWindowManager->winGetWindowFromId(nullptr, TheNameKeyGenerator->nameToKey("ControlBar.wnd:RightHUD"));

	// The hint spans both columns of the names and two of their rows.
	if (staticTextPlayer[0] && staticTextPlayer[MAX_BUTTONS / 2])
	{
		staticTextPlayer[0]->winGetSize(&s_playerTextWidth, &s_playerTextHeight);
		Int leftX, leftY, rightX, rightY, rightWidth, rightHeight;
		staticTextPlayer[0]->winGetPosition(&leftX, &leftY);
		staticTextPlayer[MAX_BUTTONS / 2]->winGetPosition(&rightX, &rightY);
		staticTextPlayer[MAX_BUTTONS / 2]->winGetSize(&rightWidth, &rightHeight);
		s_hintWidth = MAX(s_playerTextWidth, rightX + rightWidth - leftX);
		s_hintHeight = s_playerTextHeight * 2;
	}
}

void ControlBar::observePlayer(Player *player)
{
	rts::changeObservedPlayer(player);
	if (m_spectatorTable && player)
		m_spectatorTable->showPlayer(player);
	showObserverPanel();
}

//-------------------------------------------------------------------------------------------------
/** TheSuperHackers @feature tedovichka 07/11/2026 The observer's panel as its mode and the watched player say. The table
	* of the players takes the window of the panel's list, its buttons and names hidden, and the info stays hidden: the table
	* shows the watched player. Otherwise, as the panel always did: the info of the watched player with BACK, or the list
	* of the players when none is watched. */
//-------------------------------------------------------------------------------------------------
void ControlBar::showObserverPanel()
{
	if (!ObserverPlayerInfoWindow || !ObserverPlayerListWindow)
		return;
	const Bool watching = getObserverLookAtPlayer() != nullptr;
	if (buttonIdleWorker)
		buttonIdleWorker->winHide(!watching);
	if (isSpectatorTableOn())
	{
		ObserverPlayerInfoWindow->winHide(TRUE);
		ObserverPlayerListWindow->winHide(FALSE);
		populateObserverList();
		return;
	}
	ObserverPlayerInfoWindow->winHide(!watching);
	ObserverPlayerListWindow->winHide(watching);
	if (watching)
		populateObserverInfoWindow();
	else
		populateObserverList();
}

//-------------------------------------------------------------------------------------------------
Bool ControlBar::isSpectatorTableOn() const
{
#if RTS_ZEROHOUR
	return m_isObserverCommandBar && m_spectatorTable != nullptr && TheGlobalData->m_playerInfoListFontSize > 0
		&& TheRecorder != nullptr && TheRecorder->isMultiplayer();
#else
	return FALSE;
#endif
}

//-------------------------------------------------------------------------------------------------
void ControlBar::refreshSpectatorTable()
{
	if (m_spectatorTable)
		m_spectatorTable->refresh();
	if (m_isObserverCommandBar && m_currContext == CB_CONTEXT_OBSERVER_LIST)
		showObserverPanel();
}

//-------------------------------------------------------------------------------------------------
Bool ControlBar::watchNextObserverPlayer(Int step)
{
	if (!m_isObserverCommandBar || m_spectatorTable == nullptr)
		return FALSE;
	Player *next = m_spectatorTable->nextPlayer(getObserverLookAtPlayer(), step);
	if (next == nullptr)
		return FALSE;
	observePlayer(next);
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
void ControlBar::drawSpectatorTable(GameWindow *panel)
{
	if (panel == nullptr || !isSpectatorTableOn())
		return;
	IRegion2D area;
	Int width = 0;
	Int height = 0;
	panel->winGetScreenPosition(&area.lo.x, &area.lo.y);
	panel->winGetSize(&width, &height);
	area.hi.x = area.lo.x + width;
	area.hi.y = area.lo.y + height;
	if (s_panelButtons)
	{
		Int buttonsX = 0;
		Int buttonsY = 0;
		Int buttonsW = 0;
		Int buttonsH = 0;
		s_panelButtons->winGetScreenPosition(&buttonsX, &buttonsY);
		s_panelButtons->winGetSize(&buttonsW, &buttonsH);
		if (buttonsX + buttonsW > area.lo.x && buttonsX < area.hi.x)
			area.lo.x = buttonsX + buttonsW + 2;
	}
	m_spectatorTable->draw(area);
}

//-------------------------------------------------------------------------------------------------
Bool ControlBar::spectatorTableInput(UnsignedInt msg, Int x, Int y)
{
	return isSpectatorTableOn() && m_spectatorTable->input(msg, x, y);
}

//-------------------------------------------------------------------------------------------------
Bool ControlBar::spectatorTableCovers(GameWindow *window) const
{
	if (window == nullptr || ObserverPlayerListWindow == nullptr || ObserverPlayerListWindow->winIsHidden() || !isSpectatorTableOn())
		return FALSE;
	ICoord2D position;
	ICoord2D size;
	ICoord2D panel;
	ICoord2D panelSize;
	window->winGetScreenPosition(&position.x, &position.y);
	window->winGetSize(&size.x, &size.y);
	ObserverPlayerListWindow->winGetScreenPosition(&panel.x, &panel.y);
	ObserverPlayerListWindow->winGetSize(&panelSize.x, &panelSize.y);
	return position.x < panel.x + panelSize.x && panel.x < position.x + size.x
		&& position.y < panel.y + panelSize.y && panel.y < position.y + size.y;
}

//-------------------------------------------------------------------------------------------------
void ControlBar::setObserverLookAtPlayer(Player *player)
{
	if (player != nullptr && player == ThePlayerList->findPlayerWithNameKey(s_replayObserverNameKey))
	{
		// Looking at the observer. Treat as not looking at player.
		m_observerLookAtPlayer = nullptr;
	}
	else
	{
		m_observerLookAtPlayer = player;
	}
}

//-------------------------------------------------------------------------------------------------
void ControlBar::setObservedPlayer(Player *player)
{
	if (player != nullptr && player == ThePlayerList->findPlayerWithNameKey(s_replayObserverNameKey))
	{
		// Looking at the observer. Treat as not observing player.
		m_observedPlayer = nullptr;
	}
	else
	{
		m_observedPlayer = player;
	}
}

//-------------------------------------------------------------------------------------------------
/** System callback for the ControlBarObserverSystem */
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType ControlBarObserverSystem( GameWindow *window, UnsignedInt msg,
																			 WindowMsgData mData1, WindowMsgData mData2 )
{
	static NameKeyType buttonCommunicator = NAMEKEY_INVALID;

	switch( msg )
	{
		// --------------------------------------------------------------------------------------------
		case GWM_CREATE:
		{
				break;

		}

		//---------------------------------------------------------------------------------------------
		case GBM_MOUSE_ENTERING:
		case GBM_MOUSE_LEAVING:
		{
			break;
		}

		//---------------------------------------------------------------------------------------------
		case GBM_SELECTED:
		case GBM_SELECTED_RIGHT:
		{
			GameWindow *control = (GameWindow *)mData1;

			Int controlID = control->winGetWindowId();
			if( controlID == buttonCancelID)
				TheControlBar->observePlayer(nullptr);

			for(Int i = 0; i <MAX_BUTTONS; ++i)
			{
				if( controlID == buttonPlayerID[i])
				{
					TheControlBar->observePlayer(static_cast<Player*>(GadgetButtonGetData(buttonPlayer[i])));
					return MSG_HANDLED;
				}
			}

		//	if( controlID == buttonCommunicator && TheGameLogic->getGameMode() == GAME_INTERNET )
	/*
		{
				popupCommunicatorLayout = TheWindowManager->winCreateLayout( "Menus/PopupCommunicator.wnd" );
				popupCommunicatorLayout->runInit();
				popupCommunicatorLayout->hide( FALSE );
				popupCommunicatorLayout->bringForward();
			}
*/

			break;

		}

		//---------------------------------------------------------------------------------------------
		default:
			return MSG_IGNORED;

	}

	return MSG_HANDLED;

}

//-----------------------------------------------------------------------------
// PRIVATE FUNCTIONS //////////////////////////////////////////////////////////
//-----------------------------------------------------------------------------

void ControlBar::populateObserverList()
{
	Int currentButton = 0, i;
	placeObserverList(isSpectatorTableOn());
	// The first name takes its own size back from the hint.
	if (staticTextPlayer[0] && s_playerTextWidth > 0)
		staticTextPlayer[0]->winSetSize(s_playerTextWidth, s_playerTextHeight);
	// TheSuperHackers @feature tedovichka 07/11/2026 The table of the players takes the panel: its buttons and names go.
	if (isSpectatorTableOn())
	{
		for (i = 0; i < MAX_BUTTONS; ++i)
		{
			buttonPlayer[i]->winHide(TRUE);
			staticTextPlayer[i]->winHide(TRUE);
		}
		return;
	}
	if(TheRecorder->isMultiplayer())
	{
#if RTS_ZEROHOUR
		// TheSuperHackers @feature tedovichka 06/11/2026 More players than the buttons, and the table of the players off:
		// Tab goes through them all, and the panel says so in the place of its names.
		Int players = 0;
		for (i = 0; i < MAX_SLOTS; ++i)
		{
			Player *p = ThePlayerList->getPlayerFromSlotIndex(i);
			if (p && !p->isPlayerObserver())
				++players;
		}
		if (players > MAX_BUTTONS && staticTextPlayer[0] && s_hintWidth > 0)
		{
			for (i = 0; i < MAX_BUTTONS; ++i)
			{
				buttonPlayer[i]->winHide(TRUE);
				staticTextPlayer[i]->winHide(TRUE);
			}
			staticTextPlayer[0]->winSetSize(s_hintWidth, s_hintHeight);
			staticTextPlayer[0]->winSetEnabledTextColors(GameMakeColor(220, 220, 220, 255), GameMakeColor(0, 0, 0, 255));
			GadgetStaticTextSetText(staticTextPlayer[0], UnicodeString(commandersText(CT_OBSERVER_TAB_HINT)));
			staticTextPlayer[0]->winHide(FALSE);
			return;
		}
#endif

		// TheSuperHackers @bugfix tedovichka 01/11/2026 Games larger than the panel show their first players.
		for (i = 0; i < MAX_SLOTS && currentButton < MAX_BUTTONS; ++i)
		{
			Player *p = ThePlayerList->getPlayerFromSlotIndex(i);
			if(p)
			{
				if(p->isPlayerObserver())
					continue;
				DEBUG_ASSERTCRASH(currentButton < MAX_BUTTONS, ("ControlBar::populateObserverList trying to populate more buttons then we have"));
				GadgetButtonSetData(buttonPlayer[currentButton], (void *)p);
				GadgetButtonSetEnabledImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getEnabledImage() );
				//GadgetButtonSetHiliteImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getHiliteImage() );
				//GadgetButtonSetHiliteSelectedImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getPushedImage() );
				//GadgetButtonSetDisabledImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getDisabledImage() );
				buttonPlayer[currentButton]->winSetTooltip(p->getPlayerDisplayName());
				buttonPlayer[currentButton]->winHide(FALSE);
				buttonPlayer[currentButton]->winSetStatus( WIN_STATUS_USE_OVERLAY_STATES );

				const GameSlot *slot = TheGameInfo->getConstSlot(i);
				Color playerColor = p->getPlayerColor();
				Color backColor = GameMakeColor(0, 0, 0, 255);
				staticTextPlayer[currentButton]->winSetEnabledTextColors( playerColor, backColor );
				staticTextPlayer[currentButton]->winHide(FALSE);
				AsciiString teamStr;
				teamStr.format("Team:%d", slot->getTeamNumber() + 1);
				if (slot->isAI() && slot->getTeamNumber() == -1)
					teamStr = "Team:AI";

				UnicodeString text;
				text.format(TheGameText->fetch("CONTROLBAR:ObsPlayerLabel"), p->getPlayerDisplayName().str(),
					TheGameText->fetch(teamStr).str());

				GadgetStaticTextSetText(staticTextPlayer[currentButton], text );

				++currentButton;
			}
		}
		for(currentButton; currentButton<MAX_BUTTONS; ++currentButton)
		{
			buttonPlayer[currentButton]->winHide(TRUE);
			staticTextPlayer[currentButton]->winHide(TRUE);
		}
	}
	else
	{
		for(i =0; i < MAX_PLAYER_COUNT; ++i)
		{
			Player *p = ThePlayerList->getNthPlayer(i);
			if(p && !p->isPlayerObserver() && p->getPlayerType() == PLAYER_HUMAN)
			{
				DEBUG_ASSERTCRASH(currentButton < MAX_BUTTONS, ("ControlBar::populateObserverList trying to populate more buttons then we have"));
				GadgetButtonSetData(buttonPlayer[currentButton], (void *)p);
				GadgetButtonSetEnabledImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getEnabledImage() );
				//GadgetButtonSetHiliteImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getHiliteImage() );
				//GadgetButtonSetHiliteSelectedImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getPushedImage() );
				//GadgetButtonSetDisabledImage( buttonPlayer[currentButton], p->getPlayerTemplate()->getDisabledImage() );
				buttonPlayer[currentButton]->winSetTooltip(p->getPlayerDisplayName());
				buttonPlayer[currentButton]->winHide(FALSE);
				buttonPlayer[currentButton]->winSetStatus( WIN_STATUS_USE_OVERLAY_STATES );

				Color playerColor = p->getPlayerColor();
				Color backColor = GameMakeColor(0, 0, 0, 255);
				staticTextPlayer[currentButton]->winSetEnabledTextColors( playerColor, backColor );
				staticTextPlayer[currentButton]->winHide(FALSE);
				GadgetStaticTextSetText(staticTextPlayer[currentButton], p->getPlayerDisplayName());

				++currentButton;
				break;
			}
		}
		for(currentButton; currentButton<MAX_BUTTONS; ++currentButton)
		{
			buttonPlayer[currentButton]->winHide(TRUE);
			staticTextPlayer[currentButton]->winHide(TRUE);
		}
	}
}

void ControlBar::populateObserverInfoWindow ()
{
	if(ObserverPlayerInfoWindow->winIsHidden())
		return;

	if( !m_observerLookAtPlayer )
	{
		ObserverPlayerInfoWindow->winHide(TRUE);
		ObserverPlayerListWindow->winHide(FALSE);
		buttonIdleWorker->winHide(TRUE);
		populateObserverList();
		return;
	}

	UnicodeString uString;
	KindOfMaskType mask,clearmask;
	mask.set(KINDOF_SCORE);
	clearmask.set(KINDOF_STRUCTURE);

	uString.format(L"%d",m_observerLookAtPlayer->countObjects(mask,clearmask));
	GadgetStaticTextSetText(staticTextNumberOfUnits, uString);

	Int numBuildings = 0;
	mask.clear();
	mask.set(KINDOF_SCORE);
	mask.set(KINDOF_STRUCTURE);
	clearmask.clear();
	numBuildings = m_observerLookAtPlayer->countObjects(mask,clearmask);
	mask.clear();
	mask.set(KINDOF_SCORE_CREATE);
	mask.set(KINDOF_STRUCTURE);
	numBuildings += m_observerLookAtPlayer->countObjects(mask,clearmask);
	mask.clear();
	mask.set(KINDOF_SCORE_DESTROY);
	mask.set(KINDOF_STRUCTURE);
	numBuildings += m_observerLookAtPlayer->countObjects(mask,clearmask);
	uString.format(L"%d",numBuildings);
	GadgetStaticTextSetText(staticTextNumberOfBuildings, uString);
	uString.format(L"%d",m_observerLookAtPlayer->getScoreKeeper()->getTotalUnitsDestroyed());
	GadgetStaticTextSetText(staticTextNumberOfUnitsKilled, uString);
	uString.format(L"%d",m_observerLookAtPlayer->getScoreKeeper()->getTotalUnitsLost());
	GadgetStaticTextSetText(staticTextNumberOfUnitsLost, uString);
	GadgetStaticTextSetText(staticTextPlayerName, m_observerLookAtPlayer->getPlayerDisplayName());
	Color color = m_observerLookAtPlayer->getPlayerColor();
	staticTextPlayerName->winSetEnabledTextColors(color, GameMakeColor(0,0,0,255));
	winFlag->winSetEnabledImage(0, m_observerLookAtPlayer->getPlayerTemplate()->getFlagWaterMarkImage());
	winGeneralPortrait->winHide(FALSE);
	buttonIdleWorker->winHide(FALSE);
}
