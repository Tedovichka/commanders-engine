// The entry point of the engine in the macOS app: what WinMain and GameMain do, what WebMain.cpp does in the browser
// and AndroidMain.cpp in the Android app, see docs/macos/PLAN.md. The program's main thread is the app's (the window and
// its events, macos/platform/MacWindow.mm); the engine runs on a thread of its own:
//   --zh <folder> [--generals <folder>] [--language <name>] [--log <file>] [--headless] [--window WxH] [--fullscreen]
//   [--window-hidden: the window made and never shown, no sound, for an automated check of its surface]
//   [--resolution WxH] [--detail 0-3] [--mute 1] [--modern <parts>] [--pool <threads>] [--snapshots <folder>]
//   [--env NAME=VALUE] [arguments of the game: -mod <folder> -userDataDir <folder> -authoritativeClient <config>
//   -lobbyFrontend <port> -lobbyShell ...]
// Started without arguments (the app opened from the Finder), it takes them from Contents/Resources/arguments.txt of
// its bundle, one a line.
// The mouse and the keys of the window come as the calls of web/device/WebInput.cpp, queued by the app's thread for the
// engine's. A headless run has no app and no window: the device draws into its back buffer, the sounds are heard by
// nobody.
#include "PreRTS.h"

#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#include <string>
#include <vector>

#include "Common/AudioAffect.h"
#include "Common/CommandLine.h"
#include "Common/CriticalSection.h"
#include "Common/FramePacer.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "Common/GameLog.h"
#include "Common/GameLOD.h"
#include "Common/GameMemory.h"
#include "Common/INIException.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "Common/version.h"
#include "gitinfo.h"
#include "GameClient/ClientInstance.h"
#include "GameClient/ControlBar.h"
#include "GameClient/Display.h"
#include "GameClient/GUICallbacks.h"
#include "GameClient/HeaderTemplate.h"
#include "GameClient/InGameUI.h"
#include "GameClient/Mouse.h"
#include "GameClient/Shell.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/AuthoritativeClient.h"
#include "GameNetwork/LobbyFrontend.h"
#include "Protocol.h"
#include "Win32Device/GameClient/Win32Mouse.h"

#include "dx8modern.h"
#include "dx8threaded.h"
#include "WebDeviceStats.h"
#include <emscripten.h>
#include "../platform/MacPlatform.h"
// The game read in place from the player's zip (android/common, MacGameZip.cpp).
#include "GameZip.h"

#define VERSION_MAJOR 1
#define VERSION_MINOR 4
#define VERSION_BUILDNUM 601

// What WinMain defines for the engine. The window is the app's, which has no handle of Windows: the engine only passes
// it along.
static int theAppWindow;
HINSTANCE ApplicationHInstance = nullptr;
HWND ApplicationHWnd = &theAppWindow;
Win32Mouse* TheWin32Mouse = nullptr;
DWORD TheMessageTime = 0;
const Char* g_strFile = "data\\Generals.str";
const Char* g_csfFile = "data\\%s\\Generals.csf";
const char* gAppPrefix = "";

extern "C" {
// The branch of the build, beside gitinfo.h (web/gitinfo.cmake).
extern const char WebBuildBranch[];
// web/device/WebInput.cpp
void web_input_mouse(int message, int x, int y, int buttons, int wheel);
void web_input_mouse_outside();
void web_input_key(int scanCode, int down, int capsLock);
void web_input_release_keys();
}

namespace
{

/// What this thread has worked so far, in milliseconds: the time it ran, not the time it waited.
double threadCpuMs()
{
	timespec time;
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time);
	return time.tv_sec * 1000.0 + time.tv_nsec / 1.0e6;
}

CriticalSection theAsciiStrings, theUnicodeStrings, theDma, theMemoryPools;

// The engine's allocator is the whole process's on macOS: its operator new and delete are the global ones, which the
// system's libraries use too, from threads of their own, as soon as the app starts (AppKit reads the app's bundle in a
// worker thread while the main thread goes on). So the allocator's locks stand from before main, not from the engine's
// start: without them two threads were in its lists at once, and a start of the app hung in a destructor of the system
// (17 Nov 2026, a sample of the process).
struct AllocatorLocks
{
	AllocatorLocks()
	{
		TheAsciiStringCriticalSection = &theAsciiStrings;
		TheUnicodeStringCriticalSection = &theUnicodeStrings;
		TheDmaCriticalSection = &theDma;
		TheMemoryPoolCriticalSection = &theMemoryPools;
	}
} theAllocatorLocks;

