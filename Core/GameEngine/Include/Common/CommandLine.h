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

// CommandLine.h
// The command-line interface
// Author: Matthew D. Campbell, September 2001

#pragma once

// TheSuperHackers @build tedovichka 13/11/2026 findModFolder returns an AsciiString: the header has it of its own, for
// the files that include it without PreRTS.h first (the main of the Google tests, z_googletest).
#include "Common/AsciiString.h"

class CommandLine
{
public:

	// Parses startup flags and applies the process working directory.
	static void parseCommandLineForStartup();
	static void parseCommandLineForEngineInit();

	// Returns true if command-line parsing consumed the zero-based argument index.
	// The index excludes the executable name.
	static bool wasCommandLineArgumentParsed(int argIndex);

	// TheSuperHackers @feature tedovichka 04/11/2026 The folder that -mod names, found before the engine's parse (empty for
	// none), and the reading of its mod.ini (Hide = <path>), for BIGFileSystem::init.
	static AsciiString findModFolder();
	static void readModConfig(const AsciiString& modDir);
};
