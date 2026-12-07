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

// RadiusDecal.cpp ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#define DEFINE_SHADOW_NAMES

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/Xfer.h"
#include "GameClient/RadiusDecal.h"
#include "GameClient/Shadow.h"
#include "GameLogic/GameLogic.h"


// ------------------------------------------------------------------------------------------------
RadiusDecalTemplate::RadiusDecalTemplate() :
	m_shadowType(SHADOW_ALPHA_DECAL),
	m_minOpacity(1.0f),
	m_maxOpacity(1.0f),
	m_opacityThrobTime(LOGICFRAMES_PER_SECOND),
	m_color(0),
	m_onlyVisibleToOwningPlayer(true),
	m_name(AsciiString::TheEmptyString)
{
}

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
RadiusDecalStartRecorder TheRadiusDecalStartRecorder = nullptr;
RadiusDecalChangeRecorder TheRadiusDecalChangeRecorder = nullptr;

// ------------------------------------------------------------------------------------------------
void RadiusDecalTemplate::setReplicated(const AsciiString& name, ShadowType shadowType, Real minOpacity, Real maxOpacity,
	UnsignedInt opacityThrobTime, Color color, Bool onlyVisibleToOwningPlayer)
{
	m_name = name;
	m_shadowType = shadowType;
	m_minOpacity = minOpacity;
	m_maxOpacity = maxOpacity;
	// RadiusDecal::update() divides by it.
	m_opacityThrobTime = opacityThrobTime > 0 ? opacityThrobTime : 1;
	m_color = color;
	m_onlyVisibleToOwningPlayer = onlyVisibleToOwningPlayer;
}
#endif

// ------------------------------------------------------------------------------------------------
void RadiusDecalTemplate::createRadiusDecal(const Coord3D& pos, Real radius, const Player* owningPlayer, RadiusDecal& result) const
{
	result.clear();

	if (owningPlayer == nullptr)
	{
		DEBUG_CRASH(("You MUST specify a non-null owningPlayer to createRadiusDecal. (srj)"));
		return;
	}

	if (m_name.isEmpty() || radius <= 0.0f)
		return;

	// it is now considered nonEmpty, regardless of the state of m_decal, etc
	result.m_empty = false;

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @bugfix tedovichka 09/11/2026 The local player of the authoritative server owns no decal: the server sends
	// it to the players who see it, whose clients make it.
	if (TheRadiusDecalStartRecorder != nullptr)
		result.m_replicatedID = TheRadiusDecalStartRecorder(*this, pos, radius, *owningPlayer);
#endif

	if (!m_onlyVisibleToOwningPlayer ||
			owningPlayer->getPlayerIndex() == ThePlayerList->getLocalPlayer()->getPlayerIndex())
	{
		Shadow::ShadowTypeInfo decalInfo;
		decalInfo.allowUpdates = FALSE;										// shadow texture will never update
		decalInfo.allowWorldAlign = TRUE;									// shadow image will wrap around world objects
		decalInfo.m_type = m_shadowType;
		strlcpy(decalInfo.m_ShadowName, m_name.str(), ARRAY_SIZE(decalInfo.m_ShadowName));		// name of your texture
		decalInfo.m_sizeX = radius*2;									// world space dimensions
		decalInfo.m_sizeY = radius*2;									// world space dimensions

		result.m_decal = TheProjectedShadowManager->addDecal(&decalInfo);
		if (result.m_decal)
		{
			result.m_decal->setAngle(0.0f);
			result.m_decal->setColor(m_color == 0 ? owningPlayer->getPlayerColor() : m_color);
			result.m_decal->setPosition(pos.x, pos.y, pos.z);
			result.m_template = this;
		}
		else
		{
			DEBUG_CRASH(("Unable to add decal %s",decalInfo.m_ShadowName));
		}
	}
}

// ------------------------------------------------------------------------------------------------
void RadiusDecalTemplate::xferRadiusDecalTemplate( Xfer *xfer )
{
  // version
  XferVersion currentVersion = 1;
  XferVersion version = currentVersion;
  xfer->xferVersion( &version, currentVersion );

	xfer->xferAsciiString(&m_name);
	xfer->xferUser(&m_shadowType, sizeof(m_shadowType));
	xfer->xferReal(&m_minOpacity);
  xfer->xferReal(&m_maxOpacity);
	xfer->xferUnsignedInt(&m_opacityThrobTime);
	xfer->xferColor(&m_color);
	xfer->xferBool(&m_onlyVisibleToOwningPlayer);
}

