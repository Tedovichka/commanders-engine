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

// The layout of the pad (GameClient/Gamepad.h): what each button and stick does, frame by frame. It knows the game only
// through GamepadOutput, so a test drives it with a pad of its own.
//
// The layout, as the settings of the lobby show it:
// - left stick: the cursor, slower over what it can choose, faster when held all the way over;
// - right stick: the camera scrolls; with LB held it zooms (up and down) and turns (left and right);
// - A or LT: the left button of the mouse (held, it drags a box; twice, a double click); B or RT: the right button;
// - X: attack move; Y: the units like the chosen ones on screen;
// - LB held: A attacks by force (Ctrl), B stops, X chooses all the army, Y the next idle worker;
// - RB held: Shift, as with the mouse (RB + A adds to the choice or takes out of it, RB + the cross adds a team);
// - RB alone, pressed and let go: the cursor goes to the buttons on screen, the cross steps over them, A presses, B or RB
//   goes back to the map;
// - the cross: the teams 1 to 4 (5 to 8 with LB): a press chooses the team, twice it shows it, held it makes it;
// - View: the cursor goes to the radar, and back again; the stick takes it off the radar as off anything else;
// - L3: the command center; R3: the last event of the radar (with LB: the camera as it was);
// - Menu: the menu of the match.
//
// TheSuperHackers @tweak tedovichka 14/11/2026 The triggers are the buttons of the mouse, LT the left and RT the right,
// as players take them; Shift went from RT to RB held, and the zoom and the turn of the camera from LT to LB. The radar
// no longer holds the cursor: a player who came there by View, not knowing it, could not leave it with the stick.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/Gamepad.h"

#include "Common/MessageStream.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Mouse.h"

#include <cmath>
#include <cstdlib>

namespace
{

UnsignedInt bitOf( GamepadState::Button button )
{
	return 1u << button;
}

Real clampReal( Real value, Real low, Real high )
{
	return value < low ? low : ( value > high ? high : value );
}

Int clampInt( Int value, Int low, Int high )
{
	return value < low ? low : ( value > high ? high : value );
}

/// A stick past its dead zone: its direction, and how far it goes from 0 to 1 of the rest of its way.
void shapeStick( Real x, Real y, Real deadZone, Real *directionX, Real *directionY, Real *amount )
{
	const Real length = sqrtf( x * x + y * y );
	if( length <= deadZone || length <= 0.0f )
	{
		*directionX = 0.0f;
		*directionY = 0.0f;
		*amount = 0.0f;
		return;
	}
	*directionX = x / length;
	*directionY = y / length;
	*amount = clampReal( ( length - deadZone ) / ( 1.0f - deadZone ), 0.0f, 1.0f );
}

/// The directions of the cross, in the order of the teams they choose: up 1, right 2, down 3, left 4.
const GamepadState::Button TEAM_BUTTONS[ 4 ] =
{
	GamepadState::BUTTON_UP,
	GamepadState::BUTTON_RIGHT,
	GamepadState::BUTTON_DOWN,
	GamepadState::BUTTON_LEFT,
};

const Int STEP_X[ 4 ] = { 0, 1, 0, -1 };
const Int STEP_Y[ 4 ] = { -1, 0, 1, 0 };

} // namespace

//-------------------------------------------------------------------------------------------------
GamepadState::GamepadState()
	: buttons( 0 ), connected( FALSE ), blocked( FALSE )
{
	for( Int i = 0; i < AXIS_COUNT; ++i )
		axes[ i ] = 0.0f;
}

//-------------------------------------------------------------------------------------------------
GamepadOptions::GamepadOptions()
	: on( TRUE ), cursorSpeed( 5 ), cameraSpeed( 5 ), deadZone( 15 ), invertCamera( FALSE ), swapAB( FALSE )
{
}

