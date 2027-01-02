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


#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

#include "Common/ArchiveFileSystem.h"
#include "Common/ClientTrace.h"
#include "Common/CommandLine.h"
#include "Common/CRCDebug.h"
#include "Common/FileSystem.h"
#include "Common/GameRules.h"
#include "Common/INI.h"
#include "Common/LocalFileSystem.h"
#include "Common/version.h"
#include "Common/WorkingDirectory.h"
#include "GameClient/ClientInstance.h"
#include "GameClient/TerrainVisual.h" // for TERRAIN_LOD_MIN definition
#include "GameClient/GameText.h"
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/LobbyFrontend.h"
#include "GameNetwork/AuthoritativeServer.h"
#include "GameNetwork/NetworkDefs.h"




Bool TheDebugIgnoreSyncErrors = FALSE;
extern Int DX8Wrapper_PreserveFPU;

#ifdef DEBUG_CRC
Int TheCRCFirstFrameToLog = -1;
UnsignedInt TheCRCLastFrameToLog = 0xffffffff;
Bool g_keepCRCSaves = FALSE;
Bool g_saveDebugCRCPerFrame = FALSE;
AsciiString g_saveDebugCRCPerFrameDir;
Bool g_crcModuleDataFromLogic = FALSE;
Bool g_crcModuleDataFromClient = FALSE;
Bool g_verifyClientCRC = FALSE; // verify that GameLogic CRC doesn't change from client
Bool g_clientDeepCRC = FALSE;
Bool g_logObjectCRCs = FALSE;
#endif

#if defined(RTS_DEBUG)
extern Bool g_useStringFile;
#endif

// Retval is number of cmd-line args eaten
typedef Int (*FuncPtr)( char *args[], int num );

static const UnsignedByte F_NOCASE = 1; // Case-insensitive

struct CommandLineParam
{
	const char *name;
	FuncPtr func;
};

static void ConvertShortMapPathToLongMapPath(AsciiString &mapName)
{
	AsciiString path = mapName;
	AsciiString token;
	AsciiString actualpath;

	if (getFirstPathSeparator(path.str()) == nullptr)
	{
		DEBUG_CRASH(("Invalid map name %s", mapName.str()));
		return;
	}
	path.nextToken(&token, "\\/");
	while (!token.endsWithNoCase(".map") && (!token.isEmpty()))
	{
		actualpath.concat(token);
		actualpath.concat('\\');
		path.nextToken(&token, "\\/");
	}

	if (!token.endsWithNoCase(".map"))
	{
		DEBUG_CRASH(("Invalid map name %s", mapName.str()));
		return;
	}
	// remove the .map from the end.
	token.truncateBy(4);

	actualpath.concat(token);
	actualpath.concat('\\');
	actualpath.concat(token);
	actualpath.concat(".map");

	mapName = actualpath;
}

//=============================================================================
//=============================================================================
Int parseNoLogOrCrash(char *args[], int)
{
	DEBUG_CRASH(("-NoLogOrCrash not supported in this build"));
	return 1;
}

