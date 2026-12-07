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

// TheSuperHackers @feature tedovichka 13/11/2026 A gamepad plays the match. The platform hands over the state of the
// pad (the page of the browser from its Gamepad API, the native engine from XInput), and the pad does what a mouse and a
// keyboard do: the left stick moves a cursor, A and B are the buttons of the mouse and so are the triggers, LB and RB
// hold Ctrl and Shift, and the other buttons send the meta events of the command map (the teams, stop, select all, the
// next idle worker...), which do not depend on the keys of the player. RB alone takes the cursor to the buttons on
// screen (the control bar and the shortcuts of the general's powers) and the cross steps over them; View takes it to the
// radar. Everything goes through
// the input of the mouse and the keyboard, so the orders are the ones the mouse gives: nothing of the logic, nothing of
// the CRC.
#pragma once

#include "Lib/BaseType.h"

/// A gamepad as the standard layout of the Gamepad API of the browsers has it (w3.org/TR/gamepad), which XInput fills
/// too: the buttons by their place (A the bottom one, B the right one), the sticks from -1 to 1, right and down positive.
struct GamepadState
{
	enum Button
	{
		BUTTON_A,
		BUTTON_B,
		BUTTON_X,
		BUTTON_Y,
		BUTTON_LB,
		BUTTON_RB,
		BUTTON_LT,
		BUTTON_RT,
		BUTTON_VIEW,
		BUTTON_MENU,
		BUTTON_L3,
		BUTTON_R3,
		BUTTON_UP,
		BUTTON_DOWN,
		BUTTON_LEFT,
		BUTTON_RIGHT,
		BUTTON_HOME,
		BUTTON_COUNT
	};

	enum Axis
	{
		AXIS_LEFT_X,
		AXIS_LEFT_Y,
		AXIS_RIGHT_X,
		AXIS_RIGHT_Y,
		AXIS_COUNT
	};

	UnsignedInt buttons;  ///< a bit for each Button that is down
	Real axes[ AXIS_COUNT ];
	Bool connected;
	Bool blocked;  ///< the platform keeps the pad: the lobby covers the match, or the page is hidden

	GamepadState();
	Bool isDown( Button button ) const { return ( buttons & ( 1u << button ) ) != 0; }
};

/// The settings of the pad, which the lobby sets (LobbyFrontend.cpp) and Options.ini keeps.
struct GamepadOptions
{
	Bool on;            ///< GamepadOn: the pad plays at all
	Int cursorSpeed;    ///< GamepadCursorSpeed, 1 to 10
	Int cameraSpeed;    ///< GamepadCameraSpeed, 1 to 10
	Int deadZone;       ///< GamepadDeadZone: the part of the way of a stick that does nothing, 5 to 30 percent
	Bool invertCamera;  ///< GamepadInvertCamera: the right stick up moves the camera down
	Bool swapAB;        ///< GamepadSwapAB: the right button clicks and the bottom one cancels, as on a Nintendo pad

	GamepadOptions();
};

/// What the pad does in the game, and what it needs to know of it. The engine has its own (Gamepad.cpp); a test has
/// one that writes down what the pad did.
class GamepadOutput
{
public:
	virtual ~GamepadOutput() {}

	/// The match takes no input of the pad now: no match, a movie of a script, the lobby over the match.
	virtual Bool isBlocked() = 0;
	/// Milliseconds, as timeGetTime.
	virtual UnsignedInt now() = 0;
	virtual UnsignedInt doubleClickTime() = 0;
	virtual void getScreenSize( Int *width, Int *height ) = 0;
	/// Where the cursor of the mouse is now, for the pad to start from.
	virtual ICoord2D getMousePosition() = 0;

	/// The pad takes the cursor at x, y (TRUE), or gives it back to the mouse there.
	virtual void takeCursor( Bool pad, Int x, Int y ) = 0;
	virtual void moveCursor( Int x, Int y ) = 0;
	/// A button of the mouse at x, y: MBS_Down, MBS_Up or MBS_DoubleClick of Mouse.h.
	virtual void mouseButton( Bool right, Int state, Int x, Int y ) = 0;
	/// A key of KeyDefs.h that goes down or comes up.
	virtual void key( UnsignedByte key, Bool down ) = 0;
	/// A message of the stream, a GameMessage::Type.
	virtual void meta( Int type ) = 0;
	/// The camera scrolls this frame by x, y of the way of a scroll key, right and down positive.
	virtual void scrollCamera( Real x, Real y ) = 0;
	/// The camera zooms while this holds: 1 nearer, -1 farther, 0 still.
	virtual void zoomCamera( Int direction ) = 0;
	/// The camera turns while this holds: 1 right, -1 left, 0 still.
	virtual void rotateCamera( Int direction ) = 0;

	/// The cursor is over something to choose or to order on: it goes slower there.
	virtual Bool isOverObject() = 0;
	/// The middles of the buttons on screen that take a click: the control bar, the shortcuts of the powers.
	virtual Int getButtons( ICoord2D *middles, Int max ) = 0;
	/// The radar on screen.
	virtual Bool getRadar( IRegion2D *region ) = 0;
	/// A click on a button left the player placing a building or choosing a target on the map.
	virtual Bool wantsMap() = 0;
};