//-------------------------------------------------------------------------------------------------
GamepadMapper::GamepadMapper()
	: m_owns( FALSE ),
		m_mode( MODE_MAP ),
		m_cursorX( 0.0f ),
		m_cursorY( 0.0f ),
		m_hasLastButton( FALSE ),
		m_previous( 0 ),
		m_fullTilt( 0.0f ),
		m_leftDown( FALSE ),
		m_bAction( B_NONE ),
		m_lastLeftDown( 0 ),
		m_hasLastLeft( FALSE ),
		m_ctrl( FALSE ),
		m_shift( FALSE ),
		m_ctrlUpLater( FALSE ),
		m_shiftUpLater( FALSE ),
		m_zoom( 0 ),
		m_rotate( 0 ),
		m_checkMapFrames( 0 ),
		m_stepAt( 0 ),
		m_rbFrom( 0 ),
		m_rbAlone( FALSE )
{
	m_shown.x = m_shown.y = 0;
	m_rest.x = m_rest.y = 0;
	m_mapCursor.x = m_mapCursor.y = 0;
	m_lastButton.x = m_lastButton.y = 0;
	m_lastLeftAt.x = m_lastLeftAt.y = 0;
	m_radar.lo.x = m_radar.lo.y = m_radar.hi.x = m_radar.hi.y = 0;
	for( Int i = 0; i < 4; ++i )
	{
		m_teamFrom[ i ] = 0;
		m_teamBase[ i ] = 0;
		m_teamArmed[ i ] = FALSE;
		m_teamDone[ i ] = FALSE;
	}
}

