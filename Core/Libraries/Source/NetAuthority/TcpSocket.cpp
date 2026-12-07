/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "TcpSocket.h"

#include <cstring>

#include "UdpSocket.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef int SocketLength;
typedef SOCKET NativeSocket;
typedef int SocketDataLength;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
typedef socklen_t SocketLength;
typedef int NativeSocket;
typedef size_t SocketDataLength;
#endif

namespace NetAuthority
{

namespace
{

#ifdef _WIN32
const intptr_t INVALID_HANDLE = static_cast<intptr_t>(INVALID_SOCKET);
#else
const intptr_t INVALID_HANDLE = -1;
#endif

#if defined(MSG_NOSIGNAL)
const int SEND_FLAGS = MSG_NOSIGNAL; // A closed connection must not end the process with SIGPIPE.
#else
const int SEND_FLAGS = 0;
#endif

NativeSocket native(intptr_t handle)
{
	return static_cast<NativeSocket>(handle);
}

bool wouldBlock()
{
#ifdef _WIN32
	const int error = WSAGetLastError();
	return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS;
#else
	return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR || errno == EINPROGRESS;
#endif
}

} // namespace

TcpSocket::TcpSocket()
	: m_socket(INVALID_HANDLE)
	, m_status(STATUS_CLOSED)
{
}

TcpSocket::~TcpSocket()
{
	close();
}

bool TcpSocket::connect(const NetAddress& to)
{
	close();
	if (!UdpSocket::startupNetworking())
		return false;
	const intptr_t handle = static_cast<intptr_t>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
	if (handle == INVALID_HANDLE)
		return false;
	m_socket = handle;

#ifdef _WIN32
	u_long nonBlocking = 1;
	if (ioctlsocket(native(m_socket), static_cast<long>(FIONBIO), &nonBlocking) != 0)
#else
	const int flags = fcntl(native(m_socket), F_GETFL, 0);
	if (flags < 0 || fcntl(native(m_socket), F_SETFL, flags | O_NONBLOCK) != 0)
#endif
	{
		close();
		return false;
	}
#if defined(SO_NOSIGPIPE)
	const int noSignal = 1;
	setsockopt(native(m_socket), SOL_SOCKET, SO_NOSIGPIPE, &noSignal, sizeof(noSignal));
#endif
	// A frame goes out as soon as it is written, not when the next one fills the packet.
	const int noDelay = 1;
	setsockopt(native(m_socket), IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay));

	sockaddr_in target;
	std::memset(&target, 0, sizeof(target));
	target.sin_family = AF_INET;
	target.sin_addr.s_addr = htonl(to.ip);
	target.sin_port = htons(to.port);
	if (::connect(native(m_socket), reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == 0)
	{
		m_status = STATUS_CONNECTED;
		return true;
	}
	if (!wouldBlock())
	{
		close();
		return false;
	}
	m_status = STATUS_CONNECTING;
	return true;
}

void TcpSocket::close()
{
	if (m_socket != INVALID_HANDLE)
	{
#ifdef _WIN32
		closesocket(native(m_socket));
#else
		::close(native(m_socket));
#endif
	}
	m_socket = INVALID_HANDLE;
	m_status = STATUS_CLOSED;
}

void TcpSocket::fail()
{
	close();
	m_status = STATUS_FAILED;
}

TcpSocket::Status TcpSocket::poll()
{
	if (m_status != STATUS_CONNECTING)
		return m_status;
	fd_set writable;
	fd_set failed;
	FD_ZERO(&writable);
	FD_ZERO(&failed);
	FD_SET(native(m_socket), &writable);
	FD_SET(native(m_socket), &failed);
	timeval now;
	now.tv_sec = 0;
	now.tv_usec = 0;
	const int ready = ::select(static_cast<int>(native(m_socket)) + 1, nullptr, &writable, &failed, &now);
	if (ready < 0)
	{
		fail();
		return m_status;
	}
	if (ready == 0)
		return m_status;
	int error = 0;
	SocketLength length = sizeof(error);
	if (FD_ISSET(native(m_socket), &failed)
		|| getsockopt(native(m_socket), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) != 0 || error != 0)
	{
		fail();
		return m_status;
	}
	m_status = STATUS_CONNECTED;
	return m_status;
}

int TcpSocket::send(const uint8_t* data, size_t size)
{
	if (m_status != STATUS_CONNECTED)
		return m_status == STATUS_CONNECTING ? 0 : -1;
	if (size == 0)
		return 0;
	const int sent = static_cast<int>(::send(native(m_socket), reinterpret_cast<const char*>(data), static_cast<SocketDataLength>(size), SEND_FLAGS));
	if (sent >= 0)
		return sent;
	if (wouldBlock())
		return 0;
	fail();
	return -1;
}

int TcpSocket::receive(uint8_t* buffer, size_t capacity)
{
	if (m_status != STATUS_CONNECTED)
		return m_status == STATUS_CONNECTING ? 0 : -1;
	const int received = static_cast<int>(::recv(native(m_socket), reinterpret_cast<char*>(buffer), static_cast<SocketDataLength>(capacity), 0));
	if (received > 0)
		return received;
	if (received < 0 && wouldBlock())
		return 0;
	fail();
	return -1;
}

} // namespace NetAuthority
