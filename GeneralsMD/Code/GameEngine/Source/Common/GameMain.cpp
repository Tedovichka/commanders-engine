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

// GameMain.cpp
// The main entry point for the game
// Author: Michael S. Booth, April 2001

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/FramePacer.h"
#include "Common/GameEngine.h"
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/AuthoritativeServer.h"
#include "Common/ReplaySimulation.h"


/**
 * This is the entry point for the game system.
 */
Int GameMain()
{
	int exitcode = 0;
	// initialize the game engine using factory function
	TheFramePacer = new FramePacer();
	TheFramePacer->enableFramesPerSecondLimit(TRUE);
	TheGameEngine = CreateGameEngine();
	TheGameEngine->init();

	if (!TheGlobalData->m_simulateReplays.empty())
	{
		exitcode = ReplaySimulation::simulateReplays(TheGlobalData->m_simulateReplays, TheGlobalData->m_simulateReplayJobs);
	}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @feature tedovichka 31/10/2026 Run the authoritative game server instead of the game.
	// TheSuperHackers @feature tedovichka 02/11/2026 The host of the game servers of a node, which forks one for
	// each game. It is a server too, see AuthoritativeServer::requestHost.
	else if (AuthoritativeServer::isHostRequested())
	{
		exitcode = AuthoritativeServer::runHost();
	}
	else if (AuthoritativeServer::isRequested())
	{
		exitcode = AuthoritativeServer::run();
	}
	// TheSuperHackers @feature tedovichka 31/10/2026 Show a game of the authoritative server.
	else if (AuthoritativeClient::isRequested())
	{
		if (AuthoritativeClient::startGame())
			TheGameEngine->execute();
		else
			exitcode = 1;
	}
#endif
	else
	{
		// run it
		TheGameEngine->execute();
	}

	// since execute() returned, we are exiting the game
	delete TheFramePacer;
	TheFramePacer = nullptr;
	delete TheGameEngine;
	TheGameEngine = nullptr;

	return exitcode;
}

