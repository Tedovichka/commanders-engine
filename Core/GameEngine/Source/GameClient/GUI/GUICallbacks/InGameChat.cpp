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

// FILE: InGameChat.cpp ///////////////////////////////////////////////////////////////////////
// Author: Matthew D. Campbell - June 2002
// Desc: GUI callbacks for the in-game chat entry
///////////////////////////////////////////////////////////////////////////////////////////////////

// INCLUDES ///////////////////////////////////////////////////////////////////////////////////////
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/DisconnectMenu.h"
#include "GameClient/GameWindow.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameClient.h"
#include "GameClient/GameText.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/InGameUI.h"
#include "GameClient/LanguageFilter.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/GameInfo.h"
#include "GameNetwork/NetworkInterface.h"
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
#include "GameClient/CommandersText.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/GameFont.h"
#include "GameNetwork/LobbyFrontend.h"
#endif

static GameWindow *chatWindow = nullptr;
static GameWindow *chatTextEntry = nullptr;
static GameWindow *chatTypeStaticText = nullptr;
static UnicodeString s_savedChat;
static InGameChatType inGameChatType;

#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
// TheSuperHackers @feature tedovichka 10/11/2026 Under the shell of the native client the chat line over the match looks and
// acts as the page's line over the canvas of the browser (MatchOverlay.tsx ChatOverGame, styles.css .chat-over-game), not
// as the window of the original (InGameChat.wnd, with its CLEAR): a translucent box with an amber edge near the top left,
// the audience in front of the field ("Everyone:", "Allies:" in green, "Spectators:"), in the page's fonts and sizes
// (LobbyFrontend::cssPixels). Enter sends; Esc and a click into the game leave it and drop what was written; Tab writes to
// the allies or to everyone. The field is the game's own text entry, whose focus keeps the keys from the hotkeys, with
// the IME, as before.

static DisplayString *s_shellChatAudience = nullptr;  ///< The audience in front of the field

/// The text of the field starts this far into the window of the text entry, its clipping this far in on either side,
/// and its top this far down (W3DGadgetTextEntryDraw).
static const Int ENTRY_TEXT_X = 7;
static const Int ENTRY_CLIP_X = 5;
static const Int ENTRY_TEXT_Y = 5;

/// A spectator writes to the spectators, and has no allies.
static Bool chatOfSpectator()
{
	const Player *local = ThePlayerList->getLocalPlayer();
	return local == nullptr || !local->isPlayerActive();
}

/// The audience in front of the field as the page names it (.chat-to: 15, semibold).
static void setShellChatAudience()
{
	if (s_shellChatAudience == nullptr)
	{
		s_shellChatAudience = TheDisplayStringManager->newDisplayString();
		if (s_shellChatAudience == nullptr)
			return;
	}
	GameFont *font = LobbyFrontend::pageFont( LobbyFrontend::PAGE_FONT_SEMIBOLD, 15 );
	if (font != nullptr && s_shellChatAudience->getFont() != font)
		s_shellChatAudience->setFont( font );
	const CommandersTextId audience = chatOfSpectator() ? CT_CHAT_TO_SPECTATORS
		: inGameChatType == INGAME_CHAT_ALLIES ? CT_CHAT_TO_ALLIES : CT_CHAT_TO_EVERYONE;
	s_shellChatAudience->setText( UnicodeString( commandersText( audience ) ) );
}

