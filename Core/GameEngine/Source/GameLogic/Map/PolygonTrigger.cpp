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

// PolygonTrigger.cpp
// Class to encapsulate polygon trigger areas.
// Author: John Ahlquist, November 2001

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/DataChunk.h"
#include "Common/MapObject.h"
#include "Common/MapReaderWriterInfo.h"
#include "Common/Xfer.h"
#include "GameLogic/PolygonTrigger.h"
#include "GameLogic/TerrainLogic.h"

/* ********* PolygonTrigger class ****************************/
PolygonTrigger *PolygonTrigger::ThePolygonTriggerListPtr = nullptr;
Int PolygonTrigger::s_currentID = 1;
Bool PolygonTrigger::s_nearGridStale = true;

// TheSuperHackers @performance tedovichka 01/11/2026 The grid of getTriggersNear: square cells of
// 2^s_nearShift world units over the union of the bounds of all triggers, from (s_nearX0, s_nearY0).
// The triggers of a cell are s_nearEntries[s_nearStart[cell]] to s_nearEntries[s_nearStart[cell + 1]],
// those whose bounds touch the cell, in the order of the list. From malloc, as the allocations of the
// engine were.
static Int s_nearX0 = 0;
static Int s_nearY0 = 0;
static UnsignedInt s_nearWidth = 0;		///< x of the last point of the union minus s_nearX0
static UnsignedInt s_nearHeight = 0;
static Int s_nearShift = 0;
static Int s_nearCellsX = 0;			///< 0 while no trigger can hold a point
static Int s_nearCellsY = 0;
static Int* s_nearStart = nullptr;
static Int s_nearStartCapacity = 0;
static const PolygonTrigger** s_nearEntries = nullptr;
static Int s_nearEntryCapacity = 0;
/**
 PolygonTrigger - Constructor.
*/
PolygonTrigger::PolygonTrigger(Int initialAllocation) :
m_nextPolygonTrigger(nullptr),
m_points(nullptr),
m_numPoints(0),
m_sizePoints(0),
m_exportWithScripts(false),
m_isWaterArea(false),
m_shouldRender(true),
m_selected(false),
m_isRiver(FALSE),
m_riverStart(0)
{
	if (initialAllocation < 2) initialAllocation = 2;
	m_points = NEW ICoord3D[initialAllocation];		// pool[]ify
	m_sizePoints = initialAllocation;
	m_triggerID = s_currentID++;

	m_waterHandle.m_polygon = this;

}


/**
 PolygonTrigger - Destructor - note - if linked, deletes linked items.
*/
PolygonTrigger::~PolygonTrigger()
{
	s_nearGridStale = true;
	delete [] m_points;
	m_points = nullptr;

	if (m_nextPolygonTrigger) {
		PolygonTrigger *cur = m_nextPolygonTrigger;
		PolygonTrigger *next;
		while (cur) {
			next = cur->getNext();
			cur->setNextPoly(nullptr); // prevents recursion.
			deleteInstance(cur);
			cur = next;
		}
	}
}


/**
 PolygonTrigger::reallocate - increases the size of the points list.
 NOTE: It is expected that this will only get called in the editor, as in the game
 the poly triggers don't change.
*/
void PolygonTrigger::reallocate()
{
	DEBUG_ASSERTCRASH(m_numPoints <= m_sizePoints, ("Invalid m_numPoints."));
	if (m_numPoints == m_sizePoints) {
		if (m_sizePoints > INT_MAX / 2) {
			DEBUG_CRASH(("Too many points to allocate."));
			return;
		}
		// Reallocate.
		m_sizePoints += m_sizePoints;
		ICoord3D *newPts = NEW ICoord3D[m_sizePoints];
		Int i;
		for (i=0; i<m_numPoints; i++) {
			newPts[i] = m_points[i];
		}
		delete [] m_points;
		m_points = newPts;
	}
}

/**
* Find the polygon trigger with the matching ID
*/
PolygonTrigger *PolygonTrigger::getPolygonTriggerByID(Int triggerID)
{

	for( PolygonTrigger *poly = PolygonTrigger::getFirstPolygonTrigger();
			 poly; poly = poly->getNext() )
		if( poly->getID() == triggerID )
			return poly;

	// not found
	return nullptr;

}

