// The macOS app's shell: the player's zip of the game as the game folder, read in place as the app for Android reads it
// (android/common/GameZip.h): the zip stays where the player keeps it, and each file of the game is a slice of it. A
// player whose Mac has no Zero Hour brings the zip from a computer that has it, made without compression, as for a
// phone (the lobby's gate says how).
//
// The zip stands for one folder, GameZip in the shell's data: the shell's questions about a file of that folder are
// answered from the zip (Platform.h's fileExists), the page gets the files of the map previews out of it
// (WebViewMac.mm), and the engine's process gets a descriptor of the zip when it starts in that folder
// (COMMANDERS_GAME_ZIP_FD, macos/device/MacMain.cpp). What the game writes there, its settings, is on the disk. The
// shell's core knows only a folder.
#pragma once

#include <string>
#include <vector>

namespace mac_game_zip
{
/// The folder that a zip stands for, made when missing.
std::wstring folder();
/// Whether the path names a zip by its ending.
bool named(const std::string& path);
/// The zip as the game: "" when it is the game folder now and kept for the next starts, else why not, for the player.
std::string use(const std::string& path);
/// The zip of the starts before, once, at the first question about a file: a zip that is gone or no game any more
/// leaves the folder without a game, and the shell asks for one.
void restore();
/// A descriptor of the zip for an engine that starts with these arguments, or -1: it starts in the zip's folder.
int descriptorFor(const std::vector<std::wstring>& engineArguments);
} // namespace mac_game_zip