//-------------------------------------------------------------------------------------------------
ICoord2D GamepadMapper::getCursor() const
{
	ICoord2D at;
	at.x = (Int)floorf( m_cursorX + 0.5f );
	at.y = (Int)floorf( m_cursorY + 0.5f );
	return at;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::update( const GamepadState &state, Real seconds, GamepadOutput &out )
{
	// The keys that the last frame let go of come up now: the click of that frame took them as down.
	if( m_ctrlUpLater )
	{
		m_ctrlUpLater = FALSE;
		m_ctrl = FALSE;
		out.key( KEY_LCTRL, FALSE );
	}
	if( m_shiftUpLater )
	{
		m_shiftUpLater = FALSE;
		m_shift = FALSE;
		out.key( KEY_LSHIFT, FALSE );
	}

	UnsignedInt buttons = state.connected ? state.buttons : 0;
	if( m_options.swapAB )
	{
		const UnsignedInt a = buttons & bitOf( GamepadState::BUTTON_A );
		const UnsignedInt b = buttons & bitOf( GamepadState::BUTTON_B );
		buttons &= ~( bitOf( GamepadState::BUTTON_A ) | bitOf( GamepadState::BUTTON_B ) );
		if( a )
			buttons |= bitOf( GamepadState::BUTTON_B );
		if( b )
			buttons |= bitOf( GamepadState::BUTTON_A );
	}
	// The triggers are the buttons of the mouse as well: LT the left one, as A, and RT the right one, as B, in their
	// places whatever swapAB does with the buttons on the face of the pad.
	if( buttons & bitOf( GamepadState::BUTTON_LT ) )
		buttons |= bitOf( GamepadState::BUTTON_A );
	if( buttons & bitOf( GamepadState::BUTTON_RT ) )
		buttons |= bitOf( GamepadState::BUTTON_B );

	// Blocked, the pad does nothing, and a button held through the block does nothing when it ends either: only a press
	// after it counts.
	if( !m_options.on || !state.connected || state.blocked || out.isBlocked() )
	{
		letGo( out );
		m_previous = buttons;
		return;
	}

	const UnsignedInt pressed = buttons & ~m_previous;
	const UnsignedInt released = m_previous & ~buttons;
	m_previous = buttons;

	const Real deadZone = clampInt( m_options.deadZone, 5, 30 ) / 100.0f;
	Real leftX, leftY, leftAmount;
	Real rightX, rightY, rightAmount;
	shapeStick( state.axes[ GamepadState::AXIS_LEFT_X ], state.axes[ GamepadState::AXIS_LEFT_Y ], deadZone, &leftX, &leftY, &leftAmount );
	shapeStick( state.axes[ GamepadState::AXIS_RIGHT_X ], state.axes[ GamepadState::AXIS_RIGHT_Y ], deadZone, &rightX, &rightY, &rightAmount );

	if( !m_owns )
	{
		if( pressed == 0 && leftAmount == 0.0f && rightAmount == 0.0f )
			return;
		take( out );
	}

	seconds = clampReal( seconds, 0.0f, 0.1f );
	const Bool layer = ( buttons & bitOf( GamepadState::BUTTON_LB ) ) != 0;

	// The cursor.
	moveCursor( leftX, leftY, leftAmount, seconds, out );

	// The camera: it scrolls, or with LB it zooms and turns.
	if( layer )
	{
		const Real up = -rightY * rightAmount;
		const Real right = rightX * rightAmount;
		setZoom( up > 0.4f ? 1 : ( up < -0.4f ? -1 : 0 ), out );
		setRotate( right > 0.4f ? 1 : ( right < -0.4f ? -1 : 0 ), out );
	}
	else
	{
		setZoom( 0, out );
		setRotate( 0, out );
		if( rightAmount > 0.0f )
		{
			// Slow near the middle of the stick, as the cursor, and as fast as the scroll keys all the way over at the
			// middle speed of the settings.
			const Real speed = ( 0.25f + 0.15f * clampInt( m_options.cameraSpeed, 1, 10 ) ) * ( 0.5f * rightAmount + 0.5f * rightAmount * rightAmount );
			out.scrollCamera( rightX * speed, ( m_options.invertCamera ? -rightY : rightY ) * speed );
		}
	}

	// RB held: Shift, down at once, before a click of this frame. RB alone, let go soon with nothing pressed while it was
	// held, is a press of its own: the buttons on screen, or back to the map from them.
	const UnsignedInt now = out.now();
	if( pressed & bitOf( GamepadState::BUTTON_RB ) )
	{
		m_rbFrom = now;
		m_rbAlone = TRUE;
		if( !m_shift )
		{
			m_shift = TRUE;
			out.key( KEY_LSHIFT, TRUE );
		}
		m_shiftUpLater = FALSE;
	}
	if( pressed & ~bitOf( GamepadState::BUTTON_RB ) )
		m_rbAlone = FALSE;
	if( released & bitOf( GamepadState::BUTTON_RB ) )
	{
		if( m_shift )
			m_shiftUpLater = TRUE;
		if( m_rbAlone && now - m_rbFrom < (UnsignedInt)RB_ALONE_MS )
		{
			if( m_mode == MODE_BUTTONS )
				backToMap( out );
			else
				enterButtons( out );
		}
		m_rbAlone = FALSE;
	}

	// A: the left button of the mouse; with LB, by force (Ctrl).
	if( pressed & bitOf( GamepadState::BUTTON_A ) )
	{
		if( layer && !m_ctrl )
		{
			m_ctrl = TRUE;
			m_ctrlUpLater = FALSE;
			out.key( KEY_LCTRL, TRUE );
		}
		leftDown( out );
	}
	if( released & bitOf( GamepadState::BUTTON_A ) )
	{
		if( m_leftDown )
		{
			leftUp( out );
			if( m_mode == MODE_BUTTONS )
				m_checkMapFrames = 4;
		}
		if( m_ctrl )
			m_ctrlUpLater = TRUE;
	}

	// B: the right button of the mouse; with LB, stop. Over the buttons it goes back to the map.
	if( pressed & bitOf( GamepadState::BUTTON_B ) )
	{
		m_bAction = B_NONE;
		if( m_mode == MODE_BUTTONS )
			backToMap( out );
		else if( layer )
			out.meta( GameMessage::MSG_META_STOP );
		else
		{
			const ICoord2D at = getCursor();
			out.mouseButton( TRUE, MBS_Down, at.x, at.y );
			m_bAction = B_RIGHT_BUTTON;
		}
	}
	if( ( released & bitOf( GamepadState::BUTTON_B ) ) && m_bAction == B_RIGHT_BUTTON )
	{
		const ICoord2D at = getCursor();
		out.mouseButton( TRUE, MBS_Up, at.x, at.y );
		m_bAction = B_NONE;
	}

	if( pressed & bitOf( GamepadState::BUTTON_X ) )
		out.meta( layer ? GameMessage::MSG_META_SELECT_ALL : GameMessage::MSG_META_TOGGLE_ATTACKMOVE );
	if( pressed & bitOf( GamepadState::BUTTON_Y ) )
		out.meta( layer ? GameMessage::MSG_META_SELECT_NEXT_IDLE_WORKER : GameMessage::MSG_META_SELECT_MATCHING_UNITS );

	// The radar.
	if( pressed & bitOf( GamepadState::BUTTON_VIEW ) )
	{
		if( m_mode == MODE_RADAR )
			backToMap( out );
		else
			enterRadar( out );
	}

	if( pressed & bitOf( GamepadState::BUTTON_MENU ) )
		out.meta( GameMessage::MSG_META_OPTIONS );
	if( pressed & bitOf( GamepadState::BUTTON_L3 ) )
		out.meta( GameMessage::MSG_META_VIEW_COMMAND_CENTER );
	if( pressed & bitOf( GamepadState::BUTTON_R3 ) )
		out.meta( layer ? GameMessage::MSG_META_CAMERA_RESET : GameMessage::MSG_META_VIEW_LAST_RADAR_EVENT );

	// The cross: over the buttons it steps from one to the next, else it chooses and makes the teams.
	if( m_mode == MODE_BUTTONS )
	{
		for( Int i = 0; i < 4; ++i )
		{
			const UnsignedInt bit = bitOf( TEAM_BUTTONS[ i ] );
			m_teamArmed[ i ] = FALSE;
			if( pressed & bit )
			{
				stepButtons( STEP_X[ i ], STEP_Y[ i ], out );
				m_stepAt = now + REPEAT_DELAY_MS;
			}
			else if( ( buttons & bit ) && (Int)( now - m_stepAt ) >= 0 )
			{
				stepButtons( STEP_X[ i ], STEP_Y[ i ], out );
				m_stepAt = now + REPEAT_MS;
			}
		}
	}
	else
	{
		teams( buttons, pressed, released, out );
	}

	// After a click on a button: a building to place or a target to choose takes the cursor back to the map, where it was.
	if( m_checkMapFrames > 0 )
	{
		--m_checkMapFrames;
		if( m_mode == MODE_BUTTONS && !m_leftDown && out.wantsMap() )
		{
			m_checkMapFrames = 0;
			backToMap( out );
		}
	}
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::teams( UnsignedInt buttons, UnsignedInt pressed, UnsignedInt released, GamepadOutput &out )
{
	const UnsignedInt now = out.now();
	const Bool layer = ( buttons & bitOf( GamepadState::BUTTON_LB ) ) != 0;
	// With RB (Shift) a press adds the team to the choice, as Shift and the key of the team do.
	const Bool add = ( buttons & bitOf( GamepadState::BUTTON_RB ) ) != 0;
	for( Int i = 0; i < 4; ++i )
	{
		const UnsignedInt bit = bitOf( TEAM_BUTTONS[ i ] );
		if( pressed & bit )
		{
			m_teamArmed[ i ] = TRUE;
			m_teamDone[ i ] = FALSE;
			m_teamFrom[ i ] = now;
			m_teamBase[ i ] = layer ? 4 : 0;
		}
		if( !m_teamArmed[ i ] )
			continue;
		const Int team = m_teamBase[ i ] + i + 1;
		if( ( buttons & bit ) && !m_teamDone[ i ] && now - m_teamFrom[ i ] >= (UnsignedInt)TEAM_HOLD_MS )
		{
			m_teamDone[ i ] = TRUE;
			out.meta( GameMessage::MSG_META_CREATE_TEAM0 + team );
		}
		if( released & bit )
		{
			if( !m_teamDone[ i ] )
				out.meta( ( add ? GameMessage::MSG_META_ADD_TEAM0 : GameMessage::MSG_META_SELECT_TEAM0 ) + team );
			m_teamArmed[ i ] = FALSE;
		}
	}
}

//-------------------------------------------------------------------------------------------------
Bool GamepadMapper::onMouse( Int x, Int y, Bool click, GamepadOutput &out )
{
	if( !m_owns )
		return TRUE;
	if( !click )
	{
		if( abs( x - m_shown.x ) <= 2 && abs( y - m_shown.y ) <= 2 )
			return FALSE;
		if( abs( x - m_rest.x ) <= 2 && abs( y - m_rest.y ) <= 2 )
			return FALSE;
	}
	letGo( out );
	m_owns = FALSE;
	m_mode = MODE_MAP;
	out.takeCursor( FALSE, x, y );
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::letGo( GamepadOutput &out )
{
	if( m_leftDown )
		leftUp( out );
	if( m_bAction == B_RIGHT_BUTTON )
	{
		const ICoord2D at = getCursor();
		out.mouseButton( TRUE, MBS_Up, at.x, at.y );
		m_bAction = B_NONE;
	}
	if( m_ctrl )
	{
		m_ctrl = FALSE;
		out.key( KEY_LCTRL, FALSE );
	}
	m_ctrlUpLater = FALSE;
	if( m_shift )
	{
		m_shift = FALSE;
		out.key( KEY_LSHIFT, FALSE );
	}
	m_shiftUpLater = FALSE;
	setZoom( 0, out );
	setRotate( 0, out );
	for( Int i = 0; i < 4; ++i )
		m_teamArmed[ i ] = FALSE;
	m_checkMapFrames = 0;
	m_fullTilt = 0.0f;
	m_rbAlone = FALSE;
	// A press after this is a press, not the second of a double click.
	m_hasLastLeft = FALSE;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::take( GamepadOutput &out )
{
	m_owns = TRUE;
	m_mode = MODE_MAP;
	m_rest = out.getMousePosition();
	m_cursorX = (Real)m_rest.x;
	m_cursorY = (Real)m_rest.y;
	m_shown = m_rest;
	m_fullTilt = 0.0f;
	out.takeCursor( TRUE, m_rest.x, m_rest.y );
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::moveCursor( Real stickX, Real stickY, Real amount, Real seconds, GamepadOutput &out )
{
	if( amount <= 0.0f )
	{
		m_fullTilt = 0.0f;
		return;
	}
	Int width, height;
	out.getScreenSize( &width, &height );
	if( width <= 0 || height <= 0 )
		return;

	// Pixels a second all the way over: from 0.4 of the height of the screen at speed 1 to 2 at speed 10. Slow near the
	// middle of the stick for aim, half as fast over something to choose, and up to 1.75 times as fast after the stick
	// has been all the way over for a moment, to cross the screen.
	Real speed = height * ( 0.4f + 0.18f * ( clampInt( m_options.cursorSpeed, 1, 10 ) - 1 ) ) * amount * amount;
	if( amount >= 0.95f )
	{
		m_fullTilt += seconds;
		speed *= 1.0f + 0.75f * clampReal( ( m_fullTilt - 0.25f ) / 0.4f, 0.0f, 1.0f );
	}
	else
	{
		m_fullTilt = 0.0f;
		if( m_mode == MODE_MAP && out.isOverObject() )
			speed *= 0.5f;
	}

	m_cursorX = clampReal( m_cursorX + stickX * speed * seconds, 0.0f, (Real)( width - 1 ) );
	m_cursorY = clampReal( m_cursorY + stickY * speed * seconds, 0.0f, (Real)( height - 1 ) );

	const ICoord2D at = getCursor();
	if( at.x != m_shown.x || at.y != m_shown.y )
	{
		m_shown = at;
		out.moveCursor( at.x, at.y );
	}

	// Away from the buttons or off the radar, the stick takes the cursor back to the map: View then takes it to the radar
	// again, from where it is.
	if( m_mode == MODE_BUTTONS && nearestButtonDistance( out ) > 48 )
		m_mode = MODE_MAP;
	if( m_mode == MODE_RADAR && ( at.x < m_radar.lo.x - RADAR_MARGIN || at.x > m_radar.hi.x + RADAR_MARGIN
		|| at.y < m_radar.lo.y - RADAR_MARGIN || at.y > m_radar.hi.y + RADAR_MARGIN ) )
		m_mode = MODE_MAP;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::setCursor( Int x, Int y, GamepadOutput &out )
{
	m_cursorX = (Real)x;
	m_cursorY = (Real)y;
	const ICoord2D at = getCursor();
	m_shown = at;
	out.moveCursor( at.x, at.y );
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::leftDown( GamepadOutput &out )
{
	const ICoord2D at = getCursor();
	const UnsignedInt now = out.now();
	// As Windows: the second press near the first within the double click time is a double click.
	const Bool isDouble = m_hasLastLeft && now - m_lastLeftDown < out.doubleClickTime()
		&& abs( at.x - m_lastLeftAt.x ) < 4 && abs( at.y - m_lastLeftAt.y ) < 4;
	out.mouseButton( FALSE, isDouble ? MBS_DoubleClick : MBS_Down, at.x, at.y );
	m_hasLastLeft = !isDouble;
	m_lastLeftDown = now;
	m_lastLeftAt = at;
	m_leftDown = TRUE;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::leftUp( GamepadOutput &out )
{
	const ICoord2D at = getCursor();
	out.mouseButton( FALSE, MBS_Up, at.x, at.y );
	m_leftDown = FALSE;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::enterButtons( GamepadOutput &out )
{
	ICoord2D buttons[ MAX_BUTTONS ];
	const Int count = out.getButtons( buttons, MAX_BUTTONS );
	if( count <= 0 )
		return;
	if( m_leftDown )
		leftUp( out );
	if( m_mode == MODE_MAP )
		m_mapCursor = getCursor();

	// The button the cursor was on last, else the one nearest to the middle of the bottom of the screen.
	ICoord2D from;
	if( m_hasLastButton )
		from = m_lastButton;
	else
	{
		Int width, height;
		out.getScreenSize( &width, &height );
		from.x = width / 2;
		from.y = height;
	}
	Int best = 0;
	Int bestDistance = 0;
	for( Int i = 0; i < count; ++i )
	{
		const Int dx = buttons[ i ].x - from.x;
		const Int dy = buttons[ i ].y - from.y;
		const Int distance = dx * dx + dy * dy;
		if( i == 0 || distance < bestDistance )
		{
			best = i;
			bestDistance = distance;
		}
	}
	m_mode = MODE_BUTTONS;
	m_lastButton = buttons[ best ];
	m_hasLastButton = TRUE;
	setCursor( buttons[ best ].x, buttons[ best ].y, out );
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::stepButtons( Int dx, Int dy, GamepadOutput &out )
{
	ICoord2D buttons[ MAX_BUTTONS ];
	const Int count = out.getButtons( buttons, MAX_BUTTONS );
	const ICoord2D at = getCursor();
	Int best = -1;
	Int bestScore = 0;
	for( Int i = 0; i < count; ++i )
	{
		const Int x = buttons[ i ].x - at.x;
		const Int y = buttons[ i ].y - at.y;
		// How far the button is that way, and how far aside: the nearest in the direction wins, and one aside counts
		// twice as far.
		const Int along = x * dx + y * dy;
		const Int aside = abs( x * dy - y * dx );
		if( along <= 4 )
			continue;
		const Int score = along + 2 * aside;
		if( best < 0 || score < bestScore )
		{
			best = i;
			bestScore = score;
		}
	}
	if( best < 0 )
		return;
	m_lastButton = buttons[ best ];
	m_hasLastButton = TRUE;
	setCursor( buttons[ best ].x, buttons[ best ].y, out );
}

//-------------------------------------------------------------------------------------------------
Int GamepadMapper::nearestButtonDistance( GamepadOutput &out )
{
	ICoord2D buttons[ MAX_BUTTONS ];
	const Int count = out.getButtons( buttons, MAX_BUTTONS );
	const ICoord2D at = getCursor();
	Int nearest = 1 << 20;
	for( Int i = 0; i < count; ++i )
	{
		const Int distanceX = abs( buttons[ i ].x - at.x );
		const Int distanceY = abs( buttons[ i ].y - at.y );
		const Int distance = distanceX > distanceY ? distanceX : distanceY;
		if( distance < nearest )
			nearest = distance;
	}
	return nearest;
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::enterRadar( GamepadOutput &out )
{
	IRegion2D radar;
	if( !out.getRadar( &radar ) || radar.hi.x <= radar.lo.x || radar.hi.y <= radar.lo.y )
		return;
	if( m_leftDown )
		leftUp( out );
	if( m_mode == MODE_MAP )
		m_mapCursor = getCursor();
	m_radar = radar;
	m_mode = MODE_RADAR;
	setCursor( ( radar.lo.x + radar.hi.x ) / 2, ( radar.lo.y + radar.hi.y ) / 2, out );
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::backToMap( GamepadOutput &out )
{
	if( m_leftDown )
		leftUp( out );
	m_mode = MODE_MAP;
	setCursor( m_mapCursor.x, m_mapCursor.y, out );
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::setZoom( Int direction, GamepadOutput &out )
{
	if( direction == m_zoom )
		return;
	m_zoom = direction;
	out.zoomCamera( direction );
}

//-------------------------------------------------------------------------------------------------
void GamepadMapper::setRotate( Int direction, GamepadOutput &out )
{
	if( direction == m_rotate )
		return;
	m_rotate = direction;
	out.rotateCamera( direction );
}
