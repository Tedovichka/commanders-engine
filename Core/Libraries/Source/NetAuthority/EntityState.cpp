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

#include "EntityState.h"

#include <cmath>
#include <cstring>

namespace NetAuthority
{

namespace
{

const float TWO_PI = FULL_TURN_RADIANS;

// Angles wrap around, so the shortest signed distance is sent.
int64_t angleDelta(uint16_t from, uint16_t to)
{
	return static_cast<int16_t>(static_cast<uint16_t>(to - from));
}

bool readU8Field(ByteReader& reader, uint8_t baseline, uint8_t& out)
{
	int64_t delta;
	if (!reader.readVarS64(delta))
		return false;
	const int64_t value = static_cast<int64_t>(baseline) + delta;
	if (value < 0 || value > UINT8_MAX)
		return false;
	out = static_cast<uint8_t>(value);
	return true;
}

bool readS32Field(ByteReader& reader, int32_t baseline, int32_t& out)
{
	int64_t delta;
	if (!reader.readVarS64(delta))
		return false;
	const int64_t value = static_cast<int64_t>(baseline) + delta;
	if (value < INT32_MIN || value > INT32_MAX)
		return false;
	out = static_cast<int32_t>(value);
	return true;
}

bool readAngleField(ByteReader& reader, uint16_t baseline, uint16_t& out)
{
	int64_t delta;
	if (!reader.readVarS64(delta) || delta < INT16_MIN || delta > INT16_MAX)
		return false;
	out = static_cast<uint16_t>(baseline + static_cast<uint16_t>(delta));
	return true;
}

} // namespace

uint64_t hashView(const EntityMap& view)
{
	// FNV-1a over the little endian bytes of each value.
	uint64_t hash = 14695981039346656037ull;
	const auto mix = [&hash](uint64_t value, int bytes)
	{
		for (int i = 0; i < bytes; ++i)
		{
			hash ^= (value >> (8 * i)) & 0xFF;
			hash *= 1099511628211ull;
		}
	};
	for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
	{
		const EntityState& s = it->second;
		mix(it->first, 4);
		mix(s.templateId, 4);
		mix(s.owner, 1);
		mix(static_cast<uint32_t>(s.x), 4);
		mix(static_cast<uint32_t>(s.y), 4);
		mix(static_cast<uint32_t>(s.z), 4);
		mix(s.orientation, 2);
		mix(s.turretAngle, 2);
		mix(s.health, 1);
		mix(s.veterancy, 1);
		mix(s.modelCondition[0], 8);
		mix(s.modelCondition[1], 8);
		mix(s.publicStatus, 4);
		mix(s.construction, 1);
		mix(s.container, 4);
		mix(s.turretPitch, 2);
		mix(s.pitch, 2);
		mix(s.roll, 2);
		mix(s.shot, 2);
		mix(s.supply, 4);
		mix(s.visionSpiedBy, 8);
		mix(s.shroudRange, 2);
		mix(s.look, 2);
		mix(static_cast<uint32_t>(s.velocityX), 4);
		mix(static_cast<uint32_t>(s.velocityY), 4);
		mix(static_cast<uint32_t>(s.velocityZ), 4);
		mix(static_cast<uint32_t>(s.orientationRate), 4);
		mix(static_cast<uint32_t>(s.turretRate), 4);
		mix(s.motionFrame, 4);
	}
	return hash;
}

EntityState stateAt(const EntityState& state, uint32_t frame)
{
	EntityState out = state;
	out.x = motionAt(state.x, state.velocityX, state.motionFrame, frame);
	out.y = motionAt(state.y, state.velocityY, state.motionFrame, frame);
	out.z = motionAt(state.z, state.velocityZ, state.motionFrame, frame);
	out.orientation = angleAt(state.orientation, state.orientationRate, state.motionFrame, frame);
	out.turretAngle = angleAt(state.turretAngle, state.turretRate, state.motionFrame, frame);
	out.motionFrame = frame;
	return out;
}

EntityState shiftTrack(const EntityState& state, int32_t frames)
{
	if (frames == 0 || (state.velocityX == 0 && state.velocityY == 0 && state.velocityZ == 0 && state.orientationRate == 0
		&& state.turretRate == 0))
		return state;
	EntityState out = state;
	out.motionFrame = static_cast<uint32_t>(static_cast<int64_t>(state.motionFrame) + frames);
	return out;
}

EntityState standingAt(const EntityState& state, uint32_t frame)
{
	if (state.velocityX == 0 && state.velocityY == 0 && state.velocityZ == 0 && state.orientationRate == 0 && state.turretRate == 0)
		return state;
	EntityState out = stateAt(state, frame);
	out.velocityX = 0;
	out.velocityY = 0;
	out.velocityZ = 0;
	out.orientationRate = 0;
	out.turretRate = 0;
	return out;
}

float dequantizeAngle(uint16_t quantized)
{
	return static_cast<float>(quantized) * (TWO_PI / 65536.0f);
}

uint32_t getChangedFields(const EntityState& baseline, const EntityState& state)
{
	uint32_t fields = 0;
	if (baseline.templateId != state.templateId)
		fields |= ENTITY_FIELD_TEMPLATE;
	if (baseline.owner != state.owner)
		fields |= ENTITY_FIELD_OWNER;
	if (baseline.x != state.x || baseline.y != state.y || baseline.z != state.z)
		fields |= ENTITY_FIELD_POSITION;
	if (baseline.orientation != state.orientation)
		fields |= ENTITY_FIELD_ORIENTATION;
	if (baseline.turretAngle != state.turretAngle)
		fields |= ENTITY_FIELD_TURRET;
	if (baseline.health != state.health)
		fields |= ENTITY_FIELD_HEALTH;
	if (baseline.veterancy != state.veterancy)
		fields |= ENTITY_FIELD_VETERANCY;
	if (baseline.modelCondition[0] != state.modelCondition[0] || baseline.modelCondition[1] != state.modelCondition[1])
		fields |= ENTITY_FIELD_MODEL_CONDITION;
	if (baseline.publicStatus != state.publicStatus)
		fields |= ENTITY_FIELD_STATUS;
	if (baseline.construction != state.construction)
		fields |= ENTITY_FIELD_CONSTRUCTION;
	if (baseline.container != state.container)
		fields |= ENTITY_FIELD_CONTAINER;
	if (baseline.turretPitch != state.turretPitch)
		fields |= ENTITY_FIELD_TURRET_PITCH;
	if (baseline.pitch != state.pitch || baseline.roll != state.roll)
		fields |= ENTITY_FIELD_TILT;
	if (baseline.shot != state.shot)
		fields |= ENTITY_FIELD_SHOT;
	if (baseline.supply != state.supply)
		fields |= ENTITY_FIELD_SUPPLY;
	if (baseline.visionSpiedBy != state.visionSpiedBy)
		fields |= ENTITY_FIELD_VISION_SPIED;
	if (baseline.shroudRange != state.shroudRange)
		fields |= ENTITY_FIELD_SHROUD_RANGE;
	if (baseline.look != state.look)
		fields |= ENTITY_FIELD_LOOK;
	if (baseline.motionFrame != state.motionFrame || baseline.velocityX != state.velocityX || baseline.velocityY != state.velocityY
		|| baseline.velocityZ != state.velocityZ || baseline.orientationRate != state.orientationRate || baseline.turretRate != state.turretRate)
		fields |= ENTITY_FIELD_MOTION;
	return fields;
}

void writeEntityDelta(ByteWriter& writer, const EntityState& baseline, const EntityState& state)
{
	const uint32_t fields = getChangedFields(baseline, state);
	writer.writeVarU64(fields);

	// A new track comes first: its position and angles go as the step from where the old track would be.
	const EntityState reference = (fields & ENTITY_FIELD_MOTION) != 0 ? stateAt(baseline, state.motionFrame) : baseline;
	if (fields & ENTITY_FIELD_MOTION)
	{
		writer.writeVarS64(static_cast<int64_t>(state.motionFrame) - baseline.motionFrame);
		writer.writeVarS64(static_cast<int64_t>(state.velocityX) - baseline.velocityX);
		writer.writeVarS64(static_cast<int64_t>(state.velocityY) - baseline.velocityY);
		writer.writeVarS64(static_cast<int64_t>(state.velocityZ) - baseline.velocityZ);
		writer.writeVarS64(static_cast<int64_t>(state.orientationRate) - baseline.orientationRate);
		writer.writeVarS64(static_cast<int64_t>(state.turretRate) - baseline.turretRate);
	}
	if (fields & ENTITY_FIELD_TEMPLATE)
		writer.writeVarU64(state.templateId);
	if (fields & ENTITY_FIELD_OWNER)
		writer.writeVarS64(static_cast<int64_t>(state.owner) - baseline.owner);
	if (fields & ENTITY_FIELD_POSITION)
	{
		writer.writeVarS64(static_cast<int64_t>(state.x) - reference.x);
		writer.writeVarS64(static_cast<int64_t>(state.y) - reference.y);
		writer.writeVarS64(static_cast<int64_t>(state.z) - reference.z);
	}
	if (fields & ENTITY_FIELD_ORIENTATION)
		writer.writeVarS64(angleDelta(reference.orientation, state.orientation));
	if (fields & ENTITY_FIELD_TURRET)
		writer.writeVarS64(angleDelta(reference.turretAngle, state.turretAngle));
	if (fields & ENTITY_FIELD_HEALTH)
		writer.writeVarS64(static_cast<int64_t>(state.health) - baseline.health);
	if (fields & ENTITY_FIELD_VETERANCY)
		writer.writeVarS64(static_cast<int64_t>(state.veterancy) - baseline.veterancy);
	if (fields & ENTITY_FIELD_MODEL_CONDITION)
	{
		// Only a few flags change at a time, and the XOR keeps them in their positions.
		writer.writeVarU64(baseline.modelCondition[0] ^ state.modelCondition[0]);
		writer.writeVarU64(baseline.modelCondition[1] ^ state.modelCondition[1]);
	}
	if (fields & ENTITY_FIELD_STATUS)
		writer.writeVarU64(baseline.publicStatus ^ state.publicStatus);
	if (fields & ENTITY_FIELD_CONSTRUCTION)
		writer.writeVarS64(static_cast<int64_t>(state.construction) - baseline.construction);
	if (fields & ENTITY_FIELD_CONTAINER)
		writer.writeVarU64(state.container);
	if (fields & ENTITY_FIELD_TURRET_PITCH)
		writer.writeVarS64(angleDelta(baseline.turretPitch, state.turretPitch));
	if (fields & ENTITY_FIELD_TILT)
	{
		writer.writeVarS64(angleDelta(baseline.pitch, state.pitch));
		writer.writeVarS64(angleDelta(baseline.roll, state.roll));
	}
	if (fields & ENTITY_FIELD_SHOT)
		writer.writeVarU64(state.shot);
	// A dock gives one box at a time.
	if (fields & ENTITY_FIELD_SUPPLY)
		writer.writeVarS64(static_cast<int64_t>(state.supply) - static_cast<int64_t>(baseline.supply));
	if (fields & ENTITY_FIELD_VISION_SPIED)
		writer.writeVarU64(state.visionSpiedBy);
	if (fields & ENTITY_FIELD_SHROUD_RANGE)
		writer.writeVarU64(state.shroudRange);
	if (fields & ENTITY_FIELD_LOOK)
		writer.writeVarU64(state.look);
}

bool skipEntityDelta(ByteReader& reader)
{
	uint64_t fields;
	if (!reader.readVarU64(fields) || (fields & ~static_cast<uint64_t>(ENTITY_FIELD_ALL)) != 0)
		return false;
	// Every value is a variable length integer: so many of them for each field.
	static const struct { uint32_t field; int values; } layout[] = {
		{ ENTITY_FIELD_MOTION, 6 }, { ENTITY_FIELD_TEMPLATE, 1 }, { ENTITY_FIELD_OWNER, 1 }, { ENTITY_FIELD_POSITION, 3 },
		{ ENTITY_FIELD_ORIENTATION, 1 }, { ENTITY_FIELD_TURRET, 1 }, { ENTITY_FIELD_HEALTH, 1 }, { ENTITY_FIELD_VETERANCY, 1 },
		{ ENTITY_FIELD_MODEL_CONDITION, 2 }, { ENTITY_FIELD_STATUS, 1 }, { ENTITY_FIELD_CONSTRUCTION, 1 }, { ENTITY_FIELD_CONTAINER, 1 },
		{ ENTITY_FIELD_TURRET_PITCH, 1 }, { ENTITY_FIELD_TILT, 2 }, { ENTITY_FIELD_SHOT, 1 }, { ENTITY_FIELD_SUPPLY, 1 },
		{ ENTITY_FIELD_VISION_SPIED, 1 }, { ENTITY_FIELD_SHROUD_RANGE, 1 }, { ENTITY_FIELD_LOOK, 1 } };
	for (size_t i = 0; i < sizeof(layout) / sizeof(layout[0]); ++i)
	{
		if ((fields & layout[i].field) == 0)
			continue;
		for (int v = 0; v < layout[i].values; ++v)
		{
			uint64_t value;
			if (!reader.readVarU64(value))
				return false;
		}
	}
	return true;
}

bool readEntityDelta(ByteReader& reader, const EntityState& baseline, EntityState& out)
{
	uint64_t fields;
	if (!reader.readVarU64(fields) || (fields & ~static_cast<uint64_t>(ENTITY_FIELD_ALL)) != 0)
		return false;

	EntityState state = baseline;

	if (fields & ENTITY_FIELD_MOTION)
	{
		int64_t frame;
		if (!reader.readVarS64(frame) || !readS32Field(reader, baseline.velocityX, state.velocityX)
			|| !readS32Field(reader, baseline.velocityY, state.velocityY) || !readS32Field(reader, baseline.velocityZ, state.velocityZ)
			|| !readS32Field(reader, baseline.orientationRate, state.orientationRate) || !readS32Field(reader, baseline.turretRate, state.turretRate))
			return false;
		frame += baseline.motionFrame;
		if (frame < 0 || frame > UINT32_MAX)
			return false;
		state.motionFrame = static_cast<uint32_t>(frame);
	}
	const EntityState reference = (fields & ENTITY_FIELD_MOTION) != 0 ? stateAt(baseline, state.motionFrame) : baseline;
	if (fields & ENTITY_FIELD_TEMPLATE)
	{
		if (!reader.readVarU32(state.templateId))
			return false;
	}
	if (fields & ENTITY_FIELD_OWNER)
	{
		if (!readU8Field(reader, baseline.owner, state.owner))
			return false;
	}
	if (fields & ENTITY_FIELD_POSITION)
	{
		if (!readS32Field(reader, reference.x, state.x)
			|| !readS32Field(reader, reference.y, state.y)
			|| !readS32Field(reader, reference.z, state.z))
			return false;
	}
	if (fields & ENTITY_FIELD_ORIENTATION)
	{
		if (!readAngleField(reader, reference.orientation, state.orientation))
			return false;
	}
	if (fields & ENTITY_FIELD_TURRET)
	{
		if (!readAngleField(reader, reference.turretAngle, state.turretAngle))
			return false;
	}
	if (fields & ENTITY_FIELD_HEALTH)
	{
		if (!readU8Field(reader, baseline.health, state.health))
			return false;
	}
	if (fields & ENTITY_FIELD_VETERANCY)
	{
		if (!readU8Field(reader, baseline.veterancy, state.veterancy))
			return false;
	}
	if (fields & ENTITY_FIELD_MODEL_CONDITION)
	{
		uint64_t low;
		uint64_t high;
		if (!reader.readVarU64(low) || !reader.readVarU64(high))
			return false;
		state.modelCondition[0] = baseline.modelCondition[0] ^ low;
		state.modelCondition[1] = baseline.modelCondition[1] ^ high;
	}
	if (fields & ENTITY_FIELD_STATUS)
	{
		uint64_t status;
		if (!reader.readVarU64(status) || status > UINT32_MAX)
			return false;
		state.publicStatus = baseline.publicStatus ^ static_cast<uint32_t>(status);
	}
	if (fields & ENTITY_FIELD_CONSTRUCTION)
	{
		if (!readU8Field(reader, baseline.construction, state.construction))
			return false;
	}
	if (fields & ENTITY_FIELD_CONTAINER)
	{
		if (!reader.readVarU32(state.container))
			return false;
	}
	if (fields & ENTITY_FIELD_TURRET_PITCH)
	{
		if (!readAngleField(reader, baseline.turretPitch, state.turretPitch))
			return false;
	}
	if (fields & ENTITY_FIELD_TILT)
	{
		if (!readAngleField(reader, baseline.pitch, state.pitch) || !readAngleField(reader, baseline.roll, state.roll))
			return false;
	}
	if (fields & ENTITY_FIELD_SHOT)
	{
		uint64_t shot;
		if (!reader.readVarU64(shot) || shot > 0xFFFF)
			return false;
		state.shot = static_cast<uint16_t>(shot);
	}
	if (fields & ENTITY_FIELD_SUPPLY)
	{
		int64_t delta;
		if (!reader.readVarS64(delta))
			return false;
		const int64_t supply = static_cast<int64_t>(baseline.supply) + delta;
		if (supply < 0 || supply > UINT32_MAX)
			return false;
		state.supply = static_cast<uint32_t>(supply);
	}
	if (fields & ENTITY_FIELD_VISION_SPIED)
	{
		if (!reader.readVarU64(state.visionSpiedBy))
			return false;
	}
	if (fields & ENTITY_FIELD_SHROUD_RANGE)
	{
		uint64_t range;
		if (!reader.readVarU64(range) || range > UINT16_MAX)
			return false;
		state.shroudRange = static_cast<uint16_t>(range);
	}
	if (fields & ENTITY_FIELD_LOOK)
	{
		uint64_t look;
		if (!reader.readVarU64(look) || look > UINT16_MAX)
			return false;
		state.look = static_cast<uint16_t>(look);
	}

	out = state;
	return true;
}

} // namespace NetAuthority
