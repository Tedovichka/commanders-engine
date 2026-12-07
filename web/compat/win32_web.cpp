// The part of the Windows API that the client needs beyond the server, in the browser: the registry in
// memory, the one library d3d8.dll, the window that is the canvas, the texts of errors and dates.
#include "win32_compat.h"

#include <cctype>
#include <cstdio>
#include <ctime>
#include <map>
#include <string>

// ----------------------------------------------------------------------------------------------
// The registry: the values that the page sets, under keys without regard to case and without the root.
// ----------------------------------------------------------------------------------------------
namespace
{
struct RegistryValue
{
	DWORD type = REG_SZ;
	std::string data;
};

std::string registryName(const char* key)
{
	std::string name;
	for (const char* c = key != nullptr ? key : ""; *c != '\0'; ++c)
		name += static_cast<char>(tolower(static_cast<unsigned char>(*c == '/' ? '\\' : *c)));
	while (!name.empty() && name.back() == '\\')
		name.pop_back();
	return name;
}

std::map<std::string, std::map<std::string, RegistryValue>>& registry()
{
	static std::map<std::string, std::map<std::string, RegistryValue>> keys;
	return keys;
}

// A handle is the entry of its key, which the map keeps in place.
std::map<std::string, RegistryValue>* registryKey(HKEY handle)
{
	return static_cast<std::map<std::string, RegistryValue>*>(handle);
}
} // namespace

void web_registry_set(const char* key, const char* name, const char* value)
{
	RegistryValue& entry = registry()[registryName(key)][registryName(name)];
	entry.type = REG_SZ;
	entry.data.assign(value != nullptr ? value : "");
	entry.data.push_back('\0');
}

void web_registry_set_dword(const char* key, const char* name, DWORD value)
{
	RegistryValue& entry = registry()[registryName(key)][registryName(name)];
	entry.type = REG_DWORD;
	entry.data.assign(reinterpret_cast<const char*>(&value), sizeof(value));
}

LONG RegOpenKeyEx(HKEY, const char* subKey, DWORD, REGSAM, PHKEY result)
{
	auto found = registry().find(registryName(subKey));
	if (found == registry().end())
	{
		if (result != nullptr)
			*result = nullptr;
		return ERROR_FILE_NOT_FOUND;
	}
	if (result != nullptr)
		*result = &found->second;
	return ERROR_SUCCESS;
}

LONG RegCreateKeyEx(HKEY, const char* subKey, DWORD, char*, DWORD, REGSAM, void*, PHKEY result, LPDWORD)
{
	if (result != nullptr)
		*result = &registry()[registryName(subKey)];
	return ERROR_SUCCESS;
}

LONG RegQueryValueEx(HKEY key, const char* name, LPDWORD, LPDWORD type, LPBYTE data, LPDWORD size)
{
	if (key == nullptr)
		return ERROR_FILE_NOT_FOUND;
	auto found = registryKey(key)->find(registryName(name));
	if (found == registryKey(key)->end())
		return ERROR_FILE_NOT_FOUND;
	if (type != nullptr)
		*type = found->second.type;
	const DWORD length = static_cast<DWORD>(found->second.data.size());
	if (data != nullptr && size != nullptr)
	{
		if (*size < length)
		{
			*size = length;
			return 234L; // ERROR_MORE_DATA
		}
		memcpy(data, found->second.data.data(), length);
	}
	if (size != nullptr)
		*size = length;
	return ERROR_SUCCESS;
}

LONG RegSetValueEx(HKEY key, const char* name, DWORD, DWORD type, const BYTE* data, DWORD size)
{
	if (key == nullptr)
		return ERROR_FILE_NOT_FOUND;
	RegistryValue& entry = (*registryKey(key))[registryName(name)];
	entry.type = type;
	entry.data.assign(reinterpret_cast<const char*>(data), size);
	return ERROR_SUCCESS;
}

LONG RegCloseKey(HKEY)
{
	return ERROR_SUCCESS;
}

// ----------------------------------------------------------------------------------------------
// Libraries: d3d8.dll is the device on WebGL2 of device/WebD3D8.cpp; Bink and Miles are not there.
// ----------------------------------------------------------------------------------------------
interface IDirect3D8;
extern "C" IDirect3D8* WINAPI Direct3DCreate8(UINT sdkVersion);

