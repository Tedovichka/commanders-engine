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

// A non-blocking IPv4 UDP socket for Winsock and POSIX. It is separate from the game's own
// UDP class so that the authoritative server can also run without the game engine.

#pragma once

#include <cstddef>
#include <cstdint>

#include "NetAddress.h"

namespace NetAuthority
{

/// The buffers of the sockets of the game, for both directions.
const int SOCKET_BUFFER_BYTES = 4 * 1024 * 1024;

class UdpSocket : public DatagramSink
{
public:
	/// Largest datagram the socket receives. Snapshots of a whole base fit comfortably.
	static const size_t MAX_DATAGRAM_SIZE = 65507;

	UdpSocket();
	virtual ~UdpSocket();

	/// Initializes Winsock once per process. Does nothing on other systems.
	static bool startupNetworking();

	/// Binds to the port on all interfaces, or on the one address given in host byte order, as 127.0.0.1
	/// for a server that only its tunnel reaches; to any free port when port is 0.
	bool open(uint16_t port, uint32_t address = 0);
	void close();
	bool isOpen() const;

	uint16_t getLocalPort() const;

	virtual void sendDatagram(const NetAddress& to, const uint8_t* data, size_t size) override;
	/// A send is one sendto of the socket, which the system serializes.
	virtual bool canSendFromThreads() const override { return true; }

	/// Returns the size of the received datagram, 0 when nothing is waiting, or -1 on an error. Empty
	/// datagrams carry nothing and are skipped, so that a flood of them cannot end the reading early.
	int receiveFrom(NetAddress& from, uint8_t* buffer, size_t capacity);

	/// Parses "a.b.c.d" in host byte order.
	static bool parseIPv4(const char* text, uint32_t& out);

private:
	UdpSocket(const UdpSocket&);
	UdpSocket& operator=(const UdpSocket&);

	intptr_t m_socket;
};

} // namespace NetAuthority