/**
* PolygonTrigger::ParsePolygonTriggersDataChunk - read a polygon triggers chunk.
* Format is the newer CHUNKY format.
*	See PolygonTrigger::WritePolygonTriggersDataChunk for the writer.
*	Input: DataChunkInput
*
*/
Bool PolygonTrigger::ParsePolygonTriggersDataChunk(DataChunkInput &file, DataChunkInfo *info, void *userData)
{
	Int count;
	Int numPoints;
	Int triggerID;
	Int maxTriggerId = 0;
	Bool isWater;
	Bool isRiver;
	Int riverStart;
	AsciiString triggerName;
	AsciiString layerName;
	// Remove any existing polygon triggers, if any.
	PolygonTrigger::deleteTriggers(); // just in case.
	PolygonTrigger *pPrevTrig = nullptr;
	ICoord3D loc;
	count = file.readInt();
	while (count>0) {
		count--;
		triggerName = file.readAsciiString();
		if (info->version >= K_TRIGGERS_VERSION_4) {
			layerName = file.readAsciiString();
		}
		triggerID = file.readInt();
		isWater = false;
		if (info->version >= K_TRIGGERS_VERSION_2) {
			isWater = file.readByte();
		}
		isRiver = false;
		riverStart = 0;
		if (info->version >= K_TRIGGERS_VERSION_3) {
			isRiver = file.readByte();
			riverStart = file.readInt();
		}

		numPoints = file.readInt();
		PolygonTrigger *pTrig = newInstance(PolygonTrigger)(numPoints+1);
		pTrig->setTriggerName(triggerName);
		if (info->version >= K_TRIGGERS_VERSION_4) {
			pTrig->setLayerName(layerName);
		}
		pTrig->setWaterArea(isWater);
		pTrig->setRiver(isRiver);
		pTrig->setRiverStart(riverStart);
		pTrig->m_triggerID = triggerID;
		if (triggerID > maxTriggerId) {
			maxTriggerId = triggerID;
		}
		Int i;
		for (i=0; i<numPoints; i++) {
			loc.x = file.readInt();
			loc.y = file.readInt();
			loc.z = file.readInt();
			pTrig->addPoint(loc);
		}
#if !(RTS_GENERALS && RETAIL_COMPATIBLE_CRC)
		if (numPoints<2) {
			DEBUG_LOG(("Deleting polygon trigger '%s' with %d points.",
					pTrig->getTriggerName().str(), numPoints));
			deleteInstance(pTrig);
			continue;
		}
#endif
		if (pPrevTrig) {
			pPrevTrig->setNextPoly(pTrig);
		} else {
			PolygonTrigger::addPolygonTrigger(pTrig);
		}
		pPrevTrig = pTrig;
	}
	if (info->version == K_TRIGGERS_VERSION_1)
	{
		// before water areas existed, so create a default one.
		PolygonTrigger *pTrig = newInstance(PolygonTrigger)(4);
		pTrig->setWaterArea(true);
#ifdef RTS_DEBUG
		pTrig->setTriggerName("AutoAddedWaterAreaTrigger");
#endif
		pTrig->m_triggerID = maxTriggerId++;
		loc.x = -30*MAP_XY_FACTOR;
		loc.y = -30*MAP_XY_FACTOR;
		loc.z = 7;  // The old water position.
		pTrig->addPoint(loc);
		loc.x = 30*MAP_XY_FACTOR + TheGlobalData->m_waterExtentX;
		pTrig->addPoint(loc);
		loc.y = 30*MAP_XY_FACTOR + TheGlobalData->m_waterExtentY;
		pTrig->addPoint(loc);
		loc.x = -30*MAP_XY_FACTOR;
		pTrig->addPoint(loc);
		if (pPrevTrig) {
			pPrevTrig->setNextPoly(pTrig);
		} else {
			PolygonTrigger::addPolygonTrigger(pTrig);
		}
		pPrevTrig = pTrig;
	}
	s_currentID = maxTriggerId+1;
	DEBUG_ASSERTCRASH(file.atEndOfChunk(), ("Incorrect data file length."));
	return true;
}

