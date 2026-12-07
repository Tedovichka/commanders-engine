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

#include "SnapshotCodec.h"

namespace NetAuthority
{

namespace
{

const EntityMap& getEmptyView()
{
	static const EntityMap empty;
	return empty;
}

void writeIdList(ByteWriter& writer, const std::vector<EntityId>& ids)
{
	writer.writeVarU64(ids.size());
	EntityId previous = 0;
	for (size_t i = 0; i < ids.size(); ++i)
	{
		writer.writeVarU64(ids[i] - previous);
		previous = ids[i];
	}
}

// Reads the next id of an ascending list. The first id may be zero, every following id must grow.
bool readNextId(ByteReader& reader, bool isFirst, EntityId& previous, EntityId& out)
{
	uint32_t delta;
	if (!reader.readVarU32(delta))
		return false;
	if (!isFirst && delta == 0)
		return false;
	const uint64_t id = static_cast<uint64_t>(previous) + delta;
	if (id > UINT32_MAX)
		return false;
	out = static_cast<EntityId>(id);
	previous = out;
	return true;
}

// Rejects counts that cannot fit into the remaining bytes, so malformed data cannot make us allocate.
bool readCount(ByteReader& reader, size_t totalSize, uint32_t& out)
{
	if (!reader.readVarU32(out))
		return false;
	return out <= totalSize - reader.getPosition();
}

} // namespace

// ------------------------------------------------------------------------------------------------
void writeCompleteSnapshot(ByteWriter& writer, uint32_t sequence, uint32_t baselineSequence, uint32_t frame,
	const EntityMap& baseline, const EntityMap& view)
{
	// One merge pass over the baseline and the view, which are both in the order of the ids. Created and
	// updated entities go straight into their lists, each id as the step from the one before.
	std::vector<EntityId> removed;
	ByteWriter created;
	ByteWriter updated;
	uint64_t createdCount = 0;
	uint64_t updatedCount = 0;
	EntityId lastCreated = 0;
	EntityId lastUpdated = 0;
	const EntityState defaultState;
	EntityMap::const_iterator oldIt = baseline.begin();
	EntityMap::const_iterator newIt = view.begin();
	while (oldIt != baseline.end() || newIt != view.end())
	{
		if (newIt == view.end() || (oldIt != baseline.end() && oldIt->first < newIt->first))
		{
			removed.push_back(oldIt->first);
			++oldIt;
		}
		else if (oldIt == baseline.end() || newIt->first < oldIt->first)
		{
			created.writeVarU64(newIt->first - lastCreated);
			lastCreated = newIt->first;
			writeEntityDelta(created, defaultState, newIt->second);
			++createdCount;
			++newIt;
		}
		else
		{
			if (oldIt->second != newIt->second)
			{
				updated.writeVarU64(newIt->first - lastUpdated);
				lastUpdated = newIt->first;
				writeEntityDelta(updated, oldIt->second, newIt->second);
				++updatedCount;
			}
			++oldIt;
			++newIt;
		}
	}

	writer.writeVarU64(sequence);
	writer.writeVarU64(baselineSequence);
	writer.writeVarU64(frame);
	writer.writeVarU64(SNAPSHOT_COMPLETE);
	writeIdList(writer, removed);
	writer.writeVarU64(createdCount);
	writer.writeBytes(created.getBytes().data(), created.getSize());
	writer.writeVarU64(updatedCount);
	writer.writeBytes(updated.getBytes().data(), updated.getSize());
}

// ------------------------------------------------------------------------------------------------
SnapshotReceiver::SnapshotReceiver(size_t historySize)
	: m_historySize(historySize > 0 ? historySize : 1)
	, m_latestSequence(0)
	, m_latestFrame(0)
	, m_latestComplete(false)
{
}

const EntityMap* SnapshotReceiver::findReceived(uint32_t sequence) const
{
	for (std::deque<ReceivedSnapshot>::const_iterator it = m_history.begin(); it != m_history.end(); ++it)
	{
		if (it->sequence == sequence)
			return &it->view;
	}
	return nullptr;
}

const EntityMap& SnapshotReceiver::getView() const
{
	if (m_history.empty())
		return getEmptyView();
	return m_history.back().view;
}

SnapshotReceiver::Result SnapshotReceiver::receive(const uint8_t* data, size_t size)
{
	ByteReader reader(data, size);

	uint32_t sequence;
	uint32_t baselineSequence;
	uint32_t frame;
	uint32_t flags;
	if (!reader.readVarU32(sequence) || !reader.readVarU32(baselineSequence) || !reader.readVarU32(frame) || !reader.readVarU32(flags))
		return RESULT_MALFORMED;
	if ((flags & ~SNAPSHOT_COMPLETE) != 0)
		return RESULT_MALFORMED;
	if (sequence == 0 || baselineSequence >= sequence)
		return RESULT_MALFORMED;
	if (sequence <= m_latestSequence)
		return RESULT_STALE;

	const EntityMap* baseline = &getEmptyView();
	if (baselineSequence != 0)
	{
		baseline = findReceived(baselineSequence);
		if (baseline == nullptr)
			return RESULT_MISSING_BASELINE;
	}

	// The lists come first, in the order of the ids; one walk over the baseline then builds the view.
	std::vector<EntityId> created;
	std::vector<EntityId> updated;
	std::vector<EntityId> removed;
	std::vector<EntityMap::value_type> createdStates;
	std::vector<EntityMap::value_type> updatedStates;

	uint32_t count;
	EntityId previous = 0;

	if (!readCount(reader, size, count))
		return RESULT_MALFORMED;
	for (uint32_t i = 0; i < count; ++i)
	{
		EntityId id;
		if (!readNextId(reader, i == 0, previous, id))
			return RESULT_MALFORMED;
		if (baseline->find(id) == baseline->end())
			return RESULT_MALFORMED;
		removed.push_back(id);
	}

	const EntityState defaultState;
	previous = 0;
	if (!readCount(reader, size, count))
		return RESULT_MALFORMED;
	for (uint32_t i = 0; i < count; ++i)
	{
		EntityId id;
		EntityState state;
		if (!readNextId(reader, i == 0, previous, id) || !readEntityDelta(reader, defaultState, state))
			return RESULT_MALFORMED;
		createdStates.push_back(EntityMap::value_type(id, state));
		created.push_back(id);
	}

	previous = 0;
	if (!readCount(reader, size, count))
		return RESULT_MALFORMED;
	for (uint32_t i = 0; i < count; ++i)
	{
		EntityId id;
		if (!readNextId(reader, i == 0, previous, id))
			return RESULT_MALFORMED;
		// A created id cannot be updated unless it was removed first, because the baseline defines the update.
		const EntityMap::const_iterator baselineIt = baseline->find(id);
		if (baselineIt == baseline->end())
			return RESULT_MALFORMED;
		EntityState state;
		if (!readEntityDelta(reader, baselineIt->second, state))
			return RESULT_MALFORMED;
		updatedStates.push_back(EntityMap::value_type(id, state));
		updated.push_back(id);
	}

	EntityMap view;
	view.reserve(baseline->size() + createdStates.size());
	size_t r = 0;
	size_t c = 0;
	for (EntityMap::const_iterator it = baseline->begin(); it != baseline->end(); ++it)
	{
		for (; c < createdStates.size() && createdStates[c].first < it->first; ++c)
			view.pushBack(createdStates[c].first, createdStates[c].second);
		if (r < removed.size() && removed[r] == it->first)
		{
			++r;
			continue; // It may come back as created, right after.
		}
		if (c < createdStates.size() && createdStates[c].first == it->first)
			return RESULT_MALFORMED; // Created while the baseline has it
		view.pushBack(it->first, it->second);
	}
	for (; c < createdStates.size(); ++c)
		view.pushBack(createdStates[c].first, createdStates[c].second);

	// An update needs its entity in the view: not removed, or removed and created again.
	EntityMap::iterator viewIt = view.begin();
	for (size_t u = 0; u < updatedStates.size(); ++u)
	{
		while (viewIt != view.end() && viewIt->first < updatedStates[u].first)
			++viewIt;
		if (viewIt == view.end() || viewIt->first != updatedStates[u].first)
			return RESULT_MALFORMED;
		viewIt->second = updatedStates[u].second;
	}

	if (!reader.isAtEnd())
		return RESULT_MALFORMED;

	m_history.push_back(ReceivedSnapshot());
	m_history.back().sequence = sequence;
	m_history.back().view.swap(view);
	while (m_history.size() > m_historySize)
		m_history.pop_front();

	m_latestSequence = sequence;
	m_latestFrame = frame;
	m_latestComplete = (flags & SNAPSHOT_COMPLETE) != 0;
	m_created.swap(created);
	m_updated.swap(updated);
	m_removed.swap(removed);
	return RESULT_APPLIED;
}

} // namespace NetAuthority
