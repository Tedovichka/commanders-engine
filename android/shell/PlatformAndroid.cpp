// The shell of the native client on Android (native/shell/src/Platform.h): files of POSIX in the app's storage, as on Linux;
// HTTP, the WebSocket of the game tunnel and its TLS through Java (ShellBridge.java: HttpURLConnection, SSLSocket), as the
// system has no C++ API for them; the engine's "process" is EngineService in the app's process :engine, which ShellBridge
// starts, binds and ends (docs/android/PLAN.md). The app updates through the system's installer, never by itself.
#include "AndroidShellJni.h"
#include "GameZip.h"
#include "GameFiles.h"
#include "Platform.h"

#include <android/log.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;
using namespace android_shell;

// ---- SHA-256 (FIPS 180-4), for the checks of the files the shell downloads ----

namespace
{
struct Sha256
{
	uint32_t state[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	uint8_t block[64];
	size_t used = 0;
	uint64_t length = 0;

	static uint32_t rotate(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

	void compress(const uint8_t* data)
	{
		static const uint32_t K[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
			0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
			0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
			0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
			0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
			0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
		uint32_t w[64];
		for (int i = 0; i < 16; ++i)
			w[i] = (uint32_t)data[i * 4] << 24 | (uint32_t)data[i * 4 + 1] << 16 | (uint32_t)data[i * 4 + 2] << 8 | data[i * 4 + 3];
		for (int i = 16; i < 64; ++i)
		{
			const uint32_t s0 = rotate(w[i - 15], 7) ^ rotate(w[i - 15], 18) ^ (w[i - 15] >> 3);
			const uint32_t s1 = rotate(w[i - 2], 17) ^ rotate(w[i - 2], 19) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4], f = state[5], g = state[6], h = state[7];
		for (int i = 0; i < 64; ++i)
		{
			const uint32_t t1 = h + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
			const uint32_t t2 = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
			h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
		}
		state[0] += a; state[1] += b; state[2] += c; state[3] += d; state[4] += e; state[5] += f; state[6] += g; state[7] += h;
	}

	void update(const uint8_t* data, size_t size)
	{
		length += size;
		while (size > 0)
		{
			const size_t take = std::min(size, sizeof(block) - used);
			memcpy(block + used, data, take);
			used += take;
			data += take;
			size -= take;
			if (used == sizeof(block))
			{
				compress(block);
				used = 0;
			}
		}
	}

	void digest(uint8_t out[32])
	{
		const uint64_t bits = length * 8;
		const uint8_t one = 0x80, zero = 0;
		update(&one, 1);
		while (used != 56)
			update(&zero, 1);
		uint8_t size[8];
		for (int i = 0; i < 8; ++i)
			size[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
		update(size, 8);
		for (int i = 0; i < 8; ++i)
			for (int k = 0; k < 4; ++k)
				out[i * 4 + k] = static_cast<uint8_t>(state[i] >> (24 - 8 * k));
	}
};

std::string hex(const uint8_t* bytes, size_t size)
{
	static const char* const DIGITS = "0123456789abcdef";
	std::string out;
	for (size_t i = 0; i < size; ++i)
	{
		out += DIGITS[bytes[i] >> 4];
		out += DIGITS[bytes[i] & 15];
	}
	return out;
}
} // namespace

namespace shell
{

std::wstring widen(const std::string& text)
{
	std::wstring out;
	for (size_t i = 0; i < text.size();)
	{
		const unsigned char c = static_cast<unsigned char>(text[i]);
		uint32_t point = c;
		int more = 0;
		if (c >= 0xF0) { point = c & 0x07; more = 3; }
		else if (c >= 0xE0) { point = c & 0x0F; more = 2; }
		else if (c >= 0xC0) { point = c & 0x1F; more = 1; }
		++i;
		for (int k = 0; k < more && i < text.size(); ++k, ++i)
			point = (point << 6) | (static_cast<unsigned char>(text[i]) & 0x3F);
		out.push_back(static_cast<wchar_t>(point));
	}
	return out;
}

std::string narrow(const std::wstring& text)
{
	std::string out;
	for (wchar_t w : text)
	{
		const uint32_t c = static_cast<uint32_t>(w);
		if (c < 0x80)
			out.push_back(static_cast<char>(c));
		else if (c < 0x800)
		{
			out.push_back(static_cast<char>(0xC0 | (c >> 6)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
		else if (c < 0x10000)
		{
			out.push_back(static_cast<char>(0xE0 | (c >> 12)));
			out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
		else
		{
			out.push_back(static_cast<char>(0xF0 | (c >> 18)));
			out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
		}
	}
	return out;
}

std::wstring join(const std::wstring& a, const std::wstring& b)
{
	if (a.empty())
		return b;
	return a.back() == L'/' ? a + b : a + L"/" + b;
}

/// The shell's data in the app's storage (ShellBridge.dataFolder: <external files>/shell): its log, the patch, the mods.
std::wstring dataFolder()
{
	static std::wstring s_folder;
	if (!s_folder.empty())
		return s_folder;
	JNIEnv* e = env();
	jmethodID id = method("dataFolder", "()Ljava/lang/String;");
	if (e != nullptr && id != nullptr)
	{
		jstring folder = static_cast<jstring>(e->CallStaticObjectMethod(bridgeClass(), id));
		failed(e);
		s_folder = widen(fromJava(e, folder));
		e->DeleteLocalRef(folder);
	}
	if (s_folder.empty())
		s_folder = L"/data/local/tmp/commanders-shell";
	makeFolders(s_folder);
	return s_folder;
}

std::wstring exeFolder()
{
	return dataFolder();
}

bool fileExists(const std::wstring& path)
{
	// A file of the game from the player's zip, read in place (android/common/GameZip.h).
	game_zip::Entry entry;
	if (game_zip::active() && game_zip::find(narrow(path).c_str(), entry))
		return true;
	std::error_code error;
	return fs::is_regular_file(narrow(path), error);
}

bool folderExists(const std::wstring& path)
{
	std::error_code error;
	return fs::is_directory(narrow(path), error);
}

bool makeFolders(const std::wstring& path)
{
	std::error_code error;
	fs::create_directories(narrow(path), error);
	return folderExists(path);
}

int64_t fileSize(const std::wstring& path)
{
	struct stat info;
	return stat(narrow(path).c_str(), &info) == 0 && S_ISREG(info.st_mode) ? static_cast<int64_t>(info.st_size) : -1;
}

bool readFile(const std::wstring& path, std::string& out)
{
	FILE* file = std::fopen(narrow(path).c_str(), "rb");
	if (file == nullptr)
		return false;
	out.clear();
	char chunk[65536];
	size_t count;
	while ((count = std::fread(chunk, 1, sizeof(chunk), file)) > 0)
		out.append(chunk, count);
	std::fclose(file);
	return true;
}

bool writeFile(const std::wstring& path, const std::string& data)
{
	FILE* file = std::fopen(narrow(path).c_str(), "wb");
	if (file == nullptr)
		return false;
	const bool ok = std::fwrite(data.data(), 1, data.size(), file) == data.size();
	return std::fclose(file) == 0 && ok;
}

bool replaceFile(const std::wstring& path, const std::string& data)
{
	const std::wstring part = path + L".part";
	return writeFile(part, data) && renameFile(part, path);
}

std::vector<std::wstring> listFolder(const std::wstring& folder, bool folders)
{
	std::vector<std::wstring> names;
	std::error_code error;
	for (fs::directory_iterator it(narrow(folder), error), end; !error && it != end; it.increment(error))
	{
		std::error_code kind;
		if (it->is_directory(kind) == folders)
			names.push_back(widen(it->path().filename().string()));
	}
	return names;
}

bool removeTree(const std::wstring& path)
{
	std::error_code error;
	return fs::remove_all(narrow(path), error) > 0;
}

std::string sha256File(const std::wstring& path)
{
	FILE* file = std::fopen(narrow(path).c_str(), "rb");
	if (file == nullptr)
		return std::string();
	Sha256 sha;
	std::vector<uint8_t> chunk(1 << 20);
	size_t count;
	while ((count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
		sha.update(chunk.data(), count);
	std::fclose(file);
	uint8_t digest[32];
	sha.digest(digest);
	return hex(digest, sizeof(digest));
}

std::string pieceHashFile(const std::wstring& path, const Progress& progress, const Cancelled& cancelled)
{
	const uint64_t PIECE = 16 * 1024 * 1024;
	FILE* file = std::fopen(narrow(path).c_str(), "rb");
	if (file == nullptr)
		return std::string();
	Sha256 piece, whole;
	std::vector<uint8_t> chunk(1 << 20);
	uint64_t done = 0, inPiece = 0;
	uint8_t digest[32];
	size_t count;
	bool ok = true;
	while (ok && (count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
	{
		piece.update(chunk.data(), count);
		done += count;
		inPiece += count;
		// The chunks divide the pieces: a piece ends with its last chunk.
		if (inPiece == PIECE)
		{
			piece.digest(digest);
			whole.update(digest, sizeof(digest));
			piece = Sha256();
			inPiece = 0;
		}
		if (progress)
			progress(done, 0);
		if (cancelled && cancelled())
			ok = false;
	}
	std::fclose(file);
	if (!ok)
		return std::string();
	if (inPiece > 0)
	{
		piece.digest(digest);
		whole.update(digest, sizeof(digest));
	}
	whole.digest(digest);
	return hex(digest, sizeof(digest));
}

std::wstring registryString(bool, const std::wstring&, const std::wstring&)
{
	return std::wstring();
}

bool deleteFile(const std::wstring& path)
{
	return unlink(narrow(path).c_str()) == 0;
}

bool renameFile(const std::wstring& from, const std::wstring& to)
{
	return std::rename(narrow(from).c_str(), narrow(to).c_str()) == 0;
}

int64_t modifiedTime(const std::wstring& path)
{
	struct stat info;
	return stat(narrow(path).c_str(), &info) == 0 ? static_cast<int64_t>(info.st_mtime) : 0;
}

bool canWriteIn(const std::wstring& folder)
{
	if (!makeFolders(folder))
		return false;
	const std::string probe = narrow(join(folder, L"write.test"));
	const int file = open(probe.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (file < 0)
		return false;
	close(file);
	unlink(probe.c_str());
	return true;
}

int compareNoCase(const std::string& a, const std::string& b)
{
	return strcasecmp(a.c_str(), b.c_str());
}

int compareNoCase(const std::string& a, const std::string& b, size_t count)
{
	return strncasecmp(a.c_str(), b.c_str(), count);
}

void sleepMs(int ms)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

/// No Steam on Android: the game is the one in the app's storage (ShellBridge's game folder).
std::vector<std::wstring> steamRoots()
{
	return {};
}

/// The engine runs on this system: its paths as they are.
std::wstring enginePath(const std::wstring& path)
{
	return path;
}

void allowForeground(uint32_t)
{
}

/// The engine is in the app: nothing runs it (findEngineRunner of GameFiles.h).
bool findEngineRunner(const GameFolder&, std::vector<std::wstring>& runner, std::vector<std::pair<std::string, std::string>>& environment,
	std::string&)
{
	runner.clear();
	environment.clear();
	return true;
}

// ---- The log ----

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
	if (!append)
		std::rename(narrow(path).c_str(), narrow(path + L".prev").c_str());
	s_log = std::fopen(narrow(path).c_str(), append ? "a" : "w");
}

void logPause()
{
	std::lock_guard<std::mutex> lock(s_logLock);
	if (s_log != nullptr)
		std::fclose(s_log);
	s_log = nullptr;
}

void logResume()
{
	std::lock_guard<std::mutex> lock(s_logLock);
	if (s_log == nullptr && !s_logPath.empty())
		s_log = std::fopen(narrow(s_logPath).c_str(), "a");
}

void logLine(const char* format, ...)
{
	char text[4096];
	va_list args;
	va_start(args, format);
	std::vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	const auto now = std::chrono::system_clock::now();
	const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
	const int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
	std::tm local;
	localtime_r(&seconds, &local);
	__android_log_print(ANDROID_LOG_INFO, "CommandersShell", "%s", text);
	std::lock_guard<std::mutex> lock(s_logLock);
	if (s_log != nullptr)
	{
		std::fprintf(s_log, "%02d:%02d:%02d.%03d %s\n", local.tm_hour, local.tm_min, local.tm_sec, ms, text);
		std::fflush(s_log);
	}
}

// ---- Self-update: the APK, through the system's installer ----

bool holdUpdateLock(int)
{
	return true;
}

bool updateDownloadPath(std::wstring&, std::string& error)
{
	error = "the app for Android is updated by its APK, through the system's installer";
	return false;
}

bool unpackUpdate(const std::wstring&, std::wstring&, std::string& error)
{
	error = "the app for Android is updated by its APK";
	return false;
}

int programVersion(const std::wstring&, std::string&, std::string& error)
{
	error = "the app for Android is updated by its APK";
	return 0;
}

bool installUpdate(const std::wstring&, std::string& error)
{
	error = "the app for Android is updated by its APK";
	return false;
}

bool restartShell(const std::vector<std::wstring>&, std::string& error)
{
	error = "the app for Android is updated by its APK";
	return false;
}

bool undoUpdate(std::string&)
{
	return true;
}

void cleanUpUpdate()
{
}

// ---- HTTP, through ShellBridge.httpGet (HttpURLConnection) ----

namespace
{
/// What one request does with what comes: the body, a file, or a sink; its progress and its end.
struct HttpReceiver
{
	const Progress* progress = nullptr;
	const Cancelled* cancelled = nullptr;
	const Sink* sink = nullptr;
	FILE* file = nullptr;
	HttpResult* result = nullptr;
	uint64_t got = 0;
	std::string error;
};
} // namespace

HttpResult httpGet(const std::string& address, const Progress& progress, const std::wstring& toFile,
	const std::vector<std::pair<std::string, std::string>>& headers, const Cancelled& cancelled, const Sink& sink)
{
	HttpResult result;
	if (address.rfind("http://", 0) != 0 && address.rfind("https://", 0) != 0)
	{
		result.error = "not an http(s) address: " + address;
		return result;
	}
	JNIEnv* e = env();
	jmethodID get = method("httpGet", "(Ljava/lang/String;[Ljava/lang/String;J)Ljava/lang/String;");
	if (e == nullptr || get == nullptr)
	{
		result.error = "no HTTP in this app";
		return result;
	}
	const std::wstring part = toFile + L".part";
	HttpReceiver receiver;
	receiver.progress = &progress;
	receiver.cancelled = &cancelled;
	receiver.sink = sink ? &sink : nullptr;
	receiver.result = &result;
	if (!toFile.empty())
	{
		receiver.file = std::fopen(narrow(part).c_str(), "wb");
		if (receiver.file == nullptr)
		{
			result.error = "cannot write " + narrow(part);
			return result;
		}
	}
	std::vector<std::string> pairs;
	for (const auto& header : headers)
	{
		pairs.push_back(header.first);
		pairs.push_back(header.second);
	}
	jstring url = toJava(e, address);
	jobjectArray headerArray = toJava(e, pairs);
	// The answer: "<status>\n<error>"; the body comes through nativeHttpChunk meanwhile.
	jstring answer = static_cast<jstring>(e->CallStaticObjectMethod(bridgeClass(), get, url, headerArray, reinterpret_cast<jlong>(&receiver)));
	failed(e);
	const std::string text = fromJava(e, answer);
	e->DeleteLocalRef(url);
	e->DeleteLocalRef(headerArray);
	if (answer != nullptr)
		e->DeleteLocalRef(answer);
	const size_t newline = text.find('\n');
	result.status = std::atoi(text.substr(0, newline).c_str());
	if (result.error.empty())
		result.error = receiver.error.empty() ? (newline != std::string::npos ? text.substr(newline + 1) : std::string()) : receiver.error;
	if (receiver.file != nullptr)
	{
		std::fclose(receiver.file);
		if (result.ok())
		{
			if (!renameFile(part, toFile))
				result.error = "cannot rename " + narrow(part);
		}
		else
			deleteFile(part);
	}
	return result;
}

// ---- The WebSocket of the game tunnel, through ShellBridge's (SSLSocket, with the pin of the direct way) ----

struct WebSocket::Impl
{
	jlong handle = 0;
	std::mutex lock;
};

WebSocket::WebSocket() : m_impl(new Impl) {}

WebSocket::~WebSocket()
{
	close();
	delete m_impl;
}

bool WebSocket::connect(const std::string& address, int timeoutMs, std::string& error, const std::string& pinSha256,
	const std::vector<std::pair<std::string, std::string>>& headers)
{
	JNIEnv* e = env();
	jmethodID open = method("webSocketOpen", "(Ljava/lang/String;ILjava/lang/String;[Ljava/lang/String;[Ljava/lang/String;)J");
	if (e == nullptr || open == nullptr)
	{
		error = "no WebSocket in this app";
		return false;
	}
	std::vector<std::string> pairs;
	for (const auto& header : headers)
	{
		pairs.push_back(header.first);
		pairs.push_back(header.second);
	}
	jstring url = toJava(e, address);
	jstring pin = toJava(e, pinSha256);
	jobjectArray headerArray = toJava(e, pairs);
	jobjectArray errorOut = toJava(e, std::vector<std::string>{ std::string() });
	const jlong handle = e->CallStaticLongMethod(bridgeClass(), open, url, static_cast<jint>(timeoutMs), pin, headerArray, errorOut);
	failed(e);
	if (handle == 0)
	{
		jstring why = static_cast<jstring>(e->GetObjectArrayElement(errorOut, 0));
		error = fromJava(e, why);
		if (why != nullptr)
			e->DeleteLocalRef(why);
		if (error.empty())
			error = "the WebSocket did not open";
	}
	e->DeleteLocalRef(url);
	e->DeleteLocalRef(pin);
	e->DeleteLocalRef(headerArray);
	e->DeleteLocalRef(errorOut);
	std::lock_guard<std::mutex> lock(m_impl->lock);
	m_impl->handle = handle;
	return handle != 0;
}

bool WebSocket::sendBinary(const uint8_t* data, size_t size)
{
	jlong handle;
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		handle = m_impl->handle;
	}
	JNIEnv* e = env();
	jmethodID send = method("webSocketSend", "(J[B)Z");
	if (handle == 0 || e == nullptr || send == nullptr)
		return false;
	jbyteArray bytes = e->NewByteArray(static_cast<jsize>(size));
	e->SetByteArrayRegion(bytes, 0, static_cast<jsize>(size), reinterpret_cast<const jbyte*>(data));
	const jboolean sent = e->CallStaticBooleanMethod(bridgeClass(), send, handle, bytes);
	failed(e);
	e->DeleteLocalRef(bytes);
	return sent != JNI_FALSE;
}

bool WebSocket::receive(std::vector<uint8_t>& message)
{
	jlong handle;
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		handle = m_impl->handle;
	}
	JNIEnv* e = env();
	jmethodID receive = method("webSocketReceive", "(J)[B");
	if (handle == 0 || e == nullptr || receive == nullptr)
		return false;
	jbyteArray bytes = static_cast<jbyteArray>(e->CallStaticObjectMethod(bridgeClass(), receive, handle));
	failed(e);
	if (bytes == nullptr)
		return false;
	message.resize(static_cast<size_t>(e->GetArrayLength(bytes)));
	if (!message.empty())
		e->GetByteArrayRegion(bytes, 0, static_cast<jsize>(message.size()), reinterpret_cast<jbyte*>(message.data()));
	e->DeleteLocalRef(bytes);
	return true;
}

void WebSocket::close()
{
	jlong handle;
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		handle = m_impl->handle;
	}
	JNIEnv* e = env();
	jmethodID closeId = method("webSocketClose", "(J)V");
	if (handle == 0 || e == nullptr || closeId == nullptr)
		return;
	e->CallStaticVoidMethod(bridgeClass(), closeId, handle);
	failed(e);
}

// ---- The engine's process: EngineService in :engine, through ShellBridge ----

struct ChildProcess::Impl
{
	uint32_t pid = 0;
	bool started = false;
};

ChildProcess::ChildProcess() : m_impl(new Impl) {}

ChildProcess::~ChildProcess()
{
	delete m_impl;
}

/// argv: the engine (its first argument names it) and its arguments; the output goes into outputFile (--log).
bool ChildProcess::start(const std::vector<std::wstring>& argv, const std::wstring&, const std::vector<std::pair<std::string, std::string>>&,
	const std::wstring& outputFile, std::string& error)
{
	JNIEnv* e = env();
	jmethodID start = method("engineStart", "([Ljava/lang/String;)I");
	if (e == nullptr || start == nullptr)
	{
		error = "the engine's service is not in this app";
		return false;
	}
	std::vector<std::string> args;
	for (size_t i = 1; i < argv.size(); ++i)
		args.push_back(narrow(argv[i]));
	if (!outputFile.empty())
	{
		args.push_back("--log");
		args.push_back(narrow(outputFile));
	}
	jobjectArray array = toJava(e, args);
	const jint pid = e->CallStaticIntMethod(bridgeClass(), start, array);
	failed(e);
	e->DeleteLocalRef(array);
	if (pid <= 0)
	{
		// Why, as the Activity saw it: no process in time, or the engine's library did not load on this device.
		std::string reason;
		if (jmethodID why = method("engineStartError", "()Ljava/lang/String;"))
		{
			jstring text = static_cast<jstring>(e->CallStaticObjectMethod(bridgeClass(), why));
			failed(e);
			if (text != nullptr)
			{
				reason = fromJava(e, text);
				e->DeleteLocalRef(text);
			}
		}
		error = "the engine's process did not start" + (reason.empty() ? std::string() : ": " + reason);
		return false;
	}
	m_impl->pid = static_cast<uint32_t>(pid);
	m_impl->started = true;
	return true;
}

bool ChildProcess::waitFor(int ms)
{
	if (!m_impl->started)
		return true;
	JNIEnv* e = env();
	jmethodID wait = method("engineWait", "(II)Z");
	if (e == nullptr || wait == nullptr)
		return true;
	const jboolean ended = e->CallStaticBooleanMethod(bridgeClass(), wait, static_cast<jint>(m_impl->pid), static_cast<jint>(ms));
	failed(e);
	return ended != JNI_FALSE;
}

int ChildProcess::exitCode()
{
	return waitFor(0) ? 0 : 259;
}

void ChildProcess::terminate()
{
	if (!m_impl->started || waitFor(0))
		return;
	JNIEnv* e = env();
	jmethodID stop = method("engineTerminate", "(I)V");
	if (e != nullptr && stop != nullptr)
	{
		e->CallStaticVoidMethod(bridgeClass(), stop, static_cast<jint>(m_impl->pid));
		failed(e);
	}
	waitFor(3000);
}

uint32_t ChildProcess::pid() const
{
	return m_impl->pid;
}

} // namespace shell

// ---- ShellBridge.httpGet's pieces of the body ----

extern "C" JNIEXPORT jboolean JNICALL Java_net_commandersonline_app_ShellBridge_nativeHttpChunk(JNIEnv* e, jclass, jlong receiverPtr,
	jbyteArray data, jint length, jint status, jlong total)
{
	auto* receiver = reinterpret_cast<shell::HttpReceiver*>(receiverPtr);
	if (receiver == nullptr)
		return JNI_FALSE;
	receiver->result->status = status;
	if (*receiver->cancelled && (*receiver->cancelled)())
	{
		receiver->error = "cancelled";
		return JNI_FALSE;
	}
	if (length > 0)
	{
		std::vector<char> bytes(static_cast<size_t>(length));
		e->GetByteArrayRegion(data, 0, length, reinterpret_cast<jbyte*>(bytes.data()));
		receiver->got += static_cast<uint64_t>(length);
		const bool ok = status >= 200 && status < 300;
		if (receiver->sink != nullptr)
		{
			if (!(*receiver->sink)(status, bytes.data(), bytes.size()))
			{
				receiver->error = "cancelled";
				return JNI_FALSE;
			}
		}
		else if (receiver->file != nullptr)
		{
			if (ok && std::fwrite(bytes.data(), 1, bytes.size(), receiver->file) != bytes.size())
			{
				receiver->error = "cannot write the download";
				return JNI_FALSE;
			}
		}
		else
			receiver->result->body.append(bytes.data(), bytes.size());
	}
	if (*receiver->progress)
		(*receiver->progress)(receiver->got, total > 0 ? static_cast<uint64_t>(total) : 0);
	return JNI_TRUE;
}
