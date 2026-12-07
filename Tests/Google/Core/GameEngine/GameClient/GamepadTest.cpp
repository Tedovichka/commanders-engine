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

// The layout of the pad (GameClient/Gamepad.h) over a game of the test, which writes down what the pad did: the buttons
// of the mouse, the keys, the meta events, the cursor over the buttons and the radar, and the cursor going back to the
// mouse.

#include <gtest/gtest.h>

#include "Common/MessageStream.h"
#include "GameClient/Gamepad.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Mouse.h"

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace
{

class TestOutput : public GamepadOutput
{
public:
	TestOutput()
		: blocked( FALSE ), time( 1000 ), overObject( FALSE ), placing( FALSE ), zoom( 0 ), rotate( 0 ), scrollX( 0.0f ), scrollY( 0.0f )
	{
		mouse.x = 400;
		mouse.y = 300;
		cursor = mouse;
		radar.lo.x = 10;
		radar.lo.y = 450;
		radar.hi.x = 140;
		radar.hi.y = 590;
	}

	virtual Bool isBlocked() override { return blocked; }
	virtual UnsignedInt now() override { return time; }
	virtual UnsignedInt doubleClickTime() override { return 500; }
	virtual void getScreenSize( Int *width, Int *height ) override { *width = 800; *height = 600; }
	virtual ICoord2D getMousePosition() override { return mouse; }
	virtual void takeCursor( Bool pad, Int x, Int y ) override { write( "%s %d,%d", pad ? "pad takes" : "mouse takes", x, y ); }
	virtual void moveCursor( Int x, Int y ) override { cursor.x = x; cursor.y = y; }
	virtual void mouseButton( Bool right, Int state, Int x, Int y ) override
	{
		write( "%s %s %d,%d", right ? "right" : "left", state == MBS_Down ? "down" : ( state == MBS_Up ? "up" : "double" ), x, y );
	}
	virtual void key( UnsignedByte key, Bool down ) override { write( "key %d %s", key, down ? "down" : "up" ); }
	virtual void meta( Int type ) override { metas.push_back( type ); }
	virtual void scrollCamera( Real x, Real y ) override { scrollX += x; scrollY += y; }
	virtual void zoomCamera( Int direction ) override { zoom = direction; }
	virtual void rotateCamera( Int direction ) override { rotate = direction; }
	virtual Bool isOverObject() override { return overObject; }
	virtual Int getButtons( ICoord2D *middles, Int max ) override
	{
		Int count = 0;
		for( ; count < (Int)buttons.size() && count < max; ++count )
			middles[ count ] = buttons[ count ];
		return count;
	}
	virtual Bool getRadar( IRegion2D *region ) override { *region = radar; return TRUE; }
	virtual Bool wantsMap() override { return placing; }

	void addButton( Int x, Int y )
	{
		ICoord2D at;
		at.x = x;
		at.y = y;
		buttons.push_back( at );
	}

	/// What the pad did since the last call.
	std::vector<std::string> take()
	{
		std::vector<std::string> taken;
		taken.swap( events );
		return taken;
	}

	std::vector<Int> takeMetas()
	{
		std::vector<Int> taken;
		taken.swap( metas );
		return taken;
	}

	Bool blocked;
	UnsignedInt time;
	ICoord2D mouse;
	ICoord2D cursor;
	Bool overObject;
	Bool placing;
	Int zoom;
	Int rotate;
	Real scrollX;
	Real scrollY;
	IRegion2D radar;
	std::vector<ICoord2D> buttons;

private:
	void write( const char *format, ... )
	{
		char line[ 128 ];
		va_list args;
		va_start( args, format );
		vsnprintf( line, sizeof( line ), format, args );
		va_end( args );
		events.push_back( line );
	}

	std::vector<std::string> events;
	std::vector<Int> metas;
};

UnsignedInt bit( GamepadState::Button button )
{
	return 1u << button;
}

GamepadState padWith( UnsignedInt buttons, Real leftX = 0.0f, Real leftY = 0.0f, Real rightX = 0.0f, Real rightY = 0.0f )
{
	GamepadState state;
	state.connected = TRUE;
	state.buttons = buttons;
	state.axes[ GamepadState::AXIS_LEFT_X ] = leftX;
	state.axes[ GamepadState::AXIS_LEFT_Y ] = leftY;
	state.axes[ GamepadState::AXIS_RIGHT_X ] = rightX;
	state.axes[ GamepadState::AXIS_RIGHT_Y ] = rightY;
	return state;
}

/// A frame of 16 milliseconds, or as many as given.
void frame( GamepadMapper &mapper, TestOutput &out, const GamepadState &state, UnsignedInt ms = 16 )
{
	out.time += ms;
	mapper.update( state, ms / 1000.0f, out );
}

std::vector<std::string> lines( const char *a, const char *b = nullptr, const char *c = nullptr )
{
	std::vector<std::string> result;
	result.push_back( a );
	if( b != nullptr )
		result.push_back( b );
	if( c != nullptr )
		result.push_back( c );
	return result;
}

std::string keyLine( Int key, const char *how )
{
	char line[ 32 ];
	snprintf( line, sizeof( line ), "key %d %s", key, how );
	return line;
}

} // namespace

