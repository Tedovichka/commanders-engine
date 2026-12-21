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

// TheSuperHackers @feature tedovichka 21/12/2026 The saved games of the authoritative server: the world of the logic in a
// file beside the game, from which a server plays the game on. A save game of the game holds the objects, the players, the
// teams, the scripts and the partition, but not what decides the order of the logic: the random numbers, the order of the
// update modules due in one frame, the orders of the lists of the partition and of the pathfinder, the groups of the units
// and the damage of weapons that comes later. A saved game of the server holds those too, and a load puts them back, so
// that the loaded game goes on as the game would have. The map is not in the file: the server loads it from the game
// options, which must be those of the saved game.

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include <cstdint>
#include <string>

namespace ServerSaves
{

/// What a saved game holds beside the world.
struct Header
{
	uint32_t logicFrame = 0;          ///< The logic frame at which the game goes on
	uint32_t elapsedServerFrames = 0; ///< The frames of the server since the game started, the clock of the match
	std::string gameOptions;          ///< The game options of the lobby that the game started with
	std::string settings;             ///< The settings of the server that change the logic, as key=value lines
	std::string server;               ///< What the server itself keeps beside the logic, its own bytes (the knowledge of the views)
};

/// Whether the world can be saved now: a game is on, and the logic is between two frames.
bool canSave(std::string& why);

/// Writes the game into path, through files beside it, so that a save that fails or stops halfway leaves the file before.
/// False with the reason on an error. bytes: the size of the file.
bool write(const std::string& path, const Header& header, std::string& error, uint64_t& bytes);

/// Whether a save keeps the cells, bridges and zones of the pathfinder as the game has them (about 0.4 MB more), instead of
/// the load building them from the objects, whose zones are not those of the game until it calculates them again. On by
/// default: a load is then exact.
void setSavePathMap(bool on);

/// The logic frame and the frames of the server of a save, from its first bytes, without loading it.
bool readFrames(const std::string& path, uint32_t& logicFrame, uint32_t& elapsedServerFrames);

/// Loads the game of path. The recorder has started the live game of the options of the save, without its new game, and
/// the logic is prepared for it (AuthoritativeServer.cpp). notes: what the load could not put back as it was.
bool load(const std::string& path, Header& header, std::string& error, std::string& notes);

}

#endif
