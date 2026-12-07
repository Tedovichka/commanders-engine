// The entry point of the engine in the browser: what WinMain and GameMain do, without the window, the
// splash, the crash dumps and the check for a game that runs already. The worker of the page
// (page/engine-worker.js) mounts the folder of the game and calls main with the folders of Zero Hour
// and of Generals and the arguments of the game:
//   --zh /game/zh --generals /game/generals --language english [arguments of the game]
// The loop of GameEngine::execute becomes one frame for each animation frame of the browser, at the
// rate of TheFramePacer: the worker has to go back to the browser to show the frame and to take the
// events of the page.
#include "PreRTS.h"

#include <emscripten.h>
#include <unistd.h>
#include <vector>

#include "Common/AudioAffect.h"
#include "Common/CommandLine.h"
#include "Common/CriticalSection.h"
#include "Common/FramePacer.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/GameLog.h"
#include "Common/GameMemory.h"
#include "Common/INIException.h"
#include "Common/version.h"
#include "gitinfo.h"
#include "GameClient/ClientInstance.h"
#include "WebDeviceStats.h"
#include "dx8modern.h"

// What the shadow volumes of the frames cost (W3DVolumetricShadow.cpp).
extern Int TheShadowVolumesDrawnDynamic;
extern Int TheShadowVolumesBuilt;
extern Real TheShadowVolumeDynamicBytes;
#include "Protocol.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/HeaderTemplate.h"
#include "GameClient/InGameUI.h"
#include "GameClient/MapUtil.h"
#include "GameClient/Mouse.h"
#include "GameClient/Shell.h"
#include "Common/GameLOD.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/TerrainLogic.h"
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/LobbyFrontend.h"
#include "Win32Device/GameClient/Win32Mouse.h"

#define VERSION_MAJOR 1
#define VERSION_MINOR 4
#define VERSION_BUILDNUM 601

// What WinMain defines for the engine. The window is the canvas, which has no handle of Windows: the
// engine only passes it along.
static int theCanvasWindow;
HINSTANCE ApplicationHInstance = nullptr;
HWND ApplicationHWnd = &theCanvasWindow;
Win32Mouse* TheWin32Mouse = nullptr;
DWORD TheMessageTime = 0;
const Char* g_strFile = "data\\Generals.str";
const Char* g_csfFile = "data\\%s\\Generals.csf";
const char* gAppPrefix = "";

extern "C" {
// web_library.js: the engine has started, or quit; the page may say so. The events of a match of the
// authoritative server: started (its map loads), shown (the world of the server came), ended (the server
// ended it, or the player left), rejected (the server took other data: the value is its checksum), failed.
// The engine names its build to the page when it is up: its commit, branch and the date of the commit.
void web_engine_ready(unsigned int dataChecksum, unsigned int protocolVersion, const char* commit, const char* branch,
	const char* commitDate, int uncommitted);
void web_engine_quit(int exitcode);
void web_match_event(const char* kind, unsigned int value);
void web_match_failed(const char* message);
// A problem the page reports to the lobby by itself, with the log: why, and what the engine saw.
void web_report_problem(const char* reason, const char* text);
// The progress and the result of a benchmark, as JSON (AuthoritativeClient::setBenchmarkHook).
void web_benchmark(const char* json, int done);
// The branch of the build, beside gitinfo.h (web/gitinfo.cmake).
extern const char WebBuildBranch[];
int web_set_resolution(int width, int height);
}