namespace
{
int theD3D8Library;
}

HMODULE LoadLibrary(const char* name)
{
	if (name != nullptr && strcasecmp(name, "d3d8.dll") == 0)
		return &theD3D8Library;
	return nullptr;
}

FARPROC GetProcAddress(HMODULE module, const char* name)
{
	if (module == &theD3D8Library && name != nullptr && strcmp(name, "Direct3DCreate8") == 0)
		return reinterpret_cast<FARPROC>(&Direct3DCreate8);
	return nullptr;
}

BOOL FreeLibrary(HMODULE)
{
	return TRUE;
}

// ----------------------------------------------------------------------------------------------
// The window: the canvas, of the size of the screen of the game. The cursor is where the page last saw
// the mouse (WebInput.cpp).
// ----------------------------------------------------------------------------------------------
namespace
{
int theWindowWidth = 800;
int theWindowHeight = 600;
}

void web_window_set_size(int width, int height)
{
	theWindowWidth = width;
	theWindowHeight = height;
}

BOOL GetClientRect(HWND, RECT* rect)
{
	rect->left = 0;
	rect->top = 0;
	rect->right = theWindowWidth;
	rect->bottom = theWindowHeight;
	return TRUE;
}

BOOL GetWindowRect(HWND window, RECT* rect)
{
	return GetClientRect(window, rect);
}

extern void web_input_cursor_position(int* x, int* y);

BOOL GetCursorPos(POINT* point)
{
	int x = 0;
	int y = 0;
	web_input_cursor_position(&x, &y);
	point->x = x;
	point->y = y;
	return TRUE;
}

// ----------------------------------------------------------------------------------------------
// Texts of errors and of dates.
// ----------------------------------------------------------------------------------------------
DWORD FormatMessage(DWORD flags, const void* source, DWORD messageId, DWORD, char* buffer, DWORD size, void*)
{
	char text[64];
	if ((flags & FORMAT_MESSAGE_FROM_STRING) != 0 && source != nullptr)
		snprintf(text, sizeof(text), "%s", static_cast<const char*>(source));
	else
		snprintf(text, sizeof(text), "Error %lu", static_cast<unsigned long>(messageId));
	const size_t length = strlen(text);
	if ((flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) != 0)
	{
		char* copy = static_cast<char*>(malloc(length + 1));
		memcpy(copy, text, length + 1);
		*reinterpret_cast<char**>(buffer) = copy;
		return static_cast<DWORD>(length);
	}
	if (buffer == nullptr || size == 0)
		return 0;
	snprintf(buffer, size, "%s", text);
	return static_cast<DWORD>(strlen(buffer));
}

DWORD FormatMessageW(DWORD flags, const void* source, DWORD messageId, DWORD languageId, wchar_t* buffer, DWORD size, void* arguments)
{
	char text[64];
	const DWORD length = FormatMessage(flags & ~FORMAT_MESSAGE_ALLOCATE_BUFFER & ~FORMAT_MESSAGE_FROM_STRING,
		nullptr, messageId, languageId, text, sizeof(text), arguments);
	if ((flags & FORMAT_MESSAGE_ALLOCATE_BUFFER) != 0)
	{
		wchar_t* copy = static_cast<wchar_t*>(malloc((length + 1) * sizeof(wchar_t)));
		for (DWORD i = 0; i <= length; ++i)
			copy[i] = static_cast<unsigned char>(text[i]);
		*reinterpret_cast<wchar_t**>(buffer) = copy;
		return length;
	}
	if (buffer == nullptr || size == 0)
		return 0;
	DWORD i = 0;
	for (; i < length && i + 1 < size; ++i)
		buffer[i] = static_cast<unsigned char>(text[i]);
	buffer[i] = 0;
	return i;
}

HLOCAL LocalFree(HLOCAL memory)
{
	free(memory);
	return nullptr;
}