//=============================================================================
//=============================================================================
Int parseWin(char *args[], int)
{
	TheWritableGlobalData->m_windowed = true;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoMusic(char *args[], int)
{
	TheWritableGlobalData->m_musicOn = false;

	return 1;
}


//=============================================================================
//=============================================================================
Int parseNoVideo(char *args[], int)
{
	TheWritableGlobalData->m_videoOn = false;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseFPUPreserve(char *args[], int argc)
{
	if (argc > 1)
	{
		DX8Wrapper_PreserveFPU = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
//=============================================================================
Int parseUseWaveEditor(char *args[], int num)
{
	TheWritableGlobalData->m_usingWaterTrackEditor = TRUE;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseFullViewport(char *args[], int num)
{
	TheWritableGlobalData->m_viewportHeightScale = 1.0f;

	return 1;
}

#if defined(RTS_DEBUG)

//=============================================================================
//=============================================================================
Int parseUseCSF(char *args[], int)
{
	g_useStringFile = FALSE;
	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoInputDisable(char *args[], int)
{
	TheWritableGlobalData->m_disableScriptedInputDisabling = true;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoFade(char *args[], int)
{
	TheWritableGlobalData->m_disableCameraFade = true;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoMilCap(char *args[], int)
{
	TheWritableGlobalData->m_disableMilitaryCaption = true;

	return 1;
}
#endif // RTS_DEBUG

//=============================================================================
//=============================================================================
Int parseDebugCRCFromFrame(char *args[], int argc)
{
#ifdef DEBUG_CRC
	if (argc > 1)
	{
		TheCRCFirstFrameToLog = atoi(args[1]);
	}
#endif
	return 2;
}

//=============================================================================
//=============================================================================
Int parseDebugCRCUntilFrame(char *args[], int argc)
{
#ifdef DEBUG_CRC
	if (argc > 1)
	{
		TheCRCLastFrameToLog = atoi(args[1]);
	}
#endif
	return 2;
}

//=============================================================================
//=============================================================================
Int parseKeepCRCSave(char *args[], int argc)
{
#ifdef DEBUG_CRC
	g_keepCRCSaves = TRUE;
#endif
	return 1;
}

//=============================================================================
//=============================================================================
Int parseSaveDebugCRCPerFrame(char* args[], int argc)
{
#ifdef DEBUG_CRC
	if (argc > 1)
	{
		g_saveDebugCRCPerFrame = TRUE;
		g_saveDebugCRCPerFrameDir = args[1];
		if (TheCRCFirstFrameToLog == -1)
			TheCRCFirstFrameToLog = 0;
	}
#endif
	return 2;
}

//=============================================================================
//=============================================================================
Int parseCRCLogicModuleData(char *args[], int argc)
{
#ifdef DEBUG_CRC
	g_crcModuleDataFromLogic = TRUE;
#endif
	return 1;
}

//=============================================================================
//=============================================================================
Int parseCRCClientModuleData(char *args[], int argc)
{
#ifdef DEBUG_CRC
	g_crcModuleDataFromClient = TRUE;
#endif
	return 1;
}

//=============================================================================
//=============================================================================
Int parseClientDeepCRC(char *args[], int argc)
{
#ifdef DEBUG_CRC
	g_clientDeepCRC = TRUE;
#endif
	return 1;
}

//=============================================================================
//=============================================================================
Int parseVerifyClientCRC(char *args[], int argc)
{
#ifdef DEBUG_CRC
	g_verifyClientCRC = TRUE;
#endif
	return 1;
}

//=============================================================================
//=============================================================================
Int parseLogObjectCRCs(char *args[], int argc)
{
#ifdef DEBUG_CRC
	g_logObjectCRCs = TRUE;
#endif
	return 1;
}

//=============================================================================
//=============================================================================
Int parseNetCRCInterval(char *args[], int argc)
{
#if defined(DEBUG_CRC) && !RETAIL_COMPATIBLE_NETWORKING
	if (argc > 1)
	{
		NET_CRC_INTERVAL = atoi(args[1]);
	}
#endif
	return 2;
}

//=============================================================================
//=============================================================================
Int parseReplayCRCInterval(char *args[], int argc)
{
#ifdef DEBUG_CRC
	if (argc > 1)
	{
		REPLAY_CRC_INTERVAL = atoi(args[1]);
	}
#endif
	return 2;
}

//=============================================================================
//=============================================================================
Int parseNoDraw(char *args[], int argc)
{
#ifdef DEBUG_CRC
	TheWritableGlobalData->m_noDraw = TRUE;
#endif
	return 1;
}

#if defined(RTS_DEBUG)

//=============================================================================
//=============================================================================
Int parseLogToConsole(char *args[], int)
{
#ifdef ALLOW_DEBUG_UTILS
	DebugSetFlags(DebugGetFlags() | DEBUG_FLAG_LOG_TO_CONSOLE);
#endif
	return 1;
}

#endif // RTS_DEBUG

//=============================================================================
//=============================================================================
Int parseNoAudio(char *args[], int)
{
	TheWritableGlobalData->m_audioOn = false;
	TheWritableGlobalData->m_speechOn = false;
	TheWritableGlobalData->m_soundsOn = false;
	TheWritableGlobalData->m_musicOn = false;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoWin(char *args[], int)
{
	TheWritableGlobalData->m_windowed = false;

	return 1;
}

Int parseFullVersion(char *args[], int num)
{
	if (TheVersion && num > 1)
	{
		TheVersion->setShowFullVersion(atoi(args[1]) != 0);
	}
	return 1;
}

Int parseNoShadows(char *args[], int)
{
	TheWritableGlobalData->m_useShadowVolumes = false;
	TheWritableGlobalData->m_useShadowDecals = false;

	return 1;
}

Int parseMapName(char *args[], int num)
{
	if (num == 2)
	{
		TheWritableGlobalData->m_mapName.set( args[ 1 ] );
		ConvertShortMapPathToLongMapPath(TheWritableGlobalData->m_mapName);
	}
	return 1;
}

Int parseHeadless(char *args[], int num)
{
	TheWritableGlobalData->m_headless = TRUE;
	TheWritableGlobalData->m_playIntro = FALSE;
	TheWritableGlobalData->m_playSizzle = FALSE;

	// TheSuperHackers @fix bobtista 03/02/2026 Set DX8Wrapper_IsWindowed to false in headless
	// mode so that ignoringAsserts() works correctly throughout the entire process lifetime,
	// including during shutdown after TheGlobalData has been destroyed.
	extern bool DX8Wrapper_IsWindowed;
	DX8Wrapper_IsWindowed = false;

	return 1;
}

Int parseReplay(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_simulateReplays.push_back(args[1]);

		TheWritableGlobalData->m_playIntro = FALSE;
		TheWritableGlobalData->m_playSizzle = FALSE;
		TheWritableGlobalData->m_shellMapOn = FALSE;

		// Make replay playback possible while other clients (possible retail) are running
		rts::ClientInstance::setMultiInstance(TRUE);
		rts::ClientInstance::skipPrimaryInstance();

		return 2;
	}
	return 1;
}

Int parseJobs(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_simulateReplayJobs = atoi(args[1]);
		if (TheGlobalData->m_simulateReplayJobs < SIMULATE_REPLAYS_SEQUENTIAL || TheGlobalData->m_simulateReplayJobs == 0)
		{
			printf("Invalid number of jobs: %d\n", TheGlobalData->m_simulateReplayJobs);
			exit(1);
		}
		return 2;
	}
	return 1;
}

Int parseUseCwd(char *[], int)
{
	// -useCwd restores the startup working directory.
	rts::WorkingDirectory::setStartupWorkingDirectory();
	return 1;
}

Int parseSetCwd(char *args[], int num)
{
	// -setCwd <path> overrides the working directory.
	if (num > 1)
	{
		rts::WorkingDirectory::setCustomWorkingDirectory(args[1]);
		return 2;
	}
	return 1;
}

Int parseXRes(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_xResolution = atoi(args[1]);
		return 2;
	}
	return 1;
}

Int parseYRes(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_yResolution = atoi(args[1]);
		return 2;
	}
	return 1;
}

#if defined(RTS_DEBUG)
//=============================================================================
//=============================================================================
Int parseLatencyAverage(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_latencyAverage = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
//=============================================================================
Int parseLatencyAmplitude(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_latencyAmplitude = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
//=============================================================================
Int parseLatencyPeriod(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_latencyPeriod = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
//=============================================================================
Int parseLatencyNoise(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_latencyNoise = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
//=============================================================================
Int parsePacketLoss(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_packetLoss = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
//=============================================================================
Int parseLowDetail(char *args[], int num)
{
	TheWritableGlobalData->m_terrainLOD = TERRAIN_LOD_MIN;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoDynamicLOD(char *args[], int num)
{
	TheWritableGlobalData->m_enableDynamicLOD = FALSE;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseNoStaticLOD(char *args[], int num)
{
	TheWritableGlobalData->m_enableStaticLOD = FALSE;

	return 1;
}

//=============================================================================
//=============================================================================
Int parseFPSLimit(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_framesPerSecondLimit = atoi(args[1]);
	}
	return 2;
}

//=============================================================================
Int parseNoViewLimit(char *args[], int)
{
	TheWritableGlobalData->m_useCameraConstraints = FALSE;

	return 1;
}

Int parseWireframe(char *args[], int)
{
	TheWritableGlobalData->m_wireframe = TRUE;

	return 1;
}

Int parseShowCollision(char *args[], int)
{
	TheWritableGlobalData->m_showCollisionExtents = TRUE;

	return 1;
}

Int parseNoShowClientPhysics(char *args[], int)
{
	TheWritableGlobalData->m_showClientPhysics = FALSE;

	return 1;
}

Int parseShowTerrainNormals(char *args[], int)
{
	TheWritableGlobalData->m_showTerrainNormals = TRUE;

	return 1;
}

Int parseStateMachineDebug(char *args[], int)
{
	TheWritableGlobalData->m_stateMachineDebug = TRUE;

	return 1;
}

Int parseJabber(char *args[], int)
{
	TheWritableGlobalData->m_jabberOn = TRUE;

	return 1;
}

Int parseMunkee(char *args[], int)
{
	TheWritableGlobalData->m_munkeeOn = TRUE;

	return 1;
}
#endif // defined(RTS_DEBUG)

Int parseScriptDebug(char *args[], int)
{
	TheWritableGlobalData->m_scriptDebug = TRUE;
	TheWritableGlobalData->m_winCursors = TRUE;

	return 1;
}

Int parseParticleEdit(char *args[], int)
{
	TheWritableGlobalData->m_particleEdit = TRUE;
	TheWritableGlobalData->m_winCursors = TRUE;
	TheWritableGlobalData->m_windowed = TRUE;

	return 1;
}


Int parseBuildMapCache(char *args[], int)
{
	TheWritableGlobalData->m_buildMapCache = true;

	return 1;
}


#if defined(RTS_DEBUG) || defined(_ALLOW_DEBUG_CHEATS_IN_RELEASE)
Int parsePreload( char *args[], int num )
{
	TheWritableGlobalData->m_preloadAssets = TRUE;

	return 1;
}
#endif


#if defined(RTS_DEBUG)
Int parseDisplayDebug(char *args[], int)
{
	TheWritableGlobalData->m_displayDebug = TRUE;

	return 1;
}

Int parseFile(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_initialFile = args[1];
		ConvertShortMapPathToLongMapPath(TheWritableGlobalData->m_initialFile);
	}
	return 2;
}


Int parsePreloadEverything( char *args[], int num )
{
	TheWritableGlobalData->m_preloadAssets = TRUE;
	TheWritableGlobalData->m_preloadEverything = TRUE;

	return 1;
}

Int parseLogAssets( char *args[], int num )
{
	FILE *logfile=fopen("PreloadedAssets.txt","w");
	if (logfile)	//clear the file
		fclose(logfile);
	TheWritableGlobalData->m_preloadReport = TRUE;

	return 1;
}

/// begin stuff for VTUNE
Int parseVTune ( char *args[], int num )
{
	TheWritableGlobalData->m_vTune = TRUE;

	return 1;
}
/// end stuff for VTUNE

#endif // defined(RTS_DEBUG)

Int parseLoadSave(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_loadSaveGame = args[1];
		TheWritableGlobalData->m_shellMapOn = FALSE;
		TheWritableGlobalData->m_playIntro = FALSE;
		TheWritableGlobalData->m_playSizzle = FALSE;

		return 2;
	}
	return 1;
}

// TheSuperHackers @feature tedovichka 01/11/2026 The trace of what the client shows and plays, see
// ClientTrace.h.
Int parseClientTrace(char *args[], int num)
{
	if (num > 1)
	{
		ClientTrace::requestFile(args[1]);
		return 2;
	}
	return 1;
}

Int parseClientTraceFrames(char *args[], int num)
{
	if (num > 1)
	{
		ClientTrace::requestEndFrame(static_cast<UnsignedInt>(atoi(args[1])));
		return 2;
	}
	return 1;
}

Int parseClientTraceSlot(char *args[], int num)
{
	if (num > 1)
	{
		ClientTrace::requestLocalSlot(atoi(args[1]));
		return 2;
	}
	return 1;
}

Int parseClientTracePlay(char *args[], int num)
{
	ClientTrace::requestPlay();
	return 1;
}

Int parseClientTraceActions(char *args[], int num)
{
	if (num > 1)
	{
		ClientTrace::requestActions(args[1]);
		return 2;
	}
	return 1;
}

Int parseClientTraceServerRules(char *args[], int num)
{
	ClientTrace::requestServerRules();
	return 1;
}

Int parseClientTraceFollow(char *args[], int num)
{
	if (num > 1)
	{
		ClientTrace::requestFollow(args[1]);
		return 2;
	}
	return 1;
}

Int parseLoadReplay(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_loadReplayGame = args[1];
		TheWritableGlobalData->m_shellMapOn = FALSE;
		TheWritableGlobalData->m_playIntro = FALSE;
		TheWritableGlobalData->m_playSizzle = FALSE;

		return 2;
	}
	return 1;
}

//=============================================================================
//=============================================================================

Int parseNoFX(char *args[], int)
{
	TheWritableGlobalData->m_useFX = FALSE;

	return 1;
}

#if defined(RTS_DEBUG) && ENABLE_CONFIGURABLE_SHROUD
Int parseNoShroud(char *args[], int)
{
	TheWritableGlobalData->m_shroudOn = FALSE;

	return 1;
}
#endif

Int parseForceBenchmark(char *args[], int)
{
	TheWritableGlobalData->m_forceBenchmark = TRUE;

	return 1;
}

Int parseNoMoveCamera(char *args[], int)
{
	TheWritableGlobalData->m_disableCameraMovement = true;

	return 1;
}

#if defined(RTS_DEBUG)
Int parseNoCinematic(char *args[], int)
{
	TheWritableGlobalData->m_disableCameraMovement = true;
	TheWritableGlobalData->m_disableMilitaryCaption = true;
	TheWritableGlobalData->m_disableCameraFade = true;
	TheWritableGlobalData->m_disableScriptedInputDisabling = true;

	return 1;
}
#endif

Int parseSync(char *args[], int)
{
	TheDebugIgnoreSyncErrors = true;

	return 1;
}

Int parseNoShellMap(char *args[], int)
{
	TheWritableGlobalData->m_shellMapOn = FALSE;

	return 1;
}

Int parseNoShaders(char *args[], int)
{
	TheWritableGlobalData->m_chipSetType = 1;	//force to a voodoo card which uses least amount of features.

	return 1;
}

Int parseNoLogo(char *args[], int)
{
	TheWritableGlobalData->m_playIntro = FALSE;
	TheWritableGlobalData->m_playSizzle = FALSE;

	return 1;
}

Int parseShellMap(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_shellMapName = args[1];
	}
	return 2;
}

Int parseNoWindowAnimation(char *args[], int num)
{
	TheWritableGlobalData->m_animateWindows = FALSE;

	return 1;
}

Int parseWinCursors(char *args[], int num)
{
	TheWritableGlobalData->m_winCursors = TRUE;

	return 1;
}

Int parseQuickStart( char *args[], int num )
{
	parseNoLogo( args, num );
	parseNoShellMap( args, num );
	parseNoWindowAnimation( args, num );
	return 1;
}

Int parseConstantDebug( char *args[], int num )
{
	TheWritableGlobalData->m_constantDebugUpdate = TRUE;

	return 1;
}

#if defined(RTS_DEBUG)
Int parseExtraLogging( char *args[], int num )
{
	TheWritableGlobalData->m_extraLogging = TRUE;

	return 1;
}
#endif

//-allAdvice feature
/*
Int parseAllAdvice( char *args[], int num )
{
	TheWritableGlobalData->m_allAdvice = TRUE;

	return 1;
}
*/

Int parseShowTeamDot( char *args[], int num )
{
	TheWritableGlobalData->m_showTeamDot = TRUE;

	return 1;
}


#if defined(RTS_DEBUG)
Int parseSelectAll( char *args[], int num )
{
	TheWritableGlobalData->m_allowUnselectableSelection = TRUE;

	return 1;
}
#endif


Int parseSeed(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_fixedSeed = atoi(args[1]);
	}
	return 2;
}

Int parseIncrAGPBuf(char *args[], int num)
{
	TheWritableGlobalData->m_incrementalAGPBuf = TRUE;

	return 1;
}

Int parseNetMinPlayers(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_netMinPlayers = atoi(args[1]);
	}
	return 2;
}

Int parsePlayStats(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_playStats  = atoi(args[1]);
	}
	return 2;
}

Int parseDemoLoadScreen(char *args[], int num)
{
	TheWritableGlobalData->m_loadScreenDemo = TRUE;

	return 1;
}

#if defined(RTS_DEBUG)
Int parseSaveStats(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_saveStats = TRUE;
		TheWritableGlobalData->m_baseStatsDir = args[1];
	}
	return 2;
}
#endif

#if defined(RTS_DEBUG)
Int parseSaveAllStats(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_saveStats = TRUE;
		TheWritableGlobalData->m_baseStatsDir = args[1];
		TheWritableGlobalData->m_saveAllStats = TRUE;
	}
	return 2;
}
#endif

#if defined(RTS_DEBUG)
Int parseLocalMOTD(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_useLocalMOTD = TRUE;
		TheWritableGlobalData->m_MOTDPath = args[1];
	}
	return 2;
}
#endif

#if defined(RTS_DEBUG)
Int parseCameraDebug(char *args[], int num)
{
	TheWritableGlobalData->m_debugCamera = TRUE;

	return 1;
}
#endif

#if defined(RTS_DEBUG)
Int parseBenchmark(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_benchmarkTimer = atoi(args[1]);
		TheWritableGlobalData->m_playStats  = atoi(args[1]);
	}
	return 2;
}
#endif

