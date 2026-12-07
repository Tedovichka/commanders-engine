// The part of the Windows API that the game server uses, on Linux: see win32_compat.h.
#include "win32_compat.h"

#include <cerrno>
#include <ctime>
#include <pthread.h>
#include <sys/time.h>
#include <sys/sysinfo.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <fnmatch.h>
#include <string>

DWORD GetLastError()
{
	return static_cast<DWORD>(errno);
}

static void fillSystemTime(SYSTEMTIME* time, const struct tm& parts, long milliseconds)
{
	time->wYear = static_cast<WORD>(parts.tm_year + 1900);
	time->wMonth = static_cast<WORD>(parts.tm_mon + 1);
	time->wDayOfWeek = static_cast<WORD>(parts.tm_wday);
	time->wDay = static_cast<WORD>(parts.tm_mday);
	time->wHour = static_cast<WORD>(parts.tm_hour);
	time->wMinute = static_cast<WORD>(parts.tm_min);
	time->wSecond = static_cast<WORD>(parts.tm_sec);
	time->wMilliseconds = static_cast<WORD>(milliseconds);
}

void GetLocalTime(SYSTEMTIME* time)
{
	struct timeval now;
	gettimeofday(&now, nullptr);
	struct tm parts;
	localtime_r(&now.tv_sec, &parts);
	fillSystemTime(time, parts, now.tv_usec / 1000);
}

void GetSystemTime(SYSTEMTIME* time)
{
	struct timeval now;
	gettimeofday(&now, nullptr);
	struct tm parts;
	gmtime_r(&now.tv_sec, &parts);
	fillSystemTime(time, parts, now.tv_usec / 1000);
}

static int64_t monotonicNanoseconds()
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return static_cast<int64_t>(now.tv_sec) * 1000000000 + now.tv_nsec;
}

BOOL QueryPerformanceCounter(LARGE_INTEGER* count)
{
	count->QuadPart = monotonicNanoseconds();
	return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency)
{
	frequency->QuadPart = 1000000000;
	return TRUE;
}

// A critical section of Windows may be entered again by the thread that holds it. Its mutex comes
// from malloc, not from the memory manager of the game, which is gone when the sections of main go.
void InitializeCriticalSection(CRITICAL_SECTION* section)
{
	pthread_mutexattr_t attributes;
	pthread_mutexattr_init(&attributes);
	pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_t* mutex = static_cast<pthread_mutex_t*>(malloc(sizeof(pthread_mutex_t)));
	pthread_mutex_init(mutex, &attributes);
	pthread_mutexattr_destroy(&attributes);
	section->mutex = mutex;
}

void DeleteCriticalSection(CRITICAL_SECTION* section)
{
	pthread_mutex_t* mutex = static_cast<pthread_mutex_t*>(section->mutex);
	if (mutex == nullptr)
		return;
	pthread_mutex_destroy(mutex);
	free(mutex);
	section->mutex = nullptr;
}

void EnterCriticalSection(CRITICAL_SECTION* section)
{
	pthread_mutex_lock(static_cast<pthread_mutex_t*>(section->mutex));
}

void LeaveCriticalSection(CRITICAL_SECTION* section)
{
	pthread_mutex_unlock(static_cast<pthread_mutex_t*>(section->mutex));
}

BOOL TryEnterCriticalSection(CRITICAL_SECTION* section)
{
	return pthread_mutex_trylock(static_cast<pthread_mutex_t*>(section->mutex)) == 0;
}

BOOL CloseHandle(HANDLE)
{
	return TRUE;
}

DWORD GetCurrentProcessId()
{
	return static_cast<DWORD>(getpid());
}

static char* unsignedToText(unsigned long long value, bool negative, char* buffer, int radix)
{
	char digits[72];
	int count = 0;
	do
	{
		const unsigned digit = static_cast<unsigned>(value % static_cast<unsigned>(radix));
		digits[count++] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10);
		value /= static_cast<unsigned>(radix);
	}
	while (value != 0);
	char* out = buffer;
	if (negative)
		*out++ = '-';
	while (count > 0)
		*out++ = digits[--count];
	*out = '\0';
	return buffer;
}

static char* signedToText(long long value, char* buffer, int radix)
{
	// Like MSVC: only base 10 writes a minus sign; other bases write the bits of the value.
	if (radix == 10 && value < 0)
		return unsignedToText(static_cast<unsigned long long>(-(value + 1)) + 1, true, buffer, radix);
	return unsignedToText(static_cast<unsigned long>(value), false, buffer, radix);
}

char* itoa(int value, char* buffer, int radix) { return signedToText(value, buffer, radix); }
char* _itoa(int value, char* buffer, int radix) { return signedToText(value, buffer, radix); }
char* ltoa(long value, char* buffer, int radix) { return signedToText(value, buffer, radix); }
char* _ltoa(long value, char* buffer, int radix) { return signedToText(value, buffer, radix); }
char* ultoa(unsigned long value, char* buffer, int radix) { return unsignedToText(value, false, buffer, radix); }