/// The layout of the pad: what each button and stick does, frame by frame.
class GamepadMapper
{
public:
	enum Mode
	{
		MODE_MAP,      ///< the cursor goes over the whole screen
		MODE_BUTTONS,  ///< the cursor is on a button on screen, and the cross steps to the next one
		MODE_RADAR,    ///< View took the cursor to the radar: View takes it back, the stick off the radar ends it
	};

	enum
	{
		TEAM_HOLD_MS = 500,     ///< a direction of the cross held this long makes the team rather than chooses it
		REPEAT_DELAY_MS = 350,  ///< a direction held over the buttons steps again after this
		REPEAT_MS = 140,        ///< and then every this
		RB_ALONE_MS = 400,      ///< RB let go within this, with nothing pressed while it was held, is a press of its own
		RADAR_MARGIN = 24,      ///< pixels around the radar that the cursor can go and still be on it
		MAX_BUTTONS = 64,
	};

	GamepadMapper();

	void setOptions( const GamepadOptions &options ) { m_options = options; }
	const GamepadOptions &getOptions() const { return m_options; }

	/// A frame of the game: the pad as it is now, and the seconds since the last frame.
	void update( const GamepadState &state, Real seconds, GamepadOutput &out );

	/// The mouse moved to x, y of the screen of the game, or clicked there. TRUE: the event is the mouse's own, and the
	/// mouse takes the cursor back if the pad had it. FALSE: the pad has the cursor, and the event is but the platform's
	/// cursor coming where the pad put it, or a mouse at rest moving a pixel: the platform drops it.
	Bool onMouse( Int x, Int y, Bool click, GamepadOutput &out );

	Bool ownsCursor() const { return m_owns; }
	Mode getMode() const { return m_mode; }
	ICoord2D getCursor() const;

	/// Lets go of all the pad holds: the buttons of the mouse, Shift and Ctrl, the camera.
	void letGo( GamepadOutput &out );

private:
	enum BAction
	{
		B_NONE,
		B_RIGHT_BUTTON,
	};

	void take( GamepadOutput &out );
	void moveCursor( Real stickX, Real stickY, Real amount, Real seconds, GamepadOutput &out );
	void setCursor( Int x, Int y, GamepadOutput &out );
	void leftDown( GamepadOutput &out );
	void leftUp( GamepadOutput &out );
	void enterButtons( GamepadOutput &out );
	void stepButtons( Int dx, Int dy, GamepadOutput &out );
	Int nearestButtonDistance( GamepadOutput &out );
	void enterRadar( GamepadOutput &out );
	void backToMap( GamepadOutput &out );
	void setZoom( Int direction, GamepadOutput &out );
	void setRotate( Int direction, GamepadOutput &out );
	void teams( UnsignedInt buttons, UnsignedInt pressed, UnsignedInt released, GamepadOutput &out );

	GamepadOptions m_options;
	Bool m_owns;               ///< the pad has the cursor
	Mode m_mode;
	Real m_cursorX;
	Real m_cursorY;
	ICoord2D m_shown;          ///< where the pad put the cursor last: its echo from the platform does nothing
	ICoord2D m_rest;           ///< where the mouse was when the pad took the cursor
	ICoord2D m_mapCursor;      ///< where the cursor was on the map, before the buttons or the radar
	ICoord2D m_lastButton;     ///< the button the cursor was on last
	Bool m_hasLastButton;
	IRegion2D m_radar;
	UnsignedInt m_previous;    ///< the buttons of the pad of the last frame
	Real m_fullTilt;           ///< seconds the left stick has been all the way over
	Bool m_leftDown;
	BAction m_bAction;
	UnsignedInt m_lastLeftDown;  ///< for a double click, as Windows makes one
	ICoord2D m_lastLeftAt;
	Bool m_hasLastLeft;
	Bool m_ctrl;               ///< Ctrl held for the click of LB + A
	Bool m_shift;              ///< Shift held by RB
	Bool m_ctrlUpLater;        ///< up in the next frame, after the click of this one took it
	Bool m_shiftUpLater;
	Int m_zoom;
	Int m_rotate;
	Int m_checkMapFrames;      ///< frames after a click on a button to see whether it wants the map
	UnsignedInt m_teamFrom[ 4 ];
	Int m_teamBase[ 4 ];
	Bool m_teamArmed[ 4 ];
	Bool m_teamDone[ 4 ];
	UnsignedInt m_stepAt;      ///< when a held direction over the buttons steps next
	UnsignedInt m_rbFrom;      ///< when RB went down
	Bool m_rbAlone;            ///< nothing else was pressed since RB went down
};

/// The pad of the engine: the platform sets its state, the game client updates it once a frame.
class Gamepad
{
public:
	/// The pad as the platform has it now: the page of the browser whenever it changes, the native engine each frame.
	static void setState( const GamepadState &state );
	/// A frame of the game client, before the keyboard and the mouse take their input.
	static void update();
	/// A real event of the mouse at x, y of the screen of the game (GamepadMapper::onMouse): FALSE to drop it.
	static Bool onMouse( Int x, Int y, Bool click );
	static Bool ownsCursor();

	static const GamepadOptions &getOptions();
	static void setOptions( const GamepadOptions &options );

	/// The platform shows the cursor of the pad at x, y of the screen of the game, or the mouse's own again: the page
	/// draws it over the canvas, the native engine moves the cursor of Windows there.
	static void ( *showCursor )( Bool pad, Int x, Int y );
};