namespace
{
CriticalSection theAsciiStrings, theUnicodeStrings, theDma, theMemoryPools;
double theLastFrameTime = 0.0;

// TheSuperHackers @bugfix tedovichka 14/11/2026 A hidden page: the frames go on a timer of the worker and draw nothing.
// The browser runs the frames at the rate of the screen (requestAnimationFrame), which Chrome on macOS slows to a few a
// second while the page is hidden: the tunnel went silent and the server dropped the player of a match whose tab he
// left for a video (14 Nov 2026). On a timer the logic and the network keep their pace; frames that no one sees are not
// drawn, which spares the battery and the GPU.
const int HIDDEN_FRAME_MS = 16;
bool thePageHidden = false;
// The drawing this switched off, which it switches on again (a cheat of a debug build may have it off already).
bool theRenderOffForHidden = false;

// The page is the frame of the browser lobby (--embed 1), which is the LobbyFrontend of the game.
bool theEmbedded = false;
// The detail level the page starts the engine with (--detail 0 to 3, low to very high), as a benchmark
// does, or -1 for that of the options of the player.
int theStartDetail = -1;
// The resolution the page starts the engine with (--resolution WxH), as a benchmark does, or 0 for that of
// the options of the player. The device of the browser starts at the size of the options (-xres and -yres
// do not start it), and takes this one once the engine is up, as the page sets it for a match.
int theStartWidth = 0;
int theStartHeight = 0;
// A run without sound (--mute 1), as a benchmark, whose battle is loud: the audio of the game stays off for this
// run only, and the options of the player, the volumes among them, stay as they are for the next.
bool theMuted = false;

// What the page last heard of the match of the authoritative server.
Bool theInMatch = FALSE;
// The frames the engine drew since it started, for the check of the page (commanders.selfCheck()).
unsigned theFramesDrawn = 0;

// A player once saw the interface of a match but a black world, with the logic in sync. Some time after a
// match shows, the engine writes what it drew and where its camera looks, and has the page report it when
// something is off (checkWorldShown()).
const double WORLD_CHECK_MS = 20000.0;
double theShownAt = 0.0;
unsigned theWorldDrawsAtShown = 0;
Bool theWorldChecked = FALSE;
Bool theMatchShown = FALSE;
// The match shows when a frame drew its world after the first view of the server came, not when the view
// came: the screen of the lobby over the frame goes when the game is there. A world that draws nothing still
// shows after a while, for the check of the world to report it.
const double SHOWN_AT_THE_LATEST_MS = 5000.0;
Bool theViewCame = FALSE;
double theViewCameAt = 0.0;
unsigned theWorldDrawsAtView = 0;
// The page asked to leave while the map still loaded: 1 to leave, 2 to surrender, once it has.
Int theLeaveAfterLoading = 0;

// Leaves the match as its quit menu does: a surrender ends the game for the player, else the game ends
// here only (clearGameData tells the server). Either way the shell comes back, for the next match.
void leaveMatch(Bool surrender)
{
	if (!AuthoritativeClient::isPuppetActive())
		return;
	if (surrender)
		AuthoritativeClient::surrender();
	else if (TheGameLogic != nullptr && TheGameLogic->isInGame())
		TheGameLogic->exitGame();
	else
		AuthoritativeClient::leaveGame();
}

const char* shroudName(CellShroudStatus status)
{
	return status == CELLSHROUD_CLEAR ? "clear" : status == CELLSHROUD_FOGGED ? "fogged" : "shrouded";
}

// What the match drew since it showed and where it looks, into the log; a report of the problem when the
// world was not drawn, a shader failed, the camera looks outside the map or at nothing, or all the objects of
// the player are under the shroud.
void checkWorldShown()
{
	const unsigned draws = theWorldDraws - theWorldDrawsAtShown;
	char problems[256] = "";
	auto problem = [&problems](const char* text) {
		if (problems[0] != '\0')
			strlcat(problems, ", ", sizeof(problems));
		strlcat(problems, text, sizeof(problems));
	};
	if (draws == 0)
		problem("no draws of the world");
	if (theShaderFailures > 0)
		problem("shaders failed");

	char camera[200] = "no tactical view";
	Coord3D position;
	position.zero();
	if (TheTacticalView != nullptr)
	{
		position = TheTacticalView->getPosition();
		Int originX = 0, originY = 0;
		TheTacticalView->getOrigin(&originX, &originY);
		snprintf(camera, sizeof(camera), "at %.0f, %.0f, %.0f, zoom %.2f, pitch %.2f, the view %dx%d at %d, %d of the display %dx%d",
			position.x, position.y, position.z, TheTacticalView->getZoom(), TheTacticalView->getPitch(), TheTacticalView->getWidth(),
			TheTacticalView->getHeight(), originX, originY, TheDisplay != nullptr ? TheDisplay->getWidth() : 0, TheDisplay != nullptr ? TheDisplay->getHeight() : 0);
		if (!(position.x == position.x && position.y == position.y && position.z == position.z))
			problem("the camera is at no number");
		if (TheTacticalView->getWidth() <= 0 || TheTacticalView->getHeight() <= 0)
			problem("the view has no size");
	}
	else
		problem("no tactical view");

	char map[120] = "no terrain";
	if (TheTerrainLogic != nullptr)
	{
		Region3D extent;
		TheTerrainLogic->getExtent(&extent);
		snprintf(map, sizeof(map), "from %.0f, %.0f to %.0f, %.0f", extent.lo.x, extent.lo.y, extent.hi.x, extent.hi.y);
		if (position.x < extent.lo.x || position.y < extent.lo.y || position.x > extent.hi.x || position.y > extent.hi.y)
			problem("the camera looks outside the map");
	}

	Player* local = ThePlayerList != nullptr ? ThePlayerList->getLocalPlayer() : nullptr;
	const Int localIndex = local != nullptr ? local->getPlayerIndex() : -1;
	Int objects = 0, own = 0, ownSeen = 0;
	for (Object* object = TheGameLogic->getFirstObject(); object != nullptr; object = object->getNextObject())
	{
		++objects;
		if (local == nullptr || object->getControllingPlayer() != local)
			continue;
		++own;
		if (ThePartitionManager->getShroudStatusForPlayer(localIndex, object->getPosition()) != CELLSHROUD_SHROUDED)
			++ownSeen;
	}
	if (own > 0 && ownSeen == 0)
		problem("all the objects of the player are under the shroud");
	const char* cameraCell = ThePartitionManager != nullptr && localIndex >= 0
		? shroudName(ThePartitionManager->getShroudStatusForPlayer(localIndex, &position)) : "unknown";

	char text[900];
	snprintf(text, sizeof(text), "The world %.0f s after the match showed: %u draws of the world, %u shaders failed; the camera %s, "
		"its cell %s; the map %s; player %d with %d of the %d objects, %d of them out of the shroud%s%s",
		WORLD_CHECK_MS / 1000.0, draws, theShaderFailures.load(), camera, cameraCell, map, (int)localIndex, (int)own, (int)objects, (int)ownSeen,
		problems[0] != '\0' ? "; problems: " : "", problems);
	printf("%s\n", text);
	if (problems[0] != '\0')
		web_report_problem("world", text);
}

void reportMatch()
{
	if (theLeaveAfterLoading != 0 && TheGameLogic != nullptr && !TheGameLogic->isLoadingMap())
	{
		leaveMatch(theLeaveAfterLoading == 2);
		theLeaveAfterLoading = 0;
	}
	const Bool inMatch = AuthoritativeClient::isPuppetActive();
	if (inMatch && !theViewCame && AuthoritativeClient::isMatchShown())
	{
		theViewCame = TRUE;
		theViewCameAt = emscripten_get_now();
		theWorldDrawsAtView = theWorldDraws;
	}
	if (inMatch && theViewCame && !theMatchShown
		&& (theWorldDraws > theWorldDrawsAtView || emscripten_get_now() - theViewCameAt >= SHOWN_AT_THE_LATEST_MS))
	{
		theMatchShown = TRUE;
		web_match_event("shown", 0);
		theShownAt = emscripten_get_now();
		theWorldDrawsAtShown = theWorldDrawsAtView;
		theWorldChecked = FALSE;
	}
	if (inMatch && theMatchShown && !theWorldChecked && emscripten_get_now() - theShownAt >= WORLD_CHECK_MS)
	{
		theWorldChecked = TRUE;
		checkWorldShown();
	}
	if (theInMatch && !inMatch)
	{
		UnsignedInt serverChecksum = 0;
		if (AuthoritativeClient::takeDataRejection(serverChecksum))
			web_match_event("rejected", serverChecksum);
		else if (AuthoritativeClient::takeConnectionLoss())
			web_match_event("connectionLost", 0);
		else if (const Int own = AuthoritativeClient::takeOwnLeave())
			web_match_event(own == 2 ? "surrendered" : "left", 0);
		else
			web_match_event("ended", 0);
		theMatchShown = FALSE;
		theViewCame = FALSE;
	}
	theInMatch = inMatch;
}

// What the frames of the engine cost, without the waits of the pacer: in the log every 30 seconds, for
// the browser may slow down a page it does not show, which the counter of the game does not tell. The
// page can ask for them sooner (commanders.logFrames()), as a test does that measures one setting.
const double LONG_FRAME_MS = 100.0;

struct FrameStats
{
	double since = 0.0;
	double work = 0.0;
	double longest = 0.0;
	int frames = 0;

