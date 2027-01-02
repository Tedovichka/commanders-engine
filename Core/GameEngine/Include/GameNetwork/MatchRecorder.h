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

// TheSuperHackers @feature tedovichka 29/12/2026 The game server writes down how the match goes, for the score screen of the
// clients, whose own logic knows neither the money nor the orders of the other players (NetAuthority/MatchRecord.h).

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include "MatchRecord.h"

class Object;
class Player;
class SpecialPowerTemplate;

class MatchRecorder
{
public:
	/// Each logic frame, with the frame that decided the match, 0 before. Nothing is written after that frame.
	void update(UnsignedInt frame, UnsignedInt endFrame);
	void noteBuilt(const Player& player, const Object& object);
	void notePower(const Object& source, const SpecialPowerTemplate& power);

	const NetAuthority::MatchRecord& getRecord() const { return m_record; }

private:
	/// The player in the record, who comes into it here; nullptr for one that plays no side, like the civilians.
	NetAuthority::MatchRecordPlayer* find(const Player& player);
	void sample(UnsignedInt frame);
	void addEvent(UnsignedInt player, NetAuthority::MatchRecordEventType type, const char* thing, const char* power, Int rank);

	NetAuthority::MatchRecord m_record;
	std::map<Int, Int> m_rank;       ///< Of each player, as the last frame had it
	std::map<Int, bool> m_defeated;
	UnsignedInt m_thinned = 0;       ///< How many times every other sample went
};

#endif // RTS_HAS_AUTHORITATIVE_SERVER
