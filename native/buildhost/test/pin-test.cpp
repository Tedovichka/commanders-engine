// The pin of the direct way (WebSocket::connect of PlatformWin.cpp or PlatformLinux.cpp), against pin-server.py: without a
// pin a certificate of nobody's is refused as before; a wrong pin is refused before the request goes out; the right pin
// connects and gets the server's message. Then both again: the client may resume the TLS session the right pin opened,
// whose handshake shows no certificate to be asked about. With a third url, of a server whose certificate an authority of
// the system signed: a wrong pin is refused, before and after no pin took it.  pin-test <wss url> <right pin> [wss url]
#include "Platform.h"

#include <cstdio>

int main(int argc, char** argv)
{
	if (argc < 3)
		return 2;
	std::string url = argv[1];
	const std::string right = argv[2];
	int failures = 0;
	auto attempt = [&](const char* name, const std::string& pin, bool shouldOpen) {
		shell::WebSocket socket;
		std::string error;
		const bool open = socket.connect(url, 4000, error, pin);
		std::vector<uint8_t> message;
		const bool got = open && socket.receive(message);
		const std::string text(message.begin(), message.end());
		const bool ok = open == shouldOpen && (!open || text == "pinned-ok");
		failures += ok ? 0 : 1;
		std::printf("%s %s: %s%s%s\n", ok ? "PASS" : "FAIL", name, open ? "open" : "refused", got ? ", got " : "",
			got ? text.c_str() : (open ? "" : (", " + error).c_str()));
		socket.close();
	};
	const std::string wrong(64, '0');
	attempt("no pin", std::string(), false);
	attempt("a wrong pin", wrong, false);
	attempt("the right pin", right, true);
	attempt("a wrong pin, after the right one", wrong, false);
	attempt("the right pin, after the right one", right, true);
	if (argc >= 4)
	{
		url = argv[3];
		attempt("an authority's certificate, a wrong pin", wrong, false);
		attempt("an authority's certificate, no pin", std::string(), true);
		attempt("an authority's certificate, a wrong pin, after no pin", wrong, false);
	}
	std::fflush(stdout);
	return failures;
}
