// The entry point of the Linux server: what WinMain does for a server, without the window, the
// splash, the crash dumps of Windows and the check for a game that runs already.
#include "PreRTS.h"

#include "BuildVersion.h"
#include "Common/CommandLine.h"
#include "Common/CriticalSection.h"
#include "Common/GameMemory.h"
#include "Common/version.h"

extern Int GameMain();

// What WinMain defines for the engine: the window, which the server does not have, and the files of
// the texts of the game.
HINSTANCE ApplicationHInstance = nullptr;
HWND ApplicationHWnd = nullptr;
const Char *g_strFile = "data\\Generals.str";
const Char *g_csfFile = "data\\%s\\Generals.csf";

int main(int argc, char** argv)
{
	__argc = argc;
	__argv = argv;

	static CriticalSection asciiStrings, unicodeStrings, dma, memoryPools;
	TheAsciiStringCriticalSection = &asciiStrings;
	TheUnicodeStringCriticalSection = &unicodeStrings;
	TheDmaCriticalSection = &dma;
	TheMemoryPoolCriticalSection = &memoryPools;

	initMemoryManager();
	CommandLine::parseCommandLineForStartup();

	TheVersion = NEW Version;
	TheVersion->setVersion(VERSION_MAJOR, VERSION_MINOR, VERSION_BUILDNUM, 0, AsciiString(""), AsciiString(""),
		AsciiString(__TIME__), AsciiString(__DATE__));

	const Int exitcode = GameMain();

	delete TheVersion;
	TheVersion = nullptr;
	shutdownMemoryManager();

	// As WinMain: the memory that the static objects free after main takes no lock of the sections.
	TheAsciiStringCriticalSection = nullptr;
	TheUnicodeStringCriticalSection = nullptr;
	TheDmaCriticalSection = nullptr;
	TheMemoryPoolCriticalSection = nullptr;
	return exitcode;
}
