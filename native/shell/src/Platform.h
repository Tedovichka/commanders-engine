// The shell of the native client of Commanders Online: what it needs of the system, Windows for now.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace shell
{

std::wstring widen(const std::string& text);
std::string narrow(const std::wstring& text);

/// The folder of the shell's own data: %LOCALAPPDATA%\CommandersOnline, made when missing.
std::wstring dataFolder();
/// The folder of the exe of the shell.
std::wstring exeFolder();

bool fileExists(const std::wstring& path);
bool folderExists(const std::wstring& path);
bool makeFolders(const std::wstring& path);
int64_t fileSize(const std::wstring& path);
bool readFile(const std::wstring& path, std::string& out);
bool writeFile(const std::wstring& path, const std::string& data);
/// Writes beside and renames over: a reader never sees half a file.
bool replaceFile(const std::wstring& path, const std::string& data);
std::vector<std::wstring> listFolder(const std::wstring& folder, bool folders);
bool removeTree(const std::wstring& path);
std::wstring join(const std::wstring& a, const std::wstring& b);

/// SHA-256 of a file as 64 hex digits, empty when it cannot be read.
std::string sha256File(const std::wstring& path);

/// A value of the registry (HKLM/HKCU, both views), empty when missing; always empty on Linux.
std::wstring registryString(bool machine, const std::wstring& key, const std::wstring& name);

bool deleteFile(const std::wstring& path);
bool renameFile(const std::wstring& from, const std::wstring& to);
/// When the file or folder was last written, as a number that only compares: 0 when it is not there.
int64_t modifiedTime(const std::wstring& path);
/// A file can be made in the folder, which is made when missing.
bool canWriteIn(const std::wstring& folder);
int compareNoCase(const std::string& a, const std::string& b);
int compareNoCase(const std::string& a, const std::string& b, size_t count);
void sleepMs(int ms);
/// The roots of Steam on this system (its folder, with steamapps), the first the one in use.
std::vector<std::wstring> steamRoots();
/// A path as the engine takes it: as it is on Windows; under Wine, Z: and backslashes for the root of Linux.
std::wstring enginePath(const std::wstring& path);
/// The engine may take the front of the screen (AllowSetForegroundWindow); nothing to do on Linux.
void allowForeground(uint32_t pid);

/// A program that the shell starts: the engine, under Wine or Proton on Linux. It ends with the shell (a job object on
/// Windows, the signal of its parent's death on Linux). Its output goes into a file.
class ChildProcess
{
public:
	ChildProcess();
	~ChildProcess();
	bool start(const std::vector<std::wstring>& argv, const std::wstring& folder, const std::vector<std::pair<std::string, std::string>>& environment,
		const std::wstring& outputFile, std::string& error);
	/// True once it ended, within the time.
	bool waitFor(int ms);
	int exitCode();
	void terminate();
	uint32_t pid() const;

private:
	struct Impl;
	Impl* m_impl;
};

/// The log of the shell. append: go on with the file as it is, for a shell that an update started, so that one log tells
/// the update; else the log of before is kept one start more, as <path>.prev.
void logOpen(const std::wstring& path, bool append = false);
void logLine(const char* format, ...);
/// The log closed while a new version of the shell starts (self-update), which opens it again; logResume goes on with it
/// when that start failed.
void logPause();
void logResume();

/// Self-update (SelfUpdate.cpp; docs/native-client/DESIGN.md, Updates). Held by one start of the app at a time, to its
/// end: only that one updates the app, so that another start, which may be in a match, keeps its files. Waits for it up to
/// waitMs; true when this process holds it (or no lock can be had at all).
bool holdUpdateLock(int waitMs);
/// Where the download of the new version goes, beside what it replaces: the exe on Windows, the bundle's folder on Linux.
/// False with the reason when this shell cannot replace itself: a folder it cannot write; on Linux, a program that does
/// not run from the bundle.
bool updateDownloadPath(std::wstring& file, std::string& error);
/// The download, checked, made ready where it will run: on Linux the bundle unpacked beside the player's folder (the
/// archive then goes); on Windows the download itself. program: the new version's program. False with the reason; what it
/// made is removed.
bool unpackUpdate(const std::wstring& file, std::wstring& program, std::string& error);
/// The new version's program asked for its version (--write-version: nothing else of it runs), 15 s at most. 1 with the
/// version; 0 when it does not start on this system or ends without one; -1 when that cannot be told (no answer in time,
/// no start for a reason of the moment).
int programVersion(const std::wstring& program, std::string& version, std::string& error);
/// The new version in the place of this shell: on Windows the exe that runs moves aside to <exe>.old and the new one takes
/// its name; on Linux the unpacked bundle and the player's folder are swapped by rename. False with the reason, the shell
/// as it was; when the shell of before could not go back to its place, both stay, with a line in the log.
bool installUpdate(const std::wstring& program, std::string& error);
/// The shell now in this one's place, with these arguments. Linux: exec in this process, the environment of the session
/// back (what waits for the app, Steam or gamescope, goes on waiting), so it returns only when that failed. Windows: a new
/// process; true once it started, and this one then ends.
bool restartShell(const std::vector<std::wstring>& args, std::string& error);
/// The shell of before back in its place, when the new version did not start (restartShell failed).
bool undoUpdate(std::string& error);
/// What an update left beside the shell (the exe or bundle of before, a download, an unpacked bundle) removed: at the
/// start, and when an update stops before its install.
void cleanUpUpdate();

/// An HTTP GET: the body into the string, or into the file when one is named (written beside, then renamed), or into the
/// sink as it comes.
struct HttpResult
{
	int status = 0;
	std::string body;
	std::string error;
	bool ok() const { return status >= 200 && status < 300 && error.empty(); }
};
using Progress = std::function<void(uint64_t bytes, uint64_t total)>;
/// Asked between the pieces of a long task: true ends it (a download then fails with "cancelled").
using Cancelled = std::function<bool()>;
/// The body of an answer piece by piece as it comes, with the answer's status: false ends the request ("cancelled").
using Sink = std::function<bool(int status, const char* data, size_t size)>;
HttpResult httpGet(const std::string& url, const Progress& progress = {}, const std::wstring& toFile = L"",
	const std::vector<std::pair<std::string, std::string>>& headers = {}, const Cancelled& cancelled = {}, const Sink& sink = {});

/// The hash of an archive of a mod, as the lobby's tools/mods/make-mod-index.py and the page's gameCheck.ts make it: the
/// SHA-256 of the SHA-256 digests of each 16 MiB of the file, as 64 hex digits. Empty when it cannot be read or is
/// cancelled.
std::string pieceHashFile(const std::wstring& path, const Progress& progress = {}, const Cancelled& cancelled = {});

/// A WebSocket client (WinHTTP). Blocking calls, one reader thread; close() from any thread ends a receive.
class WebSocket
{
public:
	WebSocket();
	~WebSocket();
	/// Connects to ws:// or wss://, within the timeout. With a pin (the SHA-256 of the DER bytes of a certificate, in hex) the
	/// server must show that certificate, whatever its name and issuer, before anything of the request goes out: the direct
	/// way of the lobby, past Cloudflare, has a certificate that the lobby makes itself.
	bool connect(const std::string& url, int timeoutMs, std::string& error, const std::string& pinSha256 = std::string(),
		const std::vector<std::pair<std::string, std::string>>& headers = {});
	bool sendBinary(const uint8_t* data, size_t size);
	/// A whole message: true with its bytes, false when the connection ended.
	bool receive(std::vector<uint8_t>& message);
	void close();

	struct Impl; ///< Of the system (WinHTTP, libsoup), whose callbacks reach it

private:
	Impl* m_impl;
};

} // namespace shell
