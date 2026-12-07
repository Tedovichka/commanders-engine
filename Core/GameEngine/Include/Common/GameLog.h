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
// TheSuperHackers @feature tedovichka 02/11/2026
// The log of a run of the game of Commanders Online, which a release build writes too, so that a player
// can send what happened: Logs\game-<date>-<time>-pid<pid>.log in the user data folder of the game, the
// newest MAX_FILES of them kept. It tells the build and how the game was started, the system, every archive
// that the game loaded and the loose files of Data that override them, the library of Direct3D and the
// graphics adapter, each subsystem as it starts, the lobby and the matches, a line of statistics every
// minute, and how the game ended: a crash with its place, or the exit.
// Every line is written at once, so the log is complete up to a crash. Without open() it writes nothing,
// as on the game servers, which have logs of their own.
#pragma once

#include "Lib/BaseType.h"

class GameLog
{
public:
	enum { MAX_FILES = 20 };

	/// Opens a new log in folder\Logs, with the build, the command line and the system as its first lines.
	static void open(const char* userDataFolder);
	static Bool isOpen();
	static void close(Int exitCode);

	/// A line with the time since the start of the game.
	static void write(const char* format, ...);
	static void writeLine(const char* line);

	/// A file under Data that the game read from the disk rather than from an archive: such files override
	/// every archive, mods and the Community Patch included. Each file once, the first ones only.
	static void noteLooseFile(const char* path);

	/// A line of statistics once a minute: frames per second, the frame of the logic, objects and memory.
	static void update(UnsignedInt logicFrame, Int objectCount, Real framesPerSecond);

	/// The path of the open log, or an empty string.
	static const char* getPath();
};