#if defined(RTS_DEBUG)
#ifdef DUMP_PERF_STATS
Int parseStats(char *args[], int num)
{
	if (num > 1)
	{
		TheWritableGlobalData->m_dumpStatsAtInterval = TRUE;
		TheWritableGlobalData->m_statsInterval  = atoi(args[1]);
	}
	return 2;
}
#endif
#endif

#ifdef DEBUG_CRASHING
Int parseIgnoreAsserts(char *args[], int num)
{
	if (num > 0)
	{
		TheWritableGlobalData->m_debugIgnoreAsserts = true;
	}
	return 1;
}
#endif

#ifdef DEBUG_STACKTRACE
Int parseIgnoreStackTrace(char *args[], int num)
{
	if (num > 0)
	{
		TheWritableGlobalData->m_debugIgnoreStackTrace = true;
	}
	return 1;
}
#endif

Int parseNoFPSLimit(char *args[], int num)
{
	TheWritableGlobalData->m_useFpsLimit = false;
	TheWritableGlobalData->m_framesPerSecondLimit = 30000;

	return 1;
}

Int parseDumpAssetUsage(char *args[], int num)
{
	TheWritableGlobalData->m_dumpAssetUsage = true;

	return 1;
}

Int parseJumpToFrame(char *args[], int num)
{
	if (num > 1)
	{
		parseNoFPSLimit(args, num);
		TheWritableGlobalData->m_noDraw = atoi(args[1]);
		return 2;
	}
	return 1;
}