/// The box and the field where the page has them: 16 and 132 from the top left, min(620, the width less 32) wide, the
/// border of 1 and the padding of 6 and 10 inside it (box-sizing: border-box), the field 8 after the audience, its line
/// of text of 16 (line-height 1.35) with 4 above and below.
static void layoutShellChat()
{
	if (chatWindow == nullptr || chatTextEntry == nullptr || TheDisplay == nullptr)
		return;
	setShellChatAudience();
	GameFont *font = LobbyFrontend::pageFont( LobbyFrontend::PAGE_FONT_TEXT, 16 );
	if (font != nullptr && chatTextEntry->winGetFont() != font)
		chatTextEntry->winSetFont( font );
	Int audienceWidth = 0, audienceHeight = 0;
	if (s_shellChatAudience != nullptr)
		s_shellChatAudience->getSize( &audienceWidth, &audienceHeight );
	const Int fontHeight = font != nullptr ? font->height : audienceHeight;
	const Int border = 1;
	const Int paddingX = LobbyFrontend::cssPixels( 10 );
	const Int field = MAX( fontHeight, LobbyFrontend::cssPixels( 16 * 1.35f ) ) + 2 * LobbyFrontend::cssPixels( 4 );
	const Int width = MIN( LobbyFrontend::cssPixels( 620 ), TheDisplay->getWidth() - LobbyFrontend::cssPixels( 32 ) );
	const Int height = 2 * border + 2 * LobbyFrontend::cssPixels( 6 ) + MAX( field, audienceHeight );
	chatWindow->winSetPosition( LobbyFrontend::cssPixels( 16 ), LobbyFrontend::cssPixels( 132 ) );
	chatWindow->winSetSize( width, height );
	// The text where the page's field has it, and clipped at the end of the box's padding.
	const Int textX = border + paddingX + audienceWidth + LobbyFrontend::cssPixels( 8 );
	const Int textY = (height - fontHeight) / 2;
	const Int textEnd = width - border - paddingX;
	chatTextEntry->winSetPosition( textX - ENTRY_TEXT_X, textY - ENTRY_TEXT_Y );
	chatTextEntry->winSetSize( textEnd - textX + ENTRY_TEXT_X + ENTRY_CLIP_X, fontHeight + 2 * ENTRY_TEXT_Y );
}

/// The box of .chat-over-game, rgba(11, 14, 18, .72) with a border of rgba(240, 166, 65, .55) and a radius of 4, and the
/// audience in var(--accent), the allies in var(--good).
static void drawShellChat( GameWindow *window, WinInstanceData *instData )
{
	Int x = 0, y = 0, width = 0, height = 0;
	window->winGetScreenPosition( &x, &y );
	window->winGetSize( &width, &height );
	LobbyFrontend::drawBox( x, y, width, height, LobbyFrontend::cssPixels( 4 ), GameMakeColor( 11, 14, 18, 184 ),
		GameMakeColor( 240, 166, 65, 140 ) );
	if (s_shellChatAudience == nullptr)
		return;
	Int audienceWidth = 0, audienceHeight = 0;
	s_shellChatAudience->getSize( &audienceWidth, &audienceHeight );
	const Bool allies = inGameChatType == INGAME_CHAT_ALLIES && !chatOfSpectator();
	s_shellChatAudience->draw( x + 1 + LobbyFrontend::cssPixels( 10 ), y + (height - audienceHeight) / 2,
		allies ? GameMakeColor( 92, 201, 138, 255 ) : GameMakeColor( 240, 166, 65, 255 ), GameMakeColor( 0, 0, 0, 0 ) );
}

/// Tab writes to the allies or to everyone, as on the page (a spectator's line has no allies); the other keys are the text
/// entry's.
static WindowMsgHandledType shellChatEntryInput( GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2 )
{
	if (msg == GWM_CHAR && mData1 == KEY_TAB)
	{
		if (BitIsSet( mData2, KEY_STATE_DOWN ) && !chatOfSpectator())
			SetInGameChatType( inGameChatType == INGAME_CHAT_ALLIES ? INGAME_CHAT_EVERYONE : INGAME_CHAT_ALLIES );
		return MSG_HANDLED;
	}
	return GadgetTextEntryInput( window, msg, mData1, mData2 );
}

