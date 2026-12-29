// The macOS app: the engine's files of the game from the player's zip, read in place as the app for Android reads them
// (android/common/GameZip.h; android/device/AndroidGameZip.cpp is this file there). The shell hands the engine's process
// a descriptor of the zip (macos/shell/GameZipMac.mm: COMMANDERS_GAME_ZIP_FD), the engine opens it as its game folder
// (MacMain.cpp), and these answer for the files of that folder: LocalFile opens one as a stream of its own over the zip,
// StdLocalFileSystem finds, lists and sizes them. They have the names that the shared code calls them by.
#include "GameZip.h"

#include <cstring>

FILE* AndroidGameZip_fopen(const char* filename, const char* mode)
{
	if (!game_zip::active() || mode == nullptr || mode[0] != 'r' || strchr(mode, '+') != nullptr)
		return nullptr;
	game_zip::Entry entry;
	if (!game_zip::find(filename, entry))
		return nullptr;
	return game_zip::openStream(entry);
}

bool AndroidGameZip_exists(const char* filename)
{
	game_zip::Entry entry;
	return game_zip::active() && game_zip::find(filename, entry);
}

bool AndroidGameZip_fileInfo(const char* filename, unsigned long long& size, long long& time)
{
	game_zip::Entry entry;
	if (!game_zip::active() || !game_zip::find(filename, entry))
		return false;
	size = entry.size;
	time = game_zip::unixTime(entry);
	return true;
}

bool AndroidGameZip_list(const char* folder, std::vector<std::string>& files, std::vector<std::string>& folders)
{
	return game_zip::active() && game_zip::list(folder, files, folders);
}