	void add(double start, double end)
	{
		const double cost = end - start;
		// A long frame, as one that a new model makes wait, says what it made for the first time.
		if (cost >= LONG_FRAME_MS)
			printf("Frames: a frame of %.0f ms: %d programs or pipelines built in %.0f ms, %d texture levels given in %.0f ms\n",
				cost, theFrameCosts.programs.count, theFrameCosts.programs.ms, theFrameCosts.textures.count, theFrameCosts.textures.ms);
		theFrameCosts = WebFrameCosts();
		work += cost;
		longest = cost > longest ? cost : longest;
		++frames;
		if (since == 0.0)
			since = start;
		if (end - since >= 30000.0)
			log(end);
	}

	void log(double end)
	{
		if (frames == 0)
			return;
		const WebDeviceStats& device = theDeviceStats;
		printf("Frames: %.1f per second, the engine %.1f ms each on average, %.0f ms the longest; each frame %d draws "
			"taking %.1f ms, present %.1f ms, %.0f KB uploaded\n",
			frames * 1000.0 / (end - since), work / frames, longest, device.draws / frames, device.drawMs / frames,
			device.presentMs / frames, device.uploadBytes / 1024.0 / frames);
		printf("Frames: each frame binds %.1f framebuffers, clears %.1f times, reads pixels %.1f times, updates %.1f buffers "
			"and %.1f texture levels\n", (double)device.targets / frames, (double)device.clears / frames, (double)device.reads / frames,
			(double)device.bufferUpdates / frames, (double)device.textureUpdates / frames);
		if (device.gpuFrames > 0)
			printf("Frames: the GPU took %.1f ms each, %d of them measured\n", device.gpuMs / device.gpuFrames, device.gpuFrames);
		if (device.ringUniformBytes + device.ringRecordBytes + device.ringStreamBytes > 0.0)
			printf("Frames: WebGPU gives each frame %.0f KB of uniform blocks, %.0f KB of draw records and %.0f KB of its stream\n",
				device.ringUniformBytes / 1024.0 / frames, device.ringRecordBytes / 1024.0 / frames, device.ringStreamBytes / 1024.0 / frames);
		if (device.streamSkinBytes + device.streamSortedBytes + device.streamLockBytes > 0.0)
			printf("Frames: of the stream, %.0f KB a frame are vertices of dynamic buffers drawn with static indices (the skins) in %.1f draws, "
				"%.0f KB with dynamic indices (sorted polygons, particles) in %.1f draws, %.0f KB whole locks that %.1f draws read\n",
				device.streamSkinBytes / 1024.0 / frames, (double)device.streamSkinDraws / frames,
				device.streamSortedBytes / 1024.0 / frames, (double)device.streamSortedDraws / frames,
				device.streamLockBytes / 1024.0 / frames, (double)device.streamLockDraws / frames);
		if (device.repeats > 0)
			printf("Frames: %.1f draws each frame repeat the draw before but for their uniforms, %.1f of them with its lighting too\n",
				(double)device.repeats / frames, (double)device.repeatsLit / frames);
		if (TheShadowVolumesDrawnDynamic > 0 || TheShadowVolumesBuilt > 0)
			printf("Frames: each frame draws %.1f shadow volumes from the dynamic buffer, %.0f KB of them, and builds %.1f volumes again\n",
				(double)TheShadowVolumesDrawnDynamic / frames, TheShadowVolumeDynamicBytes / 1024.0 / frames, (double)TheShadowVolumesBuilt / frames);
		TheShadowVolumesDrawnDynamic = TheShadowVolumesBuilt = 0;
		TheShadowVolumeDynamicBytes = 0.0f;
		// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer (dx8modern.h): what it drew instanced, and
		// the rigid meshes that stayed draws of their own, with why.
		const DX8Modern::Stats& modern = DX8Modern::TheStats;
		if (modern.draws > 0 || modern.classic > 0)
			printf("Frames: the modern renderer draws each frame %.1f instanced draws of %.1f meshes, %.1f of them with the scroll of their texture in their instance, "
				"with %.1f light sets given %.1f times; "
				"%.1f rigid meshes stay draws of their own (%.1f without lights, %.1f overridden, %.1f under a material pass, %.1f sorted)\n",
				(double)modern.draws / frames, (double)modern.instances / frames, (double)modern.scrolled / frames,
				modern.frames > 0 ? (double)modern.lightSets / modern.frames : 0.0, (double)device.lightSetUpdates / frames,
				(double)modern.classic / frames, (double)modern.classicLights / frames, (double)modern.classicOverride / frames,
				(double)modern.classicPass / frames, (double)modern.classicSorted / frames);
		if (modern.volumeDraws > 0 || modern.volumesClassic > 0)
			printf("Frames: the vertex shader extrudes %.1f shadow volumes each frame in %.1f instanced draws; the CPU builds the volumes of %.1f\n",
				(double)modern.volumes / frames, (double)modern.volumeDraws / frames, (double)modern.volumesClassic / frames);
		if (modern.skinDraws > 0 || modern.skinsClassic > 0)
			printf("Frames: the vertex shader deforms %.1f skins each frame in %.1f instanced draws, with %.1f bones; the CPU deforms %.1f skins\n",
				(double)modern.skins / frames, (double)modern.skinDraws / frames, (double)modern.bones / frames, (double)modern.skinsClassic / frames);
		if (modern.passes > 0)
			printf("Frames: the pass over the visible objects prepares %.1f objects each frame on the pool's threads in %.2f ms of the engine's thread "
				"(%.2f ms at most); %.1f meshes are drawn from their slots, with no render task\n",
				(double)modern.passObjects / frames, modern.passMicros / 1000.0 / frames, modern.passMicrosMost / 1000.0,
				(double)modern.direct / frames);
		if (modern.poolNodes > 0)
			printf("Frames: the sorted pool holds each frame %.1f nodes of %.1f triangles, drawn in %.1f runs; %.1f of the runs are draws of sprites, "
				"of %.1f triangles with %.1f textures, %.1f vertices lit by the pool; %.1f triangles of sprites had no slot for their texture, "
				"%.1f nodes are no sprites\n",
				(double)modern.poolNodes / frames, (double)modern.poolPolygons / frames, (double)modern.poolRuns / frames,
				(double)modern.poolSpriteDraws / frames, (double)modern.poolSpritePolygons / frames, (double)modern.poolSpriteTextures / frames,
				(double)modern.poolLitVertices / frames, (double)modern.poolNoSlot / frames, (double)modern.poolOther / frames);
		DX8Modern::TheStats = DX8Modern::Stats();
		// The draws of each part of the frame.
		{
			const unsigned* draws = DX8Modern::ThePhaseDraws;
			using namespace DX8Modern;
			printf("Frames: the draws of each frame by part: terrain %.1f, rigid meshes %.1f, skins %.1f, mesh decals and delayed passes %.1f, "
				"shadow decals %.1f, trees %.1f, shadow volumes %.1f, static sort lists %.1f, translucent meshes %.1f, "
				"particles and sorted %.1f, the rest %.1f; %.1f of them while the occluded objects go into the stencil\n",
				(double)draws[PHASE_TERRAIN] / frames, (double)draws[PHASE_RIGID] / frames, (double)draws[PHASE_SKIN] / frames,
				(double)draws[PHASE_MESH_DECAL] / frames, (double)draws[PHASE_SHADOW_DECAL] / frames, (double)draws[PHASE_TREES] / frames,
				(double)draws[PHASE_SHADOW_VOLUME] / frames, (double)draws[PHASE_STATIC_SORT] / frames, (double)draws[PHASE_TRANSLUCENT] / frames,
				(double)draws[PHASE_SORTED] / frames, (double)draws[PHASE_OTHER] / frames, (double)TheOccludedDraws / frames);
			for (unsigned& count : ThePhaseDraws)
				count = 0;
			TheOccludedDraws = 0;
		}
		printf("Frames: the first textures of the draws each frame filter %.1f none, %.1f point, %.1f linear, %.1f anisotropic (up to %dx)\n",
			(double)device.stageFilters[0] / frames, (double)device.stageFilters[1] / frames, (double)device.stageFilters[2] / frames,
			(double)device.stageFilters[3] / frames, device.anisotropy);
		*this = FrameStats();
		theDeviceStats = WebDeviceStats();
	}
} theFrameStats;

void shutdown(int exitcode)
{
	delete TheFramePacer;
	TheFramePacer = nullptr;
	delete TheGameEngine;
	TheGameEngine = nullptr;
	delete TheVersion;
	TheVersion = nullptr;
	shutdownMemoryManager();
	GameLog::close(exitcode);
	web_engine_quit(exitcode);
}

// One turn of the loop of GameEngine::execute.
void frame()
{
	if (TheGameEngine->getQuitting())
	{
		emscripten_cancel_main_loop();
		shutdown(0);
		return;
	}

	// The frame pacer waits for the time of the next frame; the browser calls this at the rate of the
	// screen, so the frames come when their time is near, and the pacer only waits the rest.
	const Int maxFps = TheFramePacer->getActualFramesPerSecondLimit();
	const double now = emscripten_get_now();
	if (maxFps > 0 && now - theLastFrameTime < 1000.0 / maxFps - 2.0)
		return;
	theLastFrameTime = now;

	const double start = emscripten_get_now();
	try
	{
		TheGameEngine->update();
	}
	catch (INIException e)
	{
		if (e.mFailureMessage)
			RELEASE_CRASH((e.mFailureMessage));
		else
			RELEASE_CRASH(("Uncaught Exception in GameEngine::update"));
	}
	catch (...)
	{
		RELEASE_CRASH(("Uncaught Exception in GameEngine::update"));
	}

	theFrameStats.add(start, emscripten_get_now());
	++theFramesDrawn;
	reportMatch();
	TheFramePacer->update();
}

// The value that follows the argument name anywhere in the arguments, which it takes off them: those of
// the page may come after those of the engine, like -mod.
const char* takeArgument(int& argc, char**& argv, const char* name)
{
	for (int i = 1; i + 1 < argc; ++i)
	{
		if (strcmp(argv[i], name) != 0)
			continue;
		const char* value = argv[i + 1];
		for (int j = i; j + 2 <= argc; ++j)
			argv[j] = argv[j + 2];
		argc -= 2;
		return value;
	}
	return nullptr;
}
} // namespace

