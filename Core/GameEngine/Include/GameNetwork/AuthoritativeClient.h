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

// TheSuperHackers @feature tedovichka 31/10/2026
// The client of the authoritative server. It does not simulate the game. It loads the map, sends
// the player's commands to the server, and shows the objects the server lets this player see.
//
// Start it with:
//   generalszh.exe -authoritativeClient <config file>
//
// The config file has one "key=value" per line, lines starting with # are comments:
//   server=192.168.0.10:8088
//   token=<join token of this player, 16 hex digits>
//   slot=<slot of this player in the game options>
//   gameOptions=<the same game options string as on the server>
// and these, which the lobby writes only when they are not the default:
//   cameraHeight=<how high the camera may go, in percent of the game's limit, 100>
//   smoothMotion=<0 to show the snapshots as they come and units in the steps of the logic, 1>

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include "Common/GameType.h"

struct Coord3D;
struct ReplicatedPlayback;
struct ReplicatedPlayerStats;
class Player;

class AuthoritativeClient
{
public:
	/// Remembers the config file from the command line.
	static void request(const char* configPath);
	static Bool isRequested();

	/// Queues the start of the game that the client shows. Call once after the engine is initialized.
	static Bool startGame();

	/// Why the last startGame() failed, once, as "the map maps\\x\\x.map is not there"; empty when it did not say.
	static AsciiString takeStartFailure();

	/// The map of a match as the map cache knows it: the map of the game options, or a custom map of the same
	/// folder among the maps of the player's user data, where the lobby puts it while the server has it in the
	/// game's own folder of maps; else the file of the game options, as a custom map that the desktop client put in
	/// the game's folder. Empty when there is none of them: the match would load an empty world.
	static AsciiString findMatchMap(const AsciiString& map);

	/// The link to the server is dead though the match goes on, as when the lobby restarted and the tunnel of
	/// the browser went with it: the client says hello again with the config of a new ticket for the same slot,
	/// keeping the world and the match on the screen, which catch up once the whole view came again. FALSE when
	/// no match goes on, or the config is not of the same slot, or not of a game server.
	static Bool reconnect(const char* configPath);

	/// True while a game of the server is shown. GameLogic then calls updatePuppet() instead of simulating.
	static Bool isPuppetActive();

	/// The world of the match came. Until then the map is loading, or the server waits for the players
	/// and the world is empty, black under the fog.
	static Bool isMatchShown();

	/// The frame of the server that the view of the client shows.
	static UnsignedInt getViewFrame();

	/// Whether the server of the last match rejected the data of this game, with its own checksum
	/// (0xFFFFFFFF when it did not tell); true once.
	static Bool takeDataRejection(UnsignedInt& serverChecksum);
	/// Once after a server rejected the rate of the logic of this engine: the server's. The engine must start
	/// again at that rate (SetLogicFramesPerSecond before it loads).
	static Bool takeFrameRateRejection(UnsignedInt& serverFramesPerSecond);
	/// Once after the match ended because the server went silent or dropped this client before the game was over:
	/// the lobby can join it again while its window for that is open.
	static Bool takeConnectionLoss();
	/// Once after a match that the player ended: 1 when the player or the lobby left it, 2 when the player surrendered,
	/// 0 when the match ended otherwise.
	static Int takeOwnLeave();
	/// Once after a server rejected the version of the protocol of this engine: the server's, 0xFFFFFFFF when
	/// it did not say. The site was updated, and the page has to load again.
	static Bool takeProtocolRejection(UnsignedInt& serverVersion);
	/// The version of the protocol of this engine.
	static UnsignedInt getProtocolVersion();

	/// The logic frame of the game that the view shows, as a normal game counts it, or 0 when the
	/// client did not see the game start.
	static UnsignedInt getGameFrame();

	/// Talks to the server and makes the local objects match what the server sent. Called once per logic frame.
	static void updatePuppet();

	/// The player leaves the game: the server learns that it is on purpose, so nobody waits for the player.
	/// The client stops showing the server's game, a later skirmish is local again.
	static void leaveGame();

	/// The player gives up through the menu. The server counts it as a defeat, and the game ends here at
	/// once, without a score screen: the lobby shows the statistics.
	static void surrender();

	/// The lobby learned that the server of the game crashed or hangs. The game ends here at once.
	static void abandon();

	/// The player votes, an EngineVote of NetAuthorityEngine.h: about a player that the paused game waits for,
	/// by the server player index, to kick him or to wait another minute for him; or for a pause of a minute,
	/// or to go on before its end.
	static void vote(Int kind, Int serverPlayerIndex);

	/// The rest of the waypoint path of an own unit, as the server sent it. Returns the number of points.
	static Int getWaypointPath(ObjectID id, const Coord3D*& points);

