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

#include "GameClient/ControlBarTalents.h"

#include "Common/MessageStream.h"
#include "Common/NameKeyGenerator.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/PlayerTemplate.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/GameFont.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/Image.h"
#include "GameClient/Mouse.h"
#include "GameLogic/GameLogic.h"

namespace
{
// The places of the strip, in a window of DESIGN_WIDTH by DESIGN_HEIGHT whose left POWERS_WIDTH is the game's own.
enum
{
	DESIGN_WIDTH = 744, DESIGN_HEIGHT = 598, POWERS_WIDTH = 542,
	STRIP_LEFT = 531, STRIP_TOP = 10, STRIP_BOTTOM = 562,	///< Of the painting; the game's own lies over its left edge.
	CELL_WIDTH = 75, CELL_HEIGHT = 60, SPINE_X = 637,
	FRAME_WIDTH = 218, FRAME_HEIGHT = 102, NODE_WIDTH = 48, NODE_HEIGHT = 46, LOST_WIDTH = 83, LOST_HEIGHT = 68,
	TICK_SIZE = 22, TICK_INSET = 9,
	TEXT_POINTS = 13, SMALLEST_TEXT_POINTS = 6
};
const Int s_rowY[ ControlBarTalents::ROW_COUNT ] = { 505, 381, 299, 217, 93 };	///< The middles, the lowest rank at the foot
const Int s_cellX[ 2 ] = { 549, 650 };

/// Where the design is on the screen.
struct Layout
{
	explicit Layout( GameWindow *window )
	{
		window->winGetScreenPosition( &m_origin.x, &m_origin.y );
		window->winGetSize( &m_size.x, &m_size.y );
	}
	Int x( Int designX ) const { return m_origin.x + designX * m_size.x / DESIGN_WIDTH; }
	Int y( Int designY ) const { return m_origin.y + designY * m_size.y / DESIGN_HEIGHT; }
	IRegion2D rect( Int left, Int top, Int right, Int bottom ) const
	{
		IRegion2D region;
		region.lo.x = x( left );
		region.lo.y = y( top );
		region.hi.x = x( right );
		region.hi.y = y( bottom );
		return region;
	}
	IRegion2D around( Int middleX, Int middleY, Int width, Int height ) const
	{
		return rect( middleX - width / 2, middleY - height / 2, middleX - width / 2 + width, middleY - height / 2 + height );
	}
	IRegion2D cell( Int card ) const
	{
		const Int top = s_rowY[ card / 2 ] - CELL_HEIGHT / 2;
		return rect( s_cellX[ card % 2 ], top, s_cellX[ card % 2 ] + CELL_WIDTH, top + CELL_HEIGHT );
	}
	ICoord2D m_origin;
	ICoord2D m_size;
};

void drawPiece( const Image *image, const IRegion2D &at )
{
	if( image != nullptr )
		TheDisplay->drawImage( image, at.lo.x, at.lo.y, at.hi.x, at.hi.y );
}

ControlBarTalents *s_shownTalents = nullptr;	///< For the function that draws the window

void drawTalentWindow( GameWindow *window, WinInstanceData *instData )
{
	if( s_shownTalents != nullptr )
		s_shownTalents->draw( window );
}

void drawTalentButton( GameWindow *window, WinInstanceData *instData )
{
	// ControlBarTalents::draw draws the cards.
}
}

//-------------------------------------------------------------------------------------------------
ControlBarTalents::ControlBarTalents()
	: m_shown( FALSE )
	, m_powersWidth( 0 )
	, m_wideWidth( 0 )
	, m_shift( 0 )
	, m_windowDraw( nullptr )
	, m_pendingRow( -1 )
	, m_pendingFrame( 0 )
	, m_captionString( nullptr )
{
	Int i;
	for( i = 0; i < CARD_COUNT; i++ )
	{
		m_buttons[ i ] = nullptr;
		m_pictures[ i ] = nullptr;
	}
	for( i = 0; i < PIECE_COUNT; i++ )
		m_pieces[ i ] = nullptr;
	for( i = 0; i < ROW_COUNT; i++ )
		m_rankStrings[ i ] = nullptr;
}