Int parseUpdateImages(char *args[], int num)
{
	TheWritableGlobalData->m_shouldUpdateTGAToDDS = TRUE;

	return 1;
}

// TheSuperHackers @feature tedovichka 04/11/2026 How the engine runs a mod: mod.ini in the mod's folder beside its archives,
// written by the lobby's tools/mods/build-mod.sh, never part of the mod's data. Lines "Key = Value", "; comment" lines.
// Hide = <a path under the game folder>, any number of them: the loose files there are absent for the game, so that the
// mod's archives give them (Data/Scripts of a Steam install for Contra), as its game servers see the folder. An archive of
// the game folder named so (INIZH.big) is not loaded either, and the mod's archives then load with the game's, before
// GameData.ini is read: C&C World War II replaces the game's archives, as GenLauncher does in the game folder. Other keys
// are for later versions.
// TheSuperHackers @feature tedovichka 22/12/2026 Two keys for a mod that is the data of another game (C&C Generals):
// Edits = <a file in the mod folder>: edits of the INI files, applied as the engine reads them (INIEdits.h); the mod ships
// them rather than the files. Loose = <path> from <path>: the loose files under the first path of the game folder are read
// from under the second, which may start with <Generals>, the folder of Generals whose archives the engine loads
// (ZH_Generals on Steam): the AI scripts of Generals in Data/Scripts. Rules = Generals: the rules of retail Generals where
// the code of Zero Hour does otherwise (GameRules.h), for the mod of Generals' own data. TheSuperHackers @feature tedovichka
// 23/12/2026 HideInArchive = <archive> <path>: the files under the path of the archives of that name are absent
// (FileSystem::hideInArchives); Over = <path> [<files>]: an archive of the game folders put over the others, or only its
// files that match (putArchiveOver). TheSuperHackers @feature tedovichka 29/12/2026 Patch = <INI file of the game> <file> and
// Add = <INI file of the game> <file>: a file of the mod read after the game's, whose blocks edit those of the game or are
// new (INI::addAfter): a mod that ships its changes rather than whole files of the game. Strings = <file>: a string file whose
// labels go over the game's (GameTextInterface::addStrings). Rule = <name>: a single rule that the mod's own engine has
// (GameRules.h).
Bool GameRules::s_generals = FALSE;
UnsignedInt GameRules::s_rules = 0;

Bool GameRules::turnOn(const char* name)
{
	static const char* const names[] =
	{
		"BuildOnExploredGround",
		"MoneySounds",
		"ExtraOrders",
		"BattleRules",
		"BlockedSight",
		"HighGroundRange",
		"RevealAttackers",
		"OrdersInFog",
		"GuardInSight",
		"Factories",
		"BuildersKeepJobs",
		"SupplyLines",
		"RallyOrders",
		"NeutralBuildingsMend",
		"SalvageForAll",
		"UnitMotion",
		"ShotFlight",
		"BodiesKeepMomentum",
		"CapturesShow",
		"ShowsMore",
		"MobFormation",
		"HazardCleaners",
	};
	static_assert(ARRAY_SIZE(names) == RULE_COUNT, "a name for each rule");
	for (Int i = 0; i < RULE_COUNT; ++i)
	{
		if (stricmp(name, names[i]) == 0)
		{
			s_rules |= 1u << i;
			return TRUE;
		}
	}
	return FALSE;
}

