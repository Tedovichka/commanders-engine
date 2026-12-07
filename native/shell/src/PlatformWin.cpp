// The shell on Windows: files, the registry, the log, HTTP and WebSockets of WinHTTP, SHA-256 of BCrypt.
#include "Platform.h"

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace shell
{

std::wstring widen(const std::string& text)
{
	if (text.empty())
		return std::wstring();
	const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
	std::wstring out(static_cast<size_t>(size), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &out[0], size);
	return out;
}

std::string narrow(const std::wstring& text)
{
	if (text.empty())
		return std::string();
	const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
	std::string out(static_cast<size_t>(size), '\0');
	WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &out[0], size, nullptr, nullptr);
	return out;
}

std::wstring join(const std::wstring& a, const std::wstring& b)
{
	if (a.empty())
		return b;
	const wchar_t last = a.back();
	return last == L'\\' || last == L'/' ? a + b : a + L"\\" + b;
}

std::wstring dataFolder()
{
	static std::wstring s_folder;
	if (!s_folder.empty())
		return s_folder;
	wchar_t path[MAX_PATH];
	if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path)))
		s_folder = join(path, L"CommandersOnline");
	else
		s_folder = join(exeFolder(), L"CommandersOnlineData");
	makeFolders(s_folder);
	return s_folder;
}

std::wstring exeFolder()
{
	wchar_t path[MAX_PATH];
	const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
	std::wstring exe(path, length);
	const size_t slash = exe.find_last_of(L"\\/");
	return slash == std::wstring::npos ? L"." : exe.substr(0, slash);
}