TEST( Gamepad, AClicksTheLeftButtonWhereTheMouseWas )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	EXPECT_EQ( out.take(), lines( "pad takes 400,300", "left down 400,300" ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( out.take(), lines( "left up 400,300" ) );
	EXPECT_TRUE( mapper.ownsCursor() );
}

TEST( Gamepad, TwoPressesMakeADoubleClick )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	frame( mapper, out, padWith( 0 ), 80 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ), 80 );
	frame( mapper, out, padWith( 0 ), 80 );
	std::vector<std::string> expected = lines( "pad takes 400,300", "left down 400,300", "left up 400,300" );
	expected.push_back( "left double 400,300" );
	expected.push_back( "left up 400,300" );
	EXPECT_EQ( out.take(), expected );
	// Past the double click time, a third press is a press again.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ), 600 );
	EXPECT_EQ( out.take(), lines( "left down 400,300" ) );
}

TEST( Gamepad, TheSecondPressIsTheDoubleClick )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	frame( mapper, out, padWith( 0 ), 80 );
	out.take();
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ), 80 );
	EXPECT_EQ( out.take(), lines( "left double 400,300" ) );
}

TEST( Gamepad, TheStickMovesTheCursorAndDragsABox )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	for( Int i = 0; i < 20; ++i )
		frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ), 1.0f, 0.0f ) );
	EXPECT_GT( out.cursor.x, 500 );
	EXPECT_EQ( out.cursor.y, 300 );
	out.take();
	frame( mapper, out, padWith( 0 ) );
	char up[ 64 ];
	snprintf( up, sizeof( up ), "left up %d,300", out.cursor.x );
	EXPECT_EQ( out.take(), lines( up ) );
}

TEST( Gamepad, TheDeadZoneDoesNothing )
{
	GamepadMapper mapper;
	TestOutput out;
	for( Int i = 0; i < 10; ++i )
		frame( mapper, out, padWith( 0, 0.1f, -0.1f, 0.1f, 0.0f ) );
	EXPECT_FALSE( mapper.ownsCursor() );
	EXPECT_TRUE( out.take().empty() );
	EXPECT_EQ( out.scrollX, 0.0f );
}

TEST( Gamepad, TheCursorStaysOnTheScreen )
{
	GamepadMapper mapper;
	TestOutput out;
	for( Int i = 0; i < 200; ++i )
		frame( mapper, out, padWith( 0, -1.0f, 1.0f ) );
	EXPECT_EQ( out.cursor.x, 0 );
	EXPECT_EQ( out.cursor.y, 599 );
}

TEST( Gamepad, LBWithAHoldsCtrlUntilTheFrameAfterTheClick )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ) ) );
	out.take();
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_A ) ) );
	std::vector<std::string> expected;
	expected.push_back( keyLine( KEY_LCTRL, "down" ) );
	expected.push_back( "left down 400,300" );
	EXPECT_EQ( out.take(), expected );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ) ) );
	EXPECT_EQ( out.take(), lines( "left up 400,300" ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ) ) );
	expected.clear();
	expected.push_back( keyLine( KEY_LCTRL, "up" ) );
	EXPECT_EQ( out.take(), expected );
}

