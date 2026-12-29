// The macOS app's shell: what it needs of the system (Platform.h of native/shell), as PlatformLinux.cpp has it for Linux.
// Files and the log with POSIX, as there; SHA-256 by CommonCrypto; HTTP and the WebSocket of the tunnel by NSURLSession;
// the engine as a child process, which is the app's own program beside the shell's (no Wine: the engine is native).
// The app does not update itself: the lobby tells its player when the site has another version (WindowMac.mm).
#import <AppKit/AppKit.h>
#import <CommonCrypto/CommonDigest.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include "GameFiles.h"
#include "GameZip.h"
#include "GameZipMac.h"
#include "Platform.h"

#include <fcntl.h>
#include <mach-o/dyld.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

extern char** environ;

namespace fs = std::filesystem;

namespace shell
{

std::wstring widen(const std::string& text)
{
	// UTF-8 to the code points of a wchar_t of 32 bits.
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

std::wstring dataFolder()
{
	static std::wstring s_folder;
	if (!s_folder.empty())
		return s_folder;
	// The folder of the app's own data, as macOS has it: ~/Library/Application Support/CommandersOnline. A check on the
	// Mac of a person at work names another, so that it leaves that person's sign-in and settings alone.
	const char* given = std::getenv("COMMANDERS_SHELL_DATA");
	const char* home = std::getenv("HOME");
	s_folder = widen(given != nullptr && *given != 0 ? std::string(given)
		: std::string(home != nullptr ? home : "/tmp") + "/Library/Application Support/CommandersOnline");
	makeFolders(s_folder);
	return s_folder;
}

std::wstring exeFolder()
{
	char path[PATH_MAX];
	uint32_t size = sizeof(path);
	if (_NSGetExecutablePath(path, &size) != 0)
		return std::wstring();
	std::error_code error;
	const fs::path real = fs::canonical(path, error);
	return widen((error ? fs::path(path) : real).parent_path().string());
}

bool fileExists(const std::wstring& path)
{
	// A file of the game from the player's zip, read in place (GameZipMac.h).
	mac_game_zip::restore();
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

namespace
{
std::string hexOf(const unsigned char* bytes, size_t size)
{
	static const char* const DIGITS = "0123456789abcdef";
	std::string out;
	for (size_t i = 0; i < size; ++i)
	{
		out.push_back(DIGITS[bytes[i] >> 4]);
		out.push_back(DIGITS[bytes[i] & 15]);
	}
	return out;
}
} // namespace

std::string sha256File(const std::wstring& path)
{
	FILE* file = std::fopen(narrow(path).c_str(), "rb");
	if (file == nullptr)
		return std::string();
	CC_SHA256_CTX context;
	CC_SHA256_Init(&context);
	std::vector<unsigned char> chunk(1 << 20);
	size_t count;
	while ((count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
		CC_SHA256_Update(&context, chunk.data(), static_cast<CC_LONG>(count));
	std::fclose(file);
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	CC_SHA256_Final(digest, &context);
	return hexOf(digest, sizeof(digest));
}

std::string pieceHashFile(const std::wstring& path, const Progress& progress, const Cancelled& cancelled)
{
	const uint64_t PIECE = 16 * 1024 * 1024;
	FILE* file = std::fopen(narrow(path).c_str(), "rb");
	if (file == nullptr)
		return std::string();
	CC_SHA256_CTX piece, whole;
	CC_SHA256_Init(&piece);
	CC_SHA256_Init(&whole);
	std::vector<unsigned char> chunk(1 << 20);
	uint64_t done = 0;
	uint64_t inPiece = 0;
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	bool ok = true;
	size_t count;
	while (ok && (count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
	{
		CC_SHA256_Update(&piece, chunk.data(), static_cast<CC_LONG>(count));
		done += count;
		inPiece += count;
		// The chunks divide the pieces: a piece ends with its last chunk.
		if (inPiece == PIECE)
		{
			CC_SHA256_Final(digest, &piece);
			CC_SHA256_Update(&whole, digest, sizeof(digest));
			CC_SHA256_Init(&piece);
			inPiece = 0;
		}
		if (progress)
			progress(done, 0);
		if (cancelled && cancelled())
			ok = false;
	}
	if (ok && inPiece > 0)
	{
		CC_SHA256_Final(digest, &piece);
		CC_SHA256_Update(&whole, digest, sizeof(digest));
	}
	std::string hex;
	if (ok && !std::ferror(file))
	{
		CC_SHA256_Final(digest, &whole);
		hex = hexOf(digest, sizeof(digest));
	}
	std::fclose(file);
	return hex;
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

std::vector<std::wstring> steamRoots()
{
	// Steam for macOS has no Zero Hour (a game of Windows): the player names the folder of a copy.
	return {};
}

std::wstring enginePath(const std::wstring& path)
{
	return path;
}

/// The engine may take the front of the screen: the shell, the app in front, yields it to the engine's program, which
/// then activates itself when its match shows (macOS lets an app come to the front only so).
void allowForeground(uint32_t pid)
{
	if (pid == 0)
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		NSRunningApplication* engine = [NSRunningApplication runningApplicationWithProcessIdentifier:static_cast<pid_t>(pid)];
		if (engine != nil)
			[NSApp yieldActivationToApplication:engine];
	});
}

/// The engine is a program of macOS: nothing runs it.
bool findEngineRunner(const GameFolder&, std::vector<std::wstring>& runner, std::vector<std::pair<std::string, std::string>>& environment,
	std::string&)
{
	runner.clear();
	environment.clear();
	return true;
}

namespace
{
std::mutex s_logLock;
FILE* s_log = nullptr;
std::wstring s_logPath;
} // namespace

void logOpen(const std::wstring& path, bool append)
{
	std::lock_guard<std::mutex> lock(s_logLock);
	s_logPath = path;
	// The log of the shell that ran before stays one start more.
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
	std::lock_guard<std::mutex> lock(s_logLock);
	FILE* out = s_log != nullptr ? s_log : stderr;
	std::fprintf(out, "%02d:%02d:%02d.%03d %s\n", local.tm_hour, local.tm_min, local.tm_sec, ms, text);
	std::fflush(out);
}

// ------------------------------------------------------------------------------------------------
// Self-update (SelfUpdate.cpp): the app for macOS never updates itself (its main starts the shell with --no-update);
// were it asked to, it could not. The lobby's page tells its player to download the site's version when that is
// another one (the page's nativeUpdate.ts, by the version the shell names).

bool holdUpdateLock(int)
{
	return true;
}

bool updateDownloadPath(std::wstring&, std::string& error)
{
	error = "the app for macOS does not update itself";
	return false;
}

bool unpackUpdate(const std::wstring&, std::wstring&, std::string& error)
{
	error = "the app for macOS does not update itself";
	return false;
}

int programVersion(const std::wstring&, std::string&, std::string& error)
{
	error = "the app for macOS does not update itself";
	return 0;
}

bool installUpdate(const std::wstring&, std::string& error)
{
	error = "the app for macOS does not update itself";
	return false;
}

bool restartShell(const std::vector<std::wstring>&, std::string& error)
{
	error = "the app for macOS does not update itself";
	return false;
}

bool undoUpdate(std::string&)
{
	return true;
}

void cleanUpUpdate()
{
}

} // namespace shell

// ------------------------------------------------------------------------------------------------
// HTTP by NSURLSession: a session of its own for each request, whose delegate hands the answer over piece by piece.

@interface CommandersHttpTask : NSObject <NSURLSessionDataDelegate>
@end

@implementation CommandersHttpTask
{
@public
	shell::HttpResult* result;
	const shell::Progress* progress;
	const shell::Cancelled* cancelled;
	const shell::Sink* sink;
	FILE* file;
	std::string part;
	std::string address;
	uint64_t got;
	uint64_t total;
	dispatch_semaphore_t done;
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveResponse:(NSURLResponse*)response
	completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler
{
	if ([response isKindOfClass:[NSHTTPURLResponse class]])
		result->status = static_cast<int>(((NSHTTPURLResponse*)response).statusCode);
	total = response.expectedContentLength > 0 ? static_cast<uint64_t>(response.expectedContentLength) : 0;
	if (!part.empty() && result->ok())
	{
		file = std::fopen(part.c_str(), "wb");
		if (file == nullptr)
		{
			result->error = "cannot write " + part;
			completionHandler(NSURLSessionResponseCancel);
			return;
		}
	}
	completionHandler(NSURLSessionResponseAllow);
}

- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data
{
	if (!result->error.empty())
		return;
	if (*cancelled && (*cancelled)())
	{
		result->error = "cancelled";
		[task cancel];
		return;
	}
	[data enumerateByteRangesUsingBlock:^(const void* bytes, NSRange range, BOOL* stop) {
		const char* chunk = static_cast<const char*>(bytes);
		if (*sink)
		{
			if (!(*sink)(result->status, chunk, range.length))
				result->error = "cancelled";
		}
		else if (file != nullptr)
		{
			if (std::fwrite(chunk, 1, range.length, file) != range.length)
				result->error = "cannot write " + part;
		}
		else
			result->body.append(chunk, range.length);
		if (!result->error.empty())
			*stop = YES;
	}];
	got += data.length;
	if (!result->error.empty())
	{
		[task cancel];
		return;
	}
	if (*progress)
		(*progress)(got, total);
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error
{
	if (error != nil && result->error.empty())
		result->error = (result->status == 0 ? "the request of " : "the answer of ") + address + (result->status == 0 ? " failed: " : " broke: ")
			+ error.localizedDescription.UTF8String;
	dispatch_semaphore_signal(done);
}

@end

namespace shell
{

HttpResult httpGet(const std::string& address, const Progress& progress, const std::wstring& toFile,
	const std::vector<std::pair<std::string, std::string>>& headers, const Cancelled& cancelled, const Sink& sink)
{
	HttpResult result;
	if (address.rfind("http://", 0) != 0 && address.rfind("https://", 0) != 0)
	{
		result.error = "not an http(s) address: " + address;
		return result;
	}
	@autoreleasepool
	{
		NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:address.c_str()]];
		if (url == nil)
		{
			result.error = "a broken address: " + address;
			return result;
		}
		NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
		[request setValue:@"CommandersOnline-Shell/1" forHTTPHeaderField:@"User-Agent"];
		for (const auto& header : headers)
			[request setValue:[NSString stringWithUTF8String:header.second.c_str()] forHTTPHeaderField:[NSString stringWithUTF8String:header.first.c_str()]];
		CommandersHttpTask* handler = [[CommandersHttpTask alloc] init];
		handler->result = &result;
		handler->progress = &progress;
		handler->cancelled = &cancelled;
		handler->sink = &sink;
		handler->file = nullptr;
		handler->part = toFile.empty() ? std::string() : narrow(toFile + L".part");
		handler->address = address;
		handler->got = 0;
		handler->total = 0;
		handler->done = dispatch_semaphore_create(0);
		// No answer for a minute ends the request, as the session of libsoup; no cache and no cookies of its own.
		NSURLSessionConfiguration* configuration = [NSURLSessionConfiguration ephemeralSessionConfiguration];
		configuration.timeoutIntervalForRequest = 60;
		configuration.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
		NSOperationQueue* queue = [[NSOperationQueue alloc] init];
		queue.maxConcurrentOperationCount = 1;
		NSURLSession* session = [NSURLSession sessionWithConfiguration:configuration delegate:handler delegateQueue:queue];
		NSURLSessionDataTask* task = [session dataTaskWithRequest:request];
		[task resume];
		// The callbacks of the task run on the session's queue; this thread waits for the last one, and asks meanwhile
		// whether the caller gave the request up (a download without data for a while still ends).
		while (dispatch_semaphore_wait(handler->done, dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC)) != 0)
		{
			if (cancelled && cancelled())
				[task cancel];
		}
		[session finishTasksAndInvalidate];
		if (handler->file != nullptr)
		{
			std::fclose(handler->file);
			if (result.ok())
			{
				if (!renameFile(toFile + L".part", toFile))
					result.error = "cannot rename " + handler->part;
			}
			else
				deleteFile(toFile + L".part");
		}
		if (cancelled && cancelled() && !result.ok())
			result.error = "cancelled";
	}
	return result;
}

} // namespace shell

// ------------------------------------------------------------------------------------------------
// The WebSocket of the tunnel: a task of NSURLSession, whose callbacks run on a queue of their own; the messages that
// come wait in a queue for receive().

namespace
{
/// What the callbacks of the session share with the calls of the class: it lives as long as either needs it.
struct SocketState
{
	std::mutex lock;
	std::condition_variable changed;
	std::deque<std::vector<uint8_t>> inbox;
	bool open = false;
	bool finished = false; ///< The connection failed, or ended
	std::string error;
	std::string pin;
	bool pinChecked = false; ///< The handshake showed the certificate of the pin

	void finish(const std::string& why)
	{
		std::lock_guard<std::mutex> guard(lock);
		if (error.empty() && !why.empty())
			error = why;
		finished = true;
		changed.notify_all();
	}
};
} // namespace

struct shell::WebSocket::Impl
{
	std::shared_ptr<SocketState> state = std::make_shared<SocketState>();
	NSURLSession* session = nil;
	NSURLSessionWebSocketTask* task = nil;
	dispatch_source_t pings = nullptr;
};

@interface CommandersSocketDelegate : NSObject <NSURLSessionWebSocketDelegate>
@end

@implementation CommandersSocketDelegate
{
@public
	std::shared_ptr<SocketState> state;
}

// The certificate of the server, at every handshake, before anything of the request goes out. With a pin (the direct
// way of the lobby, whose certificate the lobby makes itself and no authority signed) the server must show the
// certificate of that hash, whatever its name and issuer; another one ends the connection here, and the request with
// the token is never sent. Without a pin the system decides, as for any site.
//
// With the pin's certificate the trust itself is told what the pin stands for, before the answer: that certificate is
// its only anchor, and what is asked of it is that it is a certificate in its time, not what the system asks of a web
// server. The system looks at the trust of the answer once more by itself ("strict TLS Trust evaluation") and ends the
// connection when that fails, whatever this delegate answered. The lobby's own certificate fails all it asks of a web
// server: no authority (AnchorTrusted), twenty years of validity (OtherTrustValidityPeriod), no name, with a number
// for an address (SSLHostname), no usage (ServerAuthEKU). Until 18 Nov 2026 the direct way never opened from a Mac:
// "A TLS error caused the secure connection to fail", and every match went through the lobby.
- (void)URLSession:(NSURLSession*)session didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
	completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))completionHandler
{
	if (![challenge.protectionSpace.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust] || state->pin.empty())
	{
		completionHandler(NSURLSessionAuthChallengePerformDefaultHandling, nil);
		return;
	}
	SecTrustRef trust = challenge.protectionSpace.serverTrust;
	std::string shown;
	NSArray* leaf = nil; ///< The certificate the server showed, as the anchors of its trust
	if (trust != nullptr)
	{
		CFArrayRef chain = SecTrustCopyCertificateChain(trust);
		if (chain != nullptr && CFArrayGetCount(chain) > 0)
		{
			SecCertificateRef certificate = (SecCertificateRef)CFArrayGetValueAtIndex(chain, 0);
			leaf = @[ (__bridge id)certificate ];
			CFDataRef der = SecCertificateCopyData(certificate);
			if (der != nullptr)
			{
				unsigned char digest[CC_SHA256_DIGEST_LENGTH];
				CC_SHA256(CFDataGetBytePtr(der), static_cast<CC_LONG>(CFDataGetLength(der)), digest);
				static const char* const DIGITS = "0123456789abcdef";
				for (unsigned char byte : digest)
				{
					shown.push_back(DIGITS[byte >> 4]);
					shown.push_back(DIGITS[byte & 15]);
				}
				CFRelease(der);
			}
		}
		if (chain != nullptr)
			CFRelease(chain);
	}
	if (!shown.empty() && leaf != nil && strcasecmp(shown.c_str(), state->pin.c_str()) == 0)
	{
		SecPolicyRef policy = SecPolicyCreateBasicX509();
		const OSStatus policies = SecTrustSetPolicies(trust, policy);
		CFRelease(policy);
		const OSStatus anchors = SecTrustSetAnchorCertificates(trust, (__bridge CFArrayRef)leaf);
		const OSStatus only = SecTrustSetAnchorCertificatesOnly(trust, true);
		CFErrorRef why = nullptr;
		if (!SecTrustEvaluateWithError(trust, &why))
		{
			// The pin matched and the system still does not take the certificate (its time is over, say): the system
			// ends the connection after this answer, and the log says why.
			NSString* reason = why != nullptr ? CFBridgingRelease(CFErrorCopyDescription(why)) : @"no reason given";
			shell::logLine("the direct way: the system does not take the lobby's certificate of the pin (%s; policies %d, anchors %d, only %d)",
				reason.UTF8String, static_cast<int>(policies), static_cast<int>(anchors), static_cast<int>(only));
		}
		if (why != nullptr)
			CFRelease(why);
		state->pinChecked = true;
		completionHandler(NSURLSessionAuthChallengeUseCredential, [NSURLCredential credentialForTrust:trust]);
		return;
	}
	{
		std::lock_guard<std::mutex> guard(state->lock);
		state->error = "the direct way showed another certificate than the lobby's";
	}
	completionHandler(NSURLSessionAuthChallengeCancelAuthenticationChallenge, nil);
}

- (void)URLSession:(NSURLSession*)session webSocketTask:(NSURLSessionWebSocketTask*)task didOpenWithProtocol:(NSString*)protocol
{
	// The pin decides in the challenge; should the system ever not ask, the connection is not used.
	if (!state->pin.empty() && !state->pinChecked)
	{
		state->finish("the direct way showed a certificate that was not checked");
		[task cancel];
		return;
	}
	std::lock_guard<std::mutex> guard(state->lock);
	state->open = true;
	state->changed.notify_all();
}

- (void)URLSession:(NSURLSession*)session webSocketTask:(NSURLSessionWebSocketTask*)task didCloseWithCode:(NSURLSessionWebSocketCloseCode)code
	reason:(NSData*)reason
{
	state->finish("the connection closed");
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error
{
	state->finish(error != nil ? error.localizedDescription.UTF8String : "the connection closed");
}

@end

namespace shell
{

namespace
{
/// The next message of the task into the inbox, and the one after it: the task hands over one message for each ask.
void receiveNext(const std::shared_ptr<SocketState>& shared, NSURLSessionWebSocketTask* task)
{
	// A copy for the block: a block takes a reference as it is, and the caller's is gone when the message comes.
	const std::shared_ptr<SocketState> state = shared;
	[task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage* message, NSError* error) {
		if (error != nil || message == nil)
		{
			state->finish(error != nil ? error.localizedDescription.UTF8String : "the connection closed");
			return;
		}
		NSData* data = message.type == NSURLSessionWebSocketMessageTypeData ? message.data : [message.string dataUsingEncoding:NSUTF8StringEncoding];
		const uint8_t* bytes = static_cast<const uint8_t*>(data.bytes);
		{
			std::lock_guard<std::mutex> guard(state->lock);
			if (state->finished)
				return;
			state->inbox.emplace_back(bytes, bytes + data.length);
			state->changed.notify_all();
		}
		receiveNext(state, task);
	}];
}
} // namespace

WebSocket::WebSocket() : m_impl(new Impl) {}

WebSocket::~WebSocket()
{
	close();
	delete m_impl;
}

bool WebSocket::connect(const std::string& address, int timeoutMs, std::string& error, const std::string& pinSha256,
	const std::vector<std::pair<std::string, std::string>>& headers)
{
	Impl* impl = m_impl;
	const std::shared_ptr<SocketState> state = impl->state;
	state->pin = pinSha256;
	@autoreleasepool
	{
		NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:address.c_str()]];
		if (url == nil)
		{
			error = "a broken address";
			return false;
		}
		NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:url];
		request.timeoutInterval = timeoutMs / 1000.0 + 1;
		for (const auto& header : headers)
			[request setValue:[NSString stringWithUTF8String:header.second.c_str()] forHTTPHeaderField:[NSString stringWithUTF8String:header.first.c_str()]];
		CommandersSocketDelegate* delegate = [[CommandersSocketDelegate alloc] init];
		delegate->state = state;
		// A session of its own, with no memory of the handshakes of another: every connection shows its certificate.
		NSURLSessionConfiguration* configuration = [NSURLSessionConfiguration ephemeralSessionConfiguration];
		NSOperationQueue* queue = [[NSOperationQueue alloc] init];
		queue.maxConcurrentOperationCount = 1;
		impl->session = [NSURLSession sessionWithConfiguration:configuration delegate:delegate delegateQueue:queue];
		impl->task = [impl->session webSocketTaskWithRequest:request];
		impl->task.maximumMessageSize = 4 * 1024 * 1024;
		receiveNext(state, impl->task);
		[impl->task resume];
	}
	std::unique_lock<std::mutex> guard(state->lock);
	const bool ready = state->changed.wait_for(guard, std::chrono::milliseconds(timeoutMs), [&state] { return state->open || state->finished; });
	if (state->open && !state->finished)
	{
		// A ping every 20 s keeps the connection, as the WebSocket of libsoup does.
		NSURLSessionWebSocketTask* task = impl->task;
		impl->pings = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
		dispatch_source_set_timer(impl->pings, dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC), 20 * NSEC_PER_SEC, NSEC_PER_SEC);
		dispatch_source_set_event_handler(impl->pings, ^{
			[task sendPingWithPongReceiveHandler:^(NSError*) {
			}];
		});
		dispatch_resume(impl->pings);
		return true;
	}
	error = !ready ? "the WebSocket did not open in time" : state->error.empty() ? "the WebSocket did not open" : state->error;
	guard.unlock();
	close();
	return false;
}

