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

// TheSuperHackers @feature tedovichka 02/11/2026 The log of a run of the game, see GameLog.h.

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/GameLog.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#include <psapi.h>
#endif

#include "gitinfo.h"

namespace
{
	FILE* s_file = nullptr;
	std::mutex s_mutex;
	std::chrono::steady_clock::time_point s_start;
	std::chrono::steady_clock::time_point s_lastStatistics;
	std::string s_path;
	std::set<std::string> s_looseFiles;
	const size_t MAX_LOOSE_FILES_LOGGED = 64;

	void writeLocked(const char* line)
	{
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s_start).count();
		fprintf(s_file, "[%9.3f] %s\n", seconds, line);
		fflush(s_file);
	}

#ifdef _WIN32
	// The logs of older runs, the oldest first.
	std::vector<std::string> listLogs(const std::string& folder)
	{
		std::vector<std::string> names;
		WIN32_FIND_DATAA found;
		HANDLE find = FindFirstFileA((folder + "game-*.log").c_str(), &found);
		if (find != INVALID_HANDLE_VALUE)
		{
			do
				names.push_back(found.cFileName);
			while (FindNextFileA(find, &found));
			FindClose(find);
		}
		std::sort(names.begin(), names.end());
		return names;
	}

	void writeSystem()
	{
		char line[512];
		HMODULE ntdll = GetModuleHandleA("ntdll.dll");
		typedef LONG (WINAPI *RtlGetVersionType)(OSVERSIONINFOW*);
		RtlGetVersionType rtlGetVersion = ntdll != nullptr ? (RtlGetVersionType)GetProcAddress(ntdll, "RtlGetVersion") : nullptr;
		OSVERSIONINFOW version = {};
		version.dwOSVersionInfoSize = sizeof(version);
		if (rtlGetVersion != nullptr && rtlGetVersion(&version) == 0)
		{
			snprintf(line, sizeof(line), "Windows %lu.%lu build %lu", version.dwMajorVersion, version.dwMinorVersion, version.dwBuildNumber);
			writeLocked(line);
		}
		// Wine and Proton tell their version, and the system they run on.
		typedef const char* (CDECL *WineGetVersionType)();
		typedef void (CDECL *WineGetHostVersionType)(const char**, const char**);
		WineGetVersionType wineGetVersion = ntdll != nullptr ? (WineGetVersionType)GetProcAddress(ntdll, "wine_get_version") : nullptr;
		WineGetHostVersionType wineGetHostVersion = ntdll != nullptr ? (WineGetHostVersionType)GetProcAddress(ntdll, "wine_get_host_version") : nullptr;
		if (wineGetVersion != nullptr)
		{
			const char* system = "";
			const char* release = "";
			if (wineGetHostVersion != nullptr)
				wineGetHostVersion(&system, &release);
			snprintf(line, sizeof(line), "Wine %s on %s %s", wineGetVersion(), system != nullptr ? system : "", release != nullptr ? release : "");
			writeLocked(line);
		}

		char processor[128] = "";
		HKEY key;
		if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &key) == ERROR_SUCCESS)
		{
			DWORD size = sizeof(processor) - 1;
			if (RegQueryValueExA(key, "ProcessorNameString", nullptr, nullptr, (LPBYTE)processor, &size) != ERROR_SUCCESS)
				processor[0] = '\0';
			processor[sizeof(processor) - 1] = '\0';
			RegCloseKey(key);
		}
		SYSTEM_INFO info;
		GetNativeSystemInfo(&info);
		MEMORYSTATUSEX memory = {};
		memory.dwLength = sizeof(memory);
		GlobalMemoryStatusEx(&memory);
		snprintf(line, sizeof(line), "Processor %s, %lu threads; memory %llu MB, %llu MB free; screen %dx%d",
			processor, info.dwNumberOfProcessors, memory.ullTotalPhys >> 20, memory.ullAvailPhys >> 20,
			GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
		writeLocked(line);

		char folder[MAX_PATH] = "";
		GetCurrentDirectoryA(sizeof(folder), folder);
		char exe[MAX_PATH] = "";
		GetModuleFileNameA(nullptr, exe, sizeof(exe));
		snprintf(line, sizeof(line), "Executable %s, working folder %s", exe, folder);
		writeLocked(line);
		std::string commandLine = "Command line: ";
		commandLine += GetCommandLineA();
		writeLocked(commandLine.c_str());
	}
#endif
}

