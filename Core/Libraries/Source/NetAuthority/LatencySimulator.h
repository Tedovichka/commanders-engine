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


// A test aid: holds datagrams back as if each client were far away. Every new address gets a
// round trip time between the minimum and the maximum, so the clients differ like real ones.
// Each direction waits half of it. The server sends through it and hands it what it receives.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "NetAddress.h"

namespace NetAuthority
{

class LatencySimulator : public DatagramSink
{
public:
	typedef std::function<void(const NetAddress& from, const uint8_t* data, size_t size)> Receiver;

	LatencySimulator(DatagramSink& inner, uint32_t minRoundTripMs, uint32_t maxRoundTripMs, uint64_t seed);

	bool isEnabled() const { return m_maxRoundTripMs > 0; }

	/// The current time in milliseconds of a steady clock. Call before sending and receiving.
	void setTime(uint64_t nowMs) { m_nowMs = nowMs; }

	virtual void sendDatagram(const NetAddress& to, const uint8_t* data, size_t size) override;
	/// Off, it hands each datagram straight to the inner sink; on, it keeps them in a queue of its own.
	virtual bool canSendFromThreads() const override { return !isEnabled() && m_inner.canSendFromThreads(); }

	/// A datagram that arrived from the network. It reaches the receiver in update(), later.
	void receive(const NetAddress& from, const uint8_t* data, size_t size);

	/// Sends and delivers everything that is due.
	void update(const Receiver& receiver);

	/// The round trip time of an address, chosen when the address is first seen.
	uint32_t getRoundTripMs(const NetAddress& address);

	/// Addresses seen for the first time since the last call, with their round trip times.
	std::vector<std::pair<NetAddress, uint32_t> > takeNewAddresses();

private:
	struct Datagram
	{
		NetAddress address;
		std::vector<uint8_t> data;
	};

	DatagramSink& m_inner;
	uint32_t m_minRoundTripMs;
	uint32_t m_maxRoundTripMs;
	uint64_t m_random;
	uint64_t m_nowMs;
	std::map<NetAddress, uint32_t> m_roundTrip;
	std::vector<std::pair<NetAddress, uint32_t> > m_newAddresses;
	std::multimap<uint64_t, Datagram> m_outgoing;
	std::multimap<uint64_t, Datagram> m_incoming;
};

/// Milliseconds of a steady clock, for setTime().
uint64_t steadyMilliseconds();

/// Microseconds of the same clock, to measure how long a frame takes.
uint64_t steadyMicroseconds();

} // namespace NetAuthority