/**
* PolygonTrigger::WritePolygonTriggersDataChunk - Writes a Polygon triggers chunk.
* Format is the newer CHUNKY format.
*	See PolygonTrigger::ParsePolygonTriggersDataChunk for the reader.
*	Input: DataChunkInput
*
*/
void PolygonTrigger::WritePolygonTriggersDataChunk(DataChunkOutput &chunkWriter)
{
#if RTS_GENERALS && RETAIL_COMPATIBLE_DATA
	const DataChunkVersionType version = K_TRIGGERS_VERSION_3;
#else
	const DataChunkVersionType version = K_TRIGGERS_VERSION_4;
#endif
	chunkWriter.openDataChunk("PolygonTriggers", version);

		PolygonTrigger *pTrig;
		Int count = 0;
		for (pTrig=PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext()) {
			count++;
		}
		chunkWriter.writeInt(count);
		for (pTrig=PolygonTrigger::getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext()) {
			chunkWriter.writeAsciiString(pTrig->getTriggerName());
			if (version >= K_TRIGGERS_VERSION_4) {
				chunkWriter.writeAsciiString(pTrig->getLayerName());
			}
			chunkWriter.writeInt(pTrig->getID());
			chunkWriter.writeByte(pTrig->isWaterArea());
			chunkWriter.writeByte(pTrig->isRiver());
			chunkWriter.writeInt(pTrig->getRiverStart());
			chunkWriter.writeInt(pTrig->getNumPoints());
			Int i;
			for (i=0; i<pTrig->getNumPoints(); i++) {
				ICoord3D loc = *pTrig->getPoint(i);
				chunkWriter.writeInt( loc.x);
				chunkWriter.writeInt( loc.y);
				chunkWriter.writeInt( loc.z);
			}
		}

	chunkWriter.closeDataChunk();
}

/**
 PolygonTrigger::updateBounds - Updates the bounds.
*/
void PolygonTrigger::updateBounds()	const
{
	const Int BIG_INT=0x7ffff0;
	m_bounds.lo.x = m_bounds.lo.y = BIG_INT;
	m_bounds.hi.x = m_bounds.hi.y = -BIG_INT;
	Int i;
	for (i=0; i<m_numPoints; i++) {
		m_bounds.uniteWith(m_points[i].asICoord2D());
	}
	m_boundsNeedsUpdate = false;
	Real halfWidth = m_bounds.width() / 2.0f;
#if RETAIL_COMPATIBLE_CRC
	Real halfHeight = (m_bounds.hi.y + m_bounds.lo.y) / 2.0f;
#else
	Real halfHeight = m_bounds.height() / 2.0f;
#endif

	m_radius = WWMath::Sqrt(halfHeight*halfHeight + halfWidth*halfWidth);
}


/**
 PolygonTrigger::addPolygonTrigger adds a trigger to the list of triggers.
*/
void PolygonTrigger::addPolygonTrigger(PolygonTrigger *pTrigger)
{
	for (PolygonTrigger *pTrig=getFirstPolygonTrigger(); pTrig; pTrig = pTrig->getNext()) {
		DEBUG_ASSERTCRASH(pTrig != pTrigger, ("Attempting to add trigger already in list."));
		if (pTrig==pTrigger) return;
	}
	pTrigger->m_nextPolygonTrigger = ThePolygonTriggerListPtr;
	ThePolygonTriggerListPtr = pTrigger;
	s_nearGridStale = true;
}

/**
 PolygonTrigger::removePolygonTrigger removes a trigger to the list of
	triggers.  note - does NOT delete pTrigger.
*/
void PolygonTrigger::removePolygonTrigger(PolygonTrigger *pTrigger)
{
	PolygonTrigger *pPrev = nullptr;
	PolygonTrigger *pTrig=getFirstPolygonTrigger();
	for (; pTrig; pTrig = pTrig->getNext()) {
		if (pTrig==pTrigger) break;
		pPrev = pTrig;
	}
	DEBUG_ASSERTCRASH(pTrig, ("Attempting to remove a polygon not in the list."));
	if (pTrig) {
		if (pPrev) {
			DEBUG_ASSERTCRASH(pTrigger==pPrev->m_nextPolygonTrigger, ("Logic error.  jba."));
			pPrev->m_nextPolygonTrigger = pTrig->m_nextPolygonTrigger;
		} else {
			DEBUG_ASSERTCRASH(pTrigger==ThePolygonTriggerListPtr, ("Logic error.  jba."));
			ThePolygonTriggerListPtr = pTrig->m_nextPolygonTrigger;
		}
	}
	pTrigger->m_nextPolygonTrigger = nullptr;
	s_nearGridStale = true;
}

