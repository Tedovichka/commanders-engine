// The entry point of the engine in the Android app: what WinMain and GameMain do, and what WebMain.cpp does in the
// browser, in a thread of the engine's process (EngineService.java), see docs/android/PLAN.md. The shell of the app runs
// the engine as the desktop shell runs CommandersEngine.exe:
//   --zh <folder> --generals <folder> --language <name> [--log <file>] [arguments of the game: -lobbyFrontend <port>
//   -lobbyShell -userDataDir <folder> -mod <folder> ...]
// The game's window is the Surface of the shell's SurfaceView, which comes over Binder (AndroidEgl.cpp); the mouse, the
// keys and the fingers come as the calls of web/device/WebInput.cpp, queued from the shell's thread for the engine's.
#include "PreRTS.h"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <unwind.h>

#include <mutex>
#include <string>
#include <thread>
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
#include "AndroidAudio.h"
#include "WebDeviceStats.h"
#include <emscripten.h>
#include "AndroidEgl.h"
#include "AndroidProfiler.h"
#include "AndroidGameZip.h"
#include "GameZip.h"
#include "AndroidStreamRing.h"

/// The GL memory of the textures by their format (web/device/WebD3D8Resources.cpp).
void WebTextures_report();
#include "AndroidJni.h"

#define VERSION_MAJOR 1
#define VERSION_MINOR 4
#define VERSION_BUILDNUM 601

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "CommandersEngine", __VA_ARGS__)

// What WinMain defines for the engine. The window is the shell's Surface, which has no handle of Windows: the engine only
// passes it along.
static int theSurfaceWindow;
HINSTANCE ApplicationHInstance = nullptr;
HWND ApplicationHWnd = &theSurfaceWindow;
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
void web_input_camera_pan(int fromX, int fromY, int toX, int toY);
void web_input_camera_zoom(float factor);
void web_input_touch_mode(int on);
}