	/// The timer of a superweapon that the server told about, for superweapons the client cannot see.
	/// readyFrame counts in the client's frames.
	static Bool getSuperweaponTimer(ObjectID id, UnsignedInt& readyFrame, Bool& ready);
	/// TheSuperHackers @feature tedovichka 22/12/2026 The broadcast is the playback of a replay that its spectator pauses,
	/// plays faster and seeks (ServerReplay.h): how it plays, FALSE for any other game; and an order of the spectator, with
	/// the logic frame of a seek, or -1 for none.
	static Bool getPlayback(ReplicatedPlayback& out);
	static void orderPlayback(Bool paused, UnsignedInt speed, Int seekFrame);
	/// The end of the game as the server decided it: up to most players who won or lost, with won for each; 0 until the game
	/// is over.
	static Int getGameResult(Player** players, Bool* won, Int most);
	/// The numbers of a player that the server sent its spectators (ReplicatedPlayerStats); FALSE until they came, and for a
	/// player, who gets none.
	static Bool getPlayerStats(const Player* player, ReplicatedPlayerStats& out);

	/// How high the camera may go, in percent of the game's own limit: from the config of a game, or
	/// from the settings of the lobby at once during a game. A benchmark keeps the height of its recording,
	/// and the player's comes after it.
	static void setCameraHeight(Int percent);

	/// Before the client draws: the drawables that moved in the last frame of the logic show between
	/// where they were and where they are, so that they move smoothly at any frame rate.
	static void smoothDrawables();

	/// Whether the snapshots play evenly and units move smoothly, a frame or two later, or as they
	/// come: from the config of a game, or from the settings of the lobby during a game.
	static void setSmoothMotion(Bool smooth);

	/// The limit of the frame rate in a match, 0 for none: from the config of a game, or from the
	/// settings of the lobby during a game.
	static void setMaxFps(Int fps);

	/// TheSuperHackers @feature tedovichka 03/11/2026 The benchmark: a recorded broadcast that the client plays as a
	/// spectator, the camera on a script, while it measures how it draws (the config of -authoritativeClient with a
	/// recording after it). The engine calls these around each of its updates, a drawn frame.
	static void frameBegin();
	static void frameEnd();
	/// TheSuperHackers @feature tedovichka 10/11/2026 The parts of a frame in the benchmark's result: the time since the
	/// mark before (or the start of the frame) belongs to the part named. What no mark names is "other".
	enum BenchmarkPart
	{
		BENCH_OTHER,      ///< The radar, the audio, the lobby, the messages, the network, and what no mark names
		BENCH_DRAWABLES,  ///< The client's update of its drawables, their shroud and their smoothing
		BENCH_DISPLAY,    ///< The terrain's visuals and the display's update (the views, the cameras)
		BENCH_PARTICLES,  ///< The particle systems
		BENCH_DRAW,       ///< The drawing of the views and the interface, to the present
		BENCH_UI,         ///< The display strings, the shell and the interface of the game
		BENCH_LOGIC,      ///< The logic's update, which on this client plays the server's snapshots
		BENCH_STEP,       ///< The client's step after the logic
		BENCH_DRAW_PREPARE,   ///< In the drawing: the particles' buffers, the textures of the water and the shadows
		BENCH_DRAW_WORLD,     ///< In the drawing: the views of the world (terrain, objects, shadows, particles)
		BENCH_DRAW_INTERFACE, ///< In the drawing: the interface, the lobby's strips, the cursor
		BENCH_DRAW_SORTED,    ///< In the drawing: the sorted translucent polygons, drawn last
		BENCH_PRESENT,        ///< In the drawing: the end of the scene and its present
		BENCH_PART_COUNT
	};
	static void benchmarkMark(BenchmarkPart part);
	/// What the device did in a frame, from the wrapper's statistics: the benchmark's result has their averages.
	enum BenchmarkDrawStat
	{
		BENCH_DRAW_CALLS, BENCH_DX8_CALLS, BENCH_TEXTURE_CHANGES, BENCH_RENDER_STATE_CHANGES, BENCH_TEXTURE_STAGE_CHANGES,
		BENCH_VERTEX_BUFFER_CHANGES, BENCH_INDEX_BUFFER_CHANGES, BENCH_MATRIX_CHANGES, BENCH_MATERIAL_CHANGES, BENCH_LIGHT_CHANGES,
		BENCH_DRAW_STAT_COUNT
	};
	static void benchmarkDrawStats(const unsigned (&counts)[BENCH_DRAW_STAT_COUNT]);
	/// Where the progress and the result go as JSON, besides the log: done is false for the progress once a second,
	/// true for the result. The page of the browser sets it.
	typedef void (*BenchmarkHook)(const char* json, Bool done);
	static void setBenchmarkHook(BenchmarkHook hook);
	/// The match that started last is a benchmark: a recording follows its config, or a game server plays it (benchmark=).
	static Bool isBenchmark();
	/// The match that started last is the benchmark of a recording, which plays without a game server.
	static Bool isRecordedBenchmark();
	/// The detail level that the config of a benchmark asks for its run (detail=0 to 3, low to very high), -1 for the
	/// player's, as the native client writes it (the browser starts the engine with --detail instead).
	static Int getBenchmarkDetail();
};

#endif // RTS_HAS_AUTHORITATIVE_SERVER