/**
 PolygonTrigger::deleteTriggers Deletes list of triggers.
*/
void PolygonTrigger::deleteTriggers()
{
	PolygonTrigger *pList = ThePolygonTriggerListPtr;
	ThePolygonTriggerListPtr = nullptr;
	s_currentID = 1;
	s_nearGridStale = true;
	deleteInstance(pList);
}

/**
 PolygonTrigger::addPoint adds a point at the end of the polygon.
 NOTE: It is expected that this will only get called in the editor, as in the game
 the poly triggers don't change.
*/
void PolygonTrigger::addPoint(const ICoord3D &point)
{
	DEBUG_ASSERTCRASH(m_numPoints <= m_sizePoints, ("Invalid m_numPoints."));
	if (m_numPoints == m_sizePoints) {
		reallocate();
	}
	m_points[m_numPoints] = point;
	m_numPoints++;
	m_boundsNeedsUpdate = true;
	s_nearGridStale = true;
}

/**
 PolygonTrigger::setPoint sets the point at index ndx.
 NOTE: It is expected that this will only get called in the editor, as in the game
 the poly triggers don't change.
*/
void PolygonTrigger::setPoint(const ICoord3D &point, Int ndx)
{
	DEBUG_ASSERTCRASH(ndx>=0 && ndx <= m_numPoints, ("Invalid ndx."));
	if (ndx<0) return;
	if (ndx == m_numPoints) {
		// we are setting first available unused point
		addPoint(point);
		return;
	}
	if (ndx>m_numPoints) {
		// Can't skip points.
		return;
	}
	m_points[ndx] = point;
	m_boundsNeedsUpdate = true;
	s_nearGridStale = true;
}

/**
 PolygonTrigger::insertPoint .
 NOTE: It is expected that this will only get called in the editor, as in the game
 the poly triggers don't change.
*/
void PolygonTrigger::insertPoint(const ICoord3D &point, Int ndx)
{
	DEBUG_ASSERTCRASH(ndx>=0 && ndx <= m_numPoints, ("Invalid ndx."));
	if (ndx<0) return;
	if (ndx == m_numPoints) {
		// we are setting first available unused point
		addPoint(point);
		return;
	}
	if (m_numPoints == m_sizePoints) {
		reallocate();
	}
	Int i;
	for (i=m_numPoints; i>ndx; i--) {
		m_points[i] = m_points[i-1];
	}
	m_points[ndx] = point;
	m_numPoints++;
	m_boundsNeedsUpdate = true;
	s_nearGridStale = true;
}

/**
 PolygonTrigger::deletePoint .
 NOTE: It is expected that this will only get called in the editor, as in the game
 the poly triggers don't change.
*/
void PolygonTrigger::deletePoint(Int ndx)
{
	DEBUG_ASSERTCRASH(ndx>=0 && ndx < m_numPoints, ("Invalid ndx."));
	if (ndx<0 || ndx>=m_numPoints) return;
	Int i;
	for (i=ndx; i<m_numPoints-1; i++) {
		m_points[i] = m_points[i+1];
	}
	m_numPoints--;
	m_boundsNeedsUpdate = true;
	s_nearGridStale = true;
}

void PolygonTrigger::getCenterPoint(Coord3D* pOutCoord)	const
{
	DEBUG_ASSERTCRASH(pOutCoord != nullptr, ("pOutCoord was null. Non-Fatal, but shouldn't happen."));
	if (!pOutCoord) {
		return;
	}

	if (m_boundsNeedsUpdate) {
		updateBounds();
	}
	(*pOutCoord).x = (m_bounds.lo.x + m_bounds.hi.x) / 2.0f;
	(*pOutCoord).y = (m_bounds.lo.y + m_bounds.hi.y) / 2.0f;

	(*pOutCoord).z = TheTerrainLogic->getGroundHeight(pOutCoord->x, pOutCoord->y);
}

Real PolygonTrigger::getRadius()	const
{
	if (m_boundsNeedsUpdate) {
		updateBounds();
	}
	return m_radius;
}