int main(int argc, char** argv)
{
	// The folders of the game, which the worker mounts, and its language.
	AsciiString zh = "/game/zh/";
	AsciiString generals = "/game/generals/";
	AsciiString language = "english";
	for (bool taken = true; taken;)
	{
		taken = false;
		if (const char* value = takeArgument(argc, argv, "--zh")) { zh = value; taken = true; }
		if (const char* value = takeArgument(argc, argv, "--generals")) { generals = value; taken = true; }
		if (const char* value = takeArgument(argc, argv, "--language")) { language = value; taken = true; }
		if (const char* value = takeArgument(argc, argv, "--embed")) { theEmbedded = strcmp(value, "0") != 0; taken = true; }
		if (const char* value = takeArgument(argc, argv, "--detail")) { theStartDetail = atoi(value); taken = true; }
		if (const char* value = takeArgument(argc, argv, "--resolution")) { sscanf(value, "%dx%d", &theStartWidth, &theStartHeight); taken = true; }
		if (const char* value = takeArgument(argc, argv, "--mute")) { theMuted = strcmp(value, "0") != 0; taken = true; }
		// The modern renderer (dx8modern.h): --modern 0 draws as Direct3D 8 does, for a comparison (the page's ?modern=0);
		// 1 has every part of it on, another number is the sum of its parts that are on (DX8Modern::Feature).
		if (const char* value = takeArgument(argc, argv, "--modern")) { DX8Modern::Set_Wanted((unsigned)atoi(value)); taken = true; }
		// The threads of the game's pool beside the engine's (RTS3DScene's, COMMANDERS_POOL_THREADS): --pool 0 keeps its
		// work on the engine's thread, for a comparison (the page's ?pool=).
		if (const char* value = takeArgument(argc, argv, "--pool")) { setenv("COMMANDERS_POOL_THREADS", value, 1); taken = true; }
	}
	if (!zh.endsWith("/"))
		zh.concat('/');
	if (!generals.endsWith("/"))
		generals.concat('/');

	// The registry, as an install of Zero Hour leaves it.
	const char* zhKey = "SOFTWARE\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour";
	web_registry_set("SOFTWARE\\Electronic Arts\\EA Games\\Generals", "InstallPath", generals.str());
	web_registry_set(zhKey, "InstallPath", zh.str());
	web_registry_set(zhKey, "Language", language.str());
	web_registry_set_dword(zhKey, "Version", 0x10004);
	web_registry_set_dword(zhKey, "MapPackVersion", 0x10000);

	// The engine finds its archives in the current folder.
	if (chdir(zh.str()) != 0)
	{
		printf("The folder of Zero Hour %s is not there\n", zh.str());
		return 1;
	}

	// No intro in the browser: neither the movie of the logo, nor the screen of the team that improved the
	// game, nor the sizzle (Intro.cpp, which keeps them for the desktop). The engine waits paused under the
	// lobby, so they would show at the start of the first match, where the lobby's own screen of the start
	// is the only one. -nologo is read after the INI files, which could turn the intro on again.
	static std::vector<char*> arguments(argv, argv + argc);
	static char noLogo[] = "-nologo";
	arguments.push_back(noLogo);
	arguments.push_back(nullptr);
	__argc = argc + 1;
	__argv = arguments.data();

	TheAsciiStringCriticalSection = &theAsciiStrings;
	TheUnicodeStringCriticalSection = &theUnicodeStrings;
	TheDmaCriticalSection = &theDma;
	TheMemoryPoolCriticalSection = &theMemoryPools;

	initMemoryManager();
	CommandLine::parseCommandLineForStartup();
	printf("The logic steps %d frames a second\n", GetLogicFramesPerSecond());
	GameLog::open("/user/");
	// In the frame of the browser lobby the game is the window of that lobby, as with -lobbyFrontend
	// on the desktop: no shell, the matches load under the lobby, and the game asks it for its pages.
	if (theEmbedded)
		LobbyFrontend::requestPage();

	TheVersion = NEW Version;
	TheVersion->setVersion(VERSION_MAJOR, VERSION_MINOR, VERSION_BUILDNUM, 0, AsciiString(""), AsciiString(""),
		AsciiString(__TIME__), AsciiString(__DATE__));

	rts::ClientInstance::initialize();

	// GameMain, up to its loop.
	TheFramePacer = new FramePacer();
	TheFramePacer->enableFramesPerSecondLimit(TRUE);
	TheGameEngine = CreateGameEngine();
	TheGameEngine->setIsActive(TRUE);
	printf("The engine starts: build %s%s of %s, commit date %s; Zero Hour in %s, Generals in %s, %s\n", GitShortSHA1,
		GitUncommittedChanges ? " with uncommitted changes" : "", WebBuildBranch[0] != '\0' ? WebBuildBranch : "no branch", GitCommitDate,
		zh.str(), generals.str(), language.str());
	// A benchmark tells the page how it goes and what it measured (commanders.runBenchmark()).
	AuthoritativeClient::setBenchmarkHook([](const char* json, Bool done) { web_benchmark(json, done ? 1 : 0); });
	TheGameEngine->init();
	// The detail level of the start, for this run only: the options of the player stay as they are.
	if (theStartDetail >= STATIC_GAME_LOD_LOW && theStartDetail <= STATIC_GAME_LOD_VERY_HIGH && TheGameLODManager != nullptr)
	{
		TheGameLODManager->setStaticLODLevel(static_cast<StaticGameLODLevel>(theStartDetail));
		LobbyFrontend::keepDetailOfRun();
		printf("The detail level of this run: %s\n", TheGameLODManager->getStaticGameLODLevelName(static_cast<StaticGameLODLevel>(theStartDetail)));
	}
	if (theStartWidth > 0 && theStartHeight > 0 && web_set_resolution(theStartWidth, theStartHeight))
		printf("The resolution of this run: %dx%d\n", theStartWidth, theStartHeight);
	// The switches of the audio, which init set from the options: the game then makes no sound at all, not even
	// the requests of its sounds.
	if (theMuted && TheAudio != nullptr)
	{
		TheAudio->setOn(false, AudioAffect_All);
		printf("No sound in this run\n");
	}
	printf("The engine is ready, the data of the game have the checksum %08X\n", static_cast<unsigned>(TheGlobalData->m_iniCRC));
	web_engine_ready(TheGlobalData->m_iniCRC, NetAuthority::PROTOCOL_VERSION, GitSHA1, WebBuildBranch, GitCommitDate, GitUncommittedChanges ? 1 : 0);
	LobbyFrontend::greetPage();

	// A match from the command line, as the client of the desktop takes it: -authoritativeClient <config>.
	if (AuthoritativeClient::isRequested())
	{
		if (AuthoritativeClient::startGame())
		{
			theInMatch = TRUE;
			web_match_event("started", 0);
		}
		else
			web_match_event("failed", 0);
	}

	theLastFrameTime = emscripten_get_now();
	emscripten_set_main_loop(frame, 0, false);
	return 0;
}