bool WebSocket::sendBinary(const uint8_t* data, size_t size)
{
	Impl* impl = m_impl;
	const std::shared_ptr<SocketState> state = impl->state;
	NSURLSessionWebSocketTask* task = nil;
	{
		std::lock_guard<std::mutex> guard(state->lock);
		if (!state->open || state->finished)
			return false;
		task = impl->task;
	}
	NSURLSessionWebSocketMessage* message = [[NSURLSessionWebSocketMessage alloc] initWithData:[NSData dataWithBytes:data length:size]];
	[task sendMessage:message completionHandler:^(NSError* error) {
		if (error != nil)
			state->finish(error.localizedDescription.UTF8String);
	}];
	return true;
}

bool WebSocket::receive(std::vector<uint8_t>& message)
{
	const std::shared_ptr<SocketState> state = m_impl->state;
	std::unique_lock<std::mutex> guard(state->lock);
	state->changed.wait(guard, [&state] { return !state->inbox.empty() || state->finished; });
	if (state->inbox.empty())
		return false;
	message = std::move(state->inbox.front());
	state->inbox.pop_front();
	return true;
}

void WebSocket::close()
{
	Impl* impl = m_impl;
	NSURLSession* session = nil;
	NSURLSessionWebSocketTask* task = nil;
	dispatch_source_t pings = nullptr;
	{
		std::lock_guard<std::mutex> guard(impl->state->lock);
		impl->state->finished = true;
		impl->state->changed.notify_all();
		session = impl->session;
		task = impl->task;
		pings = impl->pings;
		impl->session = nil;
		impl->task = nil;
		impl->pings = nullptr;
	}
	if (pings != nullptr)
		dispatch_source_cancel(pings);
	if (task != nil)
		[task cancelWithCloseCode:NSURLSessionWebSocketCloseCodeNormalClosure reason:nil];
	// The session lets go of its delegate once it is invalid; the callbacks still on their way keep what they share.
	if (session != nil)
		[session invalidateAndCancel];
}

