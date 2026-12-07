// The shell on Linux: files, the log, HTTP and WebSockets of libsoup 3 (which WebKitGTK has), SHA-256 of GLib, the engine
// of Windows as a process under Proton or Wine.
#include "GameFiles.h"
#include "Platform.h"

#include <gio/gio.h>
#include <glib.h>
#include <libsoup/soup.h>

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <mutex>
#include <regex>
#include <thread>

extern char** environ;

#ifndef RENAME_EXCHANGE
#define RENAME_EXCHANGE (1 << 1) // of renameat2, glibc 2.28
#endif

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
	// As proton-env.sh of the desktop client named it: $XDG_DATA_HOME/CommandersOnline.
	const char* data = std::getenv("XDG_DATA_HOME");
	const char* home = std::getenv("HOME");
	const std::string base = data != nullptr && *data != 0 ? data : std::string(home != nullptr ? home : "/tmp") + "/.local/share";
	s_folder = widen(base + "/CommandersOnline");
	makeFolders(s_folder);
	return s_folder;
}

std::wstring exeFolder()
{
	std::error_code error;
	return widen(fs::read_symlink("/proc/self/exe", error).parent_path().string());
}

bool fileExists(const std::wstring& path)
{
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
	GChecksum* checksum = g_checksum_new(G_CHECKSUM_SHA256);
	std::vector<unsigned char> chunk(1 << 20);
	size_t count;
	while ((count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
		g_checksum_update(checksum, chunk.data(), static_cast<gssize>(count));
	std::fclose(file);
	const std::string hex = g_checksum_get_string(checksum);
	g_checksum_free(checksum);
	return hex;
}

std::string pieceHashFile(const std::wstring& path, const Progress& progress, const Cancelled& cancelled)
{
	const uint64_t PIECE = 16 * 1024 * 1024;
	FILE* file = std::fopen(narrow(path).c_str(), "rb");
	if (file == nullptr)
		return std::string();
	GChecksum* piece = g_checksum_new(G_CHECKSUM_SHA256);
	GChecksum* whole = g_checksum_new(G_CHECKSUM_SHA256);
	std::vector<unsigned char> chunk(1 << 20);
	uint64_t done = 0;
	uint64_t inPiece = 0;
	guint8 digest[32];
	gsize length = sizeof(digest);
	bool ok = true;
	size_t count;
	while (ok && (count = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
	{
		g_checksum_update(piece, chunk.data(), static_cast<gssize>(count));
		done += count;
		inPiece += count;
		// The chunks divide the pieces: a piece ends with its last chunk.
		if (inPiece == PIECE)
		{
			length = sizeof(digest);
			g_checksum_get_digest(piece, digest, &length);
			g_checksum_update(whole, digest, static_cast<gssize>(length));
			g_checksum_reset(piece);
			inPiece = 0;
		}
		if (progress)
			progress(done, 0);
		if (cancelled && cancelled())
			ok = false;
	}
	if (ok && inPiece > 0)
	{
		length = sizeof(digest);
		g_checksum_get_digest(piece, digest, &length);
		g_checksum_update(whole, digest, static_cast<gssize>(length));
	}
	const std::string hex = ok && !std::ferror(file) ? g_checksum_get_string(whole) : "";
	g_checksum_free(piece);
	g_checksum_free(whole);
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
	// As proton-env.sh: the Steam of the system, its links, and the one of Flatpak.
	std::vector<std::wstring> roots;
	const char* home = std::getenv("HOME");
	if (home == nullptr)
		return roots;
	for (const char* root : { "/.local/share/Steam", "/.steam/steam", "/.steam/root", "/.var/app/com.valvesoftware.Steam/.local/share/Steam" })
	{
		std::error_code error;
		const fs::path path = fs::weakly_canonical(std::string(home) + root, error);
		if (error || !fs::is_directory(path / "steamapps", error))
			continue;
		const std::wstring found = widen(path.string());
		bool known = false;
		for (const std::wstring& seen : roots)
			known = known || seen == found;
		if (!known)
			roots.push_back(found);
	}
	return roots;
}

std::wstring enginePath(const std::wstring& path)
{
	// The engine runs under Wine, whose drive Z: is the root of Linux.
	if (path.empty() || path[0] != L'/')
		return path;
	std::wstring windows = L"Z:" + path;
	for (wchar_t& c : windows)
		c = c == L'/' ? L'\\' : c;
	return windows;
}

void allowForeground(uint32_t)
{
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
// HTTP and WebSockets of libsoup 3.

namespace
{
/// A main context of its own for the libsoup of the calling thread while the object lives. A session takes the thread's
/// default context: a thread of the shell without one (the preparation of the engine) gave its sessions the default
/// context, which GTK's main loop runs. Over HTTP/2 that loop then read the session's connection beside the download
/// (libsoup: "io_read: runtime check failed: (io->in_callback == 0)"): the download hung until its timeout, and the loop
/// ran events of the session after it was gone, which crashed the shell (v139, SIGFPE).
struct OwnContext
{
	GMainContext* context = g_main_context_new();
	OwnContext() { g_main_context_push_thread_default(context); }
	~OwnContext()
	{
		g_main_context_pop_thread_default(context);
		g_main_context_unref(context);
	}
};
}

HttpResult httpGet(const std::string& address, const Progress& progress, const std::wstring& toFile,
	const std::vector<std::pair<std::string, std::string>>& headers, const Cancelled& cancelled, const Sink& sink)
{
	HttpResult result;
	if (address.rfind("http://", 0) != 0 && address.rfind("https://", 0) != 0)
	{
		result.error = "not an http(s) address: " + address;
		return result;
	}
	// A session of its own, on a context of its own (its objects go before the context does).
	OwnContext own;
	SoupSession* session = soup_session_new_with_options("timeout", 60, "user-agent", "CommandersOnline-Shell/1", nullptr);
	SoupMessage* message = soup_message_new("GET", address.c_str());
	if (message == nullptr)
	{
		g_object_unref(session);
		result.error = "a broken address: " + address;
		return result;
	}
	for (const auto& header : headers)
		soup_message_headers_append(soup_message_get_request_headers(message), header.first.c_str(), header.second.c_str());
	GError* error = nullptr;
	GInputStream* in = soup_session_send(session, message, nullptr, &error);
	FILE* file = nullptr;
	const std::wstring part = toFile + L".part";
	if (in == nullptr)
	{
		result.error = std::string("the request of ") + address + " failed: " + (error != nullptr ? error->message : "?");
		g_clear_error(&error);
	}
	else
	{
		result.status = static_cast<int>(soup_message_get_status(message));
		const uint64_t total = static_cast<uint64_t>(soup_message_headers_get_content_length(soup_message_get_response_headers(message)));
		if (!toFile.empty() && result.ok())
		{
			file = std::fopen(narrow(part).c_str(), "wb");
			if (file == nullptr)
				result.error = "cannot write " + narrow(part);
		}
		uint64_t got = 0;
		std::vector<char> chunk(256 * 1024);
		while (result.error.empty())
		{
			const gssize read = g_input_stream_read(in, chunk.data(), chunk.size(), nullptr, &error);
			if (read < 0)
			{
				result.error = std::string("the answer of ") + address + " broke: " + (error != nullptr ? error->message : "?");
				g_clear_error(&error);
				break;
			}
			if (read == 0)
				break;
			if (cancelled && cancelled())
			{
				result.error = "cancelled";
				break;
			}
			got += static_cast<uint64_t>(read);
			if (sink)
			{
				if (!sink(result.status, chunk.data(), static_cast<size_t>(read)))
					result.error = "cancelled";
			}
			else if (file != nullptr)
			{
				if (std::fwrite(chunk.data(), 1, static_cast<size_t>(read), file) != static_cast<size_t>(read))
					result.error = "cannot write " + narrow(part);
			}
			else
				result.body.append(chunk.data(), static_cast<size_t>(read));
			if (progress)
				progress(got, total);
		}
		g_object_unref(in);
	}
	if (file != nullptr)
	{
		std::fclose(file);
		if (result.ok())
		{
			if (!renameFile(part, toFile))
				result.error = "cannot rename " + narrow(part);
		}
		else
			deleteFile(part);
	}
	g_object_unref(message);
	g_object_unref(session);
	return result;
}

/// A WebSocket of libsoup, whose calls want a main loop: a thread of its own runs one, the calls of the class go to it, and
/// the messages that come wait in a queue for receive().
struct WebSocket::Impl
{
	std::mutex lock;
	std::condition_variable changed;
	std::deque<std::vector<uint8_t>> inbox;
	bool open = false;
	bool finished = false; ///< The connection failed, or ended
	std::string error;
	std::string pin;
	bool pinChecked = false; ///< The handshake showed the certificate of the pin
	GCancellable* cancellable = nullptr;
	GMainContext* context = nullptr;
	GMainLoop* loop = nullptr;
	SoupSession* session = nullptr;
	SoupWebsocketConnection* connection = nullptr;
	std::thread thread;

	void finish(const std::string& why)
	{
		std::lock_guard<std::mutex> guard(lock);
		if (error.empty() && !why.empty())
			error = why;
		finished = true;
		changed.notify_all();
	}
};

namespace
{
/// SHA-256 of the DER bytes of a certificate, in hex.
std::string certificateHash(GTlsCertificate* certificate)
{
	GByteArray* der = nullptr;
	g_object_get(certificate, "certificate", &der, nullptr);
	if (der == nullptr)
		return std::string();
	gchar* hex = g_compute_checksum_for_data(G_CHECKSUM_SHA256, der->data, der->len);
	const std::string out = hex;
	g_free(hex);
	g_byte_array_unref(der);
	return out;
}

bool hasPin(const WebSocket::Impl* impl, GTlsCertificate* certificate)
{
	return certificate != nullptr && !impl->pin.empty() && g_ascii_strcasecmp(certificateHash(certificate).c_str(), impl->pin.c_str()) == 0;
}

/// The certificate of the direct way is the lobby's own, which no authority signed: libsoup asks here whether to take it
/// all the same, when it has the hash of the pin.
gboolean acceptPinned(SoupMessage*, GTlsCertificate* certificate, GTlsCertificateFlags, gpointer data)
{
	return hasPin(static_cast<WebSocket::Impl*>(data), certificate) ? TRUE : FALSE;
}

/// After every handshake of a pinned connection, before the request goes out: the certificate must have the hash of the
/// pin. acceptPinned alone is not enough: glib-networking resumes the TLS session of a host and port it knew, and a resumed
/// handshake asks nothing, and a certificate an authority signed is not asked about either. Another certificate cancels
/// the connection here, and the request with the token is never sent.
void pinnedHandshake(SoupMessage*, GSocketClientEvent event, GIOStream* connection, gpointer data)
{
	if (event != G_SOCKET_CLIENT_TLS_HANDSHAKED || !G_IS_TLS_CONNECTION(connection))
		return;
	auto* impl = static_cast<WebSocket::Impl*>(data);
	impl->pinChecked = hasPin(impl, g_tls_connection_get_peer_certificate(G_TLS_CONNECTION(connection)));
	if (impl->pinChecked)
		return;
	{
		std::lock_guard<std::mutex> guard(impl->lock);
		impl->error = "the direct way showed another certificate than the lobby's";
	}
	g_cancellable_cancel(impl->cancellable);
}

void onMessage(SoupWebsocketConnection*, gint, GBytes* message, gpointer data)
{
	auto* impl = static_cast<WebSocket::Impl*>(data);
	gsize size = 0;
	const auto* bytes = static_cast<const uint8_t*>(g_bytes_get_data(message, &size));
	std::lock_guard<std::mutex> guard(impl->lock);
	impl->inbox.emplace_back(bytes, bytes + size);
	impl->changed.notify_all();
}

void onClosed(SoupWebsocketConnection*, gpointer data)
{
	auto* impl = static_cast<WebSocket::Impl*>(data);
	impl->finish("the connection closed");
	g_main_loop_quit(impl->loop);
}

void onConnected(GObject* source, GAsyncResult* result, gpointer data)
{
	auto* impl = static_cast<WebSocket::Impl*>(data);
	GError* error = nullptr;
	SoupWebsocketConnection* connection = soup_session_websocket_connect_finish(SOUP_SESSION(source), result, &error);
	if (connection == nullptr)
	{
		impl->finish(error != nullptr ? error->message : "the WebSocket did not open");
		g_clear_error(&error);
		g_main_loop_quit(impl->loop);
		return;
	}
	// The pin decides in pinnedHandshake; should libsoup ever not tell it of the handshake, the connection is not used.
	if (!impl->pin.empty() && !impl->pinChecked)
	{
		impl->finish("the direct way showed a certificate that was not checked");
		soup_websocket_connection_close(connection, SOUP_WEBSOCKET_CLOSE_NORMAL, nullptr);
		g_object_unref(connection);
		g_main_loop_quit(impl->loop);
		return;
	}
	soup_websocket_connection_set_max_incoming_payload_size(connection, 4 * 1024 * 1024);
	soup_websocket_connection_set_keepalive_interval(connection, 20);
	g_signal_connect(connection, "message", G_CALLBACK(onMessage), impl);
	g_signal_connect(connection, "closed", G_CALLBACK(onClosed), impl);
	std::lock_guard<std::mutex> guard(impl->lock);
	impl->connection = connection;
	impl->open = true;
	impl->changed.notify_all();
}
} // namespace

WebSocket::WebSocket() : m_impl(new Impl) {}

WebSocket::~WebSocket()
{
	close();
	// The main loop and its context go only here: a send of another thread may still be on its way to them until then.
	if (m_impl->loop != nullptr)
		g_main_loop_unref(m_impl->loop);
	if (m_impl->context != nullptr)
		g_main_context_unref(m_impl->context);
	delete m_impl;
}

bool WebSocket::connect(const std::string& address, int timeoutMs, std::string& error, const std::string& pinSha256,
	const std::vector<std::pair<std::string, std::string>>& headers)
{
	Impl* impl = m_impl;
	impl->pin = pinSha256;
	impl->context = g_main_context_new();
	impl->loop = g_main_loop_new(impl->context, FALSE);
	impl->thread = std::thread([impl, address, timeoutMs, headers] {
		g_main_context_push_thread_default(impl->context);
		impl->session = soup_session_new_with_options("timeout", timeoutMs / 1000 + 1, nullptr);
		impl->cancellable = g_cancellable_new();
		// libsoup takes http(s) for the upgrade of a WebSocket.
		std::string url = address;
		if (url.rfind("ws://", 0) == 0)
			url = "http://" + url.substr(5);
		else if (url.rfind("wss://", 0) == 0)
			url = "https://" + url.substr(6);
		SoupMessage* message = soup_message_new("GET", url.c_str());
		if (message == nullptr)
			impl->finish("a broken address");
		else
		{
			for (const auto& header : headers)
				soup_message_headers_append(soup_message_get_request_headers(message), header.first.c_str(), header.second.c_str());
			if (!impl->pin.empty())
			{
				g_signal_connect(message, "accept-certificate", G_CALLBACK(acceptPinned), impl);
				g_signal_connect(message, "network-event", G_CALLBACK(pinnedHandshake), impl);
			}
			soup_session_websocket_connect_async(impl->session, message, nullptr, nullptr, G_PRIORITY_DEFAULT, impl->cancellable, onConnected,
				impl);
			g_object_unref(message);
			g_main_loop_run(impl->loop);
		}
		if (impl->connection != nullptr)
		{
			g_object_unref(impl->connection);
			impl->connection = nullptr;
		}
		g_object_unref(impl->session);
		impl->session = nullptr;
		g_clear_object(&impl->cancellable);
		g_main_context_pop_thread_default(impl->context);
		impl->finish("");
	});
	std::unique_lock<std::mutex> guard(impl->lock);
	const bool ready = impl->changed.wait_for(guard, std::chrono::milliseconds(timeoutMs), [impl] { return impl->open || impl->finished; });
	if (impl->open)
		return true;
	error = !ready ? "the WebSocket did not open in time" : impl->error.empty() ? "the WebSocket did not open" : impl->error;
	guard.unlock();
	close();
	return false;
}

bool WebSocket::sendBinary(const uint8_t* data, size_t size)
{
	Impl* impl = m_impl;
	{
		std::lock_guard<std::mutex> guard(impl->lock);
		if (!impl->open || impl->finished || impl->context == nullptr)
			return false;
	}
	// The connection is the main loop's: the send goes to its thread.
	struct Send
	{
		Impl* impl;
		std::vector<uint8_t> bytes;
	};
	Send* send = new Send{ impl, std::vector<uint8_t>(data, data + size) };
	g_main_context_invoke_full(impl->context, G_PRIORITY_DEFAULT, [](gpointer pointer) -> gboolean {
		Send* s = static_cast<Send*>(pointer);
		if (s->impl->connection != nullptr && soup_websocket_connection_get_state(s->impl->connection) == SOUP_WEBSOCKET_STATE_OPEN)
			soup_websocket_connection_send_binary(s->impl->connection, s->bytes.data(), s->bytes.size());
		return G_SOURCE_REMOVE;
	}, send, [](gpointer pointer) { delete static_cast<Send*>(pointer); });
	return true;
}

bool WebSocket::receive(std::vector<uint8_t>& message)
{
	Impl* impl = m_impl;
	std::unique_lock<std::mutex> guard(impl->lock);
	impl->changed.wait(guard, [impl] { return !impl->inbox.empty() || impl->finished; });
	if (impl->inbox.empty())
		return false;
	message = std::move(impl->inbox.front());
	impl->inbox.pop_front();
	return true;
}

void WebSocket::close()
{
	Impl* impl = m_impl;
	if (impl->context == nullptr)
		return;
	{
		std::lock_guard<std::mutex> guard(impl->lock);
		impl->finished = true;
		impl->changed.notify_all();
	}
	g_main_context_invoke(impl->context, [](gpointer pointer) -> gboolean {
		Impl* i = static_cast<Impl*>(pointer);
		if (i->connection != nullptr && soup_websocket_connection_get_state(i->connection) == SOUP_WEBSOCKET_STATE_OPEN)
			soup_websocket_connection_close(i->connection, SOUP_WEBSOCKET_CLOSE_NORMAL, nullptr);
		g_main_loop_quit(i->loop);
		return G_SOURCE_REMOVE;
	}, impl);
	if (impl->thread.joinable() && impl->thread.get_id() != std::this_thread::get_id())
		impl->thread.join();
}

// ------------------------------------------------------------------------------------------------
// The engine as a process: in a group of its own, which ends with the shell (the signal of the parent's death).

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

/// The environment of the session, with these variables. What the launcher of the bundle set for the shell's own libraries
/// (the variables it names in COMMANDERS_BUNDLE_ENV, their values of before in COMMANDERS_HOST_<name>) is not the engine's,
/// whose Proton gets the session's, nor that of a shell that an update starts, which sets them again for its own bundle.
static std::vector<std::string> hostEnvironment(const std::vector<std::pair<std::string, std::string>>& environment)
{
	std::vector<std::string> bundled;
	if (const char* list = std::getenv("COMMANDERS_BUNDLE_ENV"))
	{
		std::string name;
		for (const char* c = list;; ++c)
		{
			if (*c == ' ' || *c == 0)
			{
				if (!name.empty())
					bundled.push_back(name);
				name.clear();
				if (*c == 0)
					break;
			}
			else
				name += *c;
		}
	}
	auto named = [](const std::string& variable, const std::string& name) { return variable.compare(0, name.size() + 1, name + "=") == 0; };
	std::vector<std::string> variables;
	for (char** e = environ; *e != nullptr; ++e)
	{
		const std::string variable = *e;
		bool replaced = named(variable, "COMMANDERS_BUNDLE_ENV") || variable.rfind("COMMANDERS_HOST_", 0) == 0;
		for (const std::string& name : bundled)
			replaced = replaced || named(variable, name);
		for (const auto& v : environment)
			replaced = replaced || named(variable, v.first);
		if (!replaced)
			variables.push_back(variable);
	}
	for (const std::string& name : bundled)
	{
		const char* before = std::getenv(("COMMANDERS_HOST_" + name).c_str());
		bool replaced = false;
		for (const auto& v : environment)
			replaced = replaced || v.first == name;
		if (before != nullptr && !replaced)
			variables.push_back(name + "=" + before);
	}
	for (const auto& v : environment)
		variables.push_back(v.first + "=" + v.second);
	return variables;
}

bool ChildProcess::start(const std::vector<std::wstring>& argv, const std::wstring& folder, const std::vector<std::pair<std::string, std::string>>& environment,
	const std::wstring& outputFile, std::string& error)
{
	if (argv.empty())
	{
		error = "nothing to start";
		return false;
	}
	// Everything the child needs is made before the fork: after it only calls that are safe in a child of threads.
	std::vector<std::string> args;
	for (const std::wstring& a : argv)
		args.push_back(narrow(a));
	std::vector<char*> argp;
	for (std::string& a : args)
		argp.push_back(&a[0]);
	argp.push_back(nullptr);
	std::vector<std::string> variables = hostEnvironment(environment);
	std::vector<char*> envp;
	for (std::string& v : variables)
		envp.push_back(&v[0]);
	envp.push_back(nullptr);
	const std::string directory = narrow(folder);
	const std::string output = narrow(outputFile);
	const pid_t parent = getpid();
	const pid_t pid = fork();
	if (pid < 0)
	{
		error = std::string("the engine did not start: ") + std::strerror(errno);
		return false;
	}
	if (pid == 0)
	{
		setpgid(0, 0);
		prctl(PR_SET_PDEATHSIG, SIGTERM);
		if (getppid() != parent)
			_exit(127);
		if (!output.empty())
		{
			const int out = open(output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
			if (out >= 0)
			{
				dup2(out, 1);
				dup2(out, 2);
				close(out);
			}
		}
		if (!directory.empty() && chdir(directory.c_str()) != 0)
			_exit(126);
		execvpe(argp[0], argp.data(), envp.data());
		_exit(127);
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
	// The whole group: Proton's script and the programs of Wine under it.
	kill(-m_impl->pid, SIGTERM);
	if (!waitFor(3000))
		kill(-m_impl->pid, SIGKILL);
}

uint32_t ChildProcess::pid() const
{
	return static_cast<uint32_t>(m_impl->pid);
}

// ------------------------------------------------------------------------------------------------
// Self-update (SelfUpdate.cpp): the new bundle is unpacked beside the player's folder of the app, the two folders are
// swapped by rename, in one step where the file system can, and this program execs the new one.

namespace
{
/// The folder of the bundle this program runs from (the one above its usr/), as it was at the first call: an update moves
/// it aside and puts the new one in its place. Empty outside a bundle.
fs::path bundleFolder()
{
	static const fs::path s_folder = [] {
		std::error_code error;
		const fs::path usr = fs::read_symlink("/proc/self/exe", error).parent_path().parent_path();
		if (error || !fs::exists(usr / "lib" / "x86_64-linux-gnu" / "webkit2gtk-4.1" / "WebKitWebProcess", error))
			return fs::path();
		return usr.parent_path();
	}();
	return s_folder;
}

/// Beside the bundle, named for its folder: the download (.update.tar.gz), what it is unpacked into (.update), the bundle of
/// before when the folders could not be swapped in one step (.old).
fs::path besideBundle(const char* what)
{
	const fs::path bundle = bundleFolder();
	return bundle.parent_path() / ("." + bundle.filename().string() + what);
}

/// tar of the system, which every desktop has: the bundle's x bits and links come as they are.
bool unpack(const fs::path& archive, const fs::path& into, std::string& error)
{
	const fs::path messages = into / ".tar-errors";
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
	posix_spawn_file_actions_addopen(&actions, 2, messages.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	const std::string from = archive.string();
	const std::string to = into.string();
	const char* const argv[] = { "tar", "-xzf", from.c_str(), "-C", to.c_str(), nullptr };
	std::vector<std::string> variables = hostEnvironment({});
	std::vector<char*> envp;
	for (std::string& v : variables)
		envp.push_back(&v[0]);
	envp.push_back(nullptr);
	pid_t pid = 0;
	const int spawned = posix_spawnp(&pid, "tar", &actions, nullptr, const_cast<char* const*>(argv), envp.data());
	posix_spawn_file_actions_destroy(&actions);
	if (spawned != 0)
	{
		error = std::string("tar did not start: ") + std::strerror(spawned);
		return false;
	}
	int status = 0;
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
	{
	}
	if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
		return true;
	std::string said;
	readFile(widen(messages.string()), said);
	said = said.substr(0, said.find('\n')).substr(0, 300);
	error = "tar failed (" + (WIFEXITED(status) ? "status " + std::to_string(WEXITSTATUS(status)) : std::string("a signal")) + ")"
		+ (said.empty() ? "" : ": " + said);
	return false;
}
}

bool holdUpdateLock(int waitMs)
{
	// flock on a file of the app's data: the lock ends with the process, and no program it starts inherits it (O_CLOEXEC;
	// the exec of a new version lets it go, and the new version takes it again).
	static int s_lock = -1;
	if (s_lock >= 0)
		return true;
	const std::string path = narrow(join(dataFolder(), L"update.lock"));
	const int file = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
	if (file < 0)
		return true;
	for (int waited = 0;; waited += 100)
	{
		if (flock(file, LOCK_EX | LOCK_NB) == 0)
		{
			s_lock = file;
			return true;
		}
		if (waited >= waitMs)
			break;
		sleepMs(100);
	}
	close(file);
	return false;
}

bool updateDownloadPath(std::wstring& file, std::string& error)
{
	const fs::path bundle = bundleFolder();
	if (bundle.empty())
	{
		error = "it does not run from the folder of its download";
		return false;
	}
	if (!canWriteIn(widen(bundle.parent_path().string())))
	{
		error = "the folder " + bundle.parent_path().string() + " cannot be written";
		return false;
	}
	file = widen(besideBundle(".update.tar.gz").string());
	return true;
}

bool unpackUpdate(const std::wstring& file, std::wstring& program, std::string& error)
{
	const fs::path unpacked = besideBundle(".update");
	const fs::path archive = narrow(file);
	std::error_code fault;
	fs::remove_all(unpacked, fault);
	fs::create_directories(unpacked, fault);
	logLine("the update: unpacking %s into %s", archive.c_str(), unpacked.c_str());
	const bool whole = unpack(archive, unpacked, error);
	// The download is of no more use, whatever came of it.
	fs::remove(archive, fault);
	if (!whole)
	{
		fs::remove_all(unpacked, fault);
		return false;
	}
	const fs::path fresh = unpacked / "CommandersOnline" / "usr" / "bin" / "commanders-online";
	if (access(fresh.c_str(), X_OK) != 0)
	{
		error = "the download holds no app (CommandersOnline/usr/bin/commanders-online)";
		fs::remove_all(unpacked, fault);
		return false;
	}
	program = widen(fresh.string());
	return true;
}

int programVersion(const std::wstring& program, std::string& version, std::string& error)
{
	const fs::path exe = narrow(program);
	const fs::path data = narrow(dataFolder());
	const fs::path out = data / "update-version.txt";
	const fs::path messages = data / "update-version.err";
	std::error_code fault;
	fs::remove(out, fault);
	posix_spawn_file_actions_t actions;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addopen(&actions, 1, "/dev/null", O_WRONLY, 0);
	posix_spawn_file_actions_addopen(&actions, 2, messages.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
	const std::string path = exe.string();
	const std::string into = out.string();
	const char* const argv[] = { path.c_str(), "--write-version", into.c_str(), nullptr };
	// The session's environment: the program sets up its own bundle, as at a start by the player.
	std::vector<std::string> variables = hostEnvironment({});
	std::vector<char*> envp;
	for (std::string& v : variables)
		envp.push_back(&v[0]);
	envp.push_back(nullptr);
	pid_t pid = 0;
	const int spawned = posix_spawn(&pid, path.c_str(), &actions, nullptr, const_cast<char* const*>(argv), envp.data());
	posix_spawn_file_actions_destroy(&actions);
	if (spawned != 0)
	{
		error = std::string("it did not start: ") + std::strerror(spawned);
		return -1;
	}
	int status = 0;
	bool ended = false;
	for (int waited = 0; waited < 15000 && !ended; waited += 50)
	{
		const pid_t done = waitpid(pid, &status, WNOHANG);
		ended = done == pid;
		if (!ended)
			sleepMs(50);
	}
	if (!ended)
	{
		kill(pid, SIGKILL);
		waitpid(pid, &status, 0);
		error = "it did not answer within 15 s";
		return -1;
	}
	std::string said;
	readFile(widen(out.string()), said);
	fs::remove(out, fault);
	while (!said.empty() && (said.back() == '\n' || said.back() == ' '))
		said.pop_back();
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 || said.empty())
	{
		std::string why;
		readFile(widen(messages.string()), why);
		why = why.substr(0, why.find('\n')).substr(0, 300);
		error = "it ended with " + (WIFEXITED(status) ? "status " + std::to_string(WEXITSTATUS(status)) : "signal " + std::to_string(WTERMSIG(status)))
			+ " and no version" + (why.empty() ? "" : ": " + why);
		return 0;
	}
	version = said;
	return 1;
}

bool installUpdate(const std::wstring&, std::string& error)
{
	const fs::path bundle = bundleFolder();
	const fs::path unpacked = besideBundle(".update");
	const fs::path fresh = unpacked / "CommandersOnline";
	std::error_code fault;
	// The player's folder keeps its name and place (their links to it go on working): the new version takes it. In one step
	// where the file system can, so that it is never missing; the version of before is then in .update.
	if (renameat2(AT_FDCWD, fresh.c_str(), AT_FDCWD, bundle.c_str(), RENAME_EXCHANGE) == 0)
		logLine("the update: %s is the new version, swapped in one step; the version of before is in %s", bundle.c_str(), fresh.c_str());
	else
	{
		const int why = errno;
		logLine("the update: no swap in one step (%s): two renames", std::strerror(why));
		const fs::path before = besideBundle(".old");
		fs::remove_all(before, fault);
		if (rename(bundle.c_str(), before.c_str()) != 0)
		{
			const int code = errno;
			error = "its folder cannot be moved aside to " + before.string() + ": " + std::strerror(code);
			fs::remove_all(unpacked, fault);
			return false;
		}
		if (rename(fresh.c_str(), bundle.c_str()) != 0)
		{
			const int code = errno;
			error = "the new version cannot take the place of " + bundle.string() + ": " + std::strerror(code);
			if (rename(before.c_str(), bundle.c_str()) == 0)
				fs::remove_all(unpacked, fault);
			else
			{
				// Neither is in the player's folder now: both stay, for a person to move one back.
				const int back = errno;
				logLine("the update: the version of before cannot go back to %s (%s): it is in %s, the new one in %s", bundle.c_str(),
					std::strerror(back), before.c_str(), fresh.c_str());
			}
			return false;
		}
		logLine("the update: %s moved aside to %s; %s is the new version", bundle.c_str(), before.c_str(), bundle.c_str());
	}
	return true;
}

bool restartShell(const std::vector<std::wstring>& args, std::string& error)
{
	const fs::path bundle = bundleFolder();
	if (bundle.empty())
	{
		error = "it does not run from the folder of its download";
		return false;
	}
	const std::string program = (bundle / "usr" / "bin" / "commanders-online").string();
	std::vector<std::string> argv = { program };
	for (const std::wstring& a : args)
		argv.push_back(narrow(a));
	std::string line;
	std::vector<char*> argp;
	for (std::string& a : argv)
	{
		line += (line.empty() ? "" : " ") + a;
		argp.push_back(&a[0]);
	}
	argp.push_back(nullptr);
	std::vector<std::string> variables = hostEnvironment({});
	std::vector<char*> envp;
	for (std::string& v : variables)
		envp.push_back(&v[0]);
	envp.push_back(nullptr);
	logLine("the update: exec %s", line.c_str());
	logPause();
	execve(program.c_str(), argp.data(), envp.data());
	const int why = errno;
	logResume();
	error = "the new version did not start: " + std::string(std::strerror(why));
	return false;
}

bool undoUpdate(std::string& error)
{
	const fs::path bundle = bundleFolder();
	const fs::path before = besideBundle(".old");
	const fs::path swapped = besideBundle(".update") / "CommandersOnline";
	std::error_code fault;
	// After two renames the version of before is in .old, after a swap in one step in .update.
	const bool renamed = fs::exists(before, fault);
	const fs::path back = renamed ? before : swapped;
	if (bundle.empty() || !fs::exists(back, fault))
	{
		error = "no version of before beside " + bundle.string();
		return false;
	}
	if (renameat2(AT_FDCWD, back.c_str(), AT_FDCWD, bundle.c_str(), RENAME_EXCHANGE) != 0)
	{
		// The new one into .update, which the swap emptied, and the one of before back.
		if (!renamed || rename(bundle.c_str(), swapped.c_str()) != 0 || rename(before.c_str(), bundle.c_str()) != 0)
		{
			const int code = errno;
			error = "the version of before cannot go back to " + bundle.string() + ": " + std::strerror(code);
			return false;
		}
	}
	logLine("the update: undone, %s is the version of before again", bundle.c_str());
	return true;
}

void cleanUpUpdate()
{
	if (bundleFolder().empty())
		return;
	for (const char* what : { ".old", ".update", ".update.tar.gz", ".update.tar.gz.part" })
	{
		const fs::path left = besideBundle(what);
		std::error_code fault;
		if (fs::exists(fs::symlink_status(left, fault)) && fs::remove_all(left, fault) > 0)
			logLine("an update left %s: removed", left.c_str());
	}
}

// ------------------------------------------------------------------------------------------------

namespace
{
const char* const ZERO_HOUR_APP = "2732960";

/// The compatibility tool Steam runs Zero Hour with: CompatToolMapping of its config.vdf for the game, else the one for
/// every game (0). Empty when Steam has none set: then it runs the game with a Proton of its own choice.
std::string steamToolOfZeroHour()
{
	for (const std::wstring& root : steamRoots())
	{
		std::string vdf;
		if (!readFile(root + L"/config/config.vdf", vdf))
			continue;
		const size_t mapping = vdf.find("\"CompatToolMapping\"");
		const size_t open = mapping == std::string::npos ? std::string::npos : vdf.find('{', mapping);
		if (open == std::string::npos)
			continue;
		size_t close = open + 1;
		for (int depth = 1; close < vdf.size() && depth > 0; ++close)
			depth += vdf[close] == '{' ? 1 : vdf[close] == '}' ? -1 : 0;
		const std::string block = vdf.substr(open, close - open);
		for (const char* app : { ZERO_HOUR_APP, "0" })
		{
			std::smatch found;
			const std::regex entry(std::string("\"") + app + "\"\\s*\\{[^}]*\"name\"\\s*\"([^\"]*)\"");
			if (std::regex_search(block, found, entry) && found[1].length() > 0)
				return found[1].str();
		}
	}
	return std::string();
}

/// The Protons of the libraries of Steam, newest first: Proton <version>, then Proton - Experimental and Proton Hotfix.
std::vector<fs::path> steamProtons(const std::vector<std::wstring>& libraries)
{
	std::vector<fs::path> numbered;
	std::vector<fs::path> others;
	for (const std::wstring& library : libraries)
	{
		std::error_code error;
		for (fs::directory_iterator it(fs::path(narrow(library)) / "steamapps" / "common", error), end; !error && it != end; it.increment(error))
		{
			const std::string name = it->path().filename().string();
			if (name.rfind("Proton", 0) != 0 || !fs::exists(it->path() / "proton"))
				continue;
			if (name.size() > 7 && name[6] == ' ' && std::isdigit(static_cast<unsigned char>(name[7])))
				numbered.push_back(it->path());
			else
				others.push_back(it->path());
		}
	}
	std::sort(numbered.begin(), numbered.end(), [](const fs::path& a, const fs::path& b) {
		return ::strverscmp(a.filename().c_str(), b.filename().c_str()) > 0;
	});
	numbered.insert(numbered.end(), others.begin(), others.end());
	return numbered;
}

/// The folder of a compatibility tool by the name Steam gives it: proton_experimental, proton_hotfix, proton_<version>
/// (proton_9 is Proton 9.0, proton_513 Proton 5.13), or a tool of compatibilitytools.d (GE-Proton...), by its folder or
/// the name of its compatibilitytool.vdf.
fs::path steamToolFolder(const std::string& tool, const std::vector<std::wstring>& libraries)
{
	for (const fs::path& proton : steamProtons(libraries))
	{
		std::string name = proton.filename().string();
		if (tool == "proton_experimental" ? name == "Proton - Experimental" : tool == "proton_hotfix" ? name == "Proton Hotfix" : false)
			return proton;
		if (tool.rfind("proton_", 0) == 0 && name.size() > 7 && name[6] == ' ' && std::isdigit(static_cast<unsigned char>(name[7])))
		{
			std::string digits;
			for (size_t i = 7; i < name.size() && (std::isdigit(static_cast<unsigned char>(name[i])) || name[i] == '.'); ++i)
				if (name[i] != '.')
					digits += name[i];
			if (digits.rfind(tool.substr(7), 0) == 0)
				return proton;
		}
	}
	for (const std::wstring& root : steamRoots())
	{
		std::error_code error;
		for (fs::directory_iterator it(fs::path(narrow(root)) / "compatibilitytools.d", error), end; !error && it != end; it.increment(error))
		{
			std::string vdf;
			readFile(widen((it->path() / "compatibilitytool.vdf").string()), vdf);
			if (fs::exists(it->path() / "proton")
				&& (it->path().filename() == tool || vdf.find("\"" + tool + "\"") != std::string::npos))
				return it->path();
		}
	}
	return fs::path();
}

/// TheSuperHackers @bugfix tedovichka 17/11/2026 gamescope's layer for Vulkan (VkLayer_FROG_gamescope_wsi) is on in
/// every program that gamescope starts (ENABLE_GAMESCOPE_WSI=1: Steam's game mode, a Steam Deck), and gives a swap
/// chain to a window at the top only. The game's window lives inside the shell's (-parentWindow), where the engine's
/// own device (Dawn on Vulkan) lost its surface 0.3 s after the engine came up, and its device with it: the engine has
/// drawn through d3d8.dll there since (NativeDevice.cpp, gamescopeLayer). DISABLE_GAMESCOPE_WSI=1, which the layer's
/// manifest names for it, turns the layer off for the engine and what it starts: their Vulkan goes through X11 as on a
/// desktop, and the device draws in the game's window (the app's benchmark at Low in a headless gamescope on the
/// Linux test machine: 83 frames a second on the device, 36 through d3d8.dll and DXVK). d3d8.dll draws
/// through X11 the same way when the device does not start. Outside gamescope the variable says nothing. The shell's
/// own environment is not changed: its window is the one at the top. A player's own DISABLE_GAMESCOPE_WSI stays: with
/// another value than 1 the engine takes the layer as on, and draws through d3d8.dll.
void withoutGamescopeLayer(std::vector<std::pair<std::string, std::string>>& environment)
{
	const char* own = std::getenv("DISABLE_GAMESCOPE_WSI");
	if (own == nullptr)
		environment.push_back({ "DISABLE_GAMESCOPE_WSI", "1" });
	const char* gamescope = std::getenv("ENABLE_GAMESCOPE_WSI");
	if (gamescope == nullptr || std::string(gamescope) != "1")
		return;
	if (own == nullptr)
		logLine("the app runs under gamescope: its layer for Vulkan is off for the engine (DISABLE_GAMESCOPE_WSI=1), whose window lives inside the app's");
	else
		logLine("the app runs under gamescope: the engine keeps the DISABLE_GAMESCOPE_WSI=%s of the environment", own);
}
}

bool findEngineRunner(const GameFolder& game, std::vector<std::wstring>& runner, std::vector<std::pair<std::string, std::string>>& environment,
	std::string& error)
{
	runner.clear();
	environment.clear();
	// A Wine of the environment, with its prefix (WINE, WINEPREFIX): tests, or a player without Steam who set them.
	const char* wine = std::getenv("WINE");
	if (wine != nullptr && *wine != 0)
	{
		runner.push_back(widen(wine));
		withoutGamescopeLayer(environment);
		return true;
	}
	// Zero Hour from Steam (app 2732960): the Proton Steam runs it with, and its prefix. Another Proton would bring the
	// prefix to its own version, and Steam's would find it changed.
	const std::vector<std::wstring> roots = steamRoots();
	if (roots.empty())
	{
		error = "Steam was not found (~/.local/share/Steam, ~/.steam or Steam of Flatpak). On Linux Commanders Online runs "
			"Zero Hour of Steam with Steam's Proton.";
		return false;
	}
	std::vector<std::wstring> libraries;
	const std::string zeroHour = narrow(game.zeroHour);
	std::error_code fault;
	const fs::path real = fs::canonical(fs::path(zeroHour) / "INIZH.big", fault).parent_path();
	const bool fromSteam = !fault && real.parent_path().filename() == "common";
	if (fromSteam)
		libraries.push_back(widen(real.parent_path().parent_path().parent_path().string()));
	for (const std::wstring& library : steamLibraries())
		if (std::find(libraries.begin(), libraries.end(), library) == libraries.end())
			libraries.push_back(library);
	std::string compat;
	for (const std::wstring& library : libraries)
	{
		const fs::path candidate = fs::path(narrow(library)) / "steamapps" / "compatdata" / ZERO_HOUR_APP;
		if (fs::is_directory(candidate / "pfx", fault))
		{
			compat = candidate.string();
			break;
		}
	}
	const std::string tool = steamToolOfZeroHour();
	fs::path proton = tool.empty() ? fs::path() : steamToolFolder(tool, libraries);
	if (proton.empty() && !tool.empty())
	{
		error = "Steam runs Zero Hour with " + tool + ", which is not installed. Start Zero Hour once from Steam, or choose "
			"another Proton in its Properties, Compatibility; then try again.";
		return false;
	}
	if (proton.empty())
	{
		const std::vector<fs::path> protons = steamProtons(libraries);
		if (!protons.empty())
			proton = protons.front();
	}
	if (proton.empty())
	{
		error = "Steam's Proton is not installed. Start Zero Hour once from Steam, which installs it (or install Proton in "
			"Steam's Library, Tools); then try again.";
		return false;
	}
	if (compat.empty())
	{
		error = fromSteam ? "Zero Hour has not run under Proton yet. Start it once from Steam and quit it; then try again."
			: "This Zero Hour is not one of Steam: on Linux Commanders Online runs the Zero Hour of Steam, with its Proton. "
			  "Choose the folder of Steam's Zero Hour, or set WINE and WINEPREFIX for another Wine.";
		return false;
	}
	runner = { widen((proton / "proton").string()), L"run" };
	environment = { { "STEAM_COMPAT_DATA_PATH", compat }, { "STEAM_COMPAT_CLIENT_INSTALL_PATH", narrow(roots.front()) },
		{ "SteamAppId", ZERO_HOUR_APP }, { "SteamGameId", ZERO_HOUR_APP } };
	// TheSuperHackers @performance tedovichka 10/11/2026 Direct3D 8 through DXVK (d8vk of Proton 9 and later), which
	// Proton gives a game only with PROTON_DXVK_D3D8=1: else Wine's d3d8 draws through wined3d and OpenGL. The engine's
	// benchmark on the Linux test machine (bench-gfx-p17-v2) went from 25 to 65 frames a second, its slowest 1% from 13.5 to
	// 28: wined3d and the GL driver took 70% of the engine's time. A player's own PROTON_DXVK_D3D8 (0 for wined3d) stays.
	const char* dxvkD3d8 = std::getenv("PROTON_DXVK_D3D8");
	if (dxvkD3d8 == nullptr)
		environment.push_back({ "PROTON_DXVK_D3D8", "1" });
	// TheSuperHackers @performance tedovichka 10/11/2026 The calls of Direct3D on a thread of their own (the engine's
	// dx8threaded.cpp): the heaviest window of the benchmark on the test machine went from 36 to 48 frames a second. A player's own
	// COMMANDERS_RENDER_THREAD (0 for none) stays.
	const char* renderThread = std::getenv("COMMANDERS_RENDER_THREAD");
	if (renderThread == nullptr)
		environment.push_back({ "COMMANDERS_RENDER_THREAD", "1" });
	withoutGamescopeLayer(environment);
	logLine("the engine runs under %s (Steam's choice: %s), with the prefix of Zero Hour of Steam %s, Direct3D 8 through %s, %s",
		proton.c_str(), tool.empty() ? "none, the newest" : tool.c_str(), compat.c_str(),
		dxvkD3d8 == nullptr || std::string(dxvkD3d8) != "0" ? "DXVK" : "wined3d (PROTON_DXVK_D3D8=0)",
		renderThread == nullptr || std::string(renderThread) == "1" ? "its calls on a thread of their own" : "its calls on the game's thread");
	return true;
}

} // namespace shell
