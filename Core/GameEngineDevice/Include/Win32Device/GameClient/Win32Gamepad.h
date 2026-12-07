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

// TheSuperHackers @feature tedovichka 13/11/2026 The pad of the native engine (GameClient/Gamepad.h): XInput, which
// Proton has too, read once a frame while the window of the game is active, and the cursor of Windows moved where the
// pad puts its cursor.
#pragma once

#include "Lib/BaseType.h"

/// Reads the pad for the frame (Win32GameEngine::update): none while the window is not active.
void Win32Gamepad_poll( Bool active );

/// A point of the client area of the window of the game in the screen of the game, as Win32Mouse takes it.
void Win32Gamepad_clientToGame( Int *x, Int *y );
