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


#include "LatencySimulator.h"

#include <chrono>

namespace NetAuthority
{

LatencySimulator::LatencySimulator(DatagramSink& inner, uint32_t minRoundTripMs, uint32_t maxRoundTripMs, uint64_t seed)
	: m_inner(inner)
	, m_minRoundTripMs(minRoundTripMs < maxRoundTripMs ? minRoundTripMs : maxRoundTripMs)
	, m_maxRoundTripMs(maxRoundTripMs)
	, m_random(seed)
	, m_nowMs(0)
{
}

uint32_t LatencySimulator::getRoundTripMs(const NetAddress& address)
{
	std::map<NetAddress, uint32_t>::const_iterator it = m_roundTrip.find(address);
	if (it != m_roundTrip.end())
		return it->second;
	// SplitMix64: enough for spreading test latencies.
	uint64_t z = (m_random += 0x9E3779B97F4A7C15ull);
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
	z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
	z ^= z >> 31;
	const uint32_t span = m_maxRoundTripMs - m_minRoundTripMs;
	const uint32_t roundTrip = m_minRoundTripMs + (span == 0 ? 0u : static_cast<uint32_t>(z % (static_cast<uint64_t>(span) + 1)));
	m_roundTrip[address] = roundTrip;
	m_newAddresses.push_back(std::make_pair(address, roundTrip));
	return roundTrip;
}

std::vector<std::pair<NetAddress, uint32_t> > LatencySimulator::takeNewAddresses()
{
	std::vector<std::pair<NetAddress, uint32_t> > addresses;
	addresses.swap(m_newAddresses);
	return addresses;
}

void LatencySimulator::sendDatagram(const NetAddress& to, const uint8_t* data, size_t size)
{
	if (!isEnabled())
	{
		m_inner.sendDatagram(to, data, size);
		return;
	}
	Datagram datagram;
	datagram.address = to;
	datagram.data.assign(data, data + size);
	m_outgoing.insert(std::make_pair(m_nowMs + getRoundTripMs(to) / 2, datagram));
}

void LatencySimulator::receive(const NetAddress& from, const uint8_t* data, size_t size)
{
	Datagram datagram;
	datagram.address = from;
	datagram.data.assign(data, data + size);
	// Off, the simulator keeps nothing of the senders: any number of them costs no memory.
	const uint32_t roundTrip = isEnabled() ? getRoundTripMs(from) : 0u;
	m_incoming.insert(std::make_pair(m_nowMs + (roundTrip - roundTrip / 2), datagram));
}

void LatencySimulator::update(const Receiver& receiver)
{
	while (!m_outgoing.empty() && m_outgoing.begin()->first <= m_nowMs)
	{
		const Datagram& datagram = m_outgoing.begin()->second;
		m_inner.sendDatagram(datagram.address, datagram.data.data(), datagram.data.size());
		m_outgoing.erase(m_outgoing.begin());
	}
	while (!m_incoming.empty() && m_incoming.begin()->first <= m_nowMs)
	{
		// Taken out first: the receiver may send, which touches only the outgoing queue.
		Datagram datagram = m_incoming.begin()->second;
		m_incoming.erase(m_incoming.begin());
		receiver(datagram.address, datagram.data.data(), datagram.data.size());
	}
}

uint64_t steadyMicroseconds()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
}

uint64_t steadyMilliseconds()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
}

} // namespace NetAuthority