TEST( Gamepad, TheTriggersAreTheButtonsOfTheMouse )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LT ) ) );
	EXPECT_EQ( out.take(), lines( "pad takes 400,300", "left down 400,300" ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( out.take(), lines( "left up 400,300" ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RT ) ) );
	EXPECT_EQ( out.take(), lines( "right down 400,300" ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( out.take(), lines( "right up 400,300" ) );
	// A and LT are one button: the second of them down or up does nothing.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ), 1000 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) | bit( GamepadState::BUTTON_LT ) ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LT ) ) );
	EXPECT_EQ( out.take(), lines( "left down 400,300" ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( out.take(), lines( "left up 400,300" ) );
}

TEST( Gamepad, RBHeldHoldsShift )
{
	GamepadMapper mapper;
	TestOutput out;
	out.addButton( 300, 560 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	std::vector<std::string> expected;
	expected.push_back( "pad takes 400,300" );
	expected.push_back( keyLine( KEY_LSHIFT, "down" ) );
	EXPECT_EQ( out.take(), expected );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) | bit( GamepadState::BUTTON_A ) ) );
	EXPECT_EQ( out.take(), lines( "left down 400,300" ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	EXPECT_EQ( out.take(), lines( "left up 400,300" ) );
	// RB comes up after a click: Shift comes up in the next frame, and the cursor stays on the map.
	frame( mapper, out, padWith( 0 ) );
	EXPECT_TRUE( out.take().empty() );
	frame( mapper, out, padWith( 0 ) );
	expected.clear();
	expected.push_back( keyLine( KEY_LSHIFT, "up" ) );
	EXPECT_EQ( out.take(), expected );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	EXPECT_EQ( out.cursor.x, 400 );
	// RB held long and let go alone does not take the cursor to the buttons either.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	for( Int i = 0; i < 5; ++i )
		frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ), 100 );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
}

TEST( Gamepad, TheCrossChoosesAndMakesTheTeams )
{
	GamepadMapper mapper;
	TestOutput out;
	// A press: team 1.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_UP ) ) );
	frame( mapper, out, padWith( 0 ), 100 );
	std::vector<Int> expected;
	expected.push_back( GameMessage::MSG_META_SELECT_TEAM1 );
	EXPECT_EQ( out.takeMetas(), expected );
	// Held: team 2 is made, once, and nothing when it comes up.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RIGHT ) ) );
	for( Int i = 0; i < 6; ++i )
		frame( mapper, out, padWith( bit( GamepadState::BUTTON_RIGHT ) ), 100 );
	frame( mapper, out, padWith( 0 ) );
	expected.clear();
	expected.push_back( GameMessage::MSG_META_CREATE_TEAM2 );
	EXPECT_EQ( out.takeMetas(), expected );
	// With LB: team 7.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_DOWN ) ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ) ), 100 );
	expected.clear();
	expected.push_back( GameMessage::MSG_META_SELECT_TEAM7 );
	EXPECT_EQ( out.takeMetas(), expected );
	// With RB: team 4 is added to the choice.
	frame( mapper, out, padWith( 0 ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) | bit( GamepadState::BUTTON_LEFT ) ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ), 100 );
	expected.clear();
	expected.push_back( GameMessage::MSG_META_ADD_TEAM4 );
	EXPECT_EQ( out.takeMetas(), expected );
}

TEST( Gamepad, TheOtherButtonsSendTheirMetaEvents )
{
	struct Case { UnsignedInt buttons; Int meta; };
	const Case cases[] =
	{
		{ bit( GamepadState::BUTTON_X ), GameMessage::MSG_META_TOGGLE_ATTACKMOVE },
		{ bit( GamepadState::BUTTON_Y ), GameMessage::MSG_META_SELECT_MATCHING_UNITS },
		{ bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_X ), GameMessage::MSG_META_SELECT_ALL },
		{ bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_Y ), GameMessage::MSG_META_SELECT_NEXT_IDLE_WORKER },
		{ bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_B ), GameMessage::MSG_META_STOP },
		{ bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_RT ), GameMessage::MSG_META_STOP },
		{ bit( GamepadState::BUTTON_MENU ), GameMessage::MSG_META_OPTIONS },
		{ bit( GamepadState::BUTTON_L3 ), GameMessage::MSG_META_VIEW_COMMAND_CENTER },
		{ bit( GamepadState::BUTTON_R3 ), GameMessage::MSG_META_VIEW_LAST_RADAR_EVENT },
		{ bit( GamepadState::BUTTON_LB ) | bit( GamepadState::BUTTON_R3 ), GameMessage::MSG_META_CAMERA_RESET },
	};
	for( const Case &c : cases )
	{
		GamepadMapper mapper;
		TestOutput out;
		// The layer first, then the button.
		frame( mapper, out, padWith( c.buttons & bit( GamepadState::BUTTON_LB ) ) );
		frame( mapper, out, padWith( c.buttons ) );
		std::vector<Int> expected;
		expected.push_back( c.meta );
		EXPECT_EQ( out.takeMetas(), expected ) << "buttons " << c.buttons;
		EXPECT_TRUE( out.take().size() <= 1u );
	}
}

