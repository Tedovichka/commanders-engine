// The Android app: the engine's files of the game from the player's zip (AndroidGameZip.cpp).
#pragma once

#include <cstdio>
#include <string>
#include <vector>

/// A file of the game from the zip as a stream to read, for LocalFile; null when the zip has no such file of the game.
FILE* AndroidGameZip_fopen(const char* filename, const char* mode);
bool AndroidGameZip_exists(const char* filename);
bool AndroidGameZip_fileInfo(const char* filename, unsigned long long& size, long long& time);
bool AndroidGameZip_list(const char* folder, std::vector<std::string>& files, std::vector<std::string>& folders);
/// The descriptor of the zip that the shell gave the engine's process, once (the engine opens it), or -1.
int AndroidGameZip_takeDescriptor();