/// The resolution asked for (--resolution WxH, or -xres and -yres of the shell), else the size of the window's view in
/// pixels at the start.
int theStartWidth = 0;
int theStartHeight = 0;
/// The detail level of the start (--detail 0 to 3), -1 for the player's options; no sound (--mute 1).
int theStartDetail = -1;
bool theMuted = false;

void applyInput()
{
	static std::vector<int> input;
	// COMMANDERS_INPUT_LOG=1: each event of the window in the output, as the engine gets it.
	static const bool said = getenv("COMMANDERS_INPUT_LOG") != nullptr && getenv("COMMANDERS_INPUT_LOG")[0] == '1';
	MacWindow_takeInput(input);
	for (size_t i = 0; i + MAC_INPUT_FIELDS <= input.size(); i += MAC_INPUT_FIELDS)
	{
		const int* e = &input[i];
		if (said)
			printf("Input: %s %d %d %d %d %d\n", e[0] == MAC_INPUT_MOUSE ? "mouse" : e[0] == MAC_INPUT_KEY ? "key" : e[0] == MAC_INPUT_MOUSE_OUTSIDE
				? "mouse outside" : "keys released", e[1], e[2], e[3], e[4], e[5]);
		switch (e[0])
		{
		case MAC_INPUT_MOUSE:
			// Under the shell, what the window procedure of the Windows engine gives the lobby's frontend before the game: a
			// click on a button of the strips that the game draws (STOP of the benchmark, AGREE of a pause) is the strip's,
			// and a press outside the chat line leaves it.
			if (e[1] != WM_MOUSEWHEEL && LobbyFrontend::isShell()
				&& LobbyFrontend::handleWindowMessage(nullptr, static_cast<UINT>(e[1]), static_cast<WPARAM>(e[4]), MAKELPARAM(e[2], e[3])))
				break;
			web_input_mouse(e[1], e[2], e[3], e[4], e[5]);
			break;
		case MAC_INPUT_MOUSE_OUTSIDE: web_input_mouse_outside(); break;
		case MAC_INPUT_KEY: web_input_key(e[1], e[2], e[3]); break;
		case MAC_INPUT_RELEASE_KEYS: web_input_release_keys(); break;
		}
	}
}

/// The resolution of the game, as WebMain's web_set_resolution sets it from the page: the display, the fonts, the mouse,
/// the windows and the control bar of the new size.
bool setResolution(int width, int height)
{
	if (TheDisplay == nullptr || width < 640 || height < 480 || TheGameLogic == nullptr || TheGameLogic->isLoadingMap())
		return false;
	if (TheGlobalData->m_xResolution == width && TheGlobalData->m_yResolution == height)
		return true;
	if (!TheDisplay->setDisplayMode(width, height, TheDisplay->getBitDepth(), TheDisplay->getWindowed()))
	{
		printf("The resolution %dx%d did not take\n", width, height);
		return false;
	}
	if (TheTacticalView != nullptr)
		TheTacticalView->forceRedraw();
	TheWritableGlobalData->m_xResolution = width;
	TheWritableGlobalData->m_yResolution = height;
	TheHeaderTemplateManager->onResolutionChanged();
	TheMouse->onResolutionChanged();
	const Bool inMatch = TheGameLogic->isInGame() && !TheGameLogic->isInShellGame();
	if (!inMatch)
		TheShell->recreateWindowLayouts();
	TheInGameUI->recreateControlBar();
	TheInGameUI->refreshCustomUiResources();
	if (inMatch)
	{
		if (Player* localPlayer = ThePlayerList != nullptr ? ThePlayerList->getLocalPlayer() : nullptr)
		{
			TheControlBar->setControlBarSchemeByPlayer(localPlayer);
			TheControlBar->initSpecialPowershortcutBar(localPlayer);
		}
		TheControlBar->hideCommunicator(FALSE);
		ShowControlBar(TRUE);
		TheControlBar->markUIDirty();
	}
	printf("The resolution is %dx%d\n", width, height);
	return true;
}