extern "C" {

// The page starts a match of the authoritative server with the config of the client that it wrote, as the
// window of the lobby of the desktop does: from the shell, without starting the engine again.
// The match did not start, with why when the client said, as a map that is not there.
static void matchFailed()
{
	web_match_failed(AuthoritativeClient::takeStartFailure().str());
}

EMSCRIPTEN_KEEPALIVE int web_start_match(const char* configPath)
{
	if (TheGameEngine == nullptr || TheGameLogic == nullptr || TheGameLogic->isLoadingMap() || TheGameLogic->isClearingGameData()
		|| AuthoritativeClient::isPuppetActive() || (TheGameLogic->isInGame() && !TheGameLogic->isInShellGame()))
	{
		web_match_event("failed", 0);
		return 0;
	}
	// From the menus, as the skirmish menu starts a game: the shell map goes, and the shell with it,
	// which would otherwise stay over the match and take its clicks.
	if (TheGameLogic->isInShellGame())
		TheGameLogic->clearGameData(FALSE);
	if (TheShell != nullptr && TheShell->isShellActive())
		TheShell->hideShell();
	// The lobby of the page follows the match as the lobby of the desktop does: its load, its end.
	if (LobbyFrontend::isActive())
	{
		if (!LobbyFrontend::startMatch(configPath))
		{
			matchFailed();
			return 0;
		}
		theInMatch = TRUE;
		theMatchShown = FALSE;
		theViewCame = FALSE;
		theLeaveAfterLoading = 0;
		web_match_event("started", 0);
		return 1;
	}
	AuthoritativeClient::request(configPath);
	if (!AuthoritativeClient::startGame())
	{
		matchFailed();
		return 0;
	}
	theInMatch = TRUE;
	theMatchShown = FALSE;
	theViewCame = FALSE;
	theLeaveAfterLoading = 0;
	web_match_event("started", 0);
	return 1;
}

// The player leaves the match from the page: as a surrender, which the server counts as a defeat, or
// only away, so that nobody waits for the player.
EMSCRIPTEN_KEEPALIVE void web_leave_match(int surrender)
{
	if (TheGameLogic != nullptr && TheGameLogic->isLoadingMap())
		theLeaveAfterLoading = surrender ? 2 : 1;
	else
		leaveMatch(surrender != 0);
}

// The lobby has a new ticket for the match that goes on, as after it restarted and the tunnel went with it:
// the client connects again with the config the page wrote for it, keeping the world on the screen. 0 when
// it did not (no match, another slot, or the link already ended): the lobby then joins the match again.
EMSCRIPTEN_KEEPALIVE int web_reconnect_match(const char* configPath)
{
	if (!theInMatch)
		return 0;
	return AuthoritativeClient::reconnect(configPath) ? 1 : 0;
}

// The page sets the resolution of the game to the size of its frame, as the options menu does, without
// keeping it in the options of the player.
EMSCRIPTEN_KEEPALIVE int web_set_resolution(int width, int height)
{
	if (TheDisplay == nullptr || width < 640 || height < 480 || TheGameLogic == nullptr || TheGameLogic->isLoadingMap())
		return 0;
	if (TheGlobalData->m_xResolution == width && TheGlobalData->m_yResolution == height)
		return 1;
	// TheSuperHackers @info tedovichka 09/11/2026 Each step in the log with its time: an iPad's engine hung here in its
	// second match, after the back buffer was made.
	double since = emscripten_get_now();
	const auto step = [&since](const char* what)
	{
		const double now = emscripten_get_now();
		printf("Resolution: %s, %.0f ms\n", what, now - since);
		since = now;
	};
	if (!TheDisplay->setDisplayMode(width, height, TheDisplay->getBitDepth(), TheDisplay->getWindowed()))
	{
		printf("The resolution %dx%d did not take\n", width, height);
		return 0;
	}
	step("the display mode");
	// The reset of the web device keeps the terrain as it was (DX8Wrapper::Reset_Device): it draws the view of the new
	// size from the next frame, as the reset of the terrain's resources made it do.
	if (TheTacticalView != nullptr)
		TheTacticalView->forceRedraw();
	TheWritableGlobalData->m_xResolution = width;
	TheWritableGlobalData->m_yResolution = height;
	TheHeaderTemplateManager->onResolutionChanged();
	step("the fonts");
	TheMouse->onResolutionChanged();
	// Made again, the main menu would start its shell map and end the match under it.
	const Bool inMatch = TheGameLogic->isInGame() && !TheGameLogic->isInShellGame();
	if (!inMatch)
		TheShell->recreateWindowLayouts();
	step("the mouse and the windows");
	TheInGameUI->recreateControlBar();
	step("the control bar");
	TheInGameUI->refreshCustomUiResources();
	step("the custom UI");
	// The control bar of a match, made again, as the start of the game sets it up: the original options
	// change the resolution outside matches only.
	if (inMatch)
	{
		if (Player* localPlayer = ThePlayerList != nullptr ? ThePlayerList->getLocalPlayer() : nullptr)
		{
			TheControlBar->setControlBarSchemeByPlayer(localPlayer);
			step("the scheme of the control bar");
			TheControlBar->initSpecialPowershortcutBar(localPlayer);
			step("the bar of the special powers");
		}
		TheControlBar->hideCommunicator(FALSE);
		ShowControlBar(TRUE);
		TheControlBar->markUIDirty();
	}
	printf("The resolution is %dx%d, the size of the frame\n", width, height);
	return 1;
}

// The page keeps the engine still while the player is in its lobby: no frames, so no work, until a match.
// A match does not pause, its server would drop the player.
EMSCRIPTEN_KEEPALIVE int web_pause()
{
	if (AuthoritativeClient::isPuppetActive())
		return 0;
	emscripten_pause_main_loop();
	return 1;
}

EMSCRIPTEN_KEEPALIVE void web_resume()
{
	theLastFrameTime = emscripten_get_now();
	emscripten_resume_main_loop();
}

// A message of the lobby of the page to LobbyFrontend, as its connection would carry it.
EMSCRIPTEN_KEEPALIVE void web_frontend_receive(int type, const unsigned char* payload, int size)
{
	LobbyFrontend::receiveFromPage(static_cast<unsigned char>(type), payload, static_cast<unsigned int>(size));
}

// The frames the engine drew since it started (commanders.selfCheck()).
EMSCRIPTEN_KEEPALIVE unsigned web_frames_drawn()
{
	return theFramesDrawn;
}

// The page went out of sight or came back (visibilitychange): the frames on a timer without drawing, or with the screen.
EMSCRIPTEN_KEEPALIVE void web_page_hidden(int hidden)
{
	const bool now = hidden != 0;
	if (now == thePageHidden)
		return;
	thePageHidden = now;
	if (now)
	{
		emscripten_set_main_loop_timing(EM_TIMING_SETTIMEOUT, HIDDEN_FRAME_MS);
		if (TheWritableGlobalData != nullptr && !TheGlobalData->m_disableRender)
		{
			TheWritableGlobalData->m_disableRender = true;
			theRenderOffForHidden = true;
		}
	}
	else
	{
		emscripten_set_main_loop_timing(EM_TIMING_RAF, 1);
		if (theRenderOffForHidden && TheWritableGlobalData != nullptr)
			TheWritableGlobalData->m_disableRender = false;
		theRenderOffForHidden = false;
		theLastFrameTime = emscripten_get_now();
	}
	printf("The page is %s: the frames go %s\n", now ? "hidden" : "shown", now ? "on a timer, without drawing" : "with the screen again");
}

// The page asks for the costs of the frames now (commanders.logFrames()).
EMSCRIPTEN_KEEPALIVE void web_log_frames()
{
	theFrameStats.log(emscripten_get_now());
}

// The page put maps into /user/Maps: the cache of the maps reads them.
EMSCRIPTEN_KEEPALIVE void web_maps_changed()
{
	if (TheMapCache != nullptr)
		TheMapCache->updateCache();
}

// Whether a match on the map of this folder would find it: the map cache, by the path of the map in the game
// options of a match (maps\<folder>\<folder>.map) or of the same folder among the maps of the user data, as
// AuthoritativeClient::startGame looks for it, not the file system. When it does not, the log names what the
// cache has of that folder.
EMSCRIPTEN_KEEPALIVE int web_has_map(const char* folder)
{
	if (TheMapCache == nullptr || folder == nullptr || folder[0] == '\0')
		return 0;
	AsciiString path;
	path.format("%s\\%s\\%s.%s", TheMapCache->getMapDir().str(), folder, folder, TheMapCache->getMapExtension().str());
	if (!AuthoritativeClient::findMatchMap(path).isEmpty())
		return 1;
	AsciiString leaf = folder;
	leaf.toLower();
	int similar = 0;
	for (MapCache::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it)
	{
		if (strstr(it->first.str(), leaf.str()) != nullptr)
		{
			printf("The map cache lacks %s, it has %s\n", path.str(), it->first.str());
			++similar;
		}
	}
	if (similar == 0)
		printf("The map cache lacks %s and has nothing of that folder\n", path.str());
	return 0;
}

} // extern "C"