void GameLog::open(const char* userDataFolder)
{
	std::lock_guard<std::mutex> lock(s_mutex);
	if (s_file != nullptr || userDataFolder == nullptr || userDataFolder[0] == '\0')
		return;
#ifdef _WIN32
	std::string folder = userDataFolder;
	if (folder.back() != '\\' && folder.back() != '/')
		folder += '\\';
	folder += "Logs\\";
	CreateDirectoryA(folder.c_str(), nullptr);

	// Room for the new one.
	std::vector<std::string> old = listLogs(folder);
	for (size_t i = 0; i + MAX_FILES <= old.size(); ++i)
		DeleteFileA((folder + old[i]).c_str());

	const time_t now = time(nullptr);
	struct tm local;
	localtime_s(&local, &now);
	char name[96];
	snprintf(name, sizeof(name), "game-%04d%02d%02d-%02d%02d%02d-pid%lu.log", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
		local.tm_hour, local.tm_min, local.tm_sec, GetCurrentProcessId());
	s_path = folder + name;
	s_file = fopen(s_path.c_str(), "w");
	if (s_file == nullptr)
	{
		s_path.clear();
		return;
	}
	s_start = s_lastStatistics = std::chrono::steady_clock::now();

	char line[256];
	snprintf(line, sizeof(line), "Commanders Online game %s%s, commit of %s; started %04d-%02d-%02d %02d:%02d:%02d", GitShortSHA1,
		GitUncommittedChanges ? " with uncommitted changes" : "", GitCommitDate, local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
		local.tm_hour, local.tm_min, local.tm_sec);
	writeLocked(line);
	writeSystem();
	snprintf(line, sizeof(line), "User data in %s", userDataFolder);
	writeLocked(line);
#endif
}

Bool GameLog::isOpen()
{
	return s_file != nullptr;
}

const char* GameLog::getPath()
{
	return s_path.c_str();
}

void GameLog::writeLine(const char* line)
{
	if (s_file == nullptr || line == nullptr)
		return;
	std::lock_guard<std::mutex> lock(s_mutex);
	if (s_file != nullptr)
		writeLocked(line);
}

void GameLog::write(const char* format, ...)
{
	if (s_file == nullptr)
		return;
	char line[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	writeLine(line);
}

void GameLog::noteLooseFile(const char* path)
{
	if (s_file == nullptr || path == nullptr)
		return;
	std::string key = path;
	std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return (char)(c == '/' ? '\\' : std::tolower(c)); });
	std::lock_guard<std::mutex> lock(s_mutex);
	if (s_file == nullptr || !s_looseFiles.insert(key).second || s_looseFiles.size() > MAX_LOOSE_FILES_LOGGED)
		return;
	std::string line = "Loose file read from the disk, over the archives: ";
	line += path;
	writeLocked(line.c_str());
}

void GameLog::update(UnsignedInt logicFrame, Int objectCount, Real framesPerSecond)
{
	if (s_file == nullptr)
		return;
	const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
	if (now - s_lastStatistics < std::chrono::seconds(60))
		return;
	s_lastStatistics = now;
#ifdef _WIN32
	// The game is a program of 32 bits: its address space runs out long before the memory of the computer.
	MEMORYSTATUSEX memory = {};
	memory.dwLength = sizeof(memory);
	GlobalMemoryStatusEx(&memory);
	PROCESS_MEMORY_COUNTERS counters = {};
	counters.cb = sizeof(counters);
	typedef BOOL (WINAPI *GetProcessMemoryInfoType)(HANDLE, PROCESS_MEMORY_COUNTERS*, DWORD);
	static GetProcessMemoryInfoType getProcessMemoryInfo =
		(GetProcessMemoryInfoType)GetProcAddress(GetModuleHandleA("kernel32.dll"), "K32GetProcessMemoryInfo");
	if (getProcessMemoryInfo != nullptr)
		getProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
	write("%.1f frames a second, logic frame %u, %d objects; memory %lu MB, address space %llu of %llu MB in use",
		framesPerSecond, logicFrame, objectCount, (unsigned long)(counters.WorkingSetSize >> 20),
		(memory.ullTotalVirtual - memory.ullAvailVirtual) >> 20, memory.ullTotalVirtual >> 20);
#else
	write("%.1f frames a second, logic frame %u, %d objects", framesPerSecond, logicFrame, objectCount);
#endif
}

void GameLog::close(Int exitCode)
{
	if (s_file == nullptr)
		return;
	const size_t loose = s_looseFiles.size();
	if (loose > MAX_LOOSE_FILES_LOGGED)
		write("%u loose files of Data in all", (unsigned)loose);
	write("Exit, code %d", exitCode);
	std::lock_guard<std::mutex> lock(s_mutex);
	fclose(s_file);
	s_file = nullptr;
}
