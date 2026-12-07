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

// GameCommon.h
// Part of header detangling
// John McDonald, Aug 2002

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/GameCommon.h"

// TheSuperHackers @feature tedovichka 03/11/2026 The frames of the logic a second, see GameCommon.h. The
// defaults are constants, which the program has before any code of it runs.
Int TheLogicFramesPerSecond = DEFAULT_LOGICFRAMES_PER_SECOND;
Real TheLogicFramesPerMsec = (Real)DEFAULT_LOGICFRAMES_PER_SECOND / (Real)MSEC_PER_SECOND;
Real TheMsecPerLogicFrame = (Real)MSEC_PER_SECOND / (Real)DEFAULT_LOGICFRAMES_PER_SECOND;
Real TheLogicFramesPerSecondReal = (Real)DEFAULT_LOGICFRAMES_PER_SECOND;
Real TheSecondsPerLogicFrame = 1.0f / (Real)DEFAULT_LOGICFRAMES_PER_SECOND;

namespace
{
Bool s_logicFramesSet = FALSE;
Bool s_logicFramesFrozen = FALSE;
#ifdef RTS_DEBUG
Bool s_logicFramesReadBeforeSet = FALSE;   ///< Read before a setting came: by a constant of the start of the program
#endif
}

#ifdef RTS_DEBUG
Int GetLogicFramesPerSecondChecked()
{
	if (!s_logicFramesSet)
		s_logicFramesReadBeforeSet = TRUE;
	return TheLogicFramesPerSecond;
}
#endif

Bool SetLogicFramesPerSecond(Int framesPerSecond)
{
	if (framesPerSecond < MIN_LOGICFRAMES_PER_SECOND || framesPerSecond > MAX_LOGICFRAMES_PER_SECOND)
		return FALSE;
	if (s_logicFramesFrozen)
	{
		DEBUG_CRASH(("The frames of the logic a second were set after the INI files loaded"));
		return framesPerSecond == TheLogicFramesPerSecond;
	}
#ifdef RTS_DEBUG
	// Something read them before, with the default: a constant computed at the start of the program keeps it.
	DEBUG_ASSERTCRASH(!s_logicFramesReadBeforeSet || framesPerSecond == TheLogicFramesPerSecond,
		("The frames of the logic a second were read as %d before they were set to %d", TheLogicFramesPerSecond, framesPerSecond));
#endif
	s_logicFramesSet = TRUE;
	TheLogicFramesPerSecond = framesPerSecond;
	TheLogicFramesPerMsec = (Real)framesPerSecond / (Real)MSEC_PER_SECOND;
	TheMsecPerLogicFrame = (Real)MSEC_PER_SECOND / (Real)framesPerSecond;
	TheLogicFramesPerSecondReal = (Real)framesPerSecond;
	TheSecondsPerLogicFrame = 1.0f / (Real)framesPerSecond;
	return TRUE;
}

void FreezeLogicFramesPerSecond()
{
	s_logicFramesSet = TRUE;
	s_logicFramesFrozen = TRUE;
}

Bool IsLogicFramesPerSecondFrozen()
{
	return s_logicFramesFrozen;
}

const char *const TheVeterancyNames[] =
{
	"REGULAR",
	"VETERAN",
	"ELITE",
	"HEROIC",
	nullptr
};
static_assert(ARRAY_SIZE(TheVeterancyNames) == LEVEL_COUNT + 1, "Incorrect array size");

const char *const TheRelationshipNames[] =
{
	"ENEMIES",
	"NEUTRAL",
	"ALLIES",
	nullptr
};
static_assert(ARRAY_SIZE(TheRelationshipNames) == RELATIONSHIP_COUNT + 1, "Incorrect array size");

//-------------------------------------------------------------------------------------------------
// TheSuperHackers @todo DO NOT USE THIS FUNCTION! Use WWMath::Normalize_Angle instead. Delete this.
Real normalizeAngle(Real angle)
{
	DEBUG_ASSERTCRASH(!_isnan(angle), ("Angle is NAN in normalizeAngle!"));

	if( _isnan(angle) )
		return 0;// ARGH!!!! Don't assert and then not handle it!  Error bad!  Fix error!

	while (angle > PI)
		angle -= 2*PI;

	while (angle <= -PI)
		angle += 2*PI;

	return angle;
}

