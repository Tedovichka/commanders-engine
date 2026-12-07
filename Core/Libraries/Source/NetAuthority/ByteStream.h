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

// Byte streams with variable length integers for the authoritative server protocol.
// The reader never reads past the end of its buffer and reports malformed input,
// because the data arrives from the network.

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace NetAuthority
{

inline uint64_t zigzagEncode(int64_t value)
{
	return (static_cast<uint64_t>(value) << 1) ^ static_cast<uint64_t>(value >> 63);
}

inline int64_t zigzagDecode(uint64_t value)
{
	return static_cast<int64_t>(value >> 1) ^ -static_cast<int64_t>(value & 1);
}

class ByteWriter
{
public:
	void writeU8(uint8_t value)
	{
		m_bytes.push_back(value);
	}

	void writeVarU64(uint64_t value)
	{
		while (value >= 0x80)
		{
			m_bytes.push_back(static_cast<uint8_t>(value | 0x80));
			value >>= 7;
		}
		m_bytes.push_back(static_cast<uint8_t>(value));
	}

	void writeVarS64(int64_t value)
	{
		writeVarU64(zigzagEncode(value));
	}

	/// Little endian, independent of the host.
	void writeU32(uint32_t value)
	{
		for (int i = 0; i < 4; ++i)
			m_bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
	}

	/// The bit pattern of the float, so the receiver gets exactly the same value.
	void writeF32(float value)
	{
		uint32_t bits;
		std::memcpy(&bits, &value, sizeof(bits));
		writeU32(bits);
	}

	void writeBytes(const uint8_t* data, size_t size)
	{
		m_bytes.insert(m_bytes.end(), data, data + size);
	}

	const std::vector<uint8_t>& getBytes() const { return m_bytes; }
	std::vector<uint8_t>& getBytes() { return m_bytes; }
	size_t getSize() const { return m_bytes.size(); }

private:
	std::vector<uint8_t> m_bytes;
};

class ByteReader
{
public:
	ByteReader(const uint8_t* data, size_t size)
		: m_data(data)
		, m_size(size)
		, m_pos(0)
	{
	}

	bool readU8(uint8_t& out)
	{
		if (m_pos >= m_size)
			return false;
		out = m_data[m_pos++];
		return true;
	}

	// A 64 bit value needs at most 10 bytes. Longer encodings and bits beyond 64 are malformed.
	bool readVarU64(uint64_t& out)
	{
		uint64_t result = 0;
		for (int shift = 0; shift < 70; shift += 7)
		{
			uint8_t byte;
			if (!readU8(byte))
				return false;
			const uint64_t payload = byte & 0x7F;
			if (shift == 63 && payload > 1)
				return false;
			result |= payload << shift;
			if ((byte & 0x80) == 0)
			{
				out = result;
				return true;
			}
		}
		return false;
	}

	bool readVarS64(int64_t& out)
	{
		uint64_t value;
		if (!readVarU64(value))
			return false;
		out = zigzagDecode(value);
		return true;
	}

	bool readVarU32(uint32_t& out)
	{
		uint64_t value;
		if (!readVarU64(value) || value > UINT32_MAX)
			return false;
		out = static_cast<uint32_t>(value);
		return true;
	}

	bool readU32(uint32_t& out)
	{
		if (m_size - m_pos < 4)
			return false;
		out = 0;
		for (int i = 0; i < 4; ++i)
			out |= static_cast<uint32_t>(m_data[m_pos++]) << (8 * i);
		return true;
	}

	bool readF32(float& out)
	{
		uint32_t bits;
		if (!readU32(bits))
			return false;
		std::memcpy(&out, &bits, sizeof(out));
		return true;
	}

	/// Points into the buffer of the reader instead of copying.
	bool readBytes(size_t size, const uint8_t*& out)
	{
		if (m_size - m_pos < size)
			return false;
		out = m_data + m_pos;
		m_pos += size;
		return true;
	}

	size_t getRemaining() const { return m_size - m_pos; }

	bool isAtEnd() const { return m_pos == m_size; }
	size_t getPosition() const { return m_pos; }

private:
	const uint8_t* m_data;
	size_t m_size;
	size_t m_pos;
};

} // namespace NetAuthority