static void applyModConfig(const std::string& text, const AsciiString& modDir)
{
	size_t start = 0;
	while (start < text.size())
	{
		size_t end = text.find('\n', start);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(start, end - start);
		start = end + 1;
		const size_t first = line.find_first_not_of(" \t\r");
		if (first == std::string::npos || line[first] == ';' || line[first] == '#')
			continue;
		const size_t equals = line.find('=');
		if (equals == std::string::npos)
			continue;
		auto trimmed = [](std::string part) {
			const size_t from = part.find_first_not_of(" \t\r");
			const size_t to = part.find_last_not_of(" \t\r");
			return from == std::string::npos ? std::string() : part.substr(from, to - from + 1);
		};
		const std::string key = trimmed(line.substr(0, equals));
		const std::string value = trimmed(line.substr(equals + 1));
		if (stricmp(key.c_str(), "Hide") == 0 && !value.empty())
		{
			FileSystem::hideLoose(value.c_str());
			DEBUG_LOG(("The mod hides the loose files of '%s'.", value.c_str()));
		}
		else if (stricmp(key.c_str(), "Edits") == 0 && !value.empty())
		{
			// The command line may be read more than once: each file of edits is added once.
			static std::vector<std::string> added;
			AsciiString path = modDir;
			path.concat(value.c_str());
			if (std::find(added.begin(), added.end(), std::string(path.str())) != added.end())
				continue;
			added.push_back(path.str());
			File* file = TheLocalFileSystem->openFile(path.str(), File::READ | File::BINARY);
			if (file == nullptr)
			{
				printf("mod.ini: the edits '%s' are not there\n", path.str());
				if (INI::isChecking())
					INI::reportCheckOther("MISSING-FILE", "%s (Edits of mod.ini)", path.str());
				continue;
			}
			const Int size = file->size();
			std::string edits(size > 0 ? size : 0, '\0');
			if (size > 0 && file->read(&edits[0], size) != size)
				edits.clear();
			file->close();
			INI::addEdits(value.c_str(), edits.data(), edits.size());
		}
		else if ((stricmp(key.c_str(), "Patch") == 0 || stricmp(key.c_str(), "Add") == 0) && !value.empty())
		{
			const size_t space = value.find_first_of(" \t");
			if (space != std::string::npos)
				INI::addAfter(value.substr(0, space).c_str(), trimmed(value.substr(space + 1)).c_str(),
					stricmp(key.c_str(), "Patch") == 0 ? INI_LOAD_MULTIFILE : INI_LOAD_OVERWRITE);
			else
				printf("mod.ini: '%s = %s' wants <file of the game> <file>\n", key.c_str(), value.c_str());
		}
		else if (stricmp(key.c_str(), "Strings") == 0 && !value.empty())
		{
			GameTextInterface::addStrings(value.c_str());
		}
		else if (stricmp(key.c_str(), "HideInArchive") == 0 && !value.empty())
		{
			const size_t space = value.find_first_of(" \t");
			if (space != std::string::npos)
				FileSystem::hideInArchives(value.substr(0, space).c_str(), trimmed(value.substr(space + 1)).c_str());
			else
				printf("mod.ini: 'HideInArchive = %s' wants <archive> <path>\n", value.c_str());
		}
		else if (stricmp(key.c_str(), "Over") == 0 && !value.empty())
		{
			// Over = <archive> [<path>]: the archive, or only its files under the path.
			const size_t space = value.find_first_of(" \t");
			if (space == std::string::npos)
				FileSystem::putArchiveOver(value.c_str(), nullptr);
			else
				FileSystem::putArchiveOver(value.substr(0, space).c_str(), trimmed(value.substr(space + 1)).c_str());
		}
		else if (stricmp(key.c_str(), "Rules") == 0 && !value.empty())
		{
			if (stricmp(value.c_str(), "Generals") == 0)
				GameRules::setGenerals(TRUE);
			else
				printf("mod.ini: 'Rules = %s' is not known here\n", value.c_str());
		}
		else if (stricmp(key.c_str(), "Rule") == 0 && !value.empty())
		{
			if (!GameRules::turnOn(value.c_str()))
				printf("mod.ini: 'Rule = %s' is not known here\n", value.c_str());
		}
		else if (stricmp(key.c_str(), "Loose") == 0 && !value.empty())
		{
			const size_t from = value.find(" from ");
			if (from != std::string::npos)
				FileSystem::aliasLoose(trimmed(value.substr(0, from)).c_str(), trimmed(value.substr(from + 6)).c_str());
			else
				printf("mod.ini: 'Loose = %s' wants <path> from <path>\n", value.c_str());
		}
		else
			DEBUG_LOG(("mod.ini: '%s' is not known here.", key.c_str()));
	}
}

void CommandLine::readModConfig(const AsciiString& modDir)
{
	AsciiString path = modDir;
	path.concat("mod.ini");
	File* file = TheLocalFileSystem->openFile(path.str(), File::READ | File::BINARY);
	if (file == nullptr)
		return;
	const Int size = file->size();
	std::string text(size > 0 ? size : 0, '\0');
	if (size > 0 && file->read(&text[0], size) != size)
		text.clear();
	file->close();
	applyModConfig(text, modDir);
}

// The folder that -mod names: a full path as it is, any other under the user data folder.
static AsciiString modPathOf(const char* arg)
{
	AsciiString modPath = arg;
	if (!(strchr(modPath.str(), ':') || modPath.startsWith("/") || modPath.startsWith("\\")))
		modPath.format("%s%s", TheGlobalData->getPath_UserData().str(), arg);
	return modPath;
}

// TheSuperHackers @feature tedovichka 04/11/2026 The folder of -mod before the command line is parsed for the engine, which
// happens after the archives of the game and GameData.ini load: BIGFileSystem::init reads its mod.ini first, so that the
// archives the mod hides are not loaded and the mod's load with the game's. It marks nothing as parsed: parseMod still
// takes -mod at the engine's init. Empty for no -mod, or a -mod that is a file or no folder.
AsciiString CommandLine::findModFolder()
{
	for (int arg = 1; arg + 1 < __argc; ++arg)
	{
		if (stricmp(__argv[arg], "-mod") != 0)
			continue;
		AsciiString modPath = modPathOf(__argv[arg + 1]);
		struct _stat statBuf;
		if (_stat(modPath.str(), &statBuf) != 0 || !(statBuf.st_mode & _S_IFDIR))
			return AsciiString::TheEmptyString;
		if (!modPath.endsWith("\\") && !modPath.endsWith("/"))
			modPath.concat('\\');
		return modPath;
	}
	return AsciiString::TheEmptyString;
}

Int parseMod(char *args[], Int num)
{
	if (num > 1)
	{
		AsciiString modPath = modPathOf(args[1]);
		DEBUG_LOG(("Looking for mod '%s'", modPath.str()));

		if (!TheLocalFileSystem->doesFileExist(modPath.str()))
		{
			DEBUG_LOG(("Mod does not exist."));
			return 2; // no such file/dir.
		}

		// now check for dir-ness
		struct _stat statBuf;
		if (_stat(modPath.str(), &statBuf) != 0)
		{
			DEBUG_LOG(("Could not _stat() mod."));
			return 2; // could not stat the file/dir.
		}

		if (statBuf.st_mode & _S_IFDIR)
		{
			if (!modPath.endsWith("\\") && !modPath.endsWith("/"))
				modPath.concat('\\');
			DEBUG_LOG(("Mod dir is '%s'.", modPath.str()));
			TheWritableGlobalData->m_modDir = modPath;
			CommandLine::readModConfig(modPath);
		}
		else
		{
			DEBUG_LOG(("Mod file is '%s'.", modPath.str()));
			TheWritableGlobalData->m_modBIG = modPath;
		}

		return 2;
	}
	return 1;
}

#ifdef DEBUG_LOGGING
Int parseSetDebugLevel(char *args[], int num)
{
	if (num > 1)
	{
		AsciiString val = args[1];
		for (Int i=0; i<DEBUG_LEVEL_MAX; ++i)
		{
			if (val == TheDebugLevels[i])
			{
				DebugLevelMask |= 1<<i;
				break;
			}
		}
	}
	return 2;
}