namespace
{
CriticalSection theAsciiStrings, theUnicodeStrings, theDma, theMemoryPools;

/// The shell's input, queued by its thread (EngineService's Binder) for the engine's: six numbers an event.
enum InputKind
{
	INPUT_MOUSE = 1,        ///< message, x, y, buttons, wheel: as WebInput's mouse
	INPUT_MOUSE_OUTSIDE = 2,
	INPUT_KEY = 3,          ///< scan code (DIK_*), down, caps lock
	INPUT_RELEASE_KEYS = 4,
	INPUT_CAMERA_PAN = 5,   ///< from x, from y, to x, to y
	INPUT_CAMERA_ZOOM = 6,  ///< the factor in millionths
	INPUT_TOUCH_MODE = 7,   ///< on
};
const int INPUT_FIELDS = 6;
std::mutex theInputMutex;
std::vector<int> theInput;

/// The drawing that a missing Surface switched off, which its return switches on again.
bool theRenderOffForNoWindow = false;

/// The resolution the shell asks for (--resolution WxH), else the size of the Surface the engine finds at its start.
int theStartWidth = 0;
int theStartHeight = 0;
/// The detail level of the start (--detail 0 to 3), -1 for the player's options; no sound (--mute 1).
int theStartDetail = -1;
bool theMuted = false;

void applyInput()
{
	std::vector<int> input;
	{
		std::lock_guard<std::mutex> lock(theInputMutex);
		input.swap(theInput);
	}
	for (size_t i = 0; i + INPUT_FIELDS <= input.size(); i += INPUT_FIELDS)
	{
		const int* e = &input[i];
		switch (e[0])
		{
		case INPUT_MOUSE:
			// Under the shell, what the window procedure of the Windows engine gives the lobby's frontend before the game (as
			// the macOS app's main does, 9a2f455ee): a click on a button of the strips that the game draws (STOP of the
			// benchmark, AGREE of a pause) is the strip's, a tap of a finger as a click of the mouse. Without it STOP did
			// nothing in the app.
			if (e[1] != WM_MOUSEWHEEL && LobbyFrontend::isShell()
				&& LobbyFrontend::handleWindowMessage(nullptr, static_cast<UINT>(e[1]), static_cast<WPARAM>(e[4]), MAKELPARAM(e[2], e[3])))
				break;
			web_input_mouse(e[1], e[2], e[3], e[4], e[5]);
			break;
		case INPUT_MOUSE_OUTSIDE: web_input_mouse_outside(); break;
		case INPUT_KEY: web_input_key(e[1], e[2], e[3]); break;
		case INPUT_RELEASE_KEYS: web_input_release_keys(); break;
		case INPUT_CAMERA_PAN: web_input_camera_pan(e[1], e[2], e[3], e[4]); break;
		case INPUT_CAMERA_ZOOM: web_input_camera_zoom(static_cast<float>(e[1]) / 1000000.0f); break;
		case INPUT_TOUCH_MODE: web_input_touch_mode(e[1]); break;
		}
	}
}

/// The Surface came or went: without one the frames go on, with the logic and the network, and draw nothing.
void followWindow()
{
	// The surfaces are the context's, which the render thread has when it runs: the change goes there, after every call
	// of the device before it, only when there is one.
	bool changed = false;
	if (AndroidEgl_pending())
		DX8Threaded::RunOnThread([](void* context) { *static_cast<bool*>(context) = AndroidEgl_update(); }, &changed);
	if (!changed || TheWritableGlobalData == nullptr)
		return;
	if (!AndroidEgl_hasWindow())
	{
		if (!TheGlobalData->m_disableRender)
		{
			TheWritableGlobalData->m_disableRender = true;
			theRenderOffForNoWindow = true;
		}
		printf("The Surface went: the frames go on without drawing\n");
	}
	else
	{
		if (theRenderOffForNoWindow)
			TheWritableGlobalData->m_disableRender = false;
		theRenderOffForNoWindow = false;
		printf("The Surface came: the frames draw again\n");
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

/// The output of the engine (printf, the log of the game) into the file the shell names, as the desktop shell takes the
/// output of its engine, and into the log of Android.
void redirectOutput(const char* file)
{
	int fds[2];
	if (pipe(fds) != 0)
		return;
	const int out = file != nullptr ? open(file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
	setvbuf(stdout, nullptr, _IOLBF, 0);
	setvbuf(stderr, nullptr, _IONBF, 0);
	dup2(fds[1], STDOUT_FILENO);
	dup2(fds[1], STDERR_FILENO);
	close(fds[1]);
	std::thread([read = fds[0], out]()
	{
		char buffer[4096];
		std::string line;
		for (;;)
		{
			const ssize_t count = ::read(read, buffer, sizeof(buffer));
			if (count <= 0)
				break;
			if (out >= 0)
				::write(out, buffer, static_cast<size_t>(count));
			line.append(buffer, static_cast<size_t>(count));
			size_t end;
			while ((end = line.find('\n')) != std::string::npos)
			{
				__android_log_print(ANDROID_LOG_INFO, "CommandersEngine", "%s", line.substr(0, end).c_str());
				line.erase(0, end + 1);
			}
		}
	}).detach();
}

// ---- A crash of the engine in its own log ----
// The system's crash dump goes to the log of the system, which the shell does not read: the engine writes the signal and
// its stack into its own output (the file of --log and logcat), as offsets in its library for llvm-addr2line of the build.

struct Backtrace
{
	void** frames;
	int count;
	int max;
};

_Unwind_Reason_Code backtraceStep(struct _Unwind_Context* context, void* data)
{
	Backtrace* trace = static_cast<Backtrace*>(data);
	const uintptr_t pc = _Unwind_GetIP(context);
	if (pc != 0 && trace->count < trace->max)
		trace->frames[trace->count++] = reinterpret_cast<void*>(pc);
	return trace->count < trace->max ? _URC_NO_REASON : _URC_END_OF_STACK;
}

void onCrash(int signal, siginfo_t* info, void* context)
{
	void* frames[48];
	Backtrace trace = { frames, 0, 48 };
	_Unwind_Backtrace(backtraceStep, &trace);
	char line[512];
	snprintf(line, sizeof(line), "CRASH: signal %d (code %d) at %p", signal, info != nullptr ? info->si_code : 0,
		info != nullptr ? info->si_addr : nullptr);
	__android_log_write(ANDROID_LOG_FATAL, "CommandersEngine", line);
	dprintf(STDERR_FILENO, "%s\n", line);
#if defined(__aarch64__)
	if (context != nullptr)
	{
		const mcontext_t& m = static_cast<ucontext_t*>(context)->uc_mcontext;
		for (int r = 0; r < 31; r += 4)
		{
			snprintf(line, sizeof(line), "CRASH:   x%-2d %016llx  x%-2d %016llx  x%-2d %016llx  x%-2d %016llx", r, (unsigned long long)m.regs[r],
				r + 1, (unsigned long long)(r + 1 < 31 ? m.regs[r + 1] : 0), r + 2, (unsigned long long)(r + 2 < 31 ? m.regs[r + 2] : 0),
				r + 3, (unsigned long long)(r + 3 < 31 ? m.regs[r + 3] : m.sp));
			dprintf(STDERR_FILENO, "%s\n", line);
		}
	}
#endif
	for (int i = 0; i < trace.count; ++i)
	{
		Dl_info where = {};
		const bool known = dladdr(frames[i], &where) != 0 && where.dli_fbase != nullptr;
		snprintf(line, sizeof(line), "CRASH:   #%02d pc %p %s+0x%zx %s", i, frames[i], known && where.dli_fname ? where.dli_fname : "?",
			known ? static_cast<size_t>(static_cast<char*>(frames[i]) - static_cast<char*>(where.dli_fbase)) : 0,
			known && where.dli_sname ? where.dli_sname : "");
		__android_log_write(ANDROID_LOG_FATAL, "CommandersEngine", line);
		dprintf(STDERR_FILENO, "%s\n", line);
	}
	// The system's handler after ours: the process ends as a crash, which the shell sees.
	struct sigaction fallback = {};
	fallback.sa_handler = SIG_DFL;
	sigaction(signal, &fallback, nullptr);
	raise(signal);
}

void catchCrashes()
{
	struct sigaction action = {};
	action.sa_sigaction = onCrash;
	action.sa_flags = SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&action.sa_mask);
	for (int signal : { SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT })
		sigaction(signal, &action, nullptr);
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

int engineMain(std::vector<std::string> given)
{
	std::vector<std::string> storage = given;
	std::vector<char*> args;
	static char program[] = "commanders";
	args.push_back(program);
	for (std::string& arg : storage)
		args.push_back(arg.data());

	catchCrashes();
	AsciiString zh = "game/";
	AsciiString generals = "game/ZH_Generals/";
	AsciiString language = "english";
	for (bool taken = true; taken;)
	{
		taken = false;
		if (const char* value = takeArgument(args, "--zh")) { zh = value; taken = true; }
		if (const char* value = takeArgument(args, "--generals")) { generals = value; taken = true; }
		if (const char* value = takeArgument(args, "--language")) { language = value; taken = true; }
		if (const char* value = takeArgument(args, "--log")) { redirectOutput(value); taken = true; }
		if (const char* value = takeArgument(args, "--detail")) { theStartDetail = atoi(value); taken = true; }
		if (const char* value = takeArgument(args, "--resolution")) { sscanf(value, "%dx%d", &theStartWidth, &theStartHeight); taken = true; }
		if (const char* value = takeArgument(args, "--mute")) { theMuted = strcmp(value, "0") != 0; taken = true; }
		// The modern renderer (dx8modern.h), as the engine page's: --modern 0 draws as Direct3D 8 does, for a comparison; 1
		// has every part of it on, another number is the sum of its parts that are on (DX8Modern::Feature).
		if (const char* value = takeArgument(args, "--modern")) { DX8Modern::Set_Wanted((unsigned)atoi(value)); taken = true; }
		// The threads of the game's pool beside the engine's (COMMANDERS_POOL_THREADS): --pool 0 keeps their work on the
		// engine's thread, for a comparison.
		if (const char* value = takeArgument(args, "--pool")) { setenv("COMMANDERS_POOL_THREADS", value, 1); taken = true; }
		// A variable of the environment for the engine, NAME=VALUE (COMMANDERS_INI_TRACE=1 for INI.cpp, say).
		if (const char* value = takeArgument(args, "--env"))
		{
			const std::string pair = value;
			const size_t equals = pair.find('=');
			if (equals != std::string::npos)
				setenv(pair.substr(0, equals).c_str(), pair.substr(equals + 1).c_str(), 1);
			taken = true;
		}
	}
	// The shell of the app gives the desktop's arguments (EngineHost.cpp): the game's folder in -setCwd, the size in -xres
	// and -yres, which the engine takes itself too.
	bool zhGiven = false, generalsGiven = false;
	for (size_t i = 1; i < storage.size(); ++i)
	{
		zhGiven = zhGiven || storage[i - 1] == "--zh";
		generalsGiven = generalsGiven || storage[i - 1] == "--generals";
	}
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
	if (!zh.endsWith("/"))
		zh.concat('/');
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

	// The engine finds its archives in the current folder.
	if (chdir(zh.str()) != 0)
	{
		printf("The folder of Zero Hour %s is not there\n", zh.str());
		return 1;
	}

	// The player's zip of the game, which the shell handed over: its files stand for those of the game folder, read in
	// place (AndroidGameZip.cpp). The folder on the disk then holds none of the game.
	{
		const int zip = AndroidGameZip_takeDescriptor();
		if (zip >= 0)
		{
			char folder[PATH_MAX];
			const std::string problem = game_zip::open(zip, getcwd(folder, sizeof(folder)) != nullptr ? folder : zh.str());
			close(zip);
			if (problem.empty())
				printf("The game is read from the player's zip in place: %.1f GB\n", game_zip::zipSize() / 1e9);
			else
				printf("The player's zip is no game here (%s): the folder on the disk serves\n", problem.c_str());
		}
	}

	// No intro: the shell shows the lobby, as in the browser (WebMain.cpp).
	static char noLogo[] = "-nologo";
	args.push_back(noLogo);
	// The game's folder stays the current one: without -setCwd the command line makes it the folder of the program,
	// which is Android's app_process in /system/bin (CommandLine::parseCommandLineForStartup).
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
	// The resolution: the shell's, else the size of the Surface the engine starts with.
	if (theStartWidth <= 0 || theStartHeight <= 0)
		AndroidEgl_windowSize(&theStartWidth, &theStartHeight);
	if (theStartWidth > 0 && theStartHeight > 0)
		setResolution(theStartWidth, theStartHeight);
	if (theMuted && TheAudio != nullptr)
		TheAudio->setOn(false, AudioAffect_All);
	printf("The engine is ready, the data of the game have the checksum %08X\n", static_cast<unsigned>(TheGlobalData->m_iniCRC));
	fflush(stdout);

	// A match from the command line, as the client of the desktop takes it: -authoritativeClient <config>.
	if (AuthoritativeClient::isRequested())
		AuthoritativeClient::startGame();

	// The loop of GameEngine::execute, with the Surface and the input of the shell between the frames, and the frames of
	// each 10 s in the output.
	double statsSince = emscripten_get_now();
	int statsFrames = 0;
	AndroidProfiler_start("engine");
	if (DX8Threaded::Device() != nullptr)
		DX8Threaded::RunOnThread([](void*) { AndroidProfiler_start("render"); }, nullptr);
	while (!TheGameEngine->getQuitting())
	{
		const double now = emscripten_get_now();
		if (now - statsSince >= 10000.0)
		{
			printf("Frames: %.1f a second over %.0f s, %dx%d%s\n", statsFrames * 1000.0 / (now - statsSince), (now - statsSince) / 1000.0,
				TheGlobalData->m_xResolution, TheGlobalData->m_yResolution, AndroidEgl_hasWindow() ? "" : ", not drawn");
			// What the device did a frame (web/device/WebDeviceStats.h): its draws and their time, the uploads, the targets.
			if (statsFrames > 0)
			{
				const double frames = statsFrames;
				printf("Device: a frame %.0f draws in %.1f ms, %.0f KB given to GL, %.0f buffer and %.0f texture updates, %.1f targets, %.1f clears\n",
					theDeviceStats.draws / frames, theDeviceStats.drawMs / frames, theDeviceStats.uploadBytes / 1024.0 / frames,
					theDeviceStats.bufferUpdates / frames, theDeviceStats.textureUpdates / frames, theDeviceStats.targets / frames,
					theDeviceStats.clears / frames);
			}
			theDeviceStats = WebDeviceStats();
			statsSince = now;
			statsFrames = 0;
			AndroidProfiler_report();
			AndroidStreamRings_report();
			AndroidAudio_report();
			WebTextures_report();
		}
		++statsFrames;
		followWindow();
		applyInput();
		AndroidAudio_update();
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
	}
	shutdown(0);
	return 0;
}
} // namespace

// ---- JNI: net.commandersonline.app.EngineService ----

extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_EngineService_nativeStart(JNIEnv* env, jclass, jobjectArray arguments)
{
	std::vector<std::string> args;
	const jsize count = env->GetArrayLength(arguments);
	for (jsize i = 0; i < count; ++i)
	{
		jstring text = static_cast<jstring>(env->GetObjectArrayElement(arguments, i));
		const char* chars = env->GetStringUTFChars(text, nullptr);
		args.emplace_back(chars);
		env->ReleaseStringUTFChars(text, chars);
		env->DeleteLocalRef(text);
	}
	// The engine's thread, with the stack of the game's main thread on Windows (its INI parsing recurses deeply).
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	pthread_attr_setstacksize(&attributes, 16u * 1024u * 1024u);
	pthread_t thread;
	auto* given = new std::vector<std::string>(std::move(args));
	pthread_create(&thread, &attributes, [](void* data) -> void*
	{
		std::unique_ptr<std::vector<std::string>> args(static_cast<std::vector<std::string>*>(data));
		AndroidJni_attachThread("CommandersEngine");
		const int code = engineMain(*args);
		LOG("The engine ended with %d", code);
		AndroidJni_engineEnded(code);
		return nullptr;
	}, given);
	pthread_detach(thread);
	pthread_attr_destroy(&attributes);
}

extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_EngineService_nativeSetSurface(JNIEnv* env, jclass, jobject surface)
{
	AndroidEgl_setWindow(surface != nullptr ? ANativeWindow_fromSurface(env, surface) : nullptr);
}

extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_EngineService_nativeInput(JNIEnv* env, jclass, jintArray events)
{
	const jsize count = env->GetArrayLength(events);
	if (count <= 0 || count % INPUT_FIELDS != 0)
		return;
	std::lock_guard<std::mutex> lock(theInputMutex);
	const size_t at = theInput.size();
	theInput.resize(at + static_cast<size_t>(count));
	env->GetIntArrayRegion(events, 0, count, &theInput[at]);
}