/// The value that follows the argument name anywhere in the arguments, which it takes off them.
const char* takeArgument(std::vector<char*>& args, const char* name)
{
	for (size_t i = 1; i + 1 < args.size(); ++i)
	{
		if (strcmp(args[i], name) != 0)
			continue;
		const char* value = args[i + 1];
		args.erase(args.begin() + i, args.begin() + i + 2);
		return value;
	}
	return nullptr;
}

/// The argument of that name, which stands alone, taken off the arguments.
bool takeFlag(std::vector<char*>& args, const char* name)
{
	for (size_t i = 1; i < args.size(); ++i)
	{
		if (strcmp(args[i], name) != 0)
			continue;
		args.erase(args.begin() + i);
		return true;
	}
	return false;
}

/// The output of the engine (printf, the log of the device) into the file the caller names.
void redirectOutput(const char* file)
{
	const int out = open(file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (out < 0)
		return;
	dup2(out, STDOUT_FILENO);
	dup2(out, STDERR_FILENO);
	close(out);
}

// ---- A crash of the engine in its own output: the signal and its stack, with the names of the functions. ----

void onCrash(int signal, siginfo_t* info, void*)
{
	char line[160];
	const int length = snprintf(line, sizeof(line), "CRASH: signal %d (code %d) at %p\n", signal, info != nullptr ? info->si_code : 0,
		info != nullptr ? info->si_addr : nullptr);
	write(STDERR_FILENO, line, static_cast<size_t>(length));
	void* frames[64];
	const int count = backtrace(frames, 64);
	backtrace_symbols_fd(frames, count, STDERR_FILENO);
	// The system's handler after ours: the process ends as a crash, with the system's report.
	struct sigaction fallback = {};
	fallback.sa_handler = SIG_DFL;
	sigaction(signal, &fallback, nullptr);
	raise(signal);
}

void catchCrashes()
{
	struct sigaction action = {};
	action.sa_sigaction = onCrash;
	action.sa_flags = SA_SIGINFO;
	sigemptyset(&action.sa_mask);
	for (int signal : { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT })
		sigaction(signal, &action, nullptr);
	// A socket that the other side closed is an error of its call, not the end of the engine.
	::signal(SIGPIPE, SIG_IGN);
}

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
	printf("The engine quit with %d\n", exitcode);
	fflush(stdout);
}

/// The arguments of the program, with what the app takes of them itself already taken off.
std::vector<std::string> theArguments;

