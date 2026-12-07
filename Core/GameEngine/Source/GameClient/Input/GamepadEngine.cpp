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

// The pad of the engine (GameClient/Gamepad.h): the layout of GamepadMapper over the game. The cursor and the buttons of
// the mouse go into the events of the mouse, Shift and Ctrl into the keys of the keyboard, the rest into the messages
// of the stream, as the command map makes them of keys; the platform shows the cursor (Gamepad::showCursor).

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/Gamepad.h"

#include "Common/FramePacer.h"
#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "Common/NameKeyGenerator.h"
#include "Common/OptionPreferences.h"
#include "GameClient/Display.h"
#include "GameClient/Gadget.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Keyboard.h"
#include "GameClient/Mouse.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include "GameNetwork/LobbyFrontend.h"
#endif

#include <cstring>

void ( *Gamepad::showCursor )( Bool pad, Int x, Int y ) = nullptr;

namespace
{

/// The scroll of a scroll key in a frame (SCROLL_AMT of LookAtXlat.cpp).
const Real SCROLL_AMOUNT = 200.0f;

Bool isShownOnScreen( GameWindow *window )
{
	for( ; window != nullptr; window = window->winGetParent() )
	{
		if( window->winIsHidden() )
			return FALSE;
	}
	return TRUE;
}

/// The push buttons on screen that take a click, in the windows from this one on and their children.
void collectButtons( GameWindow *window, Int width, Int height, ICoord2D *middles, Int max, Int *count )
{
	for( ; window != nullptr && *count < max; window = window->winGetNext() )
	{
		if( window->winIsHidden() )
			continue;
		if( ( window->winGetStyle() & GWS_PUSH_BUTTON ) && window->winGetEnabled() )
		{
			Int x, y, w, h;
			window->winGetScreenPosition( &x, &y );
			window->winGetSize( &w, &h );
			const Int middleX = x + w / 2;
			const Int middleY = y + h / 2;
			// Not a button as big as a quarter of the screen: such a window only catches clicks over a part of it.
			if( w > 4 && h > 4 && w < width / 2 && h < height / 2 && middleX >= 0 && middleY >= 0 && middleX < width && middleY < height )
			{
				middles[ *count ].x = middleX;
				middles[ *count ].y = middleY;
				++*count;
			}
		}
		collectButtons( window->winGetChild(), width, height, middles, max, count );
	}
}

MouseIO mouseEvent( Int x, Int y )
{
	MouseIO event;
	memset( &event, 0, sizeof( event ) );
	event.pos.x = x;
	event.pos.y = y;
	event.time = timeGetTime();
	event.leftState = MBS_None;
	event.rightState = MBS_None;
	event.middleState = MBS_None;
	return event;
}

class EngineOutput : public GamepadOutput
{
public:
	virtual Bool isBlocked() override
	{
		if( TheGameLogic == nullptr || !TheGameLogic->isInGame() || TheGameLogic->isInShellGame() || TheGameLogic->isLoadingMap() )
			return TRUE;
		if( TheInGameUI == nullptr || !TheInGameUI->getInputEnabled() || TheMouse == nullptr || TheKeyboard == nullptr
			|| TheMessageStream == nullptr || TheDisplay == nullptr || TheTacticalView == nullptr || TheWritableGlobalData == nullptr )
			return TRUE;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		if( LobbyFrontend::isOverlayShown() )
			return TRUE;
#endif
		return FALSE;
	}

	virtual UnsignedInt now() override
	{
		return timeGetTime();
	}

	virtual UnsignedInt doubleClickTime() override
	{
		return TheGlobalData != nullptr ? TheGlobalData->m_doubleClickTimeMS : 500;
	}

	virtual void getScreenSize( Int *width, Int *height ) override
	{
		*width = TheDisplay != nullptr ? (Int)TheDisplay->getWidth() : 0;
		*height = TheDisplay != nullptr ? (Int)TheDisplay->getHeight() : 0;
	}

	virtual ICoord2D getMousePosition() override
	{
		return TheMouse->getMouseStatus()->pos;
	}

	virtual void takeCursor( Bool pad, Int x, Int y ) override
	{
		if( pad )
		{
			// The orders of the left button, as with the fingers (WebInput.cpp web_input_touch_mode): A clicks, B cancels.
			TheWritableGlobalData->m_useAlternateMouse = FALSE;
			if( !TheMouse->isCursorInside() )
				TheMouse->onCursorMovedInside();
		}
		else
		{
			OptionPreferences prefs;
			TheWritableGlobalData->m_useAlternateMouse = prefs.getAlternateMouseModeEnabled();
		}
		if( Gamepad::showCursor != nullptr )
			Gamepad::showCursor( pad, x, y );
	}

	virtual void moveCursor( Int x, Int y ) override
	{
		TheMouse->injectEvent( mouseEvent( x, y ) );
		if( !TheMouse->isCursorInside() )
			TheMouse->onCursorMovedInside();
		if( Gamepad::showCursor != nullptr )
			Gamepad::showCursor( TRUE, x, y );
	}

	virtual void mouseButton( Bool right, Int state, Int x, Int y ) override
	{
		MouseIO event = mouseEvent( x, y );
		if( right )
			event.rightState = (MouseButtonState)state;
		else
			event.leftState = (MouseButtonState)state;
		TheMouse->injectEvent( event );
	}