// The arguments of the program, which main sets, as the C runtime of Windows does.
int __argc = 0;
char** __argv = nullptr;

DWORD GetCurrentDirectory(DWORD size, char* buffer)
{
	if (buffer == nullptr || getcwd(buffer, size) == nullptr)
		return 0;
	return static_cast<DWORD>(strlen(buffer));
}

BOOL SetCurrentDirectory(const char* path)
{
	return chdir(path) == 0;
}

BOOL CreateDirectory(const char* path, void*)
{
	return mkdir(path, 0755) == 0;
}

BOOL DeleteFile(const char* path)
{
	return unlink(path) == 0;
}

BOOL CopyFile(const char* from, const char* to, BOOL failIfExists)
{
	FILE* in = fopen(from, "rb");
	if (in == nullptr)
		return FALSE;
	if (failIfExists && access(to, F_OK) == 0)
	{
		fclose(in);
		return FALSE;
	}
	FILE* out = fopen(to, "wb");
	if (out == nullptr)
	{
		fclose(in);
		return FALSE;
	}
	char buffer[65536];
	size_t read;
	bool ok = true;
	while ((read = fread(buffer, 1, sizeof(buffer), in)) > 0)
		ok = ok && fwrite(buffer, 1, read, out) == read;
	fclose(in);
	return fclose(out) == 0 && ok;
}

BOOL MoveFile(const char* from, const char* to)
{
	return rename(from, to) == 0;
}