int engineMain(void*)
{
	std::vector<std::string> storage = theArguments;
	std::vector<char*> args;
	static char program[] = "commanders";
	args.push_back(program);
	for (std::string& arg : storage)
		args.push_back(arg.data());

	AsciiString zh;
	AsciiString generals;
	AsciiString language = "english";
	bool zhGiven = false, generalsGiven = false;
	for (bool taken = true; taken;)
	{
		taken = false;
		if (const char* value = takeArgument(args, "--zh")) { zh = value; zhGiven = true; taken = true; }
		if (const char* value = takeArgument(args, "--generals")) { generals = value; generalsGiven = true; taken = true; }
		if (const char* value = takeArgument(args, "--language")) { language = value; taken = true; }
		if (const char* value = takeArgument(args, "--detail")) { theStartDetail = atoi(value); taken = true; }
		if (const char* value = takeArgument(args, "--resolution")) { sscanf(value, "%dx%d", &theStartWidth, &theStartHeight); taken = true; }
		if (const char* value = takeArgument(args, "--mute")) { theMuted = strcmp(value, "0") != 0; taken = true; }
		// The modern renderer (dx8modern.h), as the engine page's: --modern 0 draws as Direct3D 8 does, for a comparison; 1
		// has every part of it on, another number is the sum of its parts that are on (DX8Modern::Feature).
		if (const char* value = takeArgument(args, "--modern")) { DX8Modern::Set_Wanted((unsigned)atoi(value)); taken = true; }
		// The threads of the game's pool beside the engine's (COMMANDERS_POOL_THREADS): --pool 0 keeps their work on the
		// engine's thread, for a comparison.
		if (const char* value = takeArgument(args, "--pool")) { setenv("COMMANDERS_POOL_THREADS", value, 1); taken = true; }
	}
	// The shell gives the desktop's arguments (EngineHost.cpp): the game's folder in -setCwd, the size in -xres and
	// -yres, which the engine takes itself too.
	bool shellCwd = false;
	for (size_t i = 1; i + 1 < args.size(); ++i)
	{
		if (strcmp(args[i], "-setCwd") == 0)
		{
			shellCwd = true;
			if (!zhGiven)
				zh = args[i + 1];
		}
		else if (strcmp(args[i], "-xres") == 0 && theStartWidth <= 0)
			theStartWidth = atoi(args[i + 1]);
		else if (strcmp(args[i], "-yres") == 0 && theStartHeight <= 0)
			theStartHeight = atoi(args[i + 1]);
	}
	if (zh.isEmpty())
	{
		printf("No folder of Zero Hour: --zh <folder>\n");
		return 1;
	}
	if (!zh.endsWith("/"))
		zh.concat('/');
	// The engine finds its archives in the current folder.
	if (chdir(zh.str()) != 0)
	{
		printf("The folder of Zero Hour %s is not there\n", zh.str());
		return 1;
	}

	// The player's zip of the game, whose descriptor the shell handed over (macos/shell/GameZipMac.mm): its files stand
	// for those of the game folder, read in place (MacGameZip.cpp), as in the app for Android. The folder on the disk
	// then holds none of the game, only what the game writes. The folder by the name the system has for it, which the
	// paths without a folder are made of too.
	if (const char* given = getenv("COMMANDERS_GAME_ZIP_FD"))
	{
		const int zip = atoi(given);
		char folder[PATH_MAX];
		const bool named = getcwd(folder, sizeof(folder)) != nullptr;
		const std::string problem = zip > 2 ? game_zip::open(zip, named ? folder : zh.str()) : std::string("unreadable");
		if (zip > 2)
			close(zip);
		if (problem.empty())
		{
			if (named)
			{
				zh = folder;
				zh.concat('/');
			}
			printf("The game is read from the player's zip in place: %.1f GB\n", game_zip::zipSize() / 1e9);
		}
		else
			printf("The player's zip is no game here (%s): the folder on the disk serves\n", problem.c_str());
	}

	if (!generalsGiven)
	{
		generals = zh;
		generals.concat("ZH_Generals/");
	}
	if (!generals.endsWith("/"))
		generals.concat('/');

	// The registry, as an install of Zero Hour leaves it.
	const char* zhKey = "SOFTWARE\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour";
	web_registry_set("SOFTWARE\\Electronic Arts\\EA Games\\Generals", "InstallPath", generals.str());
	web_registry_set(zhKey, "InstallPath", zh.str());
	web_registry_set(zhKey, "Language", language.str());
	web_registry_set_dword(zhKey, "Version", 0x10004);
	web_registry_set_dword(zhKey, "MapPackVersion", 0x10000);

	// No intro: the lobby is the menu, as in the browser (WebMain.cpp).
	static char noLogo[] = "-nologo";
	args.push_back(noLogo);
	// The game's folder stays the current one: without -setCwd the command line makes it the folder of the program
	// (CommandLine::parseCommandLineForStartup).
	static char setCwd[] = "-setCwd";
	static std::string cwd;
	cwd = zh.str();
	if (!shellCwd)
	{
		args.push_back(setCwd);
		args.push_back(cwd.data());
	}
	static std::vector<char*> arguments;
	arguments = args;
	arguments.push_back(nullptr);
	__argc = static_cast<int>(args.size());
	__argv = arguments.data();

	TheAsciiStringCriticalSection = &theAsciiStrings;
	TheUnicodeStringCriticalSection = &theUnicodeStrings;
	TheDmaCriticalSection = &theDma;
	TheMemoryPoolCriticalSection = &theMemoryPools;

	initMemoryManager();
	CommandLine::parseCommandLineForStartup();
	printf("The logic steps %d frames a second\n", GetLogicFramesPerSecond());
	// The log of the game in the user data, before the game data exist, as WinMain opens it.
	GameLog::open(GlobalData::buildOwnUserDataPath().str());

	TheVersion = NEW Version;
	TheVersion->setVersion(VERSION_MAJOR, VERSION_MINOR, VERSION_BUILDNUM, 0, AsciiString(""), AsciiString(""),
		AsciiString(__TIME__), AsciiString(__DATE__));

	rts::ClientInstance::initialize();

	TheFramePacer = new FramePacer();
	TheFramePacer->enableFramesPerSecondLimit(TRUE);
	TheGameEngine = CreateGameEngine();
	TheGameEngine->setIsActive(TRUE);
	printf("The engine starts: build %s%s of %s, commit date %s; Zero Hour in %s, Generals in %s, %s\n", GitShortSHA1,
		GitUncommittedChanges ? " with uncommitted changes" : "", WebBuildBranch[0] != '\0' ? WebBuildBranch : "no branch", GitCommitDate,
		zh.str(), generals.str(), language.str());
	TheGameEngine->init();
	if (theStartDetail >= STATIC_GAME_LOD_LOW && theStartDetail <= STATIC_GAME_LOD_VERY_HIGH && TheGameLODManager != nullptr)
	{
		TheGameLODManager->setStaticLODLevel(static_cast<StaticGameLODLevel>(theStartDetail));
	}
	// The resolution: the one asked for, else the size of the window's view.
	if (theStartWidth <= 0 || theStartHeight <= 0)
		MacWindow_pixelSize(&theStartWidth, &theStartHeight);
	if (theStartWidth > 0 && theStartHeight > 0)
		setResolution(theStartWidth, theStartHeight);
	if (theMuted && TheAudio != nullptr)
		TheAudio->setOn(false, AudioAffect_All);
	printf("The engine is ready, the data of the game have the checksum %08X\n", static_cast<unsigned>(TheGlobalData->m_iniCRC));
	fflush(stdout);

	// A match from the command line, as the client of the desktop takes it: -authoritativeClient <config>.
	if (AuthoritativeClient::isRequested())
		AuthoritativeClient::startGame();

	// The loop of GameEngine::execute, with the input of the window between the frames, and the frames of each 10 s in
	// the output.
	double statsSince = emscripten_get_now();
	int statsFrames = 0;
	double statsCpuMs = threadCpuMs();
	while (!TheGameEngine->getQuitting())
	{
		const double now = emscripten_get_now();
		if (now - statsSince >= 10000.0)
		{
			printf("Frames: %.1f a second over %.0f s, %dx%d\n", statsFrames * 1000.0 / (now - statsSince), (now - statsSince) / 1000.0,
				TheGlobalData->m_xResolution, TheGlobalData->m_yResolution);
			// What the device did a frame (web/device/WebDeviceStats.h): its draws and their time, the uploads, the targets.
			if (statsFrames > 0)
			{
				const double frames = statsFrames;
				printf("Device: a frame %.0f draws in %.1f ms, %.0f KB given to the GPU, %.0f buffer and %.0f texture updates, %.1f targets, %.1f clears\n",
					theDeviceStats.draws / frames, theDeviceStats.drawMs / frames, theDeviceStats.uploadBytes / 1024.0 / frames,
					theDeviceStats.bufferUpdates / frames, theDeviceStats.textureUpdates / frames, theDeviceStats.targets / frames,
					theDeviceStats.clears / frames);
				// What the GPU took for a frame, by its timestamps around each pass (WebGpuDevice.cpp), as the page's card says.
				if (theDeviceStats.gpuFrames > 0)
					printf("GPU: %.2f ms a frame, %d frames measured\n", theDeviceStats.gpuMs / theDeviceStats.gpuFrames, theDeviceStats.gpuFrames);
				// What the engine's thread worked a frame, and what the window's surface made the render thread wait: a frame
				// longer than the work of both threads waits for the window server or for the GPU.
				printf("Engine: its thread worked %.2f ms a frame\n", (threadCpuMs() - statsCpuMs) / frames);
				MacSurfaceTimes surface;
				if (MacDevice_surfaceTimes(&surface))
				{
					const double seconds = (now - statsSince) / 1000.0;
					printf("Surface: %.1f frames a second to the window, %.1f not shown (no texture of the window was ready); "
						"%.2f ms a frame waiting for a texture, %.2f ms presenting\n", surface.frames / seconds, surface.notShown / seconds,
						surface.textureMs, surface.presentMs);
				}
			}
			statsCpuMs = threadCpuMs();
			theDeviceStats = WebDeviceStats();
			statsSince = now;
			statsFrames = 0;
			MacAudio_report();
			fflush(stdout);
		}
		++statsFrames;
		// The player closed the window or quit the app.
		if (MacApp_quitRequested())
		{
			TheGameEngine->setQuitting(TRUE);
			break;
		}
		applyInput();
		MacAudio_update();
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
		TheFramePacer->update();
		// What Metal left to this thread's pool in the frame (the device's calls that the engine waits for run here).
		MacDevice_endFrame();
	}
	shutdown(0);
	return 0;
}