// ------------------------------------------------------------------------------------------------
/*static*/ void RadiusDecalTemplate::parseRadiusDecalTemplate(INI* ini, void *instance, void * store, const void* /*userData*/)
{
	static const FieldParse dataFieldParse[] =
	{
		{ "Texture",										INI::parseAsciiString,				nullptr,							offsetof( RadiusDecalTemplate, m_name ) },
		{ "Style",											INI::parseBitString32,				TheShadowNames,		offsetof( RadiusDecalTemplate, m_shadowType ) },
		{ "OpacityMin",									INI::parsePercentToReal,			nullptr,							offsetof( RadiusDecalTemplate, m_minOpacity ) },
		{ "OpacityMax",									INI::parsePercentToReal,			nullptr,							offsetof( RadiusDecalTemplate, m_maxOpacity) },
		{ "OpacityThrobTime",						INI::parseDurationUnsignedInt,nullptr,							offsetof( RadiusDecalTemplate, m_opacityThrobTime ) },
		{ "Color",											INI::parseColorInt,						nullptr,							offsetof( RadiusDecalTemplate, m_color ) },
		{ "OnlyVisibleToOwningPlayer",	INI::parseBool,								nullptr,							offsetof( RadiusDecalTemplate, m_onlyVisibleToOwningPlayer ) },
		{ nullptr, nullptr, nullptr, 0 }
	};

	ini->initFromINI(store, dataFieldParse);
}

// ------------------------------------------------------------------------------------------------
RadiusDecal::RadiusDecal() :
	m_template(nullptr),
	m_decal(nullptr),
	m_empty(true)
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	, m_replicatedID(0)
#endif
{
}

// ------------------------------------------------------------------------------------------------
RadiusDecal::RadiusDecal(const RadiusDecal& that) :
	m_template(nullptr),
	m_decal(nullptr),
	m_empty(true)
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	, m_replicatedID(0)
#endif
{
	DEBUG_CRASH(("not fully implemented"));
}

// ------------------------------------------------------------------------------------------------
RadiusDecal& RadiusDecal::operator=(const RadiusDecal& that)
{
	if (this != &that)
	{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		endReplicated();
#endif
		m_template = nullptr;
		if (m_decal)
			m_decal->release();
		m_decal = nullptr;
		m_empty = true;
		DEBUG_CRASH(("not fully implemented"));
	}
	return *this;
}

// ------------------------------------------------------------------------------------------------
void RadiusDecal::xferRadiusDecal( Xfer *xfer )
{
	/// @todo implement me
	if (xfer->getXferMode() == XFER_LOAD)
	{
		clear();
	}
}

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
// ------------------------------------------------------------------------------------------------
void RadiusDecal::endReplicated()
{
	if (m_replicatedID == 0)
		return;
	if (TheRadiusDecalChangeRecorder != nullptr)
		TheRadiusDecalChangeRecorder(m_replicatedID, RADIUS_DECAL_GONE, nullptr, 0.0f);
	m_replicatedID = 0;
}
#endif

// ------------------------------------------------------------------------------------------------
void RadiusDecal::clear()
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	endReplicated();
#endif
	m_template = nullptr;
	if (m_decal)
	{
		m_decal->release();
	}
	m_decal = nullptr;
	m_empty = true;
}

// ------------------------------------------------------------------------------------------------
RadiusDecal::~RadiusDecal()
{
	clear();
}

// ------------------------------------------------------------------------------------------------
void RadiusDecal::update()
{
	if (m_decal && m_template)
	{
		UnsignedInt now = TheGameLogic->getFrame();
		Real theta = (2*PI) * (Real)(now % m_template->m_opacityThrobTime) / (Real)m_template->m_opacityThrobTime;
		Real percent = 0.5f * (Sin(theta) + 1.0f);
		Int opac;
		if( TheGameLogic->getDrawIconUI() )
		{
			opac = REAL_TO_INT((m_template->m_minOpacity + percent * (m_template->m_maxOpacity - m_template->m_minOpacity)) * 255.0f);
		}
		else
		{
			//Scripts turned this off, so don't show them!
			opac = 0;
		}
		m_decal->setOpacity(opac);
	}
}



void RadiusDecal::setOpacity( Real o )
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (m_replicatedID != 0 && TheRadiusDecalChangeRecorder != nullptr)
		TheRadiusDecalChangeRecorder(m_replicatedID, RADIUS_DECAL_FADED, nullptr, o);
#endif
	if (m_decal)
	{
		m_decal->setOpacity(REAL_TO_INT(255.0f * o));
	}
}

// ------------------------------------------------------------------------------------------------
void RadiusDecal::setPosition(const Coord3D& pos)
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	if (m_replicatedID != 0 && TheRadiusDecalChangeRecorder != nullptr)
		TheRadiusDecalChangeRecorder(m_replicatedID, RADIUS_DECAL_MOVED, &pos, 0.0f);
#endif
	if (m_decal)
	{
		m_decal->setPosition(pos.x, pos.y, pos.z);	//world space position of center of decal
	}
}