TEST( Gamepad, RBAloneStepsOverTheButtonsAndBGoesBack )
{
	GamepadMapper mapper;
	TestOutput out;
	out.addButton( 100, 550 );
	out.addButton( 150, 550 );
	out.addButton( 100, 580 );
	// RB pressed and let go, with nothing else: the buttons.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	frame( mapper, out, padWith( 0 ), 100 );
	// The button nearest to the middle of the bottom of the screen.
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_BUTTONS );
	EXPECT_EQ( out.cursor.x, 150 );
	EXPECT_EQ( out.cursor.y, 550 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LEFT ) ) );
	EXPECT_EQ( out.cursor.x, 100 );
	EXPECT_EQ( out.cursor.y, 550 );
	frame( mapper, out, padWith( 0 ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_DOWN ) ) );
	EXPECT_EQ( out.cursor.x, 100 );
	EXPECT_EQ( out.cursor.y, 580 );
	// No team over the buttons.
	frame( mapper, out, padWith( 0 ) );
	EXPECT_TRUE( out.takeMetas().empty() );
	// B: back to the map, where the cursor was, with no right click.
	out.take();
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_B ) ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	EXPECT_EQ( out.cursor.x, 400 );
	EXPECT_EQ( out.cursor.y, 300 );
	EXPECT_TRUE( out.take().empty() );
	// RB again starts on the button it was on last, and once more goes back to the map.
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_BUTTONS );
	EXPECT_EQ( out.cursor.x, 100 );
	EXPECT_EQ( out.cursor.y, 580 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	EXPECT_EQ( out.cursor.x, 400 );
	EXPECT_EQ( out.cursor.y, 300 );
}

TEST( Gamepad, AButtonThatWantsTheMapTakesTheCursorBack )
{
	GamepadMapper mapper;
	TestOutput out;
	out.addButton( 300, 560 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_RB ) ) );
	frame( mapper, out, padWith( 0 ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( out.cursor.x, 300 );
	// The click left a building to place.
	out.placing = TRUE;
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	EXPECT_EQ( out.cursor.x, 400 );
	EXPECT_EQ( out.cursor.y, 300 );
}

TEST( Gamepad, ViewTakesTheCursorToTheRadarAndBack )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_VIEW ) ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_RADAR );
	EXPECT_EQ( out.cursor.x, 75 );
	EXPECT_EQ( out.cursor.y, 520 );
	frame( mapper, out, padWith( 0 ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_VIEW ) ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	EXPECT_EQ( out.cursor.x, 400 );
	EXPECT_EQ( out.cursor.y, 300 );
}

TEST( Gamepad, TheStickTakesTheCursorOffTheRadar )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_VIEW ) ) );
	// Over the radar, the cursor goes as anywhere.
	frame( mapper, out, padWith( 0, 0.5f, 0.0f ) );
	EXPECT_GT( out.cursor.x, 75 );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_RADAR );
	// Off it, the radar has it no longer.
	for( Int i = 0; i < 100; ++i )
		frame( mapper, out, padWith( 0, 1.0f, -1.0f ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_MAP );
	EXPECT_GT( out.cursor.x, 140 + GamepadMapper::RADAR_MARGIN );
	EXPECT_LT( out.cursor.y, 450 - GamepadMapper::RADAR_MARGIN );
	// View takes it to the radar again, and back to where it left the radar.
	const ICoord2D left = out.cursor;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_VIEW ) ) );
	EXPECT_EQ( mapper.getMode(), GamepadMapper::MODE_RADAR );
	frame( mapper, out, padWith( 0 ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_VIEW ) ) );
	EXPECT_EQ( out.cursor.x, left.x );
	EXPECT_EQ( out.cursor.y, left.y );
}

