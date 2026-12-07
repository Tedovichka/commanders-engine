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

// FILE: RadiusDecal.h ///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Common/GameCommon.h"
#include "Common/GameType.h"
#include "GameClient/Color.h"

enum ShadowType CPP_11(: Int);
class Player;
class Shadow;
class RadiusDecalTemplate;

// ------------------------------------------------------------------------------------------------
class RadiusDecal
{
	friend class RadiusDecalTemplate;
private:
	const RadiusDecalTemplate*	m_template;
	Shadow*											m_decal;
	Bool												m_empty;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	UnsignedInt									m_replicatedID;	///< On the authoritative server: the id the clients know the decal by, 0 for none
	void endReplicated();
#endif
public:
	RadiusDecal();
	RadiusDecal(const RadiusDecal& that);
	RadiusDecal& operator=(const RadiusDecal& that);
	~RadiusDecal();

	void xferRadiusDecal( Xfer *xfer );

	// please note: it is very important, for game/net sync reasons, to ensure that
	// isEmpty() returns the same value, regardless of whether this decal will
	// be visible to the local player or not.
	Bool isEmpty() const { return m_empty; }
	void clear();
	void update();
	void setPosition(const Coord3D& pos);
	void setOpacity( const Real o );
};

// ------------------------------------------------------------------------------------------------
class RadiusDecalTemplate
{
	friend class RadiusDecal;
private:
	AsciiString		m_name;
	ShadowType		m_shadowType;
	Real					m_minOpacity;
	Real					m_maxOpacity;
	UnsignedInt		m_opacityThrobTime;
	Color					m_color;
	Bool					m_onlyVisibleToOwningPlayer;

public:
	RadiusDecalTemplate();

	Bool valid() const { return m_name.isNotEmpty(); }
	void xferRadiusDecalTemplate( Xfer *xfer );

	// please note: it is very important, for game/net sync reasons, to ensure that
	// a valid radiusdecal is created, even if will not be visible to the local player,
	// since some logic makes decisions based on this.
	void createRadiusDecal(const Coord3D& pos, Real radius, const Player* owningPlayer, RadiusDecal& result) const;

	static void parseRadiusDecalTemplate(INI* ini, void *instance, void * store, const void* /*userData*/);

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @bugfix tedovichka 09/11/2026 The authoritative server sends the template of a decal that its logic made,
	// and its client makes the decal of the same template.
	const AsciiString& getTextureName() const { return m_name; }
	ShadowType getShadowType() const { return m_shadowType; }
	Real getMinOpacity() const { return m_minOpacity; }
	Real getMaxOpacity() const { return m_maxOpacity; }
	UnsignedInt getOpacityThrobTime() const { return m_opacityThrobTime; }
	Color getColor() const { return m_color; }
	Bool isOnlyVisibleToOwningPlayer() const { return m_onlyVisibleToOwningPlayer; }
	void setReplicated(const AsciiString& name, ShadowType shadowType, Real minOpacity, Real maxOpacity, UnsignedInt opacityThrobTime,
		Color color, Bool onlyVisibleToOwningPlayer);
#endif
};

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
// TheSuperHackers @bugfix tedovichka 09/11/2026 The logic draws decals on the ground itself: the mark at the target of a general's
// power (DeliverPayloadAIUpdate, the RadiusDecalUpdate of a superweapon, NeutronMissileUpdate), the area and the reticle of a
// Spectre Gunship (SpectreGunshipUpdate), the grid of a spy satellite's scan (DynamicShroudClearingRangeUpdate). The clients of the
// authoritative server run no logic and never had them. The server sets these recorders during a match: they get each decal the
// logic makes, moves, fades and removes, and the server sends it to the players who see it.
enum RadiusDecalChange CPP_11(: Int)
{
	RADIUS_DECAL_MOVED,		///< setPosition()
	RADIUS_DECAL_FADED,		///< setOpacity(): it shows the opacity the logic gives it, and no longer throbs
	RADIUS_DECAL_GONE			///< clear(), or a new decal made in its place
};
/// A decal that the logic made: returns the id that its changes name, or 0 for one that is not sent.
typedef UnsignedInt (*RadiusDecalStartRecorder)( const RadiusDecalTemplate &tmpl, const Coord3D &pos, Real radius, const Player &owningPlayer );
/// pos for RADIUS_DECAL_MOVED, opacity for RADIUS_DECAL_FADED.
typedef void (*RadiusDecalChangeRecorder)( UnsignedInt id, RadiusDecalChange change, const Coord3D *pos, Real opacity );
extern RadiusDecalStartRecorder TheRadiusDecalStartRecorder;
extern RadiusDecalChangeRecorder TheRadiusDecalChangeRecorder;
#endif
