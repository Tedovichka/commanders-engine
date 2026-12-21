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

// TheSuperHackers @feature tedovichka 21/12/2026 For the tests of saved games: what the logic does, line by line, while a test
// sets TheLogicTrace (the random numbers that it draws, the states that its machines enter, what its objects look at, the
// paths that it asks for). A loaded game and the game it was saved from write the same lines until they part.

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
typedef void (*LogicTrace)( const char *format, ... );
extern LogicTrace TheLogicTrace;
#define LOGIC_TRACE(args) do { if (TheLogicTrace != nullptr) TheLogicTrace args; } while (0)
#else
#define LOGIC_TRACE(args) ((void)0)
#endif