TEST( Gamepad, ABlockLetsGoAndAButtonHeldThroughItWaits )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) | bit( GamepadState::BUTTON_RB ) ) );
	out.take();
	out.blocked = TRUE;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) | bit( GamepadState::BUTTON_RB ) ) );
	std::vector<std::string> expected;
	expected.push_back( "left up 400,300" );
	expected.push_back( keyLine( KEY_LSHIFT, "up" ) );
	EXPECT_EQ( out.take(), expected );
	out.blocked = FALSE;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	EXPECT_TRUE( out.take().empty() );
	frame( mapper, out, padWith( 0 ) );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ) ) );
	EXPECT_EQ( out.take(), lines( "left down 400,300" ) );
}

TEST( Gamepad, TheMouseTakesTheCursorBack )
{
	GamepadMapper mapper;
	TestOutput out;
	EXPECT_TRUE( mapper.onMouse( 10, 10, FALSE, out ) );
	for( Int i = 0; i < 10; ++i )
		frame( mapper, out, padWith( 0, 1.0f, 0.0f ) );
	out.take();
	// The cursor of the platform coming where the pad put it, and a pixel of the mouse at rest: dropped.
	EXPECT_FALSE( mapper.onMouse( out.cursor.x, out.cursor.y, FALSE, out ) );
	EXPECT_FALSE( mapper.onMouse( 401, 300, FALSE, out ) );
	EXPECT_TRUE( mapper.ownsCursor() );
	// A mouse that moves.
	EXPECT_TRUE( mapper.onMouse( 200, 200, FALSE, out ) );
	EXPECT_FALSE( mapper.ownsCursor() );
	EXPECT_EQ( out.take(), lines( "mouse takes 200,200" ) );
}

TEST( Gamepad, AClickOfTheMouseTakesTheCursorBack )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_B ) ) );
	out.take();
	EXPECT_TRUE( mapper.onMouse( 400, 300, TRUE, out ) );
	EXPECT_EQ( out.take(), lines( "right up 400,300", "mouse takes 400,300" ) );
}

TEST( Gamepad, SwapABMakesTheRightButtonClick )
{
	GamepadMapper mapper;
	GamepadOptions options;
	options.swapAB = TRUE;
	mapper.setOptions( options );
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_B ) ) );
	EXPECT_EQ( out.take(), lines( "pad takes 400,300", "left down 400,300" ) );
}

TEST( Gamepad, TheRightStickScrollsAndWithLBZoomsAndTurns )
{
	GamepadMapper mapper;
	TestOutput out;
	frame( mapper, out, padWith( 0, 0.0f, 0.0f, 1.0f, 0.0f ) );
	EXPECT_GT( out.scrollX, 0.0f );
	EXPECT_EQ( out.scrollY, 0.0f );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ), 0.0f, 0.0f, 0.0f, -1.0f ) );
	EXPECT_EQ( out.zoom, 1 );
	EXPECT_EQ( out.rotate, 0 );
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_LB ), 0.0f, 0.0f, -1.0f, 0.0f ) );
	EXPECT_EQ( out.zoom, 0 );
	EXPECT_EQ( out.rotate, -1 );
	frame( mapper, out, padWith( 0 ) );
	EXPECT_EQ( out.rotate, 0 );
}

TEST( Gamepad, OffItDoesNothing )
{
	GamepadMapper mapper;
	GamepadOptions options;
	options.on = FALSE;
	mapper.setOptions( options );
	TestOutput out;
	frame( mapper, out, padWith( bit( GamepadState::BUTTON_A ), 1.0f, 0.0f ) );
	EXPECT_FALSE( mapper.ownsCursor() );
	EXPECT_TRUE( out.take().empty() );
}
