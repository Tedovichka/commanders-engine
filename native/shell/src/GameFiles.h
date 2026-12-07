// What the engine runs on: the Zero Hour of the player, found by itself; the Community Patch of the site, cached; the
// engine of the site's build, downloaded and checked; the custom maps that the lobby hands out.
#pragma once

#include "Platform.h"

#include <string>
#include <vector>

namespace shell
{

struct GameFolder
{
	std::wstring zeroHour;  ///< The folder of Zero Hour, empty when none was found
	std::wstring generals;  ///< The folder of the archives of Generals, when the shell knows it
	std::string language;   ///< Of the installed game, as its archives name it: English, German...
	std::string source;     ///< Where it was found: settings, steam, ea, registry
};

/// Whether the folder holds Zero Hour: its archives of the data.
bool isZeroHourFolder(const std::wstring& folder);
/// The language of the game in the folder: the first whose archive of Zero Hour is there, English last.
std::string languageOf(const std::wstring& folder);
/// The folder of the settings when it holds the game, else Steam, the EA app and Origin, and the keys of the game.
GameFolder findGame(const std::wstring& configured);
/// The Steam libraries: the folders of Steam (steamRoots) and those of their libraryfolders.vdf.
std::vector<std::wstring> steamLibraries();

/// The archives of the Community Patch for the language from the index of the site (archives and sizes), in a folder of
/// the shell's data, downloaded when missing or of another size. Returns the folder, or empty with the error.
std::wstring preparePatch(const std::string& indexUrl, const std::string& language, const Progress& progress, std::string& error,
	const Cancelled& cancelled = {});

/// A mod of the site, kept in the user data at Mods/<id>/<version>/ (where the page keeps it in a browser too): its
/// archives and its files, as mod.ini, which the engine reads from the folder it gets as -mod.
struct ModFolder
{
	std::string id;
	std::string version;
	std::wstring folder;
	uint64_t bytes = 0;
};
/// What the preparation of a mod is at: "checking" while it hashes the archives it has, "download" while archives come.
using ModProgress = std::function<void(const std::string& stage, uint64_t bytes, uint64_t total, const std::string& file)>;
/// The mod of an index of the site (site/mods/<id>/index.json, tools/mods/make-mod-index.py of the lobby), whose id the
/// lobby gives: its archives and files (mod.ini) checked by size and piece hash; those missing or changed downloaded, but
/// an unchanged one of an older version kept, which is moved; the older versions then removed. Without the site, the
/// version kept last.
/// False, with an error for the player, when it cannot be had.
bool prepareMod(const std::string& indexUrl, const std::string& id, const ModProgress& progress, const Cancelled& cancelled, ModFolder& mod,
	std::string& error);
/// The mods kept in the user data, each version with its size.
std::vector<ModFolder> keptMods();
/// Every archive <name>.big of the kept mods renamed <name>.big.mod (a .big beside its .big.mod replaces it): the user data
/// is in the game folder, whose search for *.big would load them over any game (Steam's Zero Hour, an engine of before).
/// Downloads of before, of the shell or the page, are kept so; the shell does it before each start of the engine.
void migrateModArchives();
/// A kept mod removed, all its versions.
bool removeMod(const std::string& id, std::string& error);

/// The engine of a build of the site: <engineUrl>windows/files.json names its files with their sizes and SHA-256, which
/// are downloaded beside each other into engine\<commit>. Returns the exe, or empty with the error.
std::wstring prepareEngine(const std::string& engineUrl, const Progress& progress, std::string& commit, std::string& error,
	const Cancelled& cancelled = {});

/// What runs the Windows engine: nothing on Windows; on Linux WINE (with WINEPREFIX) of the environment when set, else the
/// Proton of Zero Hour from Steam with its prefix, `proton run` as Steam runs the game. False, with the error, when none.
bool findEngineRunner(const GameFolder& game, std::vector<std::wstring>& runner, std::vector<std::pair<std::string, std::string>>& environment,
	std::string& error);

/// The user data of the engine (Options.ini, the custom maps, replays), one folder for every version of the engine: in the
/// game folder, <Zero Hour>\CommandersOnlineData (as the desktop client had it), where the player has the game, or %LOCALAPPDATA%\CommandersOnline\GameData
/// when the game folder cannot be written (Program Files without the rights). inGame says which.
std::wstring chooseUserDataFolder(const GameFolder& game, bool& inGame);
/// The folder chosen last (chooseUserDataFolder, or given: useUserDataFolder), or the one of %LOCALAPPDATA% before.
std::wstring userDataFolder();
void useUserDataFolder(const std::wstring& folder);

/// A custom map file under Maps of the user data: false for a path outside it.
bool writeMapFile(const std::string& path, const std::string& data, std::string& error);
/// The custom maps as paths under Maps/, as the engine page lists them.
std::vector<std::string> listMaps();

} // namespace shell
