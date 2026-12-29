// The macOS app's shell: the player's zip of the game as the game folder, see GameZipMac.h.
#include "GameZipMac.h"

#include "GameZip.h"
#include "Platform.h"

#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <mutex>

namespace mac_game_zip
{
namespace
{
std::mutex theLock;
std::atomic<bool> theRestored{ false };
/// The shell's own descriptor of the zip, of which the engine's process gets a copy (under theLock).
int theFd = -1;

/// Where the shell keeps the path of the zip from one start to the next.
std::wstring keptPath()
{
	return shell::join(shell::dataFolder(), L"game-zip.txt");
}

std::string trimmed(std::string path)
{
	while (path.size() > 1 && path.back() == '/')
		path.pop_back();
	return path;
}

/// What the player reads of why a zip is no game (GameZip.h's words), as the app for Android says it.
std::string wordsOf(const std::string& problem)
{
	if (problem == "notzip")
		return "This file is no zip.";
	if (problem == "compressed")
		return "This zip is compressed. The game reads its zip as it is, without unpacking it, so the zip must be made without "
			"compression: in the Terminal, zip -0 -r ZeroHour.zip <the folder of Zero Hour>; on Windows with 7-Zip, archive format "
			"zip, compression level Store.";
	if (problem == "nozerohour")
		return "This zip has no Zero Hour: INIZH.big and WindowZH.big are not in it.";
	if (problem == "nogenerals")
		return "This zip has no Generals: its INI.big is not in it. Zip the folder of Zero Hour with its ZH_Generals, or with "
			"the folder of Generals beside it.";
	if (problem == "damaged")
		return "This zip is damaged.";
	return "This zip could not be read.";
}

/// The zip opened as the game folder (under theLock): "" or GameZip.h's word. A zip that is none leaves the one before.
std::string openAsGame(const std::string& path)
{
	const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return "unreadable";
	const std::string problem = game_zip::open(fd, trimmed(shell::narrow(folder())));
	if (!problem.empty())
	{
		::close(fd);
		return problem;
	}
	if (theFd >= 0)
		::close(theFd);
	theFd = fd;
	return std::string();
}
} // namespace

std::wstring folder()
{
	const std::wstring path = shell::join(shell::dataFolder(), L"GameZip");
	shell::makeFolders(path);
	return path;
}

bool named(const std::string& path)
{
	return path.size() > 4 && shell::compareNoCase(path.substr(path.size() - 4), ".zip") == 0;
}

std::string use(const std::string& path)
{
	std::lock_guard<std::mutex> lock(theLock);
	theRestored = true;
	const std::string problem = openAsGame(path);
	if (!problem.empty())
	{
		shell::logLine("the zip %s is no game for the app: %s", path.c_str(), problem.c_str());
		return wordsOf(problem);
	}
	shell::replaceFile(keptPath(), path);
	shell::logLine("the player's zip of the game %s (%.1f GB) is the game folder %s now, read in place", path.c_str(), game_zip::zipSize() / 1e9,
		shell::narrow(folder()).c_str());
	return std::string();
}

void restore()
{
	if (theRestored)
		return;
	std::lock_guard<std::mutex> lock(theLock);
	if (theRestored.exchange(true))
		return;
	std::string path;
	if (!shell::readFile(keptPath(), path))
		return;
	while (!path.empty() && (path.back() == '\n' || path.back() == '\r'))
		path.pop_back();
	if (path.empty())
		return;
	const std::string problem = openAsGame(path);
	if (problem.empty())
		shell::logLine("the player's zip of the game %s (%.1f GB) is the game folder %s, read in place", path.c_str(), game_zip::zipSize() / 1e9,
			shell::narrow(folder()).c_str());
	else
		shell::logLine("the player's zip of the game %s is no game any more (%s): the folder %s has none", path.c_str(), problem.c_str(),
			shell::narrow(folder()).c_str());
}

int descriptorFor(const std::vector<std::wstring>& engineArguments)
{
	restore();
	std::lock_guard<std::mutex> lock(theLock);
	if (theFd < 0 || !game_zip::active())
		return -1;
	const std::string mine = trimmed(shell::narrow(folder()));
	for (size_t i = 0; i + 1 < engineArguments.size(); ++i)
		if (engineArguments[i] == L"-setCwd" && trimmed(shell::narrow(engineArguments[i + 1])) == mine)
			return theFd;
	return -1;
}
} // namespace mac_game_zip