// ------------------------------------------------------------------------------------------------
// The engine as a process: in a group of its own, its output in a file. It ends with the shell by itself (the engine
// watches for the end of the program that started it, macos/platform/MacWindow.mm).

struct ChildProcess::Impl
{
	pid_t pid = 0;
	bool ended = false;
	int status = 0;
};

ChildProcess::ChildProcess() : m_impl(new Impl) {}

ChildProcess::~ChildProcess()
{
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
	std::vector<std::string> args;
	for (const std::wstring& a : argv)
		args.push_back(narrow(a));
	std::vector<char*> argp;
	for (std::string& a : args)
		argp.push_back(&a[0]);
	argp.push_back(nullptr);
	// The environment of the shell, with these variables.
	std::vector<std::string> variables;
	for (char** e = environ; *e != nullptr; ++e)
	{
		const std::string variable = *e;
		bool replaced = false;
		for (const auto& v : environment)
			replaced = replaced || variable.compare(0, v.first.size() + 1, v.first + "=") == 0;
		if (!replaced)
			variables.push_back(variable);
	}
	for (const auto& v : environment)
		variables.push_back(v.first + "=" + v.second);
	// The player's zip of the game for an engine that starts in its folder: the descriptor of it, which that process
	// alone inherits by its number (macos/device/MacMain.cpp). No other engine hears of a zip.
	const int zip = mac_game_zip::descriptorFor(argv);
	for (auto it = variables.begin(); it != variables.end();)
		it = it->compare(0, 23, "COMMANDERS_GAME_ZIP_FD=") == 0 ? variables.erase(it) : it + 1;
	if (zip >= 0)
		variables.push_back("COMMANDERS_GAME_ZIP_FD=" + std::to_string(zip));
	std::vector<char*> envp;
	for (std::string& v : variables)
		envp.push_back(&v[0]);
	envp.push_back(nullptr);
	const std::string directory = narrow(folder);
	const std::string output = narrow(outputFile);

	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	if (!output.empty())
	{
		posix_spawn_file_actions_addopen(&actions, 1, output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
		posix_spawn_file_actions_adddup2(&actions, 1, 2);
	}
	if (!directory.empty())
		posix_spawn_file_actions_addchdir(&actions, directory.c_str());
	if (zip >= 0)
		posix_spawn_file_actions_addinherit_np(&actions, zip);
	posix_spawnattr_t attributes;
	posix_spawnattr_init(&attributes);
	posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
	posix_spawnattr_setpgroup(&attributes, 0);
	pid_t pid = 0;
	const int failed = posix_spawn(&pid, argp[0], &actions, &attributes, argp.data(), envp.data());
	posix_spawn_file_actions_destroy(&actions);
	posix_spawnattr_destroy(&attributes);
	if (failed != 0)
	{
		error = std::string("the engine did not start: ") + std::strerror(failed);
		return false;
	}
	m_impl->pid = pid;
	return true;
}

bool ChildProcess::waitFor(int ms)
{
	if (m_impl->pid == 0 || m_impl->ended)
		return true;
	for (int waited = 0;; waited += 20)
	{
		int status = 0;
		const pid_t done = waitpid(m_impl->pid, &status, WNOHANG);
		if (done == m_impl->pid || done < 0)
		{
			m_impl->ended = true;
			m_impl->status = status;
			return true;
		}
		if (waited >= ms)
			return false;
		sleepMs(20);
	}
}

int ChildProcess::exitCode()
{
	if (!m_impl->ended)
		return 259; // as STILL_ACTIVE of Windows
	return WIFEXITED(m_impl->status) ? WEXITSTATUS(m_impl->status) : 128 + (WIFSIGNALED(m_impl->status) ? WTERMSIG(m_impl->status) : 0);
}

void ChildProcess::terminate()
{
	if (m_impl->pid == 0 || waitFor(0))
		return;
	kill(-m_impl->pid, SIGTERM);
	if (!waitFor(3000))
		kill(-m_impl->pid, SIGKILL);
}

uint32_t ChildProcess::pid() const
{
	return static_cast<uint32_t>(m_impl->pid);
}

} // namespace shell