/**
 PolygonTrigger - pointInTrigger.
*/
Bool PolygonTrigger::pointInTrigger(ICoord3D &point) const
{
	if (m_boundsNeedsUpdate) {
		updateBounds();
	}
	if (point.x < m_bounds.lo.x) return false;
	if (point.y < m_bounds.lo.y) return false;
	if (point.x > m_bounds.hi.x) return false;
	if (point.y > m_bounds.hi.y) return false;

	Bool inside = false;
	Int i;
	for (i=0; i<m_numPoints; i++) {
		ICoord3D pt1 = m_points[i];
		ICoord3D pt2;
		if (i==m_numPoints-1) {
			pt2 = m_points[0];
		} else {
			pt2 = m_points[i+1];
		}
		if (pt1.y == pt2.y) {
			continue; // ignore horizontal lines.
		}
		if (pt1.y < point.y && pt2.y < point.y) continue;
		if (pt1.y >= point.y && pt2.y >= point.y) continue;
		if (pt1.x<point.x && pt2.x < point.x) continue;
		// Line segment crosses ray from point x->infinity.
		Int dy = pt2.y-pt1.y;
		Int dx = pt2.x-pt1.x;

		Real intersectionX = pt1.x + (dx * (point.y-pt1.y)) / ((Real)dy);
		if (intersectionX >= point.x) {
			inside = !inside;
		}
	}
	return inside;
}

// ------------------------------------------------------------------------------------------------
// TheSuperHackers @performance tedovichka 01/11/2026 Object::setTriggerAreaFlagsForChangeInPosition asked
// every trigger of the map whether it holds the new position of an object, for every move of an object
// to another whole unit. The grid hands it those whose bounds may hold it, in the order of the list, so
// the triggers it enters, the order it notes them in and the limit of MAX_TRIGGER_AREA_INFOS are the
// same: pointInTrigger returns false for a point outside its bounds, and the grid brings the bounds up
// to date as pointInTrigger would, from the points alone.
// ------------------------------------------------------------------------------------------------
void PolygonTrigger::makeNearGrid()
{
	s_nearGridStale = false;
	s_nearCellsX = 0;
	s_nearCellsY = 0;

	// the union of the bounds; a trigger without points holds no point.
	Int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
	Bool any = false;
	const PolygonTrigger *pTrig;
	for (pTrig = ThePolygonTriggerListPtr; pTrig; pTrig = pTrig->m_nextPolygonTrigger)
	{
		if (pTrig->m_numPoints == 0)
			continue;
		if (pTrig->m_boundsNeedsUpdate)
			pTrig->updateBounds();
		const IRegion2D &b = pTrig->m_bounds;
		if (b.lo.x > b.hi.x || b.lo.y > b.hi.y)
			continue;
		if (!any || b.lo.x < x0) x0 = b.lo.x;
		if (!any || b.lo.y < y0) y0 = b.lo.y;
		if (!any || b.hi.x > x1) x1 = b.hi.x;
		if (!any || b.hi.y > y1) y1 = b.hi.y;
		any = true;
	}
	if (!any)
		return;

	// cells of at least 64 units, at most 4096 of them.
	const UnsignedInt width = (UnsignedInt)x1 - (UnsignedInt)x0;
	const UnsignedInt height = (UnsignedInt)y1 - (UnsignedInt)y0;
	Int shift = 6;
	while ((UnsignedInt64)((width >> shift) + 1) * (UnsignedInt64)((height >> shift) + 1) > 4096)
		++shift;
	const Int cellsX = (Int)(width >> shift) + 1;
	const Int cellsY = (Int)(height >> shift) + 1;
	const Int cells = cellsX * cellsY;

	if (s_nearStartCapacity < cells + 1)
	{
		free(s_nearStart);
		s_nearStart = static_cast<Int*>(malloc((cells + 1) * sizeof(Int)));
		if (s_nearStart == nullptr)
			throw ERROR_OUT_OF_MEMORY;
		s_nearStartCapacity = cells + 1;
	}
	memset(s_nearStart, 0, (cells + 1) * sizeof(Int));

	// count the triggers of each cell into the slot after it, then sum to the start of each cell.
	for (Int pass = 0; pass < 2; ++pass)
	{
		for (pTrig = ThePolygonTriggerListPtr; pTrig; pTrig = pTrig->m_nextPolygonTrigger)
		{
			if (pTrig->m_numPoints == 0)
				continue;
			const IRegion2D &b = pTrig->m_bounds;
			if (b.lo.x > b.hi.x || b.lo.y > b.hi.y)
				continue;
			const Int cxLo = (Int)(((UnsignedInt)b.lo.x - (UnsignedInt)x0) >> shift);
			const Int cxHi = (Int)(((UnsignedInt)b.hi.x - (UnsignedInt)x0) >> shift);
			const Int cyLo = (Int)(((UnsignedInt)b.lo.y - (UnsignedInt)y0) >> shift);
			const Int cyHi = (Int)(((UnsignedInt)b.hi.y - (UnsignedInt)y0) >> shift);
			for (Int cy = cyLo; cy <= cyHi; ++cy)
			{
				for (Int cx = cxLo; cx <= cxHi; ++cx)
				{
					const Int cell = cy * cellsX + cx;
					if (pass == 0)
						++s_nearStart[cell + 1];
					else
						s_nearEntries[s_nearStart[cell]++] = pTrig;	// start[cell] runs to the end of the cell
				}
			}
		}
		if (pass == 0)
		{
			for (Int cell = 0; cell < cells; ++cell)
				s_nearStart[cell + 1] += s_nearStart[cell];
			const Int entries = s_nearStart[cells];
			if (s_nearEntryCapacity < entries)
			{
				free(s_nearEntries);
				s_nearEntries = static_cast<const PolygonTrigger**>(malloc(entries * sizeof(const PolygonTrigger*)));
				if (s_nearEntries == nullptr)
					throw ERROR_OUT_OF_MEMORY;
				s_nearEntryCapacity = entries;
			}
		}
	}
	// the filling moved the start of each cell to its end, which is the start of the next one.
	for (Int cell = cells; cell > 0; --cell)
		s_nearStart[cell] = s_nearStart[cell - 1];
	s_nearStart[0] = 0;

	s_nearX0 = x0;
	s_nearY0 = y0;
	s_nearWidth = width;
	s_nearHeight = height;
	s_nearShift = shift;
	s_nearCellsX = cellsX;
	s_nearCellsY = cellsY;
}

