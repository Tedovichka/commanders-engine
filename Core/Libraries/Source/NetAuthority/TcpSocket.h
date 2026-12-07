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

// A non-blocking IPv4 TCP connection for Winsock and POSIX, for the broadcast to and from the
// relay of the lobby. Nothing waits: the game calls it once per frame.

#pragma once

#include <cstddef>
#include <cstdint>

#include "NetAddress.h"

namespace NetAuthority
{

class TcpSocket
{
public:
	enum Status
	{
		STATUS_CLOSED,
		STATUS_CONNECTING,
		STATUS_CONNECTED,
		STATUS_FAILED      ///< The connection could not be made or broke. close() makes it CLOSED again.
	};

	TcpSocket();
	~TcpSocket();

	/// Starts to connect. poll() tells when it is done.
	bool connect(const NetAddress& to);
	void close();

	/// Finishes a connect that is under way and returns the status.
	Status poll();
	Status getStatus() const { return m_status; }

	/// Sends what the system takes without waiting. Returns the bytes taken, or -1 when the connection broke.
	int send(const uint8_t* data, size_t size);
	/// Returns the bytes received, 0 when nothing waits, or -1 when the other side closed or the connection broke.
	int receive(uint8_t* buffer, size_t capacity);

private:
	TcpSocket(const TcpSocket&);
	TcpSocket& operator=(const TcpSocket&);

	void fail();

	intptr_t m_socket;
	Status m_status;
};

} // namespace NetAuthority
