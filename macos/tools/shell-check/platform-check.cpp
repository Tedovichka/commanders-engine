// A check of the macOS shell's platform (macos/shell/PlatformMac.mm) with no window (macos/tools/shell-check.sh): the
// hashes of files against those the script computed, a download into a file, and the tunnel's WebSocket against an echo
// server: binary messages of several sizes there and back.
//   platform-check <folder with files and hashes.txt> <http address of that folder> <ws address of the echo server>
#include "Platform.h"

#include <cstdio>
#include <fstream>
#include <sstream>

namespace
{
int failures = 0;

void check(bool ok, const std::string& name, const std::string& detail = "")
{
	failures += ok ? 0 : 1;
	std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.empty() ? "" : ": ", detail.c_str());
}
} // namespace

int main(int argc, char** argv)
{
	if (argc < 4)
		return 2;
	const std::wstring folder = shell::widen(argv[1]);
	const std::string site = argv[2];
	const std::string echo = argv[3];

	// hashes.txt: "<name> <sha256> <piece hash>" a line.
	std::ifstream hashes(shell::narrow(shell::join(folder, L"hashes.txt")));
	std::string name, sha, piece;
	while (hashes >> name >> sha >> piece)
	{
		const std::wstring file = shell::join(folder, shell::widen(name));
		check(shell::sha256File(file) == sha, "SHA-256 of " + name);
		check(shell::pieceHashFile(file) == piece, "the piece hash of " + name);
		// The same file from the site, into a file: its size and its hash as on the disk.
		const std::wstring copy = shell::join(folder, shell::widen(name + ".copy"));
		uint64_t last = 0, total = 0;
		const shell::HttpResult got = shell::httpGet(site + name, [&](uint64_t bytes, uint64_t of) { last = bytes; total = of; }, copy);
		check(got.ok() && shell::fileSize(copy) == shell::fileSize(file) && shell::sha256File(copy) == sha, "the download of " + name,
			got.ok() ? "" : got.error + " status " + std::to_string(got.status));
		check(last == static_cast<uint64_t>(shell::fileSize(file)) || shell::fileSize(file) == 0, "the progress of the download of " + name,
			std::to_string(last) + " of " + std::to_string(total));
	}
	const shell::HttpResult missing = shell::httpGet(site + "not-there.big");
	check(missing.status == 404 && !missing.ok(), "a file that is not there", "status " + std::to_string(missing.status));
	const shell::HttpResult refused = shell::httpGet("http://127.0.0.1:9/");
	check(!refused.ok() && !refused.error.empty(), "a server that is not there", refused.error);
	bool asked = false;
	const shell::HttpResult cancelled = shell::httpGet(site + "two-pieces.big", {}, L"", {}, [&] { asked = true; return true; });
	check(asked && cancelled.error == "cancelled", "a download given up", cancelled.error);

	shell::WebSocket socket;
	std::string error;
	const bool open = socket.connect(echo, 4000, error);
	check(open, "the WebSocket opens", error);
	for (size_t size : { size_t(1), size_t(125), size_t(126), size_t(1400), size_t(70000), size_t(1) << 20 })
	{
		std::vector<uint8_t> sent(size);
		for (size_t i = 0; i < size; ++i)
			sent[i] = static_cast<uint8_t>(i * 31 + size);
		std::vector<uint8_t> back;
		const bool ok = open && socket.sendBinary(sent.data(), sent.size()) && socket.receive(back) && back == sent;
		check(ok, "a message of " + std::to_string(size) + " bytes there and back");
	}
	socket.close();
	std::vector<uint8_t> none;
	check(!socket.receive(none), "nothing after the close");
	shell::WebSocket nowhere;
	check(!nowhere.connect("ws://127.0.0.1:9/", 2000, error), "a WebSocket to no server", error);
	std::fflush(stdout);
	return failures;
}
