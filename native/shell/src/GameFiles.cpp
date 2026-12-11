#include "GameFiles.h"

#include "json.hpp"


#include <algorithm>
#include <cstring>
#include <functional>
#include <cctype>
#include <regex>

using nlohmann::json;

namespace shell
{

namespace
{

// The languages of the patch, as the language archives of Zero Hour name them, English last: an installation of another
// language may have the English archives too (CommunityPatch.cs).
const char* const LANGUAGES[] = { "Arabic", "Brazilian", "Chinese", "French", "German", "Italian", "Korean", "Polish", "Russian", "Spanish", "English" };
// The Tedovichka Patch has its texts in one archive for each language too (tools/tedovichka-patch/build-overlay.py).
const char* const LANGUAGE_ARCHIVES[] = { "600_900_SuperPatch_CoreAudio", "600_900_SuperPatch_CoreLang", "550_TedovichkaPatch_Lang" };

bool startsWithNoCase(const std::string& text, const std::string& prefix)
{
	return text.size() >= prefix.size() && compareNoCase(text, prefix, prefix.size()) == 0;
}

/// The archives for all languages, and the audio and texts of this one (CommunityPatch.BelongsTo).
bool belongsTo(const std::string& archive, const std::string& language)
{
	std::string name = archive;
	const size_t dot = name.find_last_of('.');
	if (dot != std::string::npos)
		name = name.substr(0, dot);
	for (const char* prefix : LANGUAGE_ARCHIVES)
	{
		const std::string p(prefix);
		if (startsWithNoCase(name, p) && name.size() > p.size())
			return compareNoCase(name.substr(p.size()), language) == 0;
	}
	return true;
}

/// The folder of a URL: everything up to its last slash.
std::string folderOf(const std::string& url)
{
	const size_t query = url.find('?');
	const std::string bare = url.substr(0, query);
	const size_t slash = bare.find_last_of('/');
	return slash == std::string::npos ? bare + "/" : bare.substr(0, slash + 1);
}

/// A file name of a manifest: one plain name, nothing of a path.
bool plainName(const std::string& name)
{
	return !name.empty() && name.size() < 200 && name.find_first_of("/\\:") == std::string::npos && name != "." && name != "..";
}

/// Zero Hour of Steam (app 2732960): the installdir of its manifest, else any folder of steamapps\common with the game.
std::wstring steamZeroHour()
{
	static const std::regex installLine("\"installdir\"\\s+\"([^\"]+)\"");
	for (const std::wstring& library : steamLibraries())
	{
		std::string manifest;
		if (readFile(join(join(library, L"steamapps"), L"appmanifest_2732960.acf"), manifest))
		{
			std::smatch found;
			if (std::regex_search(manifest, found, installLine))
			{
				const std::wstring folder = join(join(join(library, L"steamapps"), L"common"), widen(found[1].str()));
				if (isZeroHourFolder(folder))
					return folder;
			}
		}
	}
	for (const std::wstring& library : steamLibraries())
	{
		const std::wstring common = join(join(library, L"steamapps"), L"common");
		for (const std::wstring& name : listFolder(common, true))
		{
			const std::wstring folder = join(common, name);
			if (isZeroHourFolder(folder))
				return folder;
		}
	}
	return std::wstring();
}

std::wstring trimSlash(std::wstring path)
{
	while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/'))
		path.pop_back();
	return path;
}

/// The archives of Generals: ZH_Generals of a Steam install, or the folder of Generals that the registry names.
std::wstring generalsOf(const std::wstring& zeroHour)
{
	const std::wstring steam = join(zeroHour, L"ZH_Generals");
	if (fileExists(join(steam, L"INI.big")))
		return steam;
	for (const wchar_t* key : { L"SOFTWARE\\Electronic Arts\\EA Games\\Generals", L"SOFTWARE\\EA Games\\Generals" })
	{
		const std::wstring folder = trimSlash(registryString(true, key, L"InstallPath"));
		if (!folder.empty() && fileExists(join(folder, L"INI.big")))
			return folder;
	}
	const std::wstring beside = join(join(zeroHour, L".."), L"Command and Conquer Generals");
	return fileExists(join(beside, L"INI.big")) ? beside : std::wstring();
}

} // namespace

/// The Steam libraries: the folder of Steam and those of its libraryfolders.vdf.
std::vector<std::wstring> steamLibraries()
{
	const std::vector<std::wstring> roots = steamRoots();
	std::vector<std::wstring> libraries = roots;
	static const std::regex pathLine("\"path\"\\s+\"([^\"]+)\"");
	for (const std::wstring& root : roots)
	{
		std::string vdf;
		if (!readFile(join(join(root, L"steamapps"), L"libraryfolders.vdf"), vdf))
			continue;
		for (std::sregex_iterator it(vdf.begin(), vdf.end(), pathLine), end; it != end; ++it)
		{
			std::string path = (*it)[1].str();
			// The vdf doubles its backslashes.
			for (size_t at; (at = path.find("\\\\")) != std::string::npos;)
				path.erase(at, 1);
			const std::wstring library = widen(path);
			if (std::find(libraries.begin(), libraries.end(), library) == libraries.end())
				libraries.push_back(library);
		}
	}
	return libraries;
}

bool isZeroHourFolder(const std::wstring& folder)
{
	return !folder.empty() && fileExists(join(folder, L"INIZH.big")) && fileExists(join(folder, L"WindowZH.big"));
}

std::string languageOf(const std::wstring& folder)
{
	for (const char* language : LANGUAGES)
	{
		if (fileExists(join(folder, widen(std::string(language) + "ZH.big"))))
			return language;
	}
	return "English";
}

GameFolder findGame(const std::wstring& configured)
{
	GameFolder game;
	auto take = [&](const std::wstring& folder, const char* source) {
		if (!game.zeroHour.empty() || !isZeroHourFolder(folder))
			return;
		game.zeroHour = trimSlash(folder);
		game.source = source;
	};
	take(configured, "settings");
	if (game.zeroHour.empty())
		take(steamZeroHour(), "steam");
	// The EA app, Origin and the discs of The First Decade write the keys that the game itself reads.
	for (const wchar_t* key : { L"SOFTWARE\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour",
			 L"SOFTWARE\\EA Games\\Command and Conquer Generals Zero Hour", L"SOFTWARE\\Electronic Arts\\EA Games\\Command & Conquer The First Decade" })
	{
		take(registryString(true, key, L"InstallPath"), "ea");
		take(registryString(true, key, L"Install Dir"), "ea");
	}
#ifdef _WIN32
	for (const wchar_t* folder : { L"C:\\Program Files\\EA Games\\Command and Conquer Generals Zero Hour",
			 L"C:\\Program Files (x86)\\EA Games\\Command and Conquer Generals Zero Hour",
			 L"C:\\Program Files (x86)\\Origin Games\\Command and Conquer Generals Zero Hour",
			 L"C:\\Program Files (x86)\\EA Games\\Command & Conquer The First Decade\\Command & Conquer Generals Zero Hour" })
		take(folder, "ea");
#endif
	if (!game.zeroHour.empty())
	{
		game.language = languageOf(game.zeroHour);
		game.generals = generalsOf(game.zeroHour);
	}
	return game;
}

std::wstring preparePatch(const std::string& indexUrl, const std::string& language, const Progress& progress, std::string& error,
	const Cancelled& cancelled)
{
	const std::wstring folder = join(join(dataFolder(), L"patch"), widen(language));
	makeFolders(folder);
	const HttpResult index = httpGet(indexUrl, {}, L"", {}, cancelled);
	if (cancelled && cancelled())
	{
		error = "cancelled";
		return std::wstring();
	}
	json parsed;
	if (index.ok())
		parsed = json::parse(index.body, nullptr, false);
	if (!index.ok() || !parsed.is_object() || !parsed["archives"].is_array())
	{
		// Without the site the patch of the last time still plays, when there is one.
		if (!listFolder(folder, false).empty())
		{
			logLine("the index of the patch did not come (%s, status %d): the patch of the last time", index.error.c_str(), index.status);
			return folder;
		}
		error = "the index of the Community Patch did not come: " + (index.error.empty() ? "status " + std::to_string(index.status) : index.error);
		return std::wstring();
	}
	// An archive of the index is its name, or (from v118 on) { name, url } where the url carries ?v=<hash of its content>:
	// the hash is the key of the cache, so a changed archive comes again and an unchanged one never does.
	// A loose file of the index ("files", from v223 on) is { name, url } with its path for a name: the cursors of Data/Cursors,
	// which the engine reads as files from the folder of -mod and never from an archive (Win32Mouse). The patch's
	// ForceAttackGround is SCCAttack7.ani, a loose file of the patch that no game folder has: without it the cursor of a
	// force attack on the ground was none (9 Nov 2026). Its folder is that of the patch, its path under it the name's.
	struct Archive { std::string name; std::string big; std::string url; std::string version; uint64_t size; std::string cursor; };
	std::vector<Archive> wanted;
	uint64_t total = 0;
	if (parsed["files"].is_array())
		for (const json& entry : parsed["files"])
		{
			if (!entry.is_object() || !entry["name"].is_string() || !entry["url"].is_string())
				continue;
			Archive file;
			file.name = entry["name"].get<std::string>();
			file.url = entry["url"].get<std::string>();
			static const std::string CURSORS = "data/cursors/";
			std::string lower = file.name;
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			file.cursor = lower.compare(0, CURSORS.size(), CURSORS) == 0 ? file.name.substr(CURSORS.size()) : std::string();
			if (!plainName(file.cursor) || lower.size() < 4 || lower.compare(lower.size() - 4, 4, ".ani") != 0
				|| file.url.find("..") != std::string::npos || file.url.find("://") != std::string::npos || file.url[0] == '/')
				continue;
			file.big = file.name;
			const size_t v = file.url.find("?v=");
			if (v != std::string::npos)
				file.version = file.url.substr(v + 3);
			file.size = parsed["sizes"].is_object() && parsed["sizes"][file.name].is_number_unsigned() ? parsed["sizes"][file.name].get<uint64_t>() : 0;
			wanted.push_back(file);
			total += file.size;
		}
	for (const json& entry : parsed["archives"])
	{
		Archive archive;
		if (entry.is_string())
			archive.name = archive.url = entry.get<std::string>();
		else if (entry.is_object() && entry["name"].is_string())
		{
			archive.name = entry["name"].get<std::string>();
			archive.url = entry["url"].is_string() ? entry["url"].get<std::string>() : archive.name;
		}
		const size_t dot = archive.name.find_last_of('.');
		archive.big = (dot == std::string::npos ? archive.name : archive.name.substr(0, dot)) + ".big"; // .copatch of an older index
		if (archive.url.empty())
			archive.url = archive.name;
		if (!plainName(archive.name) || !belongsTo(archive.big, language) || archive.url.find("..") != std::string::npos
			|| archive.url.find("://") != std::string::npos || archive.url[0] == '/')
			continue;
		const size_t v = archive.url.find("?v=");
		if (v != std::string::npos)
			archive.version = archive.url.substr(v + 3);
		archive.size = parsed["sizes"].is_object() && parsed["sizes"][archive.name].is_number_unsigned() ? parsed["sizes"][archive.name].get<uint64_t>() : 0;
		wanted.push_back(archive);
		total += archive.size;
	}
	const std::wstring versionsPath = join(folder, L"versions.json");
	std::string versionsText;
	json versions = readFile(versionsPath, versionsText) ? json::parse(versionsText, nullptr, false) : json::object();
	if (!versions.is_object())
		versions = json::object();
	const std::string base = folderOf(indexUrl);
	uint64_t done = 0;
	const std::wstring cursors = join(join(folder, L"Data"), L"Cursors");
	for (const Archive& archive : wanted)
	{
		if (!archive.cursor.empty())
			makeFolders(cursors);
		const std::wstring target = archive.cursor.empty() ? join(folder, widen(archive.big)) : join(cursors, widen(archive.cursor));
		const int64_t have = fileSize(target);
		const bool sameSize = have >= 0 && (archive.size == 0 || static_cast<uint64_t>(have) == archive.size);
		const bool sameVersion = archive.version.empty() || versions.value(archive.big, std::string()) == archive.version;
		if (sameSize && sameVersion)
		{
			done += static_cast<uint64_t>(have);
			continue;
		}
		logLine("the patch: %s, %llu bytes%s%s", archive.name.c_str(), static_cast<unsigned long long>(archive.size),
			archive.version.empty() ? "" : ", version ", archive.version.c_str());
		const uint64_t before = done;
		const HttpResult got = httpGet(base + archive.url, [&](uint64_t bytes, uint64_t) {
			if (progress)
				progress(before + bytes, total);
		}, target, {}, cancelled);
		if (!got.ok())
		{
			error = "the archive " + archive.name + " of the Community Patch did not come: " + (got.error.empty() ? "status " + std::to_string(got.status) : got.error);
			return std::wstring();
		}
		if (!archive.version.empty())
		{
			versions[archive.big] = archive.version;
			replaceFile(versionsPath, versions.dump(1));
		}
		done = before + (archive.size != 0 ? archive.size : static_cast<uint64_t>(fileSize(target)));
	}
	// The archives of an older patch, or of another language, would load as well.
	for (const std::wstring& file : listFolder(folder, false))
	{
		const std::string name = narrow(file);
		if (name == "versions.json")
			continue;
		const bool keep = std::any_of(wanted.begin(), wanted.end(), [&](const Archive& a) { return compareNoCase(a.big, name) == 0; });
		if (!keep)
		{
			deleteFile(join(folder, file));
			versions.erase(name);
		}
	}
	// The cursors of a patch before, or that the index no longer names.
	for (const std::wstring& file : listFolder(cursors, false))
	{
		const std::string name = narrow(file);
		const bool keep = std::any_of(wanted.begin(), wanted.end(), [&](const Archive& a) { return compareNoCase(a.cursor, name) == 0; });
		if (!keep)
		{
			deleteFile(join(cursors, file));
			versions.erase("Data/Cursors/" + name);
		}
	}
	replaceFile(versionsPath, versions.dump(1));
	if (progress)
		progress(total, total);
	const auto files = static_cast<unsigned>(std::count_if(wanted.begin(), wanted.end(), [](const Archive& a) { return !a.cursor.empty(); }));
	logLine("the Community Patch for %s: %u archives%s in %s", language.c_str(), static_cast<unsigned>(wanted.size()) - files,
		files != 0 ? (", " + std::to_string(files) + " cursors").c_str() : "", narrow(folder).c_str());
	return folder;
}

std::wstring prepareEngine(const std::string& engineUrl, const Progress& progress, std::string& commit, std::string& error,
	const Cancelled& cancelled)
{
	// The folder of the engine page, also when the address names the page itself.
	std::string base = folderOf(engineUrl);
	// /engine/<commit>/: the build is the last part of the path.
	const size_t end = base.size() - 1;
	const size_t start = base.find_last_of('/', end - 1);
	commit = start == std::string::npos ? "" : base.substr(start + 1, end - start - 1);
	if (!plainName(commit))
	{
		error = "the address of the engine names no build: " + engineUrl;
		return std::wstring();
	}
	const std::wstring engines = join(dataFolder(), L"engine");
	const std::wstring folder = join(engines, widen(commit));
	makeFolders(folder);
	const std::wstring manifestPath = join(folder, L"files.json");
	std::string text;
	const HttpResult got = httpGet(base + "windows/files.json", {}, L"", {}, cancelled);
	if (got.ok())
		text = got.body;
	else if (!readFile(manifestPath, text))
	{
		error = "the site has no native engine of the build " + commit + " (" + (got.error.empty() ? "status " + std::to_string(got.status) : got.error) + ")";
		return std::wstring();
	}
	const json manifest = json::parse(text, nullptr, false);
	if (!manifest.is_object() || !manifest["files"].is_object() || !manifest["exe"].is_string() || !plainName(manifest["exe"].get<std::string>()))
	{
		error = "the manifest of the native engine of " + commit + " is broken";
		return std::wstring();
	}
	uint64_t total = 0;
	for (const auto& file : manifest["files"].items())
		total += file.value().value("size", static_cast<uint64_t>(0));
	uint64_t done = 0;
	for (const auto& file : manifest["files"].items())
	{
		const std::string name = file.key();
		const uint64_t size = file.value().value("size", static_cast<uint64_t>(0));
		const std::string hash = file.value().value("sha256", std::string());
		if (!plainName(name) || hash.size() != 64)
		{
			error = "the manifest of the native engine names a broken file: " + name;
			return std::wstring();
		}
		const std::wstring target = join(folder, widen(name));
		if (fileSize(target) == static_cast<int64_t>(size) && sha256File(target) == hash)
		{
			done += size;
			continue;
		}
		logLine("the engine %s: %s, %llu bytes", commit.c_str(), name.c_str(), static_cast<unsigned long long>(size));
		const uint64_t before = done;
		const HttpResult file_ = httpGet(base + "windows/" + name, [&](uint64_t bytes, uint64_t) {
			if (progress)
				progress(before + bytes, total);
		}, target, {}, cancelled);
		if (!file_.ok() || fileSize(target) != static_cast<int64_t>(size) || sha256File(target) != hash)
		{
			deleteFile(target);
			error = "the file " + name + " of the native engine did not come whole" + (file_.error.empty() ? "" : ": " + file_.error);
			return std::wstring();
		}
		done = before + size;
	}
	replaceFile(manifestPath, text);
	// Two versions stay: the one of now and the one before it.
	std::vector<std::pair<int64_t, std::wstring>> versions;
	for (const std::wstring& name : listFolder(engines, true))
	{
		if (name != widen(commit))
			versions.emplace_back(modifiedTime(join(engines, name)), name);
	}
	std::sort(versions.begin(), versions.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
	for (size_t i = 1; i < versions.size(); ++i)
		removeTree(join(engines, versions[i].second));
	return join(folder, widen(manifest["exe"].get<std::string>()));
}

namespace
{
std::wstring s_userData;

}

std::wstring chooseUserDataFolder(const GameFolder& game, bool& inGame)
{
	inGame = false;
	if (!game.zeroHour.empty())
	{
		// The folder of the desktop client of before, where the engine has always kept its user data in the game folder: the
		// settings and maps of a player who had it stay. (CommandersOnline there is a file, its Linux launcher.)
		const std::wstring folder = join(game.zeroHour, L"CommandersOnlineData");
		if (canWriteIn(folder))
		{
			inGame = true;
			s_userData = folder;
			return folder;
		}
		logLine("the game folder cannot be written: the user data go to the local application data");
	}
	s_userData = join(dataFolder(), L"GameData");
	makeFolders(s_userData);
	return s_userData;
}

void useUserDataFolder(const std::wstring& folder)
{
	s_userData = folder;
	makeFolders(folder);
}

std::wstring userDataFolder()
{
	if (s_userData.empty())
	{
		s_userData = join(dataFolder(), L"GameData");
		makeFolders(s_userData);
	}
	return s_userData;
}

namespace
{
const wchar_t* const HASHES = L".hashes.json";
/// The files of a version of a mod that the shell prepared to its end, with their sizes: only such a version is kept whole
/// (keptMods). A version a download of before left halfway, or one a player put together, is none: it is checked against
/// the index and completed before it plays, and the lobby asks before its download.
const wchar_t* const WHOLE = L".whole.json";

/// The version of a mod in the folder is whole: prepared to its end by the shell, and every file of its index there, at
/// its size (cheap: no hash; prepareMod checks the hashes before it plays).
bool keptWhole(const std::wstring& folder)
{
	std::string text;
	if (!readFile(join(folder, WHOLE), text))
		return false;
	json whole = json::parse(text, nullptr, false);
	if (!whole.is_object() || !whole.contains("files") || !whole["files"].is_array() || whole["files"].empty())
		return false;
	for (const json& file : whole["files"])
	{
		const std::string name = file.is_object() ? file.value("name", std::string()) : std::string();
		const int64_t size = file.is_object() && file.contains("size") && file["size"].is_number_unsigned() ? static_cast<int64_t>(file["size"].get<uint64_t>()) : -1;
		if (name.empty() || name.find_first_of("/\\") != std::string::npos || size < 0 || fileSize(join(folder, widen(name))) != size)
			return false;
	}
	return true;
}

/// The name of a mod's file on disk: an archive <name>.big is kept as <name>.big.mod, which the search of the game folder
/// for *.big never takes (Steam's Zero Hour neither, by the long name or the 8.3 one): the folder of the user data is in
/// the game folder. The engine loads the *.big.mod of the folder of -mod. Other files keep their names (mod.ini).
std::wstring localName(const std::string& name)
{
	const bool archive = name.size() > 4 && compareNoCase(name.substr(name.size() - 4), ".big") == 0;
	return widen(archive ? name + ".mod" : name);
}

std::wstring modsFolder()
{
	return join(userDataFolder(), L"Mods");
}

/// The piece hashes found for the archives of a folder of a mod, by name, with the size and the time of the file they
/// were found for: a later start reads no archive again.
json readHashes(const std::wstring& folder)
{
	std::string text;
	json hashes = readFile(join(folder, HASHES), text) ? json::parse(text, nullptr, false) : json::object();
	return hashes.is_object() ? hashes : json::object();
}

/// The hash of an archive, from the hashes of its folder when its file has not changed since, else read from the file
/// (and noted). Empty when the file cannot be read, or is cancelled.
std::string archiveHash(json& hashes, const std::string& name, const std::wstring& path, const Progress& progress, const Cancelled& cancelled)
{
	const int64_t size = fileSize(path);
	const int64_t time = modifiedTime(path);
	const json& known = hashes[name];
	if (known.is_object() && known.value("size", int64_t(-1)) == size && known.value("time", int64_t(-1)) == time && known["hash"].is_string())
		return known["hash"].get<std::string>();
	const std::string hash = pieceHashFile(path, progress, cancelled);
	if (!hash.empty())
		hashes[name] = json{ { "size", size }, { "time", time }, { "hash", hash } };
	return hash;
}

uint64_t folderBytes(const std::wstring& folder)
{
	uint64_t bytes = 0;
	for (const std::wstring& file : listFolder(folder, false))
	{
		const int64_t size = fileSize(join(folder, file));
		bytes += size > 0 ? static_cast<uint64_t>(size) : 0;
	}
	return bytes;
}
}

bool prepareMod(const std::string& indexUrl, const std::string& id, const ModProgress& progress, const Cancelled& cancelled, ModFolder& mod,
	std::string& error)
{
	auto cancel = [&]() {
		error = "cancelled";
		return false;
	};
	if (!plainName(id))
	{
		error = "no mod of the name " + id;
		return false;
	}
	const std::wstring root = join(modsFolder(), widen(id));
	migrateModArchives();
	const HttpResult index = httpGet(indexUrl, {}, L"", {}, cancelled);
	json parsed;
	if (index.ok())
		parsed = json::parse(index.body, nullptr, false);
	if (cancelled && cancelled())
		return cancel();
	if (!index.ok() || !parsed.is_object() || !parsed["archives"].is_array() || !parsed["version"].is_string())
	{
		// Without the site, the version kept last plays, as the patch does.
		std::vector<ModFolder> kept = keptMods();
		kept.erase(std::remove_if(kept.begin(), kept.end(), [&](const ModFolder& m) { return m.id != id; }), kept.end());
		std::sort(kept.begin(), kept.end(), [](const ModFolder& a, const ModFolder& b) { return modifiedTime(a.folder) > modifiedTime(b.folder); });
		if (!kept.empty())
		{
			logLine("the index of the mod %s did not come (%s, status %d): its version %s of the last time", id.c_str(), index.error.c_str(), index.status,
				kept[0].version.c_str());
			mod = kept[0];
			return true;
		}
		error = "The list of the files of " + id + " did not come from the site: "
			+ (index.error.empty() ? "status " + std::to_string(index.status) : index.error);
		return false;
	}
	mod.id = id;
	mod.version = parsed["version"].get<std::string>();
	if (!plainName(mod.version))
	{
		error = "the index of the mod " + id + " names no proper version";
		return false;
	}
	mod.folder = join(root, widen(mod.version));
	if (!makeFolders(mod.folder))
	{
		error = "The folder for " + id + " cannot be made: " + narrow(mod.folder);
		return false;
	}
	const std::string base = folderOf(indexUrl);
	// The archives, and the files beside them (mod.ini: how the engine runs the mod), all checked alike.
	struct Archive { std::string name; std::string url; std::string hash; uint64_t size; };
	std::vector<Archive> archives;
	json entries = parsed["archives"];
	if (parsed["files"].is_array())
		entries.insert(entries.end(), parsed["files"].begin(), parsed["files"].end());
	for (const json& entry : entries)
	{
		Archive archive;
		archive.name = entry.value("name", std::string());
		archive.url = entry.value("url", archive.name);
		archive.hash = entry.value("hash", std::string());
		archive.size = entry["size"].is_number_unsigned() ? entry["size"].get<uint64_t>() : 0;
		if (!plainName(archive.name) || archive.url.empty() || archive.url.find("..") != std::string::npos
			|| archive.url.find("://") != std::string::npos || archive.url[0] == '/' || archive.hash.size() != 64 || archive.size == 0)
		{
			error = "the index of the mod " + id + " names an archive badly: " + archive.name;
			return false;
		}
		archives.push_back(archive);
	}
	std::vector<std::wstring> older = listFolder(root, true);
	older.erase(std::remove(older.begin(), older.end(), widen(mod.version)), older.end());
	// Not whole while it changes: whole again at the end (keptMods).
	deleteFile(join(mod.folder, WHOLE));

	// The archives that are there and right; then, of the others, those an older version has unchanged, moved here.
	json hashes = readHashes(mod.folder);
	uint64_t checkTotal = 0;
	for (const Archive& archive : archives)
		if (static_cast<uint64_t>(std::max<int64_t>(0, fileSize(join(mod.folder, localName(archive.name))))) == archive.size)
			checkTotal += archive.size;
	uint64_t checked = 0;
	std::vector<const Archive*> missing;
	for (const Archive& archive : archives)
	{
		const std::wstring path = join(mod.folder, localName(archive.name));
		if (fileSize(path) == static_cast<int64_t>(archive.size))
		{
			const uint64_t before = checked;
			const std::string hash = archiveHash(hashes, archive.name, path, [&](uint64_t bytes, uint64_t) {
				if (progress)
					progress("checking", before + bytes, checkTotal, archive.name);
			}, cancelled);
			checked += archive.size;
			if (cancelled && cancelled())
				return cancel();
			if (hash == archive.hash)
				continue;
			logLine("the mod %s: %s differs from its index (%s), it comes again", id.c_str(), archive.name.c_str(), hash.c_str());
			deleteFile(path);
		}
		bool moved = false;
		for (const std::wstring& version : older)
		{
			const std::wstring folder = join(root, version);
			const std::wstring oldPath = join(folder, localName(archive.name));
			if (fileSize(oldPath) != static_cast<int64_t>(archive.size))
				continue;
			json oldHashes = readHashes(folder);
			if (archiveHash(oldHashes, archive.name, oldPath, {}, cancelled) == archive.hash && renameFile(oldPath, path))
			{
				hashes[archive.name] = json{ { "size", fileSize(path) }, { "time", modifiedTime(path) }, { "hash", archive.hash } };
				logLine("the mod %s: %s unchanged since its version %s", id.c_str(), archive.name.c_str(), narrow(version).c_str());
				moved = true;
				break;
			}
		}
		if (cancelled && cancelled())
			return cancel();
		if (!moved)
			missing.push_back(&archive);
	}
	replaceFile(join(mod.folder, HASHES), hashes.dump(1));

	uint64_t total = 0;
	for (const Archive* archive : missing)
		total += archive->size;
	uint64_t done = 0;
	for (const Archive* archive : missing)
	{
		const std::wstring path = join(mod.folder, localName(archive->name));
		logLine("the mod %s %s: %s, %llu bytes", id.c_str(), mod.version.c_str(), archive->name.c_str(), static_cast<unsigned long long>(archive->size));
		const uint64_t before = done;
		const HttpResult got = httpGet(base + archive->url, [&](uint64_t bytes, uint64_t) {
			if (progress)
				progress("download", before + bytes, total, archive->name);
		}, path, {}, cancelled);
		if (cancelled && cancelled())
			return cancel();
		if (!got.ok())
		{
			error = "The file " + archive->name + " of " + id + " did not come: " + (got.error.empty() ? "status " + std::to_string(got.status) : got.error);
			return false;
		}
		done += archive->size;
		const std::string hash = archiveHash(hashes, archive->name, path, {}, cancelled);
		if (cancelled && cancelled())
			return cancel();
		if (fileSize(path) != static_cast<int64_t>(archive->size) || hash != archive->hash)
		{
			deleteFile(path);
			error = "The file " + archive->name + " of " + id + " came damaged (its size or hash differs from the site's). Try again.";
			return false;
		}
		replaceFile(join(mod.folder, HASHES), hashes.dump(1));
	}
	// What the folder has beyond the index (a part of a download of before) and the older versions go.
	for (const std::wstring& file : listFolder(mod.folder, false))
	{
		const std::string name = narrow(file);
		const bool keep = file == HASHES || file == WHOLE || std::any_of(archives.begin(), archives.end(), [&](const Archive& a) { return localName(a.name) == file; });
		if (!keep)
			deleteFile(join(mod.folder, file));
	}
	for (const std::wstring& version : older)
	{
		logLine("the mod %s: its version %s removed", id.c_str(), narrow(version).c_str());
		removeTree(join(root, version));
	}
	// Whole: every file of the index there and right.
	json files = json::array();
	for (const Archive& archive : archives)
		files.push_back(json{ { "name", narrow(localName(archive.name)) }, { "size", archive.size } });
	replaceFile(join(mod.folder, WHOLE), json{ { "version", mod.version }, { "files", files } }.dump(1));
	mod.bytes = folderBytes(mod.folder);
	logLine("the mod %s %s: %u files, %llu bytes, in %s", id.c_str(), mod.version.c_str(), static_cast<unsigned>(archives.size()),
		static_cast<unsigned long long>(mod.bytes), narrow(mod.folder).c_str());
	return true;
}

std::vector<ModFolder> keptMods()
{
	std::vector<ModFolder> kept;
	const std::wstring mods = modsFolder();
	for (const std::wstring& id : listFolder(mods, true))
	{
		for (const std::wstring& version : listFolder(join(mods, id), true))
		{
			ModFolder mod;
			mod.id = narrow(id);
			mod.version = narrow(version);
			mod.folder = join(join(mods, id), version);
			// A version that the shell did not prepare to its end is not kept: the lobby asks before its download, and
			// without the site none plays.
			if (!keptWhole(mod.folder))
			{
				logLine("the mod %s %s is not whole: not kept", mod.id.c_str(), mod.version.c_str());
				continue;
			}
			mod.bytes = folderBytes(mod.folder);
			kept.push_back(mod);
		}
	}
	return kept;
}

void migrateModArchives()
{
	const std::wstring mods = modsFolder();
	for (const std::wstring& id : listFolder(mods, true))
	{
		for (const std::wstring& version : listFolder(join(mods, id), true))
		{
			const std::wstring folder = join(join(mods, id), version);
			for (const std::wstring& file : listFolder(folder, false))
			{
				const std::string name = narrow(file);
				if (name.size() <= 4 || compareNoCase(name.substr(name.size() - 4), ".big") != 0)
					continue;
				// A .big beside its .big.mod replaces it, as the page's migration does.
				if (renameFile(join(folder, file), join(folder, file + L".mod")))
					logLine("the mod %s %s: %s renamed to %s.mod, out of the game folder's search", narrow(id).c_str(), narrow(version).c_str(),
						name.c_str(), name.c_str());
				else
					logLine("the mod %s %s: %s could not be renamed", narrow(id).c_str(), narrow(version).c_str(), name.c_str());
			}
		}
	}
}

bool removeMod(const std::string& id, std::string& error)
{
	if (!plainName(id))
	{
		error = "no mod of the name " + id;
		return false;
	}
	const std::wstring folder = join(modsFolder(), widen(id));
	if (modifiedTime(folder) != 0 && !removeTree(folder))
	{
		error = "The folder of " + id + " cannot be removed: " + narrow(folder);
		return false;
	}
	logLine("the mod %s removed", id.c_str());
	return true;
}

bool writeMapFile(const std::string& path, const std::string& data, std::string& error)
{
	// Under Maps of the user data only: plain names, one folder deep or more, nothing above.
	std::string relative = path;
	if (startsWithNoCase(relative, "Maps/") || startsWithNoCase(relative, "Maps\\"))
		relative = relative.substr(5);
	std::wstring target = join(userDataFolder(), L"Maps");
	size_t start = 0;
	std::vector<std::string> parts;
	while (start <= relative.size())
	{
		const size_t slash = relative.find_first_of("/\\", start);
		parts.push_back(relative.substr(start, slash == std::string::npos ? std::string::npos : slash - start));
		if (slash == std::string::npos)
			break;
		start = slash + 1;
	}
	if (parts.size() < 2)
	{
		error = "a map file outside a folder of its own: " + path;
		return false;
	}
	for (const std::string& part : parts)
	{
		if (!plainName(part))
		{
			error = "a map file of a broken path: " + path;
			return false;
		}
	}
	for (size_t i = 0; i + 1 < parts.size(); ++i)
		target = join(target, widen(parts[i]));
	makeFolders(target);
	target = join(target, widen(parts.back()));
	if (!replaceFile(target, data))
	{
		error = "cannot write " + narrow(target);
		return false;
	}
	return true;
}

std::vector<std::string> listMaps()
{
	std::vector<std::string> out;
	std::function<void(const std::wstring&, const std::string&)> walk = [&](const std::wstring& folder, const std::string& prefix) {
		for (const std::wstring& name : listFolder(folder, true))
			walk(join(folder, name), prefix + narrow(name) + "/");
		for (const std::wstring& name : listFolder(folder, false))
			out.push_back(prefix + narrow(name));
	};
	walk(join(userDataFolder(), L"Maps"), "");
	return out;
}

} // namespace shell