/// The lines of Contents/Resources/arguments.txt of the app's bundle, for an app opened without arguments.
std::vector<std::string> bundleArguments()
{
	std::vector<std::string> lines;
	char path[PATH_MAX];
	uint32_t size = sizeof(path);
	if (_NSGetExecutablePath(path, &size) != 0)
		return lines;
	std::string file = path;
	const size_t slash = file.rfind('/');
	if (slash == std::string::npos)
		return lines;
	file = file.substr(0, slash) + "/../Resources/arguments.txt";
	FILE* in = fopen(file.c_str(), "r");
	if (in == nullptr)
		return lines;
	char line[4096];
	while (fgets(line, sizeof(line), in) != nullptr)
	{
		std::string text = line;
		while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
			text.pop_back();
		if (!text.empty() && text[0] != '#')
			lines.push_back(text);
	}
	fclose(in);
	return lines;
}
} // namespace

int main(int argc, char** argv)
{
	std::vector<std::string> given(argv + 1, argv + argc);
	// The Finder gives an app it opens no arguments of ours (an old system gave -psn_...).
	if (given.empty() || (given.size() == 1 && given[0].rfind("-psn_", 0) == 0))
		given = bundleArguments();

	// What is the app's, not the engine's.
	MacAppOptions options;
	std::string snapshots;
	std::vector<std::string> rest;
	for (size_t i = 0; i < given.size(); ++i)
	{
		const std::string& arg = given[i];
		const bool hasValue = i + 1 < given.size();
		if (arg == "--headless")
			options.headless = true;
		else if (arg == "--fullscreen")
			options.fullscreen = true;
		else if (arg == "--window-hidden")
			options.hidden = true;
		else if (arg == "-lobbyShell")
		{
			// The engine under the app's shell (macos/shell): the game's argument, which the app follows too.
			options.shell = true;
			rest.push_back(arg);
		}
		else if (arg == "--window" && hasValue)
			sscanf(given[++i].c_str(), "%dx%d", &options.width, &options.height);
		else if (arg == "--log" && hasValue)
			redirectOutput(given[++i].c_str());
		else if (arg == "--snapshots" && hasValue)
			snapshots = given[++i];
		else if (arg == "--env" && hasValue)
		{
			// A variable of the environment for the engine, NAME=VALUE (COMMANDERS_GPU_VSYNC=1, say).
			const std::string pair = given[++i];
			const size_t equals = pair.find('=');
			if (equals != std::string::npos)
				setenv(pair.substr(0, equals).c_str(), pair.substr(equals + 1).c_str(), 1);
		}
		else
			rest.push_back(arg);
	}
	theArguments = rest;
	setvbuf(stdout, nullptr, _IOLBF, 0);
	setvbuf(stderr, nullptr, _IONBF, 0);
	catchCrashes();
	// The render thread of the device (dx8threaded.cpp), unless the environment says no: COMMANDERS_RENDER_THREAD=0.
	setenv("COMMANDERS_RENDER_THREAD", "1", 0);
	MacDevice_setHeadless(options.headless);
	MacAudio_setSilent(options.headless || options.hidden);
	if (!snapshots.empty())
		MacDevice_setSnapshotFolder(snapshots.c_str());
	const int code = MacApp_run(options, engineMain, nullptr);
	// The process ends here, without the destructors of its static objects: the engine's memory manager, which every
	// new and delete of the program goes through (the system's libraries' too), is gone with the engine.
	fflush(stdout);
	_exit(code);
}