/// The windows of the page's line: the box, a window that draws itself with the callbacks of the game's line, and in it the
/// game's text entry, with no look of its own but the text in var(--text) and no shadow; 300 characters as the page's
/// field, of which a text entry holds ENTRY_TEXT_LEN.
static void createShellChat()
{
	WinInstanceData instData;
	instData.init();
	instData.m_style = GWS_USER_WINDOW;
	chatWindow = TheWindowManager->winCreate( nullptr, WIN_STATUS_ENABLED, 0, 0, 100, 40, InGameChatSystem, &instData );
	if (chatWindow == nullptr)
		return;
	chatWindow->winSetInputFunc( InGameChatInput );
	chatWindow->winSetDrawFunc( drawShellChat );
	EntryData entryData;
	memset( &entryData, 0, sizeof( entryData ) );
	entryData.maxTextLen = 300;
	instData.init();
	instData.m_style = GWS_ENTRY_FIELD | GWS_MOUSE_TRACK;
	chatTextEntry = TheWindowManager->gogoGadgetTextEntry( chatWindow, WIN_STATUS_ENABLED, 0, 0, 100, 24, &instData, &entryData,
		LobbyFrontend::pageFont( LobbyFrontend::PAGE_FONT_TEXT, 16 ), FALSE );
	if (chatTextEntry == nullptr)
	{
		TheWindowManager->winDestroy( chatWindow );
		chatWindow = nullptr;
		return;
	}
	chatTextEntry->winSetInputFunc( shellChatEntryInput );
	const Color text = GameMakeColor( 233, 237, 242, 255 );
	const Color none = GameMakeColor( 0, 0, 0, 0 );
	chatTextEntry->winSetEnabledTextColors( text, none );
	chatTextEntry->winSetHiliteTextColors( text, none );
	chatTextEntry->winSetDisabledTextColors( text, none );
	chatTextEntry->winSetIMECompositeTextColors( text, none );
	GadgetTextEntrySetText( chatTextEntry, UnicodeString::TheEmptyString );
	chatTypeStaticText = nullptr;
	layoutShellChat();
}