Int parseClearDebugLevel(char *args[], int num)
{
	if (num > 1)
	{
		AsciiString val = args[1];
		for (Int i=0; i<DEBUG_LEVEL_MAX; ++i)
		{
			if (val == TheDebugLevels[i])
			{
				DebugLevelMask &= ~(1<<i);
				break;
			}
		}
	}
	return 2;
}
#endif

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
// TheSuperHackers @feature tedovichka 02/11/2026 The host of the game servers of a node: it loads the game
// once and starts each game in a fork of itself, see AuthoritativeServer::runHost.
Int parseAuthoritativeServerHost(char *args[], int num)
{
	if (num > 1)
	{
		AuthoritativeServer::requestHost(args[1]);

		// As a server: it never shows anything.
		parseHeadless(args, 1);
		TheWritableGlobalData->m_shellMapOn = FALSE;
		rts::ClientInstance::setMultiInstance(TRUE);
		rts::ClientInstance::skipPrimaryInstance();

		return 2;
	}
	return 1;
}

Int parseAuthoritativeServer(char *args[], int num)
{
	if (num > 1)
	{
		AuthoritativeServer::request(args[1]);

		// The server never shows anything.
		parseHeadless(args, 1);
		TheWritableGlobalData->m_shellMapOn = FALSE;

		// Allow a server next to a running game, like replay simulation does.
		rts::ClientInstance::setMultiInstance(TRUE);
		rts::ClientInstance::skipPrimaryInstance();

		return 2;
	}
	return 1;
}

Int parseAuthoritativeClient(char *args[], int num)
{
	if (num > 1)
	{
		AuthoritativeClient::request(args[1]);

		// The client goes straight into the game of the server.
		TheWritableGlobalData->m_shellMapOn = FALSE;
		TheWritableGlobalData->m_playIntro = FALSE;
		TheWritableGlobalData->m_playSizzle = FALSE;

		// Allow several clients on one machine, for testing.
		rts::ClientInstance::setMultiInstance(TRUE);
		rts::ClientInstance::skipPrimaryInstance();

		return 2;
	}
	return 1;
}

#if !RTS_LINUX_SERVER
Int parseLobbyFrontend(char *args[], int num)
{
	if (num > 1)
	{
		LobbyFrontend::request(args[1]);

		// The lobby takes the place of the main menu and shows at once, like the client goes
		// straight into its game.
		TheWritableGlobalData->m_shellMapOn = FALSE;
		TheWritableGlobalData->m_playIntro = FALSE;
		TheWritableGlobalData->m_playSizzle = FALSE;

		// Allow several clients on one machine, for testing.
		rts::ClientInstance::setMultiInstance(TRUE);
		rts::ClientInstance::skipPrimaryInstance();

		return 2;
	}
	return 1;
}

// TheSuperHackers @feature tedovichka 03/11/2026 The native client: the lobby is the window of the shell, see
// LobbyFrontend.h. With -lobbyFrontend <port>.
Int parseLobbyShell(char *args[], int num)
{
	LobbyFrontend::requestShell();
	return 1;
}

// TheSuperHackers @feature tedovichka 04/11/2026 -parentWindow <HWND> or x11: the game's window lives in the shell's, see
// LobbyFrontend.h.
Int parseParentWindow(char *args[], int num)
{
	if (num > 1)
	{
		LobbyFrontend::requestParentWindow(args[1]);
		return 2;
	}
	return 1;
}

// -userDataDir <folder>: read by GlobalData::buildOwnUserDataPath, before the command line is parsed; skipped here.
Int parseUserDataDir(char *args[], int num)
{
	return num > 1 ? 2 : 1;
}
#endif
#endif

// Initial Params are parsed before Windows Creation.
// Note that except for TheGlobalData, no other global objects exist yet when these are parsed.
// TheSuperHackers @feature tedovichka 03/11/2026 Applied before the global data, see applyLogicFramesPerSecond.
Int parseLogicFramesPerSecond(char *args[], int num)
{
	return num > 1 ? 2 : 1;
}

// TheSuperHackers @feature tedovichka 22/12/2026 The check of the data, see INI::isChecking.
Int parseCheckINI(char *args[], int num)
{
	INI::setChecking(TRUE);
	return 1;
}

static CommandLineParam paramsForStartup[] =
{
	{ "-logicFramesPerSecond", parseLogicFramesPerSecond },

	// TheSuperHackers @feature tedovichka 22/12/2026
	// Check the data: every error of the INI files on the console with its file, line and reason, the load going on
	// past each, and the end of the process once the engine has started, with the counts. See INI::isChecking.
	{ "-checkINI", parseCheckINI },

	{ "-win", parseWin },
	{ "-fullscreen", parseNoWin },

	// TheSuperHackers @feature helmutbuhler 11/04/2025
	// This runs the game without a window, graphics, input and audio. You can combine this with -replay
	{ "-headless", parseHeadless },

	// TheSuperHackers @feature helmutbuhler 13/04/2025
	// Play back a replay. Pass the filename including .rep afterwards.
	// You can pass this multiple times to play back multiple replays.
	// You can also include wildcards. The file must be in the replay folder or in a subfolder.
	{ "-replay", parseReplay },

	// TheSuperHackers @feature helmutbuhler 23/05/2025
	// Simulate each replay in a separate process and use 1..N processes at the same time.
	// (If you have 4 cores, call it with -jobs 4)
	// If you do not call this, all replays will be simulated in sequence in the same process.
	{ "-jobs", parseJobs },

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// TheSuperHackers @feature tedovichka 31/10/2026
	// Run the authoritative game server with the given config file instead of the game. See AuthoritativeServer.h.
	{ "-authoritativeServer", parseAuthoritativeServer },
	{ "-authoritativeServerHost", parseAuthoritativeServerHost },

	// TheSuperHackers @feature tedovichka 31/10/2026
	// Join a game of the authoritative server with the given config file. See AuthoritativeClient.h.
	{ "-authoritativeClient", parseAuthoritativeClient },

#if !RTS_LINUX_SERVER
	// TheSuperHackers @feature tedovichka 01/11/2026
	// Show the lobby of the authoritative server, which listens on the given local port. See LobbyFrontend.h.
	{ "-lobbyFrontend", parseLobbyFrontend },
	{ "-lobbyShell", parseLobbyShell },
	{ "-parentWindow", parseParentWindow },
	{ "-userDataDir", parseUserDataDir },
#endif
#endif

	// TheSuperHackers @feature CryoTheRenegade 14/08/2026
	// Use the current working directory as provided by the OS, or an explicit path.
	// The last successful selection wins; otherwise use the executable directory.
	{ "-setCwd", parseSetCwd },
	{ "-useCwd", parseUseCwd },
};

