// The sockets of the shell on Windows and Linux: the loopback TCP of the engine, the UDP of the tunnel.
#pragma once

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <windows.h>
using SocketLength = int;
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
inline int lastSocketError() { return WSAGetLastError(); }
inline void startSockets()
{
	WSADATA data;
	WSAStartup(MAKEWORD(2, 2), &data);
}
/// A receive that comes back after the time, so that its thread sees whether to end.
inline void setReceiveTimeout(SOCKET socket, int ms)
{
	DWORD wait = static_cast<DWORD>(ms);
	setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof(wait));
}
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
using SOCKET = int;
using SocketLength = socklen_t;
// macOS has no flag against the signal of a closed socket: its shell ignores the signal (macos/shell/WindowMac.mm).
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
const SOCKET INVALID_SOCKET = -1;
inline int closesocket(SOCKET socket) { return close(socket); }
inline int lastSocketError() { return errno; }
inline void startSockets() {}
inline void setReceiveTimeout(SOCKET socket, int ms)
{
	timeval wait = { ms / 1000, (ms % 1000) * 1000 };
	setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
}
#endif