/// Esc or a click into the game: the line goes, and what was written with it, as the page's.
static void leaveShellChat()
{
	if (chatTextEntry != nullptr)
		GadgetTextEntrySetText( chatTextEntry, UnicodeString::TheEmptyString );
	HideInGameChat();
	s_savedChat.clear();
}
#endif

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void ShowInGameChat( Bool immediate )
{
	if (TheGameLogic->isInReplayGame())
		return;

	if (TheInGameUI->isQuitMenuVisible())
		return;

	if (TheDisconnectMenu && TheDisconnectMenu->isScreenVisible())
		return;

	if (chatWindow)
	{
		chatWindow->winHide(FALSE);
		chatWindow->winEnable(TRUE);
		chatTextEntry->winHide(FALSE);
		chatTextEntry->winEnable(TRUE);
		GadgetTextEntrySetText( chatTextEntry, s_savedChat );
		s_savedChat.clear();
	}
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
	else if (LobbyFrontend::isShell())
	{
		createShellChat();
		if (chatWindow == nullptr)
			return;
	}
#endif
	else
	{
		chatWindow = TheWindowManager->winCreateFromScript( "InGameChat.wnd" );

		static NameKeyType textEntryChatID = TheNameKeyGenerator->nameToKey( "InGameChat.wnd:TextEntryChat" );
		chatTextEntry = TheWindowManager->winGetWindowFromId( nullptr, textEntryChatID );
		GadgetTextEntrySetText( chatTextEntry, UnicodeString::TheEmptyString );

		static NameKeyType chatTypeStaticTextID = TheNameKeyGenerator->nameToKey( "InGameChat.wnd:StaticTextChatType" );
		chatTypeStaticText = TheWindowManager->winGetWindowFromId( nullptr, chatTypeStaticTextID );
	}
	TheWindowManager->winSetFocus( chatTextEntry );
	SetInGameChatType( INGAME_CHAT_EVERYONE );
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void ResetInGameChat()
{
	if(chatWindow)
		TheWindowManager->winDestroy( chatWindow );
	chatWindow = nullptr;
	chatTextEntry = nullptr;
	chatTypeStaticText = nullptr;
	s_savedChat.clear();
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
	if (s_shellChatAudience != nullptr && TheDisplayStringManager != nullptr)
		TheDisplayStringManager->freeDisplayString( s_shellChatAudience );
	s_shellChatAudience = nullptr;
#endif
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void HideInGameChat( Bool immediate )
{
	if (chatWindow)
	{
		s_savedChat = GadgetTextEntryGetText( chatTextEntry );
		chatWindow->winHide(TRUE);
		chatWindow->winEnable(FALSE);
		chatTextEntry->winHide(TRUE);
		chatTextEntry->winEnable(FALSE);
		TheWindowManager->winSetFocus( nullptr );
	}
	TheWindowManager->winSetFocus( nullptr );
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void SetInGameChatType( InGameChatType chatType )
{
	inGameChatType = chatType;
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
	if (LobbyFrontend::isShell() && chatWindow != nullptr && chatTypeStaticText == nullptr)
	{
		layoutShellChat();
		return;
	}
#endif
	if (chatTypeStaticText)
	{
		switch (inGameChatType)
		{
		case INGAME_CHAT_EVERYONE:
			if (ThePlayerList->getLocalPlayer()->isPlayerActive())
				GadgetStaticTextSetText( chatTypeStaticText, TheGameText->fetch("Chat:Everyone") );
			else
				GadgetStaticTextSetText( chatTypeStaticText, TheGameText->fetch("Chat:Observers") );
			break;
		case INGAME_CHAT_ALLIES:
			GadgetStaticTextSetText( chatTypeStaticText, TheGameText->fetch("Chat:Allies") );
			break;
		case INGAME_CHAT_PLAYERS:
			GadgetStaticTextSetText( chatTypeStaticText, TheGameText->fetch("Chat:Players") );
			break;
		}
	}
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
Bool IsInGameChatActive() {
	if (chatWindow != nullptr) {
		if (chatWindow->winIsHidden() == FALSE) {
			return TRUE;
		}
	}
	return FALSE;
}

#if !RTS_LINUX_SERVER
// Slash commands -------------------------------------------------------------------------
extern "C" {
int getQR2HostingStatus();
}
extern int isThreadHosting;
#endif

Bool handleInGameSlashCommands(UnicodeString uText)
{
	AsciiString message;
	message.translate(uText);

	if (message.getCharAt(0) != '/')
	{
		return FALSE; // not a slash command
	}

	AsciiString remainder = message.str() + 1;
	AsciiString token;
	remainder.nextToken(&token);
	token.toLower();

#if !RTS_LINUX_SERVER
	if (token == "host")
	{
		UnicodeString s;
		s.format(L"Hosting qr2:%d thread:%d", getQR2HostingStatus(), isThreadHosting);
		TheInGameUI->message(s);
		return TRUE; // was a slash command
	}
#endif

	return FALSE; // not a slash command
}

// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void ToggleInGameChat( Bool immediate )
{
	static Bool justHid = false;
	if (justHid)
	{
		justHid = false;
		return;
	}

	if (TheGameLogic->isInReplayGame())
		return;

#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
	// TheSuperHackers @feature tedovichka 03/11/2026 Under the shell of the native client the line goes to the lobby, which
	// has the chat of the match: no game of the network here.
	const Bool shell = LobbyFrontend::isShell();
#else
	const Bool shell = FALSE;
#endif
	if (!shell && !TheGameInfo->isMultiPlayer() && TheGlobalData->m_netMinPlayers)
		return;

	if (chatWindow)
	{
		Bool show = chatWindow->winIsHidden();
		if (show)
			ShowInGameChat( immediate );
		else
		{
			if (chatTextEntry)
			{
				// Send what is there, clear it out, and hide the window
				UnicodeString msg = GadgetTextEntryGetText( chatTextEntry );
				msg.trim();
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
				if (shell)
				{
					if (!msg.isEmpty())
					{
						TheLanguageFilter->filterLine(msg);
						LobbyFrontend::sendChat(msg, inGameChatType == INGAME_CHAT_ALLIES);
					}
				}
				else
#endif
				if (!msg.isEmpty() && !handleInGameSlashCommands(msg))
				{
					const Player *localPlayer = ThePlayerList->getLocalPlayer();
					Int playerMask = 0;

					for (Int i=0; i<MAX_SLOTS; ++i)
					{
						const Player *player = ThePlayerList->getPlayerFromSlotIndex(i);
						if (player && localPlayer)
						{
							switch (inGameChatType)
							{
							case INGAME_CHAT_EVERYONE:
								if (!TheGameInfo->getConstSlot(i)->isMuted())
									playerMask |= (1<<i);
								break;
							case INGAME_CHAT_ALLIES:
								if ( (player->getRelationship(localPlayer->getDefaultTeam()) == ALLIES &&
									localPlayer->getRelationship(player->getDefaultTeam()) == ALLIES) || player==localPlayer )
									playerMask |= (1<<i);
								break;
							case INGAME_CHAT_PLAYERS:
								if ( player == localPlayer )
									playerMask |= (1<<i);
								break;
							}
						}
					}
					TheLanguageFilter->filterLine(msg);
					TheNetwork->sendChat(msg, playerMask);
				}
				GadgetTextEntrySetText( chatTextEntry, UnicodeString::TheEmptyString );
				HideInGameChat( immediate );
				justHid = true;
			}
		}
	}
	else
	{
		ShowInGameChat( immediate );
	}
}


// ------------------------------------------------------------------------------------------------
// ------------------------------------------------------------------------------------------------
void InGameChatClickAt( Int x, Int y )
{
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
	if (!LobbyFrontend::isShell() || !IsInGameChatActive())
		return;
	if (chatWindow->winPointInWindow( x, y ) || (chatTextEntry != nullptr && chatTextEntry->winPointInWindow( x, y )))
		return;
	leaveShellChat();
#endif
}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType InGameChatInput( GameWindow *window, UnsignedInt msg,
																			WindowMsgData mData1, WindowMsgData mData2 )
{

	switch( msg )
	{

		// --------------------------------------------------------------------------------------------
		case GWM_CHAR:
		{
			UnsignedByte key = mData1;
//			UnsignedByte state = mData2;

			switch( key )
			{

				// ----------------------------------------------------------------------------------------
				case KEY_ESC:
				{
#if defined(RTS_HAS_AUTHORITATIVE_SERVER) && !RTS_LINUX_SERVER
					if (LobbyFrontend::isShell())
					{
						leaveShellChat();
						return MSG_HANDLED;
					}
#endif
					HideInGameChat();
					return MSG_HANDLED;
					//return MSG_IGNORED;
				}

			}

			return MSG_HANDLED;

		}

	}

	return MSG_IGNORED;

}

//-------------------------------------------------------------------------------------------------
//-------------------------------------------------------------------------------------------------
WindowMsgHandledType InGameChatSystem( GameWindow *window, UnsignedInt msg,
																			 WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{
		//---------------------------------------------------------------------------------------------
		case GGM_FOCUS_CHANGE:
		{
//			Bool focus = (Bool) mData1;
			//if (focus)
				//TheWindowManager->winSetGrabWindow( chatTextEntry );
			break;
		}

		//---------------------------------------------------------------------------------------------
		case GWM_INPUT_FOCUS:
		{
			// if we're givin the opportunity to take the keyboard focus we must say we want it
			if( mData1 == TRUE )
				*(Bool *)mData2 = TRUE;

			return MSG_HANDLED;
		}

		//---------------------------------------------------------------------------------------------
		case GEM_EDIT_DONE:
		{
			ToggleInGameChat();
			//HideInGameChat();

			break;

		}

		//---------------------------------------------------------------------------------------------
		case GBM_SELECTED:
		{
			GameWindow *control = (GameWindow *)mData1;
			static NameKeyType buttonClearID = TheNameKeyGenerator->nameToKey( "InGameChat.wnd:ButtonClear" );
			if (control && control->winGetWindowId() == buttonClearID)
			{
				if (chatTextEntry)
					GadgetTextEntrySetText( chatTextEntry, UnicodeString::TheEmptyString );
				s_savedChat.clear();
			}
			break;

		}

		//---------------------------------------------------------------------------------------------
		default:
			return MSG_IGNORED;

	}

	return MSG_HANDLED;

}