// These Params are parsed during Engine Init before INI data is loaded
static CommandLineParam paramsForEngineInit[] =
{
	{ "-nologo", parseNoLogo }, // TheSuperHackers @tweak Is now available in Release builds.
	{ "-noshellmap", parseNoShellMap },
	{ "-noShellAnim", parseNoWindowAnimation }, // TheSuperHackers @tweak Is now available in Release builds.
	{ "-xres", parseXRes },
	{ "-yres", parseYRes },
	{ "-fullVersion", parseFullVersion },
	{ "-particleEdit", parseParticleEdit },
	{ "-scriptDebug", parseScriptDebug },
	{ "-playStats", parsePlayStats },
	{ "-mod", parseMod },
	{ "-noshaders", parseNoShaders },
	{ "-quickstart", parseQuickStart },
	{ "-useWaveEditor", parseUseWaveEditor },

	// TheSuperHackers @feature bobtista 22/07/2026 Load a save game file from the command line.
	{ "-loadsave", parseLoadSave },

	// TheSuperHackers @feature bobtista 08/08/2026 Play a replay file from the command line.
	{ "-loadreplay", parseLoadReplay },
	{ "-clientTrace", parseClientTrace },
	{ "-clientTraceFrames", parseClientTraceFrames },
	{ "-clientTraceSlot", parseClientTraceSlot },
	{ "-clientTracePlay", parseClientTracePlay },
	{ "-clientTraceFollow", parseClientTraceFollow },
	{ "-clientTraceServerRules", parseClientTraceServerRules },
	{ "-clientTraceActions", parseClientTraceActions },

	// TheSuperHackers @feature xezon 03/08/2025 Force full viewport for 'Control Bar Pro' Addons like GenTool did it.
	{ "-forcefullviewport", parseFullViewport },

#if defined(RTS_DEBUG)
	{ "-noaudio", parseNoAudio },
	{ "-map", parseMapName },
	{ "-nomusic", parseNoMusic },
	{ "-novideo", parseNoVideo },
	{ "-noLogOrCrash", parseNoLogOrCrash },
	{ "-FPUPreserve", parseFPUPreserve },
	{ "-benchmark", parseBenchmark },
#ifdef DUMP_PERF_STATS
	{ "-stats", parseStats },
#endif
	{ "-saveStats", parseSaveStats },
	{ "-localMOTD", parseLocalMOTD },
	{ "-UseCSF", parseUseCSF },
	{ "-NoInputDisable", parseNoInputDisable },
#endif
#ifdef DEBUG_CRC
	// TheSuperHackers @info helmutbuhler 04/09/2025
	// The following arguments are useful for CRC debugging.
	// Note that you need to have a debug or internal configuration build in order to use this.
	// Release configuration also works if RELEASE_DEBUG_LOGGING is defined in Debug.h
	// Also note that all players need to play in the same configuration, otherwise mismatch will
	// occur almost immediately.
	// Try this if you want to play the game and have useful debug information in case mismatch occurs:
	// -ignoreAsserts -DebugCRCFromFrame 0 -VerifyClientCRC -LogObjectCRCs -NetCRCInterval 1
	// After mismatch occurs, you can examine the logfile and also reproduce the crc from the replay with this (and diff that with the log):
	// -ignoreAsserts -DebugCRCFromFrame xxx -LogObjectCRCs -SaveDebugCRCPerFrame crc

	// After which frame to log crc logging. Call with 0 to log all frames and with -1 to log none (default).
	{ "-DebugCRCFromFrame", parseDebugCRCFromFrame },

	// Last frame to log
	{ "-DebugCRCUntilFrame", parseDebugCRCUntilFrame },

	// Save data involving CRC calculation to a binary file. (This isn't that useful.)
	{ "-KeepCRCSaves", parseKeepCRCSave },

	// TheSuperHackers @feature helmutbuhler 04/09/2025
	// Store CRC Debug Logging into a separate file for each frame.
	// Pass the foldername after this where those files are to be stored.
	// This is useful for replay analysis.
	// Note that the passed folder is deleted if it already exists for every started game.
	{ "-SaveDebugCRCPerFrame", parseSaveDebugCRCPerFrame },

	{ "-CRCLogicModuleData", parseCRCLogicModuleData },
	{ "-CRCClientModuleData", parseCRCClientModuleData },

	// Verify that Game Logic CRC doesn't change during client update.
	// Client update is only for visuals and not supposed to change the crc.
	// (This is implemented using CRCVerification class in GameEngine::update)
	{ "-VerifyClientCRC", parseVerifyClientCRC },

	// Write out binary crc data pre and post client update to "clientPre.crc" and "clientPost.crc"
	{ "-ClientDeepCRC", parseClientDeepCRC },

	// Log CRC of Objects and Weapons (See Object::crc and Weapon::crc)
	{ "-LogObjectCRCs", parseLogObjectCRCs },

	// Number of frames between each CRC check between all players in multiplayer games
	// (if not all crcs are equal, mismatch occurs).
	{ "-NetCRCInterval", parseNetCRCInterval },

	// Number of frames between each CRC that is written to replay files in singleplayer games.
	{ "-ReplayCRCInterval", parseReplayCRCInterval },
#endif
#if defined(RTS_DEBUG)
	{ "-saveAllStats", parseSaveAllStats },
	{ "-noDraw", parseNoDraw },
	{ "-nomilcap", parseNoMilCap },
	{ "-nofade", parseNoFade },
	{ "-nomovecamera", parseNoMoveCamera },
	{ "-nocinematic", parseNoCinematic },
	{ "-packetloss", parsePacketLoss },
	{ "-latAvg", parseLatencyAverage },
	{ "-latAmp", parseLatencyAmplitude },
	{ "-latPeriod", parseLatencyPeriod },
	{ "-latNoise", parseLatencyNoise },
	{ "-noViewLimit", parseNoViewLimit },
	{ "-lowDetail", parseLowDetail },
	{ "-noDynamicLOD", parseNoDynamicLOD },
	{ "-noStaticLOD", parseNoStaticLOD },
	{ "-fps", parseFPSLimit },
	{ "-wireframe", parseWireframe },
	{ "-showCollision", parseShowCollision },
	{ "-noShowClientPhysics", parseNoShowClientPhysics },
	{ "-showTerrainNormals", parseShowTerrainNormals },
	{ "-stateMachineDebug", parseStateMachineDebug },
	{ "-jabber", parseJabber },
	{ "-munkee", parseMunkee },
	{ "-displayDebug", parseDisplayDebug },
	{ "-file", parseFile },

//	{ "-preload", parsePreload },

	{ "-preloadEverything", parsePreloadEverything },
	{ "-logAssets", parseLogAssets },
	{ "-netMinPlayers", parseNetMinPlayers },
	{ "-DemoLoadScreen", parseDemoLoadScreen },
	{ "-cameraDebug", parseCameraDebug },
	{ "-logToCon", parseLogToConsole },
	{ "-vTune", parseVTune },
	{ "-selectTheUnselectable", parseSelectAll },
#if ENABLE_CONFIGURABLE_SHROUD
	{ "-noshroud", parseNoShroud },
#endif
	{ "-forceBenchmark", parseForceBenchmark },
	{ "-buildmapcache", parseBuildMapCache },
	{ "-noshadowvolumes", parseNoShadows },
	{ "-nofx", parseNoFX },
	{ "-ignoresync", parseSync },
	{ "-shellmap", parseShellMap },
	{ "-winCursors", parseWinCursors },
	{ "-constantDebug", parseConstantDebug },
	{ "-seed", parseSeed },
	{ "-noagpfix", parseIncrAGPBuf },
	{ "-noFPSLimit", parseNoFPSLimit },
	{ "-dumpAssetUsage", parseDumpAssetUsage },
	{ "-jumpToFrame", parseJumpToFrame },
	{ "-updateImages", parseUpdateImages },
	{ "-showTeamDot", parseShowTeamDot },
	{ "-extraLogging", parseExtraLogging },
#endif

#ifdef DEBUG_LOGGING
	{ "-setDebugLevel", parseSetDebugLevel },
	{ "-clearDebugLevel", parseClearDebugLevel },
#endif

#ifdef DEBUG_CRASHING
	{ "-ignoreAsserts", parseIgnoreAsserts },
#endif

#ifdef DEBUG_STACKTRACE
	{ "-ignoreStackTrace", parseIgnoreStackTrace },
#endif

	//-allAdvice feature
	//{ "-allAdvice", parseAllAdvice },

#if defined(RTS_DEBUG) || defined(_ALLOW_DEBUG_CHEATS_IN_RELEASE)
	{ "-preload", parsePreload },
#endif


};

