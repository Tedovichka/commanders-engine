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

#pragma once

#include <cstddef>
#include <cstdint>

namespace NetAuthority
{

/// An IPv4 address and port in host byte order.
struct NetAddress
{
	uint32_t ip = 0;
	uint16_t port = 0;

	NetAddress() {}
	NetAddress(uint32_t ipValue, uint16_t portValue) : ip(ipValue), port(portValue) {}

	bool operator==(const NetAddress& other) const { return ip == other.ip && port == other.port; }
	bool operator!=(const NetAddress& other) const { return !(*this == other); }
	bool operator<(const NetAddress& other) const { return ip < other.ip || (ip == other.ip && port < other.port); }
};

inline NetAddress makeAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t port)
{
	return NetAddress((static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) | (static_cast<uint32_t>(c) << 8) | d, port);
}

/// Where the server and the client put their outgoing datagrams. A socket in the game, a fake network in tests.
class DatagramSink
{
public:
	virtual ~DatagramSink() {}
	virtual void sendDatagram(const NetAddress& to, const uint8_t* data, size_t size) = 0;
	/// Whether sendDatagram may be called from several threads at once: the server then sends the snapshot of each
	/// client from the thread that built it.
	virtual bool canSendFromThreads() const { return false; }
};

} // namespace NetAuthority
