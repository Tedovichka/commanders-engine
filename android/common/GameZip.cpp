// The Android app: the game read in place from the player's zip, see GameZip.h.
#include "GameZip.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

namespace game_zip
{
namespace
{
const uint32_t END = 0x06054b50;
const uint32_t END64 = 0x06064b50;
const uint32_t END64_LOCATOR = 0x07064b50;
const uint32_t CENTRAL = 0x02014b50;
const uint32_t LOCAL = 0x04034b50;

struct Raw
{
	std::string name;
	uint16_t method = 0;
	uint16_t date = 0;
	uint16_t time = 0;
	uint64_t size = 0;
	uint64_t local = 0;
};

struct State
{
	int fd = -1;
	uint64_t size = 0;
	std::string folder; ///< absolute, without a slash at its end
	std::unordered_map<std::string, Entry> files;						///< the path in the game folder, lower case
	std::map<std::string, std::vector<std::string>> fileNames;		///< a folder (lower case, "" the top): its files
	std::map<std::string, std::vector<std::string>> folderNames;	///< a folder: its folders
};

std::mutex theMutex;
std::shared_ptr<const State> theState;

uint16_t u16(const uint8_t* p)
{
	return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t u32(const uint8_t* p)
{
	return u16(p) | (static_cast<uint32_t>(u16(p + 2)) << 16);
}

uint64_t u64(const uint8_t* p)
{
	return u32(p) | (static_cast<uint64_t>(u32(p + 4)) << 32);
}

bool readAll(int fd, void* buffer, size_t bytes, uint64_t at)
{
	uint8_t* to = static_cast<uint8_t*>(buffer);
	while (bytes > 0)
	{
		const ssize_t got = pread(fd, to, bytes, static_cast<off_t>(at));
		if (got < 0 && errno == EINTR)
			continue;
		if (got <= 0)
			return false;
		to += got;
		at += static_cast<uint64_t>(got);
		bytes -= static_cast<size_t>(got);
	}
	return true;
}

std::string lower(std::string text)
{
	for (char& c : text)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return text;
}

std::string folderOf(const std::string& path)
{
	const size_t slash = path.rfind('/');
	return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string nameOf(const std::string& path)
{
	const size_t slash = path.rfind('/');
	return slash == std::string::npos ? path : path.substr(slash + 1);
}

size_t depthOf(const std::string& folder)
{
	return folder.empty() ? 0 : static_cast<size_t>(std::count(folder.begin(), folder.end(), '/')) + 1;
}

/// The entries of the central directory, without folders.
std::string readDirectory(int fd, uint64_t size, std::vector<Raw>& raws)
{
	if (size < 22)
		return "notzip";
	const uint64_t tailAt = size > 22 + 0xffff ? size - 22 - 0xffff : 0;
	std::vector<uint8_t> tail(static_cast<size_t>(size - tailAt));
	if (!readAll(fd, tail.data(), tail.size(), tailAt))
		return "unreadable";
	int64_t end = -1;
	for (int64_t i = static_cast<int64_t>(tail.size()) - 22; i >= 0 && end < 0; --i)
		if (u32(&tail[static_cast<size_t>(i)]) == END)
			end = i;
	if (end < 0)
		return "notzip";
	const uint8_t* record = &tail[static_cast<size_t>(end)];
	uint64_t count = u16(record + 10);
	uint64_t directorySize = u32(record + 12);
	uint64_t directoryAt = u32(record + 16);
	if (end >= 20 && u32(record - 20) == END64_LOCATOR)
	{
		uint8_t end64[56];
		if (!readAll(fd, end64, sizeof(end64), u64(record - 20 + 8)) || u32(end64) != END64)
			return "damaged";
		count = u64(end64 + 32);
		directorySize = u64(end64 + 40);
		directoryAt = u64(end64 + 48);
	}
	if (directoryAt + directorySize > size || directorySize > (uint64_t(256) << 20))
		return "damaged";
	std::vector<uint8_t> directory(static_cast<size_t>(directorySize));
	if (!readAll(fd, directory.data(), directory.size(), directoryAt))
		return "unreadable";
	size_t at = 0;
	for (uint64_t n = 0; n < count; ++n)
	{
		if (at + 46 > directory.size() || u32(&directory[at]) != CENTRAL)
			return "damaged";
		const uint8_t* entry = &directory[at];
		Raw raw;
		raw.method = u16(entry + 10);
		raw.time = u16(entry + 12);
		raw.date = u16(entry + 14);
		uint64_t compressed = u32(entry + 20);
		raw.size = u32(entry + 24);
		const size_t nameLength = u16(entry + 28);
		const size_t extraLength = u16(entry + 30);
		const size_t commentLength = u16(entry + 32);
		raw.local = u32(entry + 42);
		if (at + 46 + nameLength + extraLength + commentLength > directory.size())
			return "damaged";
		raw.name.assign(reinterpret_cast<const char*>(entry + 46), nameLength);
		// ZIP64: the 64-bit values of the fields that are 0xffffffff, in this order.
		const size_t extraEnd = at + 46 + nameLength + extraLength;
		for (size_t e = at + 46 + nameLength; e + 4 <= extraEnd;)
		{
			const uint16_t id = u16(&directory[e]);
			const size_t length = u16(&directory[e + 2]);
			if (id == 1)
			{
				size_t f = e + 4;
				const size_t fieldEnd = std::min(extraEnd, e + 4 + length);
				if (raw.size == 0xffffffff && f + 8 <= fieldEnd)
				{
					raw.size = u64(&directory[f]);
					f += 8;
				}
				if (compressed == 0xffffffff && f + 8 <= fieldEnd)
				{
					compressed = u64(&directory[f]);
					f += 8;
				}
				if (raw.local == 0xffffffff && f + 8 <= fieldEnd)
					raw.local = u64(&directory[f]);
			}
			e += 4 + length;
		}
		at += 46 + nameLength + extraLength + commentLength;
		std::replace(raw.name.begin(), raw.name.end(), '\\', '/');
		if (raw.name.empty() || raw.name.back() == '/')
			continue;
		raws.push_back(std::move(raw));
	}
	return std::string();
}

/// Whether a path under a folder of the game is one of the files the engine takes from it (the lobby's gameCheck.ts):
/// an archive at its top, or of its Data the cursors, the water and the scripts it ships.
bool gameFile(const std::string& lowerRest)
{
	if (lowerRest.find('/') == std::string::npos)
		return lowerRest.size() > 4 && lowerRest.compare(lowerRest.size() - 4, 4, ".big") == 0;
	return lowerRest.rfind("data/cursors/", 0) == 0 || lowerRest.rfind("data/waterplane/", 0) == 0
		|| lowerRest == "data/scripts/multiplayerscripts.scb" || lowerRest == "data/scripts/skirmishscripts.scb"
		|| lowerRest == "data/scripts/scripts.ini";
}

std::string build(int fd, uint64_t size, const std::string& gameFolder, std::shared_ptr<State>& made)
{
	std::vector<Raw> raws;
	const std::string problem = readDirectory(fd, size, raws);
	if (!problem.empty())
		return problem;
	std::unordered_map<std::string, size_t> byPath;
	std::set<std::string> folders;
	for (size_t i = 0; i < raws.size(); ++i)
	{
		const std::string path = lower(raws[i].name);
		byPath[path] = i;
		folders.insert(folderOf(path));
	}
	auto has = [&](const std::string& folder, const char* file) {
		return byPath.count(folder.empty() ? std::string(file) : folder + "/" + file) != 0;
	};
	// Zero Hour: the nearest folder with its INI and its windows.
	std::string zeroHour;
	bool foundZeroHour = false;
	for (const std::string& folder : folders)
		if (has(folder, "inizh.big") && has(folder, "windowzh.big") && (!foundZeroHour || depthOf(folder) < depthOf(zeroHour)))
		{
			zeroHour = folder;
			foundZeroHour = true;
		}
	if (!foundZeroHour)
		return "nozerohour";
	// Generals: ZH_Generals in it, else the nearest other folder with its INI and its models.
	std::string generals;
	bool foundGenerals = false;
	const std::string steam = zeroHour.empty() ? "zh_generals" : zeroHour + "/zh_generals";
	if (has(steam, "ini.big"))
	{
		generals = steam;
		foundGenerals = true;
	}
	else
	{
		for (const std::string& folder : folders)
			if (folder != zeroHour && has(folder, "ini.big") && has(folder, "w3d.big")
				&& (!foundGenerals || depthOf(folder) < depthOf(generals)))
			{
				generals = folder;
				foundGenerals = true;
			}
	}
	if (!foundGenerals)
		return "nogenerals";

	auto state = std::make_shared<State>();
	state->size = size;
	state->folder = gameFolder;
	while (state->folder.size() > 1 && state->folder.back() == '/')
		state->folder.pop_back();
	// The folder of the game that each entry is in: the nearer one when one holds the other (ZH_Generals in Zero Hour's
	// folder, or Zero Hour's folder in that of Generals).
	const std::pair<std::string, std::string> roots[2] = { { zeroHour, std::string() }, { generals, std::string("ZH_Generals/") } };
	for (const Raw& raw : raws)
	{
		const std::string path = lower(raw.name);
		const std::pair<std::string, std::string>* root = nullptr;
		for (const auto& candidate : roots)
		{
			const std::string& folder = candidate.first;
			if (!folder.empty() && path.compare(0, folder.size() + 1, folder + "/") != 0)
				continue;
			if (root == nullptr || folder.size() > root->first.size())
				root = &candidate;
		}
		if (root == nullptr)
			continue;
		const size_t from = root->first.empty() ? 0 : root->first.size() + 1;
		if (!gameFile(path.substr(from)))
			continue;
		const std::string relative = root->second + raw.name.substr(from);
		if (raw.method != 0)
			return "compressed";
		uint8_t header[30];
		if (!readAll(fd, header, sizeof(header), raw.local) || u32(header) != LOCAL)
			return "damaged";
		Entry entry;
		entry.offset = raw.local + 30 + u16(header + 26) + u16(header + 28);
		entry.size = raw.size;
		entry.date = raw.date;
		entry.time = raw.time;
		if (entry.offset + entry.size > size)
			return "damaged";
		const std::string key = lower(relative);
		state->files[key] = entry;
		state->fileNames[folderOf(key)].push_back(nameOf(relative));
		// The folders on its way, by their names in the zip.
		std::string folder = folderOf(relative);
		while (!folder.empty())
		{
			std::vector<std::string>& names = state->folderNames[lower(folderOf(folder))];
			const std::string name = nameOf(folder);
			if (std::find_if(names.begin(), names.end(), [&](const std::string& n) { return lower(n) == lower(name); }) == names.end())
				names.push_back(name);
			folder = folderOf(folder);
		}
	}
	made = state;
	return std::string();
}

/// The path of the game folder that a path names, lower case, without a slash at either end ("" its top); false when it
/// names no path in it.
bool relativeOf(const State& state, const char* path, std::string& relative)
{
	if (path == nullptr || *path == '\0')
		return false;
	std::string full = path;
	std::replace(full.begin(), full.end(), '\\', '/');
	if (full[0] != '/')
	{
		char cwd[PATH_MAX];
		if (getcwd(cwd, sizeof(cwd)) == nullptr)
			return false;
		full = std::string(cwd) + "/" + full;
	}
	// Its parts without . and .., as the engine writes "./" and "a/../b".
	std::vector<std::string> parts;
	size_t at = 0;
	while (at <= full.size())
	{
		const size_t slash = full.find('/', at);
		const std::string part = full.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
		if (part == "..")
		{
			if (!parts.empty())
				parts.pop_back();
		}
		else if (!part.empty() && part != ".")
			parts.push_back(part);
		if (slash == std::string::npos)
			break;
		at = slash + 1;
	}
	std::string normal;
	for (const std::string& part : parts)
		normal += "/" + part;
	if (normal == state.folder)
	{
		relative.clear();
		return true;
	}
	if (normal.size() <= state.folder.size() || normal.compare(0, state.folder.size() + 1, state.folder + "/") != 0)
		return false;
	relative = lower(normal.substr(state.folder.size() + 1));
	return true;
}

std::shared_ptr<const State> current()
{
	std::lock_guard<std::mutex> lock(theMutex);
	return theState;
}

struct Stream
{
	int fd;
	uint64_t base;
	uint64_t size;
	uint64_t position;
};

int streamRead(void* cookie, char* buffer, int bytes)
{
	Stream* stream = static_cast<Stream*>(cookie);
	if (bytes <= 0 || stream->position >= stream->size)
		return 0;
	const uint64_t want = std::min<uint64_t>(static_cast<uint64_t>(bytes), stream->size - stream->position);
	ssize_t got;
	do
		got = pread(stream->fd, buffer, static_cast<size_t>(want), static_cast<off_t>(stream->base + stream->position));
	while (got < 0 && errno == EINTR);
	if (got < 0)
		return -1;
	stream->position += static_cast<uint64_t>(got);
	return static_cast<int>(got);
}

fpos_t streamSeek(void* cookie, fpos_t offset, int whence)
{
	Stream* stream = static_cast<Stream*>(cookie);
	int64_t to = offset;
	if (whence == SEEK_CUR)
		to += static_cast<int64_t>(stream->position);
	else if (whence == SEEK_END)
		to += static_cast<int64_t>(stream->size);
	if (to < 0)
	{
		errno = EINVAL;
		return -1;
	}
	stream->position = static_cast<uint64_t>(to);
	return static_cast<fpos_t>(to);
}

int streamClose(void* cookie)
{
	delete static_cast<Stream*>(cookie);
	return 0;
}
} // namespace

std::string open(int fd, const std::string& gameFolder)
{
	if (fd < 0)
		return "unreadable";
	const int own = dup(fd);
	if (own < 0)
		return "unreadable";
	struct stat about = {};
	if (fstat(own, &about) != 0)
	{
		::close(own);
		return "unreadable";
	}
	std::shared_ptr<State> made;
	const std::string problem = build(own, static_cast<uint64_t>(about.st_size), gameFolder, made);
	if (!problem.empty())
	{
		::close(own);
		return problem;
	}
	made->fd = own;
	std::shared_ptr<const State> previous;
	{
		std::lock_guard<std::mutex> lock(theMutex);
		previous = theState;
		theState = made;
	}
	// The streams of an earlier zip end with it.
	if (previous && previous->fd >= 0)
		::close(previous->fd);
	return std::string();
}

void close()
{
	std::shared_ptr<const State> previous;
	{
		std::lock_guard<std::mutex> lock(theMutex);
		previous = theState;
		theState.reset();
	}
	if (previous && previous->fd >= 0)
		::close(previous->fd);
}

bool active()
{
	return current() != nullptr;
}

std::string gameFolder()
{
	const auto state = current();
	return state ? state->folder : std::string();
}

uint64_t zipSize()
{
	const auto state = current();
	return state ? state->size : 0;
}

bool find(const char* path, Entry& entry)
{
	const auto state = current();
	std::string relative;
	if (!state || !relativeOf(*state, path, relative))
		return false;
	const auto found = state->files.find(relative);
	if (found == state->files.end())
		return false;
	entry = found->second;
	return true;
}

bool list(const char* folder, std::vector<std::string>& files, std::vector<std::string>& folders)
{
	const auto state = current();
	std::string relative;
	if (!state || !relativeOf(*state, folder, relative))
		return false;
	while (!relative.empty() && relative.back() == '/')
		relative.pop_back();
	const auto foundFiles = state->fileNames.find(relative);
	const auto foundFolders = state->folderNames.find(relative);
	if (foundFiles == state->fileNames.end() && foundFolders == state->folderNames.end() && !relative.empty())
		return false;
	if (foundFiles != state->fileNames.end())
		files.insert(files.end(), foundFiles->second.begin(), foundFiles->second.end());
	if (foundFolders != state->folderNames.end())
		folders.insert(folders.end(), foundFolders->second.begin(), foundFolders->second.end());
	return true;
}

int64_t read(const Entry& entry, uint64_t at, void* buffer, uint64_t bytes)
{
	const auto state = current();
	if (!state || at >= entry.size)
		return state ? 0 : -1;
	const uint64_t want = std::min(bytes, entry.size - at);
	ssize_t got;
	do
		got = pread(state->fd, buffer, static_cast<size_t>(want), static_cast<off_t>(entry.offset + at));
	while (got < 0 && errno == EINTR);
	return got;
}

FILE* openStream(const Entry& entry)
{
	const auto state = current();
	if (!state)
		return nullptr;
	Stream* stream = new Stream{ state->fd, entry.offset, entry.size, 0 };
	FILE* file = funopen(stream, streamRead, nullptr, streamSeek, streamClose);
	if (file == nullptr)
		delete stream;
	return file;
}

int64_t unixTime(const Entry& entry)
{
	struct tm when = {};
	when.tm_year = 80 + (entry.date >> 9);
	when.tm_mon = ((entry.date >> 5) & 15) - 1;
	when.tm_mday = entry.date & 31;
	when.tm_hour = entry.time >> 11;
	when.tm_min = (entry.time >> 5) & 63;
	when.tm_sec = (entry.time & 31) * 2;
	when.tm_isdst = -1;
	return static_cast<int64_t>(mktime(&when));
}
} // namespace game_zip
