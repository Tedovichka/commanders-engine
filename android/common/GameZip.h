// The Android app: the game read in place from the player's zip of its folder, as the engine page reads it on iPhone and
// iPad (the lobby's zipEntries.ts): the zip stays where the player keeps it, the app holds a descriptor of it, and each
// file of the game is a slice of it, read with pread. Its entries must be stored (zip -0, 7-Zip's Store), as there.
//
// The files are those that the engine page gives the engine of a zip (the lobby's gameCheck.ts): the archives in the
// folders of Zero Hour (INIZH.big, WindowZH.big) and of Generals (INI.big: ZH_Generals in Zero Hour's folder, as Steam
// has it, or another folder of the zip, as the EA app has it), and of each folder's Data its cursors, its water and the
// scripts it ships. They stand for the files of the game folder: Zero Hour's at its top, Generals' in ZH_Generals.
//
// Compiled into the shell (libshell.so, which checks the game and serves its files to the lobby's page) and into the
// engine (libcommanders.so, whose LocalFile reads them), each process with its own descriptor of the zip.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace game_zip
{
struct Entry
{
	uint64_t offset = 0;	///< of its bytes in the zip, after its local header
	uint64_t size = 0;
	uint16_t date = 0;		///< DOS date and time of the entry
	uint16_t time = 0;
};

/// The zip on the descriptor (which it duplicates and keeps) as the game folder at gameFolder (absolute). Returns "" or
/// why it is no game: "notzip", "damaged", "compressed", "nozerohour", "nogenerals", "unreadable".
std::string open(int fd, const std::string& gameFolder);
/// The zip goes: the game folder is the folder on the disk again.
void close();
bool active();
std::string gameFolder();
/// The size of the zip in bytes, 0 without one.
uint64_t zipSize();

/// The entry of a path of the game folder, absolute or relative to the working directory, with / or \ and in any case;
/// false when the zip has no such file of the game.
bool find(const char* path, Entry& entry);
/// The names of the files and folders that the zip has in a folder of the game folder (the path as find's); false when
/// the path is no folder of it.
bool list(const char* folder, std::vector<std::string>& files, std::vector<std::string>& folders);
/// The bytes of an entry from its offset: how many it read, -1 on an error.
int64_t read(const Entry& entry, uint64_t at, void* buffer, uint64_t bytes);
/// A stream of the C library over an entry, read only, with its own position (funopen); null when it cannot be made.
FILE* openStream(const Entry& entry);
/// The modification time of an entry as Unix seconds (its DOS date and time, local time).
int64_t unixTime(const Entry& entry);
} // namespace game_zip