//-------------------------------------------------------------------------------------------------
ControlBarTalents::~ControlBarTalents()
{
	if( s_shownTalents == this )
		s_shownTalents = nullptr;
	freeStrings();
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::freeStrings()
{
	if( TheDisplayStringManager == nullptr )
		return;
	if( m_captionString != nullptr )
		TheDisplayStringManager->freeDisplayString( m_captionString );
	m_captionString = nullptr;
	for( Int i = 0; i < ROW_COUNT; i++ )
	{
		if( m_rankStrings[ i ] != nullptr )
			TheDisplayStringManager->freeDisplayString( m_rankStrings[ i ] );
		m_rankStrings[ i ] = nullptr;
	}
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::show( GameWindow *window, Player *player )
{
	if( window == nullptr )
		return;

#if RTS_ZEROHOUR
	const PlayerTemplate *general = player != nullptr ? player->getPlayerTemplate() : nullptr;
	if( general == nullptr || general->getTalentSciences().size() != CARD_COUNT )
	{
		hide( window );
		return;
	}

	ICoord2D position, size;
	window->winGetPosition( &position.x, &position.y );
	window->winGetSize( &size.x, &size.y );

	// The colors of a side (ControlBarScheme::init) give the window its own size back, but not its place.
	if( !m_shown || size.x != m_wideWidth )
	{
		if( m_shown )
			position.x += m_shift;
		m_powersWidth = size.x;
		m_wideWidth = size.x * DESIGN_WIDTH / POWERS_WIDTH;
		m_shift = ( m_wideWidth - m_powersWidth ) / 2;
		window->winSetPosition( position.x - m_shift, position.y );
		window->winSetSize( m_wideWidth, size.y );
		freeStrings();

		for( Int i = 0; i < CARD_COUNT; i++ )
		{
			const Int x = s_cellX[ i % 2 ] * m_wideWidth / DESIGN_WIDTH;
			const Int y = ( s_rowY[ i / 2 ] - CELL_HEIGHT / 2 ) * size.y / DESIGN_HEIGHT;
			const Int width = CELL_WIDTH * m_wideWidth / DESIGN_WIDTH, height = CELL_HEIGHT * size.y / DESIGN_HEIGHT;
			if( m_buttons[ i ] == nullptr )
			{
				WinInstanceData instance;
				instance.init();
				BitSet( instance.m_style, GWS_PUSH_BUTTON | GWS_MOUSE_TRACK );
				m_buttons[ i ] = TheWindowManager->gogoGadgetPushButton( window, WIN_STATUS_ENABLED, x, y, width, height,
					&instance, nullptr, TRUE );
				if( m_buttons[ i ] == nullptr )
					continue;
				m_buttons[ i ]->winSetDrawFunc( drawTalentButton );
				m_buttons[ i ]->setTooltipDelay( 0 );
			}
			m_buttons[ i ]->winSetPosition( x, y );
			m_buttons[ i ]->winSetSize( width, height );
			m_buttons[ i ]->winHide( FALSE );
		}
	}

	if( !m_shown )
	{
		m_windowDraw = window->winGetDrawFunc();
		window->winSetDrawFunc( drawTalentWindow );
		m_shown = TRUE;
		m_talents.clear();
	}
	s_shownTalents = this;

	if( m_talents != general->getTalentSciences() )
	{
		m_talents = general->getTalentSciences();
		m_pendingRow = -1;
		findImages( player );
		for( Int i = 0; i < CARD_COUNT; i++ )
		{
			UnicodeString name, description;
			TheScienceStore->getNameAndDescription( m_talents[ i ], name, description );
			name.concat( L"\n" );
			name.concat( description );
			if( m_buttons[ i ] != nullptr )
				m_buttons[ i ]->winSetTooltip( name );
		}
	}
	update( player );
#endif
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::hide( GameWindow *window )
{
	if( !m_shown )
		return;

	ICoord2D position, size;
	window->winGetPosition( &position.x, &position.y );
	window->winGetSize( &size.x, &size.y );
	window->winSetPosition( position.x + m_shift, position.y );
	if( size.x == m_wideWidth )
		window->winSetSize( m_powersWidth, size.y );
	window->winSetDrawFunc( m_windowDraw );
	for( Int i = 0; i < CARD_COUNT; i++ )
		if( m_buttons[ i ] != nullptr )
			m_buttons[ i ]->winHide( TRUE );
	m_shown = FALSE;
	s_shownTalents = nullptr;
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::findImages( Player *player )
{
#if RTS_ZEROHOUR
	const AsciiString side = player->getPlayerTemplate()->getBaseSide();
	const char *prefix = side.compareNoCase( "China" ) == 0 ? "ChinaPro" : side.compareNoCase( "GLA" ) == 0 ? "GlaPro" : "AmericaPro";

	AsciiString name;
	const auto find = [ & ]( Int piece, const char *what )
	{
		name.format( "%s%s", prefix, what );
		m_pieces[ piece ] = TheMappedImageCollection->findImageByName( name );
	};
	find( PIECE_WINDOW, "GeneralsPowerWindowWide" );
	find( PIECE_SPINE, "TalentSpineLit" );
	find( PIECE_TICK, "TalentTick" );
	static const char *const stateNames[ 3 ] = { "Locked", "Waiting", "Picked" };
	for( Int row = 0; row < ROW_COUNT; row++ )
	{
		AsciiString what;
		what.format( "TalentFrame%d", row + FIRST_RANK );
		find( PIECE_FRAME + row, what.str() );
		for( Int state = 0; state < 3; state++ )
		{
			what.format( "TalentNode%d%s", row + FIRST_RANK, stateNames[ state ] );
			find( PIECE_NODE + 3 * row + state, what.str() );
		}
		for( Int side = 0; side < 2; side++ )
		{
			what.format( "TalentLost%d%c", row + FIRST_RANK, 'A' + side );
			find( PIECE_LOST + 2 * row + side, what.str() );
		}
	}
	for( Int i = 0; i < CARD_COUNT; i++ )
		m_pictures[ i ] = TheMappedImageCollection->findImageByName( TheScienceStore->getInternalNameForScience( m_talents[ i ] ) );
#endif
}

//-------------------------------------------------------------------------------------------------
ControlBarTalents::State ControlBarTalents::getState( const Player *player, Int card ) const
{
	if( player == nullptr )
		return LOCKED;
	if( player->hasScience( m_talents[ card ] ) )
		return PICKED;
	if( player->hasScience( m_talents[ card ^ 1 ] ) )
		return REJECTED;
	return player->isCapableOfPurchasingScience( m_talents[ card ] ) ? WAITING : LOCKED;
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::update( Player *player )
{
	if( !m_shown )
		return;

	// Two cards of a row pressed one after the other: the second waits for what became of the first.
	if( m_pendingRow >= 0
			&& ( getState( player, 2 * m_pendingRow ) == PICKED || getState( player, 2 * m_pendingRow + 1 ) == PICKED
					 || TheGameLogic->getFrame() - m_pendingFrame > 2 * LOGICFRAMES_PER_SECOND ) )
		m_pendingRow = -1;

	for( Int i = 0; i < CARD_COUNT; i++ )
	{
		const Bool enable = getState( player, i ) == WAITING && i / 2 != m_pendingRow;
		if( m_buttons[ i ] != nullptr && m_buttons[ i ]->winGetEnabled() != enable )
			m_buttons[ i ]->winEnable( enable );
	}
}

//-------------------------------------------------------------------------------------------------
Bool ControlBarTalents::purchase( const GameWindow *control )
{
	Int card = 0;
	while( card < CARD_COUNT && ( control == nullptr || m_buttons[ card ] != control ) )
		card++;
	if( card == CARD_COUNT )
		return FALSE;

	Player *player = ThePlayerList->getLocalPlayer();
	if( m_shown && card / 2 != m_pendingRow && getState( player, card ) == WAITING )
	{
		GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_PURCHASE_SCIENCE );
		msg->appendIntegerArgument( m_talents[ card ] );
		m_pendingRow = card / 2;
		m_pendingFrame = TheGameLogic->getFrame();
		update( player );
	}
	return TRUE;
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::drawText( DisplayString *&string, const UnicodeString &text, const IRegion2D &well, Color color ) const
{
	const Int wellWidth = well.hi.x - well.lo.x, wellHeight = well.hi.y - well.lo.y;
	Int width = 0, height = 0;
	if( string == nullptr )
	{
		string = TheDisplayStringManager->newDisplayString();
		string->setText( text );
		// As large as the design has it, less in a small well.
		for( Int points = max( (Int)SMALLEST_TEXT_POINTS, wellHeight * TEXT_POINTS / 28 ); points >= SMALLEST_TEXT_POINTS; points-- )
		{
			string->setFont( TheFontLibrary->getFont( "Arial", points, TRUE ) );
			string->getSize( &width, &height );
			if( width <= wellWidth && height <= wellHeight )
				break;
		}
	}
	string->getSize( &width, &height );
	string->draw( ( well.lo.x + well.hi.x - width ) / 2, ( well.lo.y + well.hi.y - height ) / 2, color, GameMakeColor( 0, 0, 0, 255 ) );
}

//-------------------------------------------------------------------------------------------------
void ControlBarTalents::draw( GameWindow *window )
{
	const Layout layout( window );
	const Player *player = ThePlayerList->getLocalPlayer();

	IRegion2D strip = layout.rect( STRIP_LEFT, STRIP_TOP, DESIGN_WIDTH, STRIP_BOTTOM );
	if( m_pieces[ PIECE_WINDOW ] != nullptr )
	{
		TheDisplay->setClipRegion( &strip );
		drawPiece( m_pieces[ PIECE_WINDOW ], layout.rect( 0, 0, DESIGN_WIDTH, DESIGN_HEIGHT ) );
		TheDisplay->enableClipping( FALSE );
	}
	else
	{
		TheDisplay->drawFillRect( strip.lo.x, strip.lo.y, strip.hi.x - strip.lo.x, strip.hi.y - strip.lo.y, GameMakeColor( 20, 22, 26, 235 ) );
	}
	drawPiece( window->winGetEnabledImage( 0 ), layout.rect( 0, 0, POWERS_WIDTH, DESIGN_HEIGHT ) );

	Int row, card;
	State states[ CARD_COUNT ];
	for( card = 0; card < CARD_COUNT; card++ )
		states[ card ] = getState( player, card );

	// The spine is lit from its foot up to the rank of the player.
	const Int reached = player != nullptr ? min( player->getRankLevel() - (Int)FIRST_RANK, (Int)ROW_COUNT - 1 ) : -1;
	if( reached >= 0 && m_pieces[ PIECE_SPINE ] != nullptr )
	{
		const IRegion2D spine = layout.rect( 625, 93, 649, 543 );
		IRegion2D lit = spine;
		lit.lo.y = layout.y( s_rowY[ reached ] );
		TheDisplay->setClipRegion( &lit );
		drawPiece( m_pieces[ PIECE_SPINE ], spine );
		TheDisplay->enableClipping( FALSE );
	}

	for( row = 0; row < ROW_COUNT; row++ )
		if( states[ 2 * row ] == WAITING || states[ 2 * row + 1 ] == WAITING )
			drawPiece( m_pieces[ PIECE_FRAME + row ], layout.around( SPINE_X, s_rowY[ row ], FRAME_WIDTH, FRAME_HEIGHT ) );

	const ICoord2D mouse = TheMouse->getMouseStatus()->pos;
	for( card = 0; card < CARD_COUNT; card++ )
	{
		const State state = states[ card ];
		const IRegion2D cell = layout.cell( card );
		const Int width = cell.hi.x - cell.lo.x, height = cell.hi.y - cell.lo.y;
		const Bool lit = state == WAITING || state == PICKED;
		const Bool pointed = mouse.x >= cell.lo.x && mouse.x < cell.hi.x && mouse.y >= cell.lo.y && mouse.y < cell.hi.y;

		if( m_pictures[ card ] != nullptr )
			TheDisplay->drawImage( m_pictures[ card ], cell.lo.x, cell.lo.y, cell.hi.x, cell.hi.y, 0xFFFFFFFF,
				lit ? Display::DRAW_IMAGE_ALPHA : Display::DRAW_IMAGE_GRAYSCALE );
		if( !lit )
			TheDisplay->drawFillRect( cell.lo.x, cell.lo.y, width, height, GameMakeColor( 0, 0, 0, state == REJECTED ? 160 : 50 ) );

		static const Color lines[ 4 ] = { GameMakeColor( 104, 110, 118, 255 ), GameMakeColor( 242, 194, 48, 255 ),
			GameMakeColor( 206, 212, 222, 255 ), GameMakeColor( 62, 64, 68, 255 ) };
		TheDisplay->drawOpenRect( cell.lo.x, cell.lo.y, width, height, pointed ? 2.0f : 1.0f,
			pointed ? GameMakeColor( 255, 255, 255, 255 ) : lines[ state ] );

		const Int middleX = s_cellX[ card % 2 ] + CELL_WIDTH / 2, middleY = s_rowY[ card / 2 ];
		if( state == REJECTED )
			drawPiece( m_pieces[ PIECE_LOST + card ], layout.around( middleX, middleY, LOST_WIDTH, LOST_HEIGHT ) );
		else if( state == PICKED )
			drawPiece( m_pieces[ PIECE_TICK ], layout.around( s_cellX[ card % 2 ] + CELL_WIDTH - TICK_INSET,
				middleY + CELL_HEIGHT / 2 - TICK_INSET, TICK_SIZE, TICK_SIZE ) );
	}

	for( row = 0; row < ROW_COUNT; row++ )
	{
		const State a = states[ 2 * row ], b = states[ 2 * row + 1 ];
		const State state = a == PICKED || b == PICKED ? PICKED : a == WAITING || b == WAITING ? WAITING : LOCKED;
		const IRegion2D node = layout.around( SPINE_X, s_rowY[ row ], NODE_WIDTH, NODE_HEIGHT );
		drawPiece( m_pieces[ PIECE_NODE + 3 * row + state ], node );
		UnicodeString rank;
		rank.format( L"%d", row + FIRST_RANK );
		drawText( m_rankStrings[ row ], rank, layout.around( SPINE_X, s_rowY[ row ], NODE_WIDTH, 28 ),
			state == WAITING ? GameMakeColor( 242, 194, 48, 255 ) : state == PICKED ? GameMakeColor( 255, 255, 255, 255 )
				: GameMakeColor( 150, 155, 162, 255 ) );
	}
	drawText( m_captionString, TheGameText->fetch( "GUI:Talents" ), layout.rect( 554, 17, 720, 45 ), GameMakeColor( 255, 255, 255, 255 ) );
}
