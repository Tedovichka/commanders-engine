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

#include "UdpSocket.h"

#include <cstring>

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

NativeSocket native(intptr_t handle)
{
	return static_cast<NativeSocket>(handle);
}

sockaddr_in toSockaddr(const NetAddress& address)
{
	sockaddr_in result;
	std::memset(&result, 0, sizeof(result));
	result.sin_family = AF_INET;
	result.sin_addr.s_addr = htonl(address.ip);
	result.sin_port = htons(address.port);
	return result;
}

bool wouldBlock()
{
#ifdef _WIN32
	const int error = WSAGetLastError();
	// A previous send to a closed port makes Windows report a reset on the next receive. It is not fatal for UDP.
	return error == WSAEWOULDBLOCK || error == WSAECONNRESET;
#else
	return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR;
#endif
}

} // namespace

UdpSocket::UdpSocket()
	: m_socket(INVALID_HANDLE)
{
}

UdpSocket::~UdpSocket()
{
	close();
}

bool UdpSocket::startupNetworking()
{
#ifdef _WIN32
	static bool started = false;
	if (!started)
	{
		WSADATA data;
		if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
			return false;
		started = true;
	}
#endif
	return true;
}

bool UdpSocket::open(uint16_t port, uint32_t address)
{
	close();
	if (!startupNetworking())
		return false;

	const intptr_t handle = static_cast<intptr_t>(::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP));
	if (handle == INVALID_HANDLE)
		return false;
	m_socket = handle;

	// Room for a few hundred milliseconds of a big battle, as the game reads its socket only once a frame and
	// a slow frame is longer: the 64 KB of Windows and the 208 KB of Linux let the datagrams of a hitch go.
	// Linux gives no more than its net.core.rmem_max.
	const int buffer = SOCKET_BUFFER_BYTES;
	::setsockopt(native(m_socket), SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));
	::setsockopt(native(m_socket), SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buffer), sizeof(buffer));

	sockaddr_in local = toSockaddr(NetAddress(address == 0 ? static_cast<uint32_t>(INADDR_ANY) : address, port));
	if (::bind(native(m_socket), reinterpret_cast<const sockaddr*>(&local), sizeof(local)) != 0)
	{
		close();
		return false;
	}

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
	return true;
}

void UdpSocket::close()
{
	if (m_socket == INVALID_HANDLE)
		return;
#ifdef _WIN32
	closesocket(native(m_socket));
#else
	::close(native(m_socket));
#endif
	m_socket = INVALID_HANDLE;
}

bool UdpSocket::isOpen() const
{
	return m_socket != INVALID_HANDLE;
}

uint16_t UdpSocket::getLocalPort() const
{
	if (!isOpen())
		return 0;
	sockaddr_in local;
	SocketLength length = sizeof(local);
	if (getsockname(native(m_socket), reinterpret_cast<sockaddr*>(&local), &length) != 0)
		return 0;
	return ntohs(local.sin_port);
}

void UdpSocket::sendDatagram(const NetAddress& to, const uint8_t* data, size_t size)
{
	if (!isOpen() || size > MAX_DATAGRAM_SIZE)
		return;
	const sockaddr_in target = toSockaddr(to);
	// UDP is lossy anyway. A failed send is treated like a lost datagram.
	::sendto(native(m_socket), reinterpret_cast<const char*>(data), static_cast<SocketDataLength>(size), 0,
		reinterpret_cast<const sockaddr*>(&target), sizeof(target));
}

int UdpSocket::receiveFrom(NetAddress& from, uint8_t* buffer, size_t capacity)
{
	if (!isOpen())
		return -1;
	if (capacity > MAX_DATAGRAM_SIZE)
		capacity = MAX_DATAGRAM_SIZE;

	// An empty datagram would read as "nothing waiting": skip those, a bounded number of them per call.
	for (int empty = 0; empty < 1024; ++empty)
	{
		sockaddr_in source;
		SocketLength length = sizeof(source);
		const int received = static_cast<int>(::recvfrom(native(m_socket), reinterpret_cast<char*>(buffer),
			static_cast<SocketDataLength>(capacity), 0, reinterpret_cast<sockaddr*>(&source), &length));
		if (received < 0)
			return wouldBlock() ? 0 : -1;
		if (received == 0)
			continue;

		from.ip = ntohl(source.sin_addr.s_addr);
		from.port = ntohs(source.sin_port);
		return received;
	}
	return 0;
}

bool UdpSocket::parseIPv4(const char* text, uint32_t& out)
{
	if (text == nullptr)
		return false;
	uint32_t result = 0;
	for (int part = 0; part < 4; ++part)
	{
		if (*text < '0' || *text > '9')
			return false;
		uint32_t value = 0;
		int digits = 0;
		while (*text >= '0' && *text <= '9')
		{
			value = value * 10 + static_cast<uint32_t>(*text - '0');
			if (++digits > 3 || value > 255)
				return false;
			++text;
		}
		result = (result << 8) | value;
		if (part < 3)
		{
			if (*text != '.')
				return false;
			++text;
		}
	}
	if (*text != '\0')
		return false;
	out = result;
	return true;
}

} // namespace NetAuthority