	virtual void key( UnsignedByte key, Bool down ) override
	{
		if( TheKeyboard != nullptr )
			TheKeyboard->injectKey( key, down );
	}

	virtual void meta( Int type ) override
	{
		TheMessageStream->appendMessage( (GameMessage::Type)type );
	}

	virtual void scrollCamera( Real x, Real y ) override
	{
		// As the scroll keys of LookAtXlat.cpp, at the speed of the frames and the scroll speed of the settings.
		const Real fpsRatio = TheFramePacer != nullptr ? TheFramePacer->getBaseOverUpdateFpsRatio() : 1.0f;
		const Real amount = SCROLL_AMOUNT * fpsRatio * TheGlobalData->m_keyboardScrollFactor;
		Coord2D offset;
		offset.x = TheGlobalData->m_horizontalScrollSpeedFactor * amount * x;
		offset.y = TheGlobalData->m_verticalScrollSpeedFactor * amount * y;
		TheTacticalView->userScrollBy( &offset );
	}

	virtual void zoomCamera( Int direction ) override
	{
		if( TheInGameUI == nullptr )
			return;
		TheInGameUI->setCameraZoomIn( direction > 0 );
		TheInGameUI->setCameraZoomOut( direction < 0 );
	}

	virtual void rotateCamera( Int direction ) override
	{
		if( TheInGameUI == nullptr )
			return;
		TheInGameUI->setCameraRotateRight( direction > 0 );
		TheInGameUI->setCameraRotateLeft( direction < 0 );
	}

	virtual Bool isOverObject() override
	{
		return TheInGameUI->getMousedOverDrawableID() != INVALID_DRAWABLE_ID;
	}

	virtual Int getButtons( ICoord2D *middles, Int max ) override
	{
		if( TheWindowManager == nullptr || TheDisplay == nullptr )
			return 0;
		Int count = 0;
		collectButtons( TheWindowManager->winGetWindowList(), (Int)TheDisplay->getWidth(), (Int)TheDisplay->getHeight(), middles, max, &count );
		return count;
	}

	virtual Bool getRadar( IRegion2D *region ) override
	{
		if( TheWindowManager == nullptr )
			return FALSE;
		GameWindow *radar = TheWindowManager->winGetWindowFromId( nullptr, NAMEKEY( "ControlBar.wnd:LeftHUD" ) );
		if( radar == nullptr || !isShownOnScreen( radar ) )
			return FALSE;
		Int x, y, w, h;
		radar->winGetScreenPosition( &x, &y );
		radar->winGetSize( &w, &h );
		region->lo.x = x;
		region->lo.y = y;
		region->hi.x = x + w - 1;
		region->hi.y = y + h - 1;
		return w > 0 && h > 0;
	}

	virtual Bool wantsMap() override
	{
		return TheInGameUI->getPendingPlaceType() != nullptr || TheInGameUI->getGUICommand() != nullptr;
	}
};

GamepadState theState;
GamepadMapper theMapper;
EngineOutput theOutput;
GamepadOptions theOptions;
Bool theOptionsLoaded = FALSE;
UnsignedInt theLastUpdate = 0;

Int clampOption( Int value, Int low, Int high )
{
	return value < low ? low : ( value > high ? high : value );
}

/// The settings that Options.ini keeps, once: the lobby sets them later (LobbyFrontend.cpp).
void loadOptions()
{
	if( theOptionsLoaded )
		return;
	theOptionsLoaded = TRUE;
	OptionPreferences pref;
	theOptions.on = pref.getInt( "GamepadOn", 1 ) != 0;
	theOptions.cursorSpeed = clampOption( pref.getInt( "GamepadCursorSpeed", 5 ), 1, 10 );
	theOptions.cameraSpeed = clampOption( pref.getInt( "GamepadCameraSpeed", 5 ), 1, 10 );
	theOptions.deadZone = clampOption( pref.getInt( "GamepadDeadZone", 15 ), 5, 30 );
	theOptions.invertCamera = pref.getInt( "GamepadInvertCamera", 0 ) != 0;
	theOptions.swapAB = pref.getInt( "GamepadSwapAB", 0 ) != 0;
	theMapper.setOptions( theOptions );
}

} // namespace

//-------------------------------------------------------------------------------------------------
void Gamepad::setState( const GamepadState &state )
{
	theState = state;
}

//-------------------------------------------------------------------------------------------------
void Gamepad::update()
{
	loadOptions();
	const UnsignedInt now = timeGetTime();
	const Real seconds = theLastUpdate != 0 ? ( now - theLastUpdate ) / 1000.0f : 0.0f;
	theLastUpdate = now;
	theMapper.update( theState, seconds, theOutput );
}

//-------------------------------------------------------------------------------------------------
Bool Gamepad::onMouse( Int x, Int y, Bool click )
{
	return theMapper.onMouse( x, y, click, theOutput );
}

//-------------------------------------------------------------------------------------------------
Bool Gamepad::ownsCursor()
{
	return theMapper.ownsCursor();
}

//-------------------------------------------------------------------------------------------------
const GamepadOptions &Gamepad::getOptions()
{
	loadOptions();
	return theOptions;
}

//-------------------------------------------------------------------------------------------------
void Gamepad::setOptions( const GamepadOptions &options )
{
	loadOptions();
	theOptions = options;
	theMapper.setOptions( theOptions );
}