DWORD GetFileAttributes(const char* path)
{
	struct stat info;
	if (stat(path, &info) != 0)
		return INVALID_FILE_ATTRIBUTES;
	return S_ISDIR(info.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}

DWORD GetModuleFileName(HMODULE, char* buffer, DWORD size)
{
	if (buffer == nullptr || size == 0)
		return 0;
	const ssize_t length = readlink("/proc/self/exe", buffer, size - 1);
	if (length < 0)
	{
		buffer[0] = '\0';
		return 0;
	}
	buffer[length] = '\0';
	return static_cast<DWORD>(length);
}

HMODULE GetModuleHandle(const char*)
{
	return nullptr;
}

HMODULE LoadLibrary(const char*)
{
	return nullptr;
}

FARPROC GetProcAddress(HMODULE, const char*)
{
	return nullptr;
}

BOOL FreeLibrary(HMODULE)
{
	return TRUE;
}

HGLOBAL GlobalAlloc(UINT flags, SIZE_T bytes)
{
	return (flags & GMEM_ZEROINIT) ? calloc(1, bytes) : malloc(bytes);
}

HGLOBAL GlobalFree(HGLOBAL memory)
{
	free(memory);
	return nullptr;
}

// No key of the registry is there.
#define ERROR_KEY_MISSING 2L
LONG RegOpenKeyEx(HKEY, const char*, DWORD, REGSAM, PHKEY result)
{
	if (result != nullptr)
		*result = nullptr;
	return ERROR_KEY_MISSING;
}

LONG RegCreateKeyEx(HKEY, const char*, DWORD, char*, DWORD, REGSAM, void*, PHKEY result, LPDWORD)
{
	if (result != nullptr)
		*result = nullptr;
	return ERROR_KEY_MISSING;
}

LONG RegQueryValueEx(HKEY, const char*, LPDWORD, LPDWORD, LPBYTE, LPDWORD)
{
	return ERROR_KEY_MISSING;
}

LONG RegSetValueEx(HKEY, const char*, DWORD, DWORD, const BYTE*, DWORD)
{
	return ERROR_KEY_MISSING;
}

LONG RegCloseKey(HKEY)
{
	return ERROR_SUCCESS;
}

int MessageBox(HWND, const char* text, const char* caption, UINT)
{
	fprintf(stderr, "%s: %s\n", caption != nullptr ? caption : "", text != nullptr ? text : "");
	return IDOK;
}

int MessageBoxW(HWND, const wchar_t* text, const wchar_t* caption, UINT)
{
	// The two-byte text of the game, as ASCII.
	auto narrow = [](const wchar_t* wide) {
		std::string out;
		for (; wide != nullptr && *wide != 0; ++wide)
			out.push_back(*wide < 128 ? static_cast<char>(*wide) : '?');
		return out;
	};
	fprintf(stderr, "%s: %s\n", narrow(caption).c_str(), narrow(text).c_str());
	return IDOK;
}

namespace
{
struct FileSearch
{
	DIR* dir;
	std::string folder;
	std::string pattern;
};

// The next entry of the search that matches its pattern, in data.
bool nextMatch(FileSearch* search, WIN32_FIND_DATA* data)
{
	while (dirent* entry = readdir(search->dir))
	{
		if (fnmatch(search->pattern.c_str(), entry->d_name, FNM_CASEFOLD) != 0)
			continue;
		memset(data, 0, sizeof(*data));
		strncpy(data->cFileName, entry->d_name, sizeof(data->cFileName) - 1);
		struct stat info;
		const std::string path = search->folder + "/" + entry->d_name;
		if (stat(path.c_str(), &info) == 0)
		{
			data->dwFileAttributes = S_ISDIR(info.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
			const uint64_t size = static_cast<uint64_t>(info.st_size);
			data->nFileSizeLow = static_cast<DWORD>(size & 0xFFFFFFFFu);
			data->nFileSizeHigh = static_cast<DWORD>(size >> 32);
			// The time of a file as Windows counts it: 100 ns since 1601.
			const uint64_t ticks = (static_cast<uint64_t>(info.st_mtime) + 11644473600ULL) * 10000000ULL;
			data->ftLastWriteTime.dwLowDateTime = static_cast<DWORD>(ticks & 0xFFFFFFFFu);
			data->ftLastWriteTime.dwHighDateTime = static_cast<DWORD>(ticks >> 32);
			data->ftCreationTime = data->ftLastWriteTime;
			data->ftLastAccessTime = data->ftLastWriteTime;
		}
		return true;
	}
	return false;
}
}

HANDLE FindFirstFile(const char* pattern, WIN32_FIND_DATA* data)
{
	std::string path(pattern != nullptr ? pattern : "");
	for (char& c : path)
	{
		if (c == '\\')
			c = '/';
	}
	const size_t slash = path.rfind('/');
	auto* search = new FileSearch;
	search->folder = slash == std::string::npos ? "." : (slash == 0 ? "/" : path.substr(0, slash));
	search->pattern = slash == std::string::npos ? path : path.substr(slash + 1);
	search->dir = opendir(search->folder.c_str());
	if (search->dir == nullptr || !nextMatch(search, data))
	{
		if (search->dir != nullptr)
			closedir(search->dir);
		delete search;
		return INVALID_HANDLE_VALUE;
	}
	return search;
}

BOOL FindNextFile(HANDLE handle, WIN32_FIND_DATA* data)
{
	return handle != INVALID_HANDLE_VALUE && handle != nullptr && nextMatch(static_cast<FileSearch*>(handle), data);
}

BOOL FindClose(HANDLE handle)
{
	if (handle == INVALID_HANDLE_VALUE || handle == nullptr)
		return FALSE;
	auto* search = static_cast<FileSearch*>(handle);
	closedir(search->dir);
	delete search;
	return TRUE;
}

HANDLE CreateMutex(void*, BOOL, const char*)
{
	static int mutex;
	return &mutex;
}

BOOL ReleaseMutex(HANDLE)
{
	return TRUE;
}

DWORD WaitForSingleObject(HANDLE, DWORD)
{
	return WAIT_OBJECT_0;
}

void GlobalMemoryStatus(MEMORYSTATUS* status)
{
	struct sysinfo info;
	memset(status, 0, sizeof(*status));
	status->dwLength = sizeof(*status);
	if (sysinfo(&info) != 0)
		return;
	const uint64_t unit = info.mem_unit;
	auto clamp = [](uint64_t bytes) { return static_cast<SIZE_T>(bytes > 0xFFFFFFFFull ? 0xFFFFFFFFull : bytes); };
	status->dwTotalPhys = clamp(info.totalram * unit);
	status->dwAvailPhys = clamp(info.freeram * unit);
	status->dwTotalPageFile = clamp((info.totalram + info.totalswap) * unit);
	status->dwAvailPageFile = clamp((info.freeram + info.freeswap) * unit);
	status->dwTotalVirtual = 0x7FFE0000;
	status->dwAvailVirtual = 0x7FFE0000;
	if (info.totalram > 0)
		status->dwMemoryLoad = static_cast<DWORD>(100 - info.freeram * 100 / info.totalram);
}

BOOL GetVersionEx(OSVERSIONINFO* info)
{
	info->dwMajorVersion = 10;
	info->dwMinorVersion = 0;
	info->dwBuildNumber = 0;
	info->dwPlatformId = VER_PLATFORM_WIN32_NT;
	info->szCSDVersion[0] = '\0';
	return TRUE;
}

DWORD GetModuleFileNameW(HMODULE module, wchar_t* buffer, DWORD size)
{
	char path[MAX_PATH];
	const DWORD length = GetModuleFileName(module, path, sizeof(path));
	if (buffer == nullptr || size == 0)
		return 0;
	DWORD i = 0;
	for (; i < length && i + 1 < size; ++i)
		buffer[i] = static_cast<unsigned char>(path[i]);
	buffer[i] = 0;
	return i;
}

int _access(const char* path, int mode)
{
	return access(path, mode);
}
