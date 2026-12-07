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

// The pad of the native engine (Win32Gamepad.h). XInput comes from its DLL when the engine first looks for a pad
// (xinput1_4 of Windows 8 and later, else xinput1_3 or xinput9_1_0), so the engine starts without one too. The first of
// the four places of XInput that answers has the pad. Without one, the engine asks one place every half a second, in
// turn: asking a place without a pad costs time on Windows, which a frame should not wait for every frame.

#include <windows.h>

#include "Common/Debug.h"
#include "GameClient/Display.h"
#include "GameClient/Gamepad.h"
#include "Win32Device/GameClient/Win32Gamepad.h"
#include "WinMain.h"

namespace
{

// The layout of XINPUT_STATE (xinput.h), without the header.
struct XInputPad
{
	DWORD packet;
	WORD buttons;
	BYTE leftTrigger;
	BYTE rightTrigger;
	SHORT leftX;
	SHORT leftY;
	SHORT rightX;
	SHORT rightY;
};

typedef DWORD ( WINAPI *XInputGetStateFunction )( DWORD index, XInputPad *state );

// The buttons of XINPUT_GAMEPAD.
const WORD XINPUT_UP = 0x0001;
const WORD XINPUT_DOWN = 0x0002;
const WORD XINPUT_LEFT = 0x0004;
const WORD XINPUT_RIGHT = 0x0008;
const WORD XINPUT_START = 0x0010;
const WORD XINPUT_BACK = 0x0020;
const WORD XINPUT_LEFT_THUMB = 0x0040;
const WORD XINPUT_RIGHT_THUMB = 0x0080;
const WORD XINPUT_LEFT_SHOULDER = 0x0100;
const WORD XINPUT_RIGHT_SHOULDER = 0x0200;
const WORD XINPUT_A = 0x1000;
const WORD XINPUT_B = 0x2000;
const WORD XINPUT_X = 0x4000;
const WORD XINPUT_Y = 0x8000;
// TheSuperHackers @tweak tedovichka 14/11/2026 A trigger is a button of the mouse (Gamepad.cpp): it goes down past
// TRIGGER_DOWN and comes up under TRIGGER_UP, so that a finger that rests on it near one point does not click again and
// again, as it would at XINPUT_GAMEPAD_TRIGGER_THRESHOLD (30) both ways.
const BYTE TRIGGER_DOWN = 100;
const BYTE TRIGGER_UP = 64;
Bool theTriggerDown[ 2 ] = { FALSE, FALSE };

Bool triggerDown( BYTE value, Bool *down )
{
	*down = *down ? value >= TRIGGER_UP : value > TRIGGER_DOWN;
	return *down;
}

XInputGetStateFunction theGetState = nullptr;
Bool theLoaded = FALSE;
Int thePlace = -1;
Int theNextPlace = 0;
DWORD theNextLook = 0;

void load()
{
	if( theLoaded )
		return;
	theLoaded = TRUE;
	const char *const names[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
	for( const char *name : names )
	{
		HMODULE library = LoadLibraryA( name );
		if( library == nullptr )
			continue;
		theGetState = (XInputGetStateFunction)(void *)GetProcAddress( library, "XInputGetState" );
		if( theGetState != nullptr )
			return;
		FreeLibrary( library );
	}
}

Real stick( SHORT value )
{
	return value < 0 ? value / 32768.0f : value / 32767.0f;
}

/// The size of the client area of the window of the game, and of the picture of the game.
Bool sizes( Int *clientWidth, Int *clientHeight, Int *width, Int *height )
{
	RECT client;
	if( TheDisplay == nullptr || ApplicationHWnd == nullptr || !::GetClientRect( ApplicationHWnd, &client ) )
		return FALSE;
	*clientWidth = client.right - client.left;
	*clientHeight = client.bottom - client.top;
	*width = (Int)TheDisplay->getWidth();
	*height = (Int)TheDisplay->getHeight();
	return *clientWidth > 0 && *clientHeight > 0 && *width > 0 && *height > 0;
}

/// Windows shows its cursor where the pad put the cursor of the game. Windows tells the window of the move, and the
/// pad takes that for its own echo (GamepadMapper::onMouse).
void showCursor( Bool pad, Int x, Int y )
{
	Int clientWidth, clientHeight, width, height;
	if( !pad || !sizes( &clientWidth, &clientHeight, &width, &height ) )
		return;
	POINT point;
	point.x = ( x * clientWidth + clientWidth / 2 ) / width;
	point.y = ( y * clientHeight + clientHeight / 2 ) / height;
	if( ::ClientToScreen( ApplicationHWnd, &point ) )
		::SetCursorPos( point.x, point.y );
}

} // namespace

//-------------------------------------------------------------------------------------------------
void Win32Gamepad_clientToGame( Int *x, Int *y )
{
	Int clientWidth, clientHeight, width, height;
	if( !sizes( &clientWidth, &clientHeight, &width, &height ) || ( clientWidth == width && clientHeight == height ) )
		return;
	*x = *x * width / clientWidth;
	*y = *y * height / clientHeight;
}

//-------------------------------------------------------------------------------------------------
void Win32Gamepad_poll( Bool active )
{
	Gamepad::showCursor = showCursor;
	GamepadState state;
	if( !active )
	{
		Gamepad::setState( state );
		return;
	}
	load();
	if( theGetState == nullptr )
	{
		Gamepad::setState( state );
		return;
	}

	XInputPad pad;
	if( thePlace >= 0 && theGetState( (DWORD)thePlace, &pad ) != ERROR_SUCCESS )
	{
		thePlace = -1;
		theNextLook = GetTickCount();
	}
	if( thePlace < 0 )
	{
		const DWORD now = GetTickCount();
		if( (Int)( now - theNextLook ) < 0 )
		{
			Gamepad::setState( state );
			return;
		}
		if( theGetState( (DWORD)theNextPlace, &pad ) != ERROR_SUCCESS )
		{
			theNextPlace = ( theNextPlace + 1 ) % 4;
			theNextLook = now + 500;
			Gamepad::setState( state );
			return;
		}
		thePlace = theNextPlace;
	}

	const struct { WORD xinput; GamepadState::Button button; } buttons[] =
	{
		{ XINPUT_A, GamepadState::BUTTON_A },
		{ XINPUT_B, GamepadState::BUTTON_B },
		{ XINPUT_X, GamepadState::BUTTON_X },
		{ XINPUT_Y, GamepadState::BUTTON_Y },
		{ XINPUT_LEFT_SHOULDER, GamepadState::BUTTON_LB },
		{ XINPUT_RIGHT_SHOULDER, GamepadState::BUTTON_RB },
		{ XINPUT_BACK, GamepadState::BUTTON_VIEW },
		{ XINPUT_START, GamepadState::BUTTON_MENU },
		{ XINPUT_LEFT_THUMB, GamepadState::BUTTON_L3 },
		{ XINPUT_RIGHT_THUMB, GamepadState::BUTTON_R3 },
		{ XINPUT_UP, GamepadState::BUTTON_UP },
		{ XINPUT_DOWN, GamepadState::BUTTON_DOWN },
		{ XINPUT_LEFT, GamepadState::BUTTON_LEFT },
		{ XINPUT_RIGHT, GamepadState::BUTTON_RIGHT },
	};
	for( const auto &entry : buttons )
	{
		if( pad.buttons & entry.xinput )
			state.buttons |= 1u << entry.button;
	}
	if( triggerDown( pad.leftTrigger, &theTriggerDown[ 0 ] ) )
		state.buttons |= 1u << GamepadState::BUTTON_LT;
	if( triggerDown( pad.rightTrigger, &theTriggerDown[ 1 ] ) )
		state.buttons |= 1u << GamepadState::BUTTON_RT;
	// XInput has up positive, the layout of the pad down.
	state.axes[ GamepadState::AXIS_LEFT_X ] = stick( pad.leftX );
	state.axes[ GamepadState::AXIS_LEFT_Y ] = -stick( pad.leftY );
	state.axes[ GamepadState::AXIS_RIGHT_X ] = stick( pad.rightX );
	state.axes[ GamepadState::AXIS_RIGHT_Y ] = -stick( pad.rightY );
	state.connected = TRUE;
	Gamepad::setState( state );
}