bool fileExists(const std::wstring& path)
{
	const DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool folderExists(const std::wstring& path)
{
	const DWORD attributes = GetFileAttributesW(path.c_str());
	return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool makeFolders(const std::wstring& path)
{
	const int result = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
	return result == ERROR_SUCCESS || result == ERROR_ALREADY_EXISTS || result == ERROR_FILE_EXISTS;
}

int64_t fileSize(const std::wstring& path)
{
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
		return -1;
	return (static_cast<int64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
}

bool readFile(const std::wstring& path, std::string& out)
{
	FILE* file = _wfopen(path.c_str(), L"rb");
	if (file == nullptr)
		return false;
	out.clear();
	char chunk[65536];
	size_t count;
	while ((count = fread(chunk, 1, sizeof(chunk), file)) > 0)
		out.append(chunk, count);
	fclose(file);
	return true;
}

bool writeFile(const std::wstring& path, const std::string& data)
{
	FILE* file = _wfopen(path.c_str(), L"wb");
	if (file == nullptr)
		return false;
	const bool ok = fwrite(data.data(), 1, data.size(), file) == data.size();
	return fclose(file) == 0 && ok;
}

bool replaceFile(const std::wstring& path, const std::string& data)
{
	const std::wstring part = path + L".part";
	if (!writeFile(part, data))
		return false;
	return MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

std::vector<std::wstring> listFolder(const std::wstring& folder, bool folders)
{
	std::vector<std::wstring> names;
	WIN32_FIND_DATAW found;
	HANDLE find = FindFirstFileW(join(folder, L"*").c_str(), &found);
	if (find == INVALID_HANDLE_VALUE)
		return names;
	do
	{
		const std::wstring name = found.cFileName;
		if (name == L"." || name == L"..")
			continue;
		if (((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) == folders)
			names.push_back(name);
	} while (FindNextFileW(find, &found));
	FindClose(find);
	return names;
}

bool removeTree(const std::wstring& path)
{
	for (const std::wstring& name : listFolder(path, true))
		removeTree(join(path, name));
	for (const std::wstring& name : listFolder(path, false))
		DeleteFileW(join(path, name).c_str());
	return RemoveDirectoryW(path.c_str()) != 0;
}

/// SHA-256 of bytes in hex, empty when BCrypt fails.
static std::string sha256Hex(const unsigned char* data, size_t size)
{
	BCRYPT_ALG_HANDLE algorithm = nullptr;
	std::string hex;
	unsigned char digest[32];
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
		&& BCryptHash(algorithm, nullptr, 0, const_cast<unsigned char*>(data), static_cast<ULONG>(size), digest, sizeof(digest)) == 0)
	{
		static const char* const digits = "0123456789abcdef";
		for (unsigned char byte : digest)
		{
			hex.push_back(digits[byte >> 4]);
			hex.push_back(digits[byte & 15]);
		}
	}
	if (algorithm != nullptr)
		BCryptCloseAlgorithmProvider(algorithm, 0);
	return hex;
}

std::string sha256File(const std::wstring& path)
{
	FILE* file = _wfopen(path.c_str(), L"rb");
	if (file == nullptr)
		return std::string();
	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	std::string hex;
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
		&& BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0)
	{
		std::vector<unsigned char> chunk(1 << 20);
		size_t count;
		bool ok = true;
		while (ok && (count = fread(chunk.data(), 1, chunk.size(), file)) > 0)
			ok = BCryptHashData(hash, chunk.data(), static_cast<ULONG>(count), 0) == 0;
		unsigned char digest[32];
		if (ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0)
		{
			static const char* const digits = "0123456789abcdef";
			for (unsigned char byte : digest)
			{
				hex.push_back(digits[byte >> 4]);
				hex.push_back(digits[byte & 15]);
			}
		}
	}
	if (hash != nullptr)
		BCryptDestroyHash(hash);
	if (algorithm != nullptr)
		BCryptCloseAlgorithmProvider(algorithm, 0);
	fclose(file);
	return hex;
}

std::string pieceHashFile(const std::wstring& path, const Progress& progress, const Cancelled& cancelled)
{
	const uint64_t PIECE = 16 * 1024 * 1024;
	FILE* file = _wfopen(path.c_str(), L"rb");
	if (file == nullptr)
		return std::string();
	BCRYPT_ALG_HANDLE algorithm = nullptr;
	BCRYPT_HASH_HANDLE piece = nullptr;
	BCRYPT_HASH_HANDLE whole = nullptr;
	std::string hex;
	bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0
		&& BCryptCreateHash(algorithm, &whole, nullptr, 0, nullptr, 0, 0) == 0;
	std::vector<unsigned char> chunk(1 << 20);
	uint64_t done = 0;
	uint64_t inPiece = 0;
	unsigned char digest[32];
	size_t count;
	while (ok && (count = fread(chunk.data(), 1, chunk.size(), file)) > 0)
	{
		if (piece == nullptr)
			ok = BCryptCreateHash(algorithm, &piece, nullptr, 0, nullptr, 0, 0) == 0;
		ok = ok && BCryptHashData(piece, chunk.data(), static_cast<ULONG>(count), 0) == 0;
		done += count;
		inPiece += count;
		// The chunks divide the pieces: a piece ends with its last chunk.
		if (ok && inPiece == PIECE)
		{
			ok = BCryptFinishHash(piece, digest, sizeof(digest), 0) == 0 && BCryptHashData(whole, digest, sizeof(digest), 0) == 0;
			BCryptDestroyHash(piece);
			piece = nullptr;
			inPiece = 0;
		}
		if (progress)
			progress(done, 0);
		if (cancelled && cancelled())
			ok = false;
	}
	if (ok && piece != nullptr)
		ok = BCryptFinishHash(piece, digest, sizeof(digest), 0) == 0 && BCryptHashData(whole, digest, sizeof(digest), 0) == 0;
	if (ok && !ferror(file) && BCryptFinishHash(whole, digest, sizeof(digest), 0) == 0)
	{
		static const char* const digits = "0123456789abcdef";
		for (unsigned char byte : digest)
		{
			hex.push_back(digits[byte >> 4]);
			hex.push_back(digits[byte & 15]);
		}
	}
	if (piece != nullptr)
		BCryptDestroyHash(piece);
	if (whole != nullptr)
		BCryptDestroyHash(whole);
	if (algorithm != nullptr)
		BCryptCloseAlgorithmProvider(algorithm, 0);
	fclose(file);
	return hex;
}

std::wstring registryString(bool machine, const std::wstring& key, const std::wstring& name)
{
	for (REGSAM view : { KEY_WOW64_32KEY, KEY_WOW64_64KEY })
	{
		wchar_t value[2048];
		DWORD size = sizeof(value);
		if (RegGetValueW(machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, key.c_str(), name.c_str(),
				RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | (view == KEY_WOW64_32KEY ? RRF_SUBKEY_WOW6432KEY : RRF_SUBKEY_WOW6464KEY),
				nullptr, value, &size) == ERROR_SUCCESS)
			return value;
	}
	return std::wstring();
}

bool deleteFile(const std::wstring& path)
{
	return DeleteFileW(path.c_str()) != 0;
}

bool renameFile(const std::wstring& from, const std::wstring& to)
{
	return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

int64_t modifiedTime(const std::wstring& path)
{
	WIN32_FILE_ATTRIBUTE_DATA data;
	if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
		return 0;
	return (static_cast<int64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
}

bool canWriteIn(const std::wstring& folder)
{
	if (!makeFolders(folder))
		return false;
	HANDLE probe = CreateFileW(join(folder, L"write.test").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
		FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
	if (probe == INVALID_HANDLE_VALUE)
		return false;
	CloseHandle(probe);
	return true;
}

int compareNoCase(const std::string& a, const std::string& b)
{
	return _stricmp(a.c_str(), b.c_str());
}

int compareNoCase(const std::string& a, const std::string& b, size_t count)
{
	return _strnicmp(a.c_str(), b.c_str(), count);
}

void sleepMs(int ms)
{
	Sleep(static_cast<DWORD>(ms));
}

std::vector<std::wstring> steamRoots()
{
	std::vector<std::wstring> roots;
	const std::wstring fromUser = registryString(false, L"Software\\Valve\\Steam", L"SteamPath");
	const std::wstring fromMachine = registryString(true, L"SOFTWARE\\Valve\\Steam", L"InstallPath");
	for (std::wstring root : { fromUser, fromMachine, std::wstring(L"C:\\Program Files (x86)\\Steam"), std::wstring(L"C:\\Program Files\\Steam") })
	{
		for (wchar_t& c : root)
			c = c == L'/' ? L'\\' : c;
		bool known = false;
		for (const std::wstring& seen : roots)
			known = known || seen == root;
		if (!root.empty() && !known && folderExists(root))
			roots.push_back(root);
	}
	return roots;
}

std::wstring enginePath(const std::wstring& path)
{
	return path;
}

void allowForeground(uint32_t pid)
{
	if (pid != 0)
		AllowSetForegroundWindow(pid);
}

// ------------------------------------------------------------------------------------------------
// The engine as a process: in the job of the shell, so that it ends with it, also when the shell crashes.

namespace
{
HANDLE shellJob()
{
	static HANDLE s_job = [] {
		HANDLE created = CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
		limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (created != nullptr)
			SetInformationJobObject(created, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
		return created;
	}();
	return s_job;
}

std::wstring quoteArgument(const std::wstring& argument)
{
	if (!argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos)
		return argument;
	std::wstring out = L"\"";
	for (wchar_t c : argument)
	{
		if (c == L'"')
			out += L'\\';
		out += c;
	}
	// A trailing backslash would escape the closing quote.
	if (!argument.empty() && argument.back() == L'\\')
		out += L'\\';
	return out + L"\"";
}
}

// ------------------------------------------------------------------------------------------------
// Self-update (SelfUpdate.cpp): the exe that runs can be renamed but not written, so it moves aside to <exe>.old, the new
// one takes its name and starts as a new process, and its start removes <exe>.old.

namespace
{
/// The exe of this shell as it was at the first call: an update moves it aside and puts the new one in its place.
std::wstring ownExe()
{
	static const std::wstring s_exe = [] {
		wchar_t path[MAX_PATH];
		const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
		return std::wstring(path, length);
	}();
	return s_exe;
}

std::wstring updateDownload() { return ownExe() + L".update"; }
std::wstring exeBefore() { return ownExe() + L".old"; }
}

bool holdUpdateLock(int waitMs)
{
	// A file of the app's data that no other process may open while this one has it: the lock ends with the process, and
	// no child of it (the engine) inherits it.
	static HANDLE s_lock = INVALID_HANDLE_VALUE;
	if (s_lock != INVALID_HANDLE_VALUE)
		return true;
	const std::wstring path = join(dataFolder(), L"update.lock");
	for (int waited = 0;; waited += 100)
	{
		const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (file != INVALID_HANDLE_VALUE)
		{
			s_lock = file;
			return true;
		}
		if (GetLastError() != ERROR_SHARING_VIOLATION)
			return true;
		if (waited >= waitMs)
			return false;
		Sleep(100);
	}
}

bool updateDownloadPath(std::wstring& file, std::string& error)
{
	if (!canWriteIn(exeFolder()))
	{
		error = "its folder " + narrow(exeFolder()) + " cannot be written";
		return false;
	}
	file = updateDownload();
	return true;
}

bool unpackUpdate(const std::wstring& file, std::wstring& program, std::string&)
{
	// The download is the exe itself.
	program = file;
	return true;
}

int programVersion(const std::wstring& program, std::string& version, std::string& error)
{
	const std::wstring out = join(dataFolder(), L"update-version.txt");
	DeleteFileW(out.c_str());
	const std::wstring command = quoteArgument(program) + L" --write-version " + quoteArgument(out);
	std::vector<wchar_t> line(command.begin(), command.end());
	line.push_back(0);
	STARTUPINFOW startup = { sizeof(startup) };
	PROCESS_INFORMATION process = {};
	// A program that cannot load shows no dialog of the system (the child has this error mode too): it ends with the code
	// of why.
	const UINT mode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
	const BOOL started = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process);
	const DWORD code = GetLastError();
	SetErrorMode(mode);
	if (!started)
	{
		error = "it did not start (error " + std::to_string(code) + ")";
		return -1;
	}
	CloseHandle(process.hThread);
	if (WaitForSingleObject(process.hProcess, 15000) != WAIT_OBJECT_0)
	{
		TerminateProcess(process.hProcess, 1);
		WaitForSingleObject(process.hProcess, 2000);
		CloseHandle(process.hProcess);
		error = "it did not answer within 15 s";
		return -1;
	}
	DWORD exitCode = 0;
	GetExitCodeProcess(process.hProcess, &exitCode);
	CloseHandle(process.hProcess);
	std::string said;
	readFile(out, said);
	DeleteFileW(out.c_str());
	while (!said.empty() && (said.back() == '\n' || said.back() == '\r' || said.back() == ' '))
		said.pop_back();
	if (exitCode != 0 || said.empty())
	{
		char text[64];
		std::snprintf(text, sizeof(text), "it ended with 0x%08lX and no version", static_cast<unsigned long>(exitCode));
		error = text;
		return 0;
	}
	version = said;
	return 1;
}

bool installUpdate(const std::wstring& file, std::string& error)
{
	const std::wstring exe = ownExe();
	const std::wstring before = exeBefore();
	DeleteFileW(before.c_str());
	if (!MoveFileExW(exe.c_str(), before.c_str(), MOVEFILE_REPLACE_EXISTING))
	{
		const DWORD code = GetLastError();
		error = "the app cannot be moved aside to " + narrow(before) + " (error " + std::to_string(code) + ")";
		DeleteFileW(file.c_str());
		return false;
	}
	logLine("the update: %s moved aside to %s", narrow(exe).c_str(), narrow(before).c_str());
	// An antivirus may hold the new file for a moment after its download.
	DWORD code = 0;
	for (int attempt = 0; attempt < 20; ++attempt)
	{
		if (MoveFileExW(file.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING))
		{
			logLine("the update: the new version is %s", narrow(exe).c_str());
			return true;
		}
		code = GetLastError();
		Sleep(250);
	}
	error = "the new version cannot take the name " + narrow(exe) + " (error " + std::to_string(code) + ")";
	if (MoveFileExW(before.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING))
		DeleteFileW(file.c_str());
	else
	{
		// Neither has the app's name now: both stay, for a person to rename one.
		const DWORD back = GetLastError();
		logLine("the update: the app of before cannot go back to %s (error %lu): it is %s, the new one %s", narrow(exe).c_str(), back,
			narrow(before).c_str(), narrow(file).c_str());
	}
	return false;
}

bool restartShell(const std::vector<std::wstring>& args, std::string& error)
{
	const std::wstring exe = ownExe();
	std::wstring command = quoteArgument(exe);
	for (const std::wstring& argument : args)
		command += L" " + quoteArgument(argument);
	logLine("the update: starting %s", narrow(command).c_str());
	logPause();
	PROCESS_INFORMATION process = {};
	DWORD code = 0;
	bool started = false;
	// Out of a job that this process may be in (a launcher's), whose end would end the new one too, when the job allows it;
	// an antivirus may hold the new exe for a moment.
	for (int attempt = 0; attempt < 10 && !started; ++attempt)
	{
		for (const DWORD flags : { static_cast<DWORD>(CREATE_BREAKAWAY_FROM_JOB), static_cast<DWORD>(0) })
		{
			STARTUPINFOW startup = { sizeof(startup) };
			std::vector<wchar_t> line(command.begin(), command.end());
			line.push_back(0);
			if (CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &startup, &process))
			{
				started = true;
				break;
			}
			code = GetLastError();
		}
		if (!started)
			Sleep(300);
	}
	if (!started)
	{
		logResume();
		error = "the new version did not start (error " + std::to_string(code) + ")";
		return false;
	}
	// Its window comes to the front, as this one had it.
	AllowSetForegroundWindow(process.dwProcessId);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return true;
}

bool undoUpdate(std::string& error)
{
	const std::wstring exe = ownExe();
	const std::wstring before = exeBefore();
	if (GetFileAttributesW(before.c_str()) == INVALID_FILE_ATTRIBUTES)
	{
		error = "no app of before at " + narrow(before);
		return false;
	}
	// The new one aside (it may be gone), the one of before back to its name.
	MoveFileExW(exe.c_str(), updateDownload().c_str(), MOVEFILE_REPLACE_EXISTING);
	if (!MoveFileExW(before.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING))
	{
		const DWORD code = GetLastError();
		error = "the app of before cannot go back to " + narrow(exe) + " (error " + std::to_string(code) + ")";
		return false;
	}
	logLine("the update: undone, %s is the version of before again", narrow(exe).c_str());
	return true;
}

void cleanUpUpdate()
{
	for (const std::wstring& left : { updateDownload(), updateDownload() + L".part" })
	{
		if (DeleteFileW(left.c_str()))
			logLine("an update left %s: removed", narrow(left).c_str());
	}
	const std::wstring before = exeBefore();
	if (GetFileAttributesW(before.c_str()) == INVALID_FILE_ATTRIBUTES)
		return;
	// The exe of before ends a moment after it started this one.
	std::thread([before] {
		DWORD code = 0;
		for (int attempt = 0; attempt < 40; ++attempt)
		{
			if (DeleteFileW(before.c_str()))
			{
				logLine("an update left %s: removed", narrow(before).c_str());
				return;
			}
			code = GetLastError();
			if (code == ERROR_FILE_NOT_FOUND)
				return;
			Sleep(500);
		}
		logLine("an update left %s, which cannot be removed (error %lu): at the next start", narrow(before).c_str(), code);
	}).detach();
}

struct ChildProcess::Impl
{
	HANDLE process = nullptr;
	DWORD pid = 0;
};

ChildProcess::ChildProcess() : m_impl(new Impl) {}

ChildProcess::~ChildProcess()
{
	if (m_impl->process != nullptr)
		CloseHandle(m_impl->process);
	delete m_impl;
}

bool ChildProcess::start(const std::vector<std::wstring>& argv, const std::wstring& folder, const std::vector<std::pair<std::string, std::string>>& environment,
	const std::wstring& outputFile, std::string& error)
{
	if (argv.empty())
	{
		error = "nothing to start";
		return false;
	}
	std::wstring command;
	for (const std::wstring& argument : argv)
		command += (command.empty() ? L"" : L" ") + quoteArgument(argument);
	for (const auto& variable : environment)
		SetEnvironmentVariableW(widen(variable.first).c_str(), widen(variable.second).c_str());
	SECURITY_ATTRIBUTES inherit = { sizeof(inherit), nullptr, TRUE };
	HANDLE out = outputFile.empty() ? INVALID_HANDLE_VALUE
		: CreateFileW(outputFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	STARTUPINFOW startup = { sizeof(startup) };
	if (out != INVALID_HANDLE_VALUE)
	{
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdOutput = out;
		startup.hStdError = out;
		startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	}
	PROCESS_INFORMATION process = {};
	std::vector<wchar_t> line(command.begin(), command.end());
	line.push_back(0);
	const BOOL created = CreateProcessW(argv[0].c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr,
		folder.empty() ? nullptr : folder.c_str(), &startup, &process);
	const DWORD code = GetLastError();
	if (out != INVALID_HANDLE_VALUE)
		CloseHandle(out);
	if (!created)
	{
		error = "the engine did not start, error " + std::to_string(code);
		return false;
	}
	AssignProcessToJobObject(shellJob(), process.hProcess);
	ResumeThread(process.hThread);
	CloseHandle(process.hThread);
	m_impl->process = process.hProcess;
	m_impl->pid = process.dwProcessId;
	return true;
}

bool ChildProcess::waitFor(int ms)
{
	return m_impl->process == nullptr || WaitForSingleObject(m_impl->process, static_cast<DWORD>(ms)) == WAIT_OBJECT_0;
}

int ChildProcess::exitCode()
{
	DWORD code = STILL_ACTIVE;
	if (m_impl->process != nullptr)
		GetExitCodeProcess(m_impl->process, &code);
	return static_cast<int>(code);
}

void ChildProcess::terminate()
{
	if (m_impl->process != nullptr && !waitFor(0))
		TerminateProcess(m_impl->process, 1);
}

uint32_t ChildProcess::pid() const
{
	return m_impl->pid;
}

namespace
{
std::mutex s_logLock;
FILE* s_log = nullptr;
std::wstring s_logPath;
}

void logOpen(const std::wstring& path, bool append)
{
	std::lock_guard<std::mutex> lock(s_logLock);
	s_logPath = path;
	// The log of the shell that ran before stays one start more; a shell that an update started goes on with the log of
	// the one it replaced.
	if (!append)
		MoveFileExW(path.c_str(), (path + L".prev").c_str(), MOVEFILE_REPLACE_EXISTING);
	s_log = _wfopen(path.c_str(), append ? L"a" : L"w");
}

void logPause()
{
	std::lock_guard<std::mutex> lock(s_logLock);
	if (s_log != nullptr)
		fclose(s_log);
	s_log = nullptr;
}

void logResume()
{
	std::lock_guard<std::mutex> lock(s_logLock);
	if (s_log == nullptr && !s_logPath.empty())
		s_log = _wfopen(s_logPath.c_str(), L"a");
}

void logLine(const char* format, ...)
{
	char text[4096];
	va_list args;
	va_start(args, format);
	vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	SYSTEMTIME now;
	GetLocalTime(&now);
	std::lock_guard<std::mutex> lock(s_logLock);
	FILE* out = s_log != nullptr ? s_log : stderr;
	fprintf(out, "%02d:%02d:%02d.%03d %s\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, text);
	fflush(out);
}

// ------------------------------------------------------------------------------------------------
// HTTP and WebSockets of WinHTTP.

namespace
{

struct Url
{
	bool secure = false;
	std::wstring host;
	INTERNET_PORT port = 0;
	std::wstring path; // with the query
};

bool crack(const std::string& text, Url& url)
{
	// WinHTTP cracks http and https only: ws and wss are those with the upgrade to a WebSocket.
	std::string address = text;
	if (address.rfind("ws://", 0) == 0)
		address = "http://" + address.substr(5);
	else if (address.rfind("wss://", 0) == 0)
		address = "https://" + address.substr(6);
	const std::wstring wide = widen(address);
	URL_COMPONENTS parts = {};
	parts.dwStructSize = sizeof(parts);
	wchar_t host[256];
	wchar_t path[4096];
	wchar_t extra[4096];
	parts.lpszHostName = host;
	parts.dwHostNameLength = ARRAYSIZE(host);
	parts.lpszUrlPath = path;
	parts.dwUrlPathLength = ARRAYSIZE(path);
	parts.lpszExtraInfo = extra;
	parts.dwExtraInfoLength = ARRAYSIZE(extra);
	if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts))
		return false;
	url.secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
	url.host.assign(host, parts.dwHostNameLength);
	url.port = parts.nPort != 0 ? parts.nPort : (url.secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT);
	url.path.assign(path, parts.dwUrlPathLength);
	url.path.append(extra, parts.dwExtraInfoLength);
	if (url.path.empty())
		url.path = L"/";
	return true;
}

HINTERNET session()
{
	static HINTERNET s_session = WinHttpOpen(L"CommandersOnline-Shell/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
		WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	return s_session;
}

std::string lastError(const std::string& what)
{
	return what + " failed, error " + std::to_string(GetLastError());
}

} // namespace

HttpResult httpGet(const std::string& address, const Progress& progress, const std::wstring& toFile,
	const std::vector<std::pair<std::string, std::string>>& headers, const Cancelled& cancelled, const Sink& sink)
{
	HttpResult result;
	Url url;
	// ws:// and wss:// are not for here, but crack takes them; http(s) only.
	if (address.rfind("http://", 0) != 0 && address.rfind("https://", 0) != 0)
	{
		result.error = "not an http(s) address: " + address;
		return result;
	}
	if (!crack(address, url))
	{
		result.error = "a broken address: " + address;
		return result;
	}
	HINTERNET connection = WinHttpConnect(session(), url.host.c_str(), url.port, 0);
	HINTERNET request = connection != nullptr ? WinHttpOpenRequest(connection, L"GET", url.path.c_str(), nullptr, WINHTTP_NO_REFERER,
		WINHTTP_DEFAULT_ACCEPT_TYPES, url.secure ? WINHTTP_FLAG_SECURE : 0) : nullptr;
	FILE* file = nullptr;
	const std::wstring part = toFile + L".part";
	do
	{
		if (request == nullptr)
		{
			result.error = lastError("WinHttpOpenRequest");
			break;
		}
		WinHttpSetTimeouts(request, 10000, 10000, 15000, 60000);
		std::wstring extra;
		for (const auto& header : headers)
			extra += widen(header.first + ": " + header.second + "\r\n");
		if (!WinHttpSendRequest(request, extra.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra.c_str(), extra.empty() ? 0 : static_cast<DWORD>(-1L),
				WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
			|| !WinHttpReceiveResponse(request, nullptr))
		{
			result.error = lastError("the request of " + address);
			break;
		}
		DWORD status = 0;
		DWORD size = sizeof(status);
		WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
		result.status = static_cast<int>(status);
		uint64_t total = 0;
		wchar_t length[32];
		DWORD lengthSize = sizeof(length);
		if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &lengthSize, WINHTTP_NO_HEADER_INDEX))
			total = _wcstoui64(length, nullptr, 10);
		if (!toFile.empty() && result.ok())
		{
			file = _wfopen(part.c_str(), L"wb");
			if (file == nullptr)
			{
				result.error = "cannot write " + narrow(part);
				break;
			}
		}
		uint64_t got = 0;
		std::vector<char> chunk(256 * 1024);
		for (;;)
		{
			// A sink takes what came as it comes: a stream (the relay of the lobby) sends less than a buffer at a time.
			DWORD available = static_cast<DWORD>(chunk.size());
			if (sink && !WinHttpQueryDataAvailable(request, &available))
			{
				result.error = lastError("WinHttpQueryDataAvailable");
				break;
			}
			DWORD read = 0;
			if (!WinHttpReadData(request, chunk.data(), std::min(available, static_cast<DWORD>(chunk.size())), &read))
			{
				result.error = lastError("WinHttpReadData");
				break;
			}
			if (read == 0)
				break;
			if (cancelled && cancelled())
			{
				result.error = "cancelled";
				break;
			}
			got += read;
			if (sink)
			{
				if (!sink(result.status, chunk.data(), read))
				{
					result.error = "cancelled";
					break;
				}
			}
			else if (file != nullptr)
			{
				if (fwrite(chunk.data(), 1, read, file) != read)
				{
					result.error = "cannot write " + narrow(part);
					break;
				}
			}
			else
				result.body.append(chunk.data(), read);
			if (progress)
				progress(got, total);
		}
	} while (false);
	if (file != nullptr)
	{
		fclose(file);
		if (result.ok())
		{
			if (!MoveFileExW(part.c_str(), toFile.c_str(), MOVEFILE_REPLACE_EXISTING))
				result.error = "cannot rename " + narrow(part);
		}
		else
			DeleteFileW(part.c_str());
	}
	if (request != nullptr)
		WinHttpCloseHandle(request);
	if (connection != nullptr)
		WinHttpCloseHandle(connection);
	return result;
}

struct WebSocket::Impl
{
	std::mutex lock;
	HINTERNET connection = nullptr;
	HINTERNET socket = nullptr;
	bool closed = false;
};

WebSocket::WebSocket() : m_impl(new Impl) {}

WebSocket::~WebSocket()
{
	close();
	std::lock_guard<std::mutex> lock(m_impl->lock);
	if (m_impl->socket != nullptr)
		WinHttpCloseHandle(m_impl->socket);
	if (m_impl->connection != nullptr)
		WinHttpCloseHandle(m_impl->connection);
	delete m_impl;
}

// The flag of the status callback before the request goes out, which the winhttp.h of mingw-w64 leaves out.
#ifndef WINHTTP_CALLBACK_FLAG_SENDING_REQUEST
#define WINHTTP_CALLBACK_FLAG_SENDING_REQUEST WINHTTP_CALLBACK_STATUS_SENDING_REQUEST
#endif

namespace
{
/// The pin of a connection: the hash its certificate must have, and what the check found.
struct Pin
{
	std::string hash;
	bool checked = false;
	bool matches = false;
	bool closed = false;
};

/// The certificate the server showed matches the pin, whatever its name and issuer.
bool certificateMatches(HINTERNET request, const std::string& hash)
{
	PCCERT_CONTEXT certificate = nullptr;
	DWORD size = sizeof(certificate);
	if (!WinHttpQueryOption(request, WINHTTP_OPTION_SERVER_CERT_CONTEXT, &certificate, &size) || certificate == nullptr)
		return false;
	const std::string shown = sha256Hex(certificate->pbCertEncoded, certificate->cbCertEncoded);
	CertFreeCertificateContext(certificate);
	return !shown.empty() && _stricmp(shown.c_str(), hash.c_str()) == 0;
}

/// After the handshake and before the request goes out: a server of another certificate gets nothing, not even the token
/// in the address.
void CALLBACK checkPin(HINTERNET request, DWORD_PTR context, DWORD status, LPVOID, DWORD)
{
	Pin* pin = reinterpret_cast<Pin*>(context);
	if (pin == nullptr || status != WINHTTP_CALLBACK_STATUS_SENDING_REQUEST || pin->checked)
		return;
	pin->checked = true;
	pin->matches = certificateMatches(request, pin->hash);
	if (!pin->matches)
	{
		pin->closed = true;
		WinHttpCloseHandle(request);
	}
}
}

/// Before a request of the direct way with the token: a request without it to the same host, whose certificate is checked,
/// by the callback where it comes, else after the answer. False when the host shows another certificate, or none.
static bool preflightPin(HINTERNET connection, const Url& url, int timeoutMs, const std::string& hash, std::string& error)
{
	HINTERNET request = WinHttpOpenRequest(connection, L"GET", L"/", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
	if (request == nullptr)
	{
		error = lastError("the check of the direct way");
		return false;
	}
	Pin pin;
	pin.hash = hash;
	DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID
		| SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
	WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
	// The connection stays open: the request with the token after it goes over the same, checked one where WinHTTP takes it
	// from its pool.
	WinHttpSetStatusCallback(request, checkPin, WINHTTP_CALLBACK_FLAG_SENDING_REQUEST, 0);
	WinHttpSetTimeouts(request, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
	const bool answered = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(&pin))
		&& WinHttpReceiveResponse(request, nullptr);
	const bool ok = pin.checked ? pin.matches : answered && certificateMatches(request, hash);
	if (!pin.closed)
		WinHttpCloseHandle(request);
	if (!ok)
		error = answered || pin.checked ? "the direct way showed another certificate than the lobby's" : lastError("the check of the direct way");
	(void)url;
	return ok;
}

bool WebSocket::connect(const std::string& address, int timeoutMs, std::string& error, const std::string& pinSha256,
	const std::vector<std::pair<std::string, std::string>>& headers)
{
	Url url;
	if (!crack(address, url))
	{
		error = "a broken address";
		return false;
	}
	HINTERNET connection = WinHttpConnect(session(), url.host.c_str(), url.port, 0);
	if (connection == nullptr)
	{
		error = lastError("WinHttpConnect");
		return false;
	}
	// A request without the token checks the certificate first, every time: the WinHTTP of Wine (Proton Experimental 11,
	// 3 Nov 2026) calls SENDING_REQUEST, but closing the request there does not keep it from going out, so the token reached a
	// server of another certificate (pin-test.sh). The checks of the request itself stay, after it as well.
	if (!pinSha256.empty() && !preflightPin(connection, url, timeoutMs, pinSha256, error))
	{
		WinHttpCloseHandle(connection);
		return false;
	}
	HINTERNET request = WinHttpOpenRequest(connection, L"GET", url.path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
		url.secure ? WINHTTP_FLAG_SECURE : 0);
	bool ok = request != nullptr;
	// Headers of the request, as the key of a gate in front of the lobby (X-Staging-Key of the staging site).
	std::wstring extra;
	for (const auto& header : headers)
		extra += widen(header.first + ": " + header.second + "\r\n");
	Pin pin;
	pin.hash = pinSha256;
	if (ok && !pin.hash.empty())
	{
		// The certificate of the direct way is the lobby's own: the pin stands in for its issuer and name.
		DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID
			| SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
		WinHttpSetOption(request, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof(flags));
		WinHttpSetStatusCallback(request, checkPin, WINHTTP_CALLBACK_FLAG_SENDING_REQUEST, 0);
	}
	if (ok)
	{
		WinHttpSetTimeouts(request, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
		ok = WinHttpSetOption(request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)
			&& WinHttpSendRequest(request, extra.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra.c_str(), extra.empty() ? 0 : static_cast<DWORD>(-1L),
				WINHTTP_NO_REQUEST_DATA, 0, 0, reinterpret_cast<DWORD_PTR>(&pin))
			&& WinHttpReceiveResponse(request, nullptr);
		if (!ok)
			error = pin.closed ? "the direct way showed another certificate than the lobby's" : lastError("the upgrade to a WebSocket");
	}
	if (pin.closed)
		request = nullptr; // closed by the check
	// A WinHTTP that sent no callback before the request (as some of Wine's might): the certificate is checked after it,
	// and a connection to another one ends here.
	if (ok && !pin.hash.empty() && !pin.checked && !certificateMatches(request, pin.hash))
	{
		error = "the direct way showed another certificate than the lobby's";
		ok = false;
	}
	DWORD status = 0;
	if (ok)
	{
		DWORD size = sizeof(status);
		WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
		if (status != 101)
		{
			error = "the lobby answered " + std::to_string(status);
			ok = false;
		}
	}
	HINTERNET socket = ok ? WinHttpWebSocketCompleteUpgrade(request, 0) : nullptr;
	if (ok && socket == nullptr)
		error = lastError("WinHttpWebSocketCompleteUpgrade");
	if (request != nullptr)
		WinHttpCloseHandle(request);
	if (socket == nullptr)
	{
		WinHttpCloseHandle(connection);
		return false;
	}
	// The receive waits as long as it takes: the tunnel watches the silence itself.
	DWORD none = 0;
	WinHttpSetOption(socket, WINHTTP_OPTION_RECEIVE_TIMEOUT, &none, sizeof(none));
	std::lock_guard<std::mutex> lock(m_impl->lock);
	m_impl->connection = connection;
	m_impl->socket = socket;
	m_impl->closed = false;
	return true;
}

bool WebSocket::sendBinary(const uint8_t* data, size_t size)
{
	HINTERNET socket;
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		if (m_impl->closed || m_impl->socket == nullptr)
			return false;
		socket = m_impl->socket;
	}
	return WinHttpWebSocketSend(socket, WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE, const_cast<uint8_t*>(data), static_cast<DWORD>(size)) == NO_ERROR;
}

bool WebSocket::receive(std::vector<uint8_t>& message)
{
	HINTERNET socket;
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		if (m_impl->closed || m_impl->socket == nullptr)
			return false;
		socket = m_impl->socket;
	}
	message.clear();
	uint8_t chunk[65536];
	for (;;)
	{
		DWORD read = 0;
		WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
		if (WinHttpWebSocketReceive(socket, chunk, sizeof(chunk), &read, &type) != NO_ERROR)
			return false;
		if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
			return false;
		message.insert(message.end(), chunk, chunk + read);
		if (type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE)
			return true;
		if (message.size() > 1024 * 1024)
			return false;
	}
}

void WebSocket::close()
{
	std::lock_guard<std::mutex> lock(m_impl->lock);
	if (m_impl->closed)
		return;
	m_impl->closed = true;
	// Closing the handle ends a receive that waits in another thread.
	if (m_impl->socket != nullptr)
	{
		WinHttpCloseHandle(m_impl->socket);
		m_impl->socket = nullptr;
	}
}

} // namespace shell