// ------------------------------------------------------------------------------------------------
const PolygonTrigger* const* PolygonTrigger::getTriggersNear(const ICoord3D &point, Int &count)
{
	if (s_nearGridStale)
		makeNearGrid();
	count = 0;
	if (s_nearCellsX == 0)
		return nullptr;
	// outside the union of all bounds, a point is outside of each; the differences wrap below zero.
	const UnsignedInt dx = (UnsignedInt)point.x - (UnsignedInt)s_nearX0;
	const UnsignedInt dy = (UnsignedInt)point.y - (UnsignedInt)s_nearY0;
	if (dx > s_nearWidth || dy > s_nearHeight)
		return nullptr;
	const Int cell = (Int)(dy >> s_nearShift) * s_nearCellsX + (Int)(dx >> s_nearShift);
	count = s_nearStart[cell + 1] - s_nearStart[cell];
	return s_nearEntries + s_nearStart[cell];
}

// ------------------------------------------------------------------------------------------------
const WaterHandle* PolygonTrigger::getWaterHandle()	const
{

	if( isWaterArea() )
		return &m_waterHandle;

	return nullptr;  // this polygon trigger is not a water area

}

Bool PolygonTrigger::isValid() const
{
	if (m_numPoints == 0) {
		return FALSE;
	}

	return TRUE;
}

// ------------------------------------------------------------------------------------------------
/** CRC */
// ------------------------------------------------------------------------------------------------
void PolygonTrigger::crc( Xfer *xfer )
{

}

// ------------------------------------------------------------------------------------------------
/** Xfer method
	* Version Info:
	* 1: Initial version */
// ------------------------------------------------------------------------------------------------
void PolygonTrigger::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

	// number of data points
	xfer->xferInt( &m_numPoints );

	// xfer all data points
	ICoord3D *point;
	for( Int i = 0; i < m_numPoints; ++i )
	{

		// get this point
		point = &m_points[ i ];

		// xfer point
		xfer->xferICoord3D( point );

	}

	// bounds
	xfer->xferIRegion2D( &m_bounds );

	// radius
	xfer->xferReal( &m_radius );

	// bounds need update
	xfer->xferBool( &m_boundsNeedsUpdate );

	if( xfer->getXferMode() == XFER_LOAD )
		s_nearGridStale = true;

}

// ------------------------------------------------------------------------------------------------
/** Load post process */
// ------------------------------------------------------------------------------------------------
void PolygonTrigger::loadPostProcess()
{

}
