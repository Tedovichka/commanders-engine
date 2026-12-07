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

#include "Protocol.h"

#include <cstring>

namespace NetAuthority
{

namespace
{

int getIntegerCount(CommandArgumentType type)
{
	switch (type)
	{
		case COMMAND_ARG_INTEGER:
		case COMMAND_ARG_BOOLEAN:
		case COMMAND_ARG_OBJECTID:
		case COMMAND_ARG_DRAWABLEID:
		case COMMAND_ARG_TEAMID:
		case COMMAND_ARG_TIMESTAMP:
		case COMMAND_ARG_WIDECHAR:
			return 1;
		case COMMAND_ARG_PIXEL:
			return 2;
		case COMMAND_ARG_PIXELREGION:
			return 4;
		default:
			return 0;
	}
}

int getRealCount(CommandArgumentType type)
{
	switch (type)
	{
		case COMMAND_ARG_REAL:
			return 1;
		case COMMAND_ARG_LOCATION:
			return 3;
		default:
			return 0;
	}
}

// Compares floats by bit pattern, the way they travel over the network.
bool sameBits(float a, float b)
{
	return std::memcmp(&a, &b, sizeof(float)) == 0;
}

} // namespace

bool CommandArgument::operator==(const CommandArgument& other) const
{
	if (type != other.type)
		return false;
	for (int i = 0; i < getIntegerCount(type); ++i)
	{
		if (integer[i] != other.integer[i])
			return false;
	}
	for (int i = 0; i < getRealCount(type); ++i)
	{
		if (!sameBits(real[i], other.real[i]))
			return false;
	}
	return true;
}

bool CommandMessage::operator==(const CommandMessage& other) const
{
	return type == other.type && arguments == other.arguments;
}

void writeCommand(ByteWriter& writer, const CommandMessage& command)
{
	writer.writeVarU64(command.type);
	writer.writeVarU64(command.arguments.size());
	for (size_t i = 0; i < command.arguments.size(); ++i)
	{
		const CommandArgument& argument = command.arguments[i];
		writer.writeU8(static_cast<uint8_t>(argument.type));
		for (int j = 0; j < getIntegerCount(argument.type); ++j)
			writer.writeVarS64(argument.integer[j]);
		for (int j = 0; j < getRealCount(argument.type); ++j)
			writer.writeF32(argument.real[j]);
	}
}

bool readCommand(ByteReader& reader, CommandMessage& out)
{
	CommandMessage command;
	uint64_t count;
	// TheSuperHackers @bugfix tedovichka 05/11/2026 A command of more arguments than MAX_ARGUMENTS_PER_COMMAND is read
	// whole, so that the server can refuse it and go on (GameServer::handleCommands). Every argument takes two bytes at
	// least: a count beyond them is malformed, and allocates nothing.
	if (!reader.readVarU32(command.type) || !reader.readVarU64(count) || count > reader.getRemaining() / 2)
		return false;

	command.arguments.resize(static_cast<size_t>(count));
	for (size_t i = 0; i < command.arguments.size(); ++i)
	{
		CommandArgument& argument = command.arguments[i];
		uint8_t type;
		if (!reader.readU8(type) || type >= COMMAND_ARG_TYPE_COUNT)
			return false;
		argument.type = static_cast<CommandArgumentType>(type);
		for (int j = 0; j < getIntegerCount(argument.type); ++j)
		{
			int64_t value;
			if (!reader.readVarS64(value) || value < INT32_MIN || value > INT32_MAX)
				return false;
			argument.integer[j] = static_cast<int32_t>(value);
		}
		for (int j = 0; j < getRealCount(argument.type); ++j)
		{
			if (!reader.readF32(argument.real[j]))
				return false;
		}
	}

	out.type = command.type;
	out.arguments.swap(command.arguments);
	return true;
}

void writePacketHeader(ByteWriter& writer, PacketType type, uint64_t sessionToken)
{
	writePacketHeaderOfVersion(writer, PROTOCOL_VERSION, type, sessionToken);
}

void writePacketHeaderOfVersion(ByteWriter& writer, uint8_t version, PacketType type, uint64_t sessionToken)
{
	writer.writeU8(PROTOCOL_MAGIC_0);
	writer.writeU8(PROTOCOL_MAGIC_1);
	writer.writeU8(version);
	writer.writeU8(static_cast<uint8_t>(type));
	writer.writeVarU64(sessionToken);
}

bool peekPacketVersion(const uint8_t* data, size_t size, uint8_t& version, uint8_t& type)
{
	if (size < 4 || data[0] != PROTOCOL_MAGIC_0 || data[1] != PROTOCOL_MAGIC_1)
		return false;
	version = data[2];
	type = data[3];
	return true;
}

uint32_t SyncReport::getDifferenceCount() const
{
	uint32_t total = 0;
	for (size_t i = 0; i < SYNC_KIND_COUNT; ++i)
		total += counts[i];
	return total;
}

void writeSyncReport(ByteWriter& writer, const SyncReport& report)
{
	writer.writeVarU64(report.snapshotSequence);
	writer.writeVarU64(report.viewHash);
	writer.writeVarU64(report.viewSize);
	writer.writeU8(report.viewComplete ? 1 : 0);
	for (size_t i = 0; i < SYNC_KIND_COUNT; ++i)
		writer.writeVarU64(report.counts[i]);
	const size_t examples = report.examples.size() < MAX_SYNC_EXAMPLES ? report.examples.size() : MAX_SYNC_EXAMPLES;
	writer.writeVarU64(examples);
	for (size_t i = 0; i < examples; ++i)
	{
		const SyncDifference& d = report.examples[i];
		writer.writeVarU64(d.id);
		writer.writeU8(static_cast<uint8_t>(d.kind));
		writer.writeVarU64(d.templateId);
		writer.writeU8(d.owner);
		writer.writeVarS64(d.x);
		writer.writeVarS64(d.y);
		writer.writeU8(d.health);
	}
}

bool readSyncReport(ByteReader& reader, SyncReport& out)
{
	uint8_t complete;
	if (!reader.readVarU32(out.snapshotSequence) || !reader.readVarU64(out.viewHash) || !reader.readVarU32(out.viewSize)
		|| !reader.readU8(complete) || complete > 1)
		return false;
	out.viewComplete = complete != 0;
	for (size_t i = 0; i < SYNC_KIND_COUNT; ++i)
	{
		if (!reader.readVarU32(out.counts[i]))
			return false;
	}
	uint32_t examples;
	if (!reader.readVarU32(examples) || examples > MAX_SYNC_EXAMPLES)
		return false;
	out.examples.clear();
	for (uint32_t i = 0; i < examples; ++i)
	{
		SyncDifference d;
		uint8_t kind;
		int64_t x;
		int64_t y;
		if (!reader.readVarU32(d.id) || !reader.readU8(kind) || kind >= SYNC_KIND_COUNT || !reader.readVarU32(d.templateId)
			|| !reader.readU8(d.owner) || !reader.readVarS64(x) || !reader.readVarS64(y) || !reader.readU8(d.health))
			return false;
		if (x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX)
			return false;
		d.kind = static_cast<SyncDifferenceKind>(kind);
		d.x = static_cast<int32_t>(x);
		d.y = static_cast<int32_t>(y);
		out.examples.push_back(d);
	}
	return reader.isAtEnd();
}

bool readPacketHeader(ByteReader& reader, PacketHeader& out)
{
	uint8_t magic0;
	uint8_t magic1;
	uint8_t version;
	uint8_t type;
	if (!reader.readU8(magic0) || !reader.readU8(magic1) || !reader.readU8(version) || !reader.readU8(type))
		return false;
	if (magic0 != PROTOCOL_MAGIC_0 || magic1 != PROTOCOL_MAGIC_1 || version != PROTOCOL_VERSION)
		return false;
	if (type < PACKET_CLIENT_HELLO || type > PACKET_CLIENT_SYNC_REPORT)
		return false;
	uint64_t token;
	if (!reader.readVarU64(token))
		return false;
	out.type = static_cast<PacketType>(type);
	out.sessionToken = token;
	return true;
}

} // namespace NetAuthority