static void parseCommandLine(const CommandLineParam* params, int numParams, BoolVector &parsedArguments)
{
	// Startup parsing can run from static constructors, before WinMain.
	int argc = __argc;
	char **argv = __argv;
	if (argc > 0)
	{
		// Skip the first argument which is the executable file name.
		argc -= 1;
		argv += 1;
	}
	// Preserve arguments recorded by the earlier parsing phase.
	parsedArguments.resize(argc, FALSE);

#ifdef DEBUG_LOGGING
	DEBUG_LOG(("Command-line args:"));
	int debugFlags = DebugGetFlags();
	DebugSetFlags(debugFlags & ~DEBUG_FLAG_PREPEND_TIME); // turn off timestamps
	for (int debugArg = 0; debugArg < argc; ++debugArg)
	{
		DEBUG_LOG((" %s", argv[debugArg]));
	}
	DEBUG_LOG_RAW(("\n"));
	DebugSetFlags(debugFlags); // turn timestamps back on iff they were on before
#endif // DEBUG_LOGGING

	// Match complete option names without case sensitivity. Each handler returns
	// the number of arguments consumed, including the option itself.
	for (int parsedArgCount, arg = 0; arg < argc; arg += parsedArgCount)
	{
		parsedArgCount = 1;
		// Skip when already parsed by another pass.
		if (parsedArguments[arg])
			continue;

		for (int param = 0; param < numParams; ++param)
		{
			if (stricmp(argv[arg], params[param].name) != 0)
				continue;

			parsedArgCount = params[param].func(argv + arg, argc - arg);
			for (int i = 0; i < parsedArgCount && arg + i < argc; ++i)
				parsedArguments[arg + i] = TRUE;
			break;
		}
	}
}

bool CommandLine::wasCommandLineArgumentParsed(int argIndex)
{
	if (TheGlobalData == nullptr)
		return false;

	const BoolVector &parsedArguments = TheGlobalData->m_commandLineData.m_parsedArguments;
	return argIndex >= 0 && argIndex < static_cast<int>(parsedArguments.size()) && parsedArguments[argIndex];
}

// TheSuperHackers @feature tedovichka 03/11/2026 The frames of the logic a second come before anything else
// of the command line, before the global data too, which take some of their defaults from them:
// -logicFramesPerSecond <n>, or else COMMANDERS_LOGIC_FPS of the environment, or else the logicFramesPerSecond
// of the config of -authoritativeServer or -authoritativeClient. A server whose config names another rate than
// the one it was loaded for refuses to start (AuthoritativeServer::run).
static Int readLogicFramesPerSecond(const char* configPath)
{
	FILE* file = std::fopen(configPath, "r");
	if (file == nullptr)
		return 0;
	Int framesPerSecond = 0;
	char line[512];
	while (std::fgets(line, sizeof(line), file) != nullptr)
	{
		// A recorded broadcast may follow the config, as in a benchmark.
		if (std::strncmp(line, "#broadcast", 10) == 0)
			break;
		if (std::strncmp(line, "logicFramesPerSecond=", 21) == 0)
			framesPerSecond = std::atoi(line + 21);
	}
	std::fclose(file);
	return framesPerSecond;
}

static void applyLogicFramesPerSecond()
{
	static Bool s_applied = FALSE;
	if (s_applied)
		return;
	s_applied = TRUE;
	Int fromCommandLine = 0;
	Int fromConfig = 0;
	for (int i = 1; i + 1 < __argc; ++i)
	{
		if (stricmp(__argv[i], "-logicFramesPerSecond") == 0)
			fromCommandLine = std::atoi(__argv[i + 1]);
		else if (stricmp(__argv[i], "-authoritativeServer") == 0 || stricmp(__argv[i], "-authoritativeClient") == 0)
			fromConfig = readLogicFramesPerSecond(__argv[i + 1]);
	}
	const char* environment = std::getenv("COMMANDERS_LOGIC_FPS");
	const Int fromEnvironment = environment != nullptr ? std::atoi(environment) : 0;
	const Int framesPerSecond = fromCommandLine != 0 ? fromCommandLine : fromEnvironment != 0 ? fromEnvironment : fromConfig;
	if (framesPerSecond != 0 && !SetLogicFramesPerSecond(framesPerSecond))
		std::fprintf(stderr, "%d frames of the logic a second is out of %d to %d: it steps %d\n", framesPerSecond,
			static_cast<int>(MIN_LOGICFRAMES_PER_SECOND), static_cast<int>(MAX_LOGICFRAMES_PER_SECOND), GetLogicFramesPerSecond());
}

void createGlobalData()
{
	applyLogicFramesPerSecond();
	if (TheGlobalData == nullptr)
		TheWritableGlobalData = NEW GlobalData;
}


void CommandLine::parseCommandLineForStartup()
{
	// We need the GlobalData initialized before parsing the command line.
	// Note that this function is potentially called multiple times and only initializes the first time.
	createGlobalData();

	if (TheGlobalData->m_commandLineData.m_hasParsedCommandLineForStartup)
		return;
	TheWritableGlobalData->m_commandLineData.m_hasParsedCommandLineForStartup = true;

	parseCommandLine(paramsForStartup, ARRAY_SIZE(paramsForStartup),
		TheWritableGlobalData->m_commandLineData.m_parsedArguments);

	if (!rts::WorkingDirectory::hasSetWorkingDirectory())
		rts::WorkingDirectory::setExecutableWorkingDirectory();
}

void CommandLine::parseCommandLineForEngineInit()
{
	createGlobalData();

	DEBUG_ASSERTCRASH(TheGlobalData->m_commandLineData.m_hasParsedCommandLineForStartup,
		("parseCommandLineForStartup is expected to be called before parseCommandLineForEngineInit\n"));
	DEBUG_ASSERTCRASH(!TheGlobalData->m_commandLineData.m_hasParsedCommandLineForEngineInit,
		("parseCommandLineForEngineInit is expected to be called once only\n"));
	TheWritableGlobalData->m_commandLineData.m_hasParsedCommandLineForEngineInit = true;

	parseCommandLine(paramsForEngineInit, ARRAY_SIZE(paramsForEngineInit),
		TheWritableGlobalData->m_commandLineData.m_parsedArguments);
}