namespace
{
void systemTimeToTm(const SYSTEMTIME* time, struct tm* parts)
{
	memset(parts, 0, sizeof(*parts));
	if (time == nullptr)
	{
		const time_t now = ::time(nullptr);
		localtime_r(&now, parts);
		return;
	}
	parts->tm_year = time->wYear - 1900;
	parts->tm_mon = time->wMonth - 1;
	parts->tm_mday = time->wDay;
	parts->tm_wday = time->wDayOfWeek;
	parts->tm_hour = time->wHour;
	parts->tm_min = time->wMinute;
	parts->tm_sec = time->wSecond;
}

int formatTime(const char* format, const SYSTEMTIME* time, char* buffer, int size)
{
	struct tm parts;
	systemTimeToTm(time, &parts);
	char text[64];
	const size_t length = strftime(text, sizeof(text), format, &parts);
	if (buffer == nullptr || size == 0)
		return static_cast<int>(length + 1);
	snprintf(buffer, size, "%s", text);
	return static_cast<int>(strlen(buffer) + 1);
}

int widen(const char* text, int length, wchar_t* buffer, int size)
{
	if (buffer == nullptr || size == 0)
		return length;
	int i = 0;
	for (; i + 1 < length && i + 1 < size; ++i)
		buffer[i] = static_cast<unsigned char>(text[i]);
	buffer[i] = 0;
	return i + 1;
}
} // namespace

int GetDateFormat(LCID, DWORD flags, const SYSTEMTIME* date, const char*, char* buffer, int size)
{
	return formatTime((flags & DATE_LONGDATE) != 0 ? "%d %B %Y" : "%d.%m.%Y", date, buffer, size);
}

int GetTimeFormat(LCID, DWORD flags, const SYSTEMTIME* time, const char*, char* buffer, int size)
{
	return formatTime((flags & TIME_NOSECONDS) != 0 ? "%H:%M" : "%H:%M:%S", time, buffer, size);
}

int GetDateFormatW(LCID locale, DWORD flags, const SYSTEMTIME* date, const wchar_t*, wchar_t* buffer, int size)
{
	char text[64];
	const int length = GetDateFormat(locale, flags, date, nullptr, text, sizeof(text));
	return widen(text, length, buffer, size);
}

int GetTimeFormatW(LCID locale, DWORD flags, const SYSTEMTIME* time, const wchar_t*, wchar_t* buffer, int size)
{
	char text[64];
	const int length = GetTimeFormat(locale, flags, time, nullptr, text, sizeof(text));
	return widen(text, length, buffer, size);
}

// ----------------------------------------------------------------------------------------------
// The parts of a path, as the C runtime of MSVC splits it, with / or \.
// ----------------------------------------------------------------------------------------------
void _splitpath(const char* path, char* drive, char* dir, char* name, char* ext)
{
	if (drive != nullptr)
		drive[0] = '\0';
	const char* start = path;
	if (path[0] != '\0' && path[1] == ':')
	{
		if (drive != nullptr)
		{
			drive[0] = path[0];
			drive[1] = ':';
			drive[2] = '\0';
		}
		start = path + 2;
	}
	const char* lastSlash = nullptr;
	for (const char* c = start; *c != '\0'; ++c)
		if (*c == '/' || *c == '\\')
			lastSlash = c;
	const char* fileStart = lastSlash != nullptr ? lastSlash + 1 : start;
	if (dir != nullptr)
	{
		const size_t length = fileStart - start;
		memcpy(dir, start, length);
		dir[length] = '\0';
	}
	const char* dot = strrchr(fileStart, '.');
	if (dot == nullptr)
		dot = fileStart + strlen(fileStart);
	if (name != nullptr)
	{
		memcpy(name, fileStart, dot - fileStart);
		name[dot - fileStart] = '\0';
	}
	if (ext != nullptr)
		strcpy(ext, dot);
}

// ----------------------------------------------------------------------------------------------
// The name of the machine, which the game offers as the name of the player in skirmish and LAN games:
// a browser has none of its own (Emscripten answers "emscripten").
// ----------------------------------------------------------------------------------------------
extern "C" int gethostname(char* name, size_t length)
{
	if (name == nullptr || length == 0)
		return -1;
	snprintf(name, length, "%s", "Commander");
	return 0;
}
