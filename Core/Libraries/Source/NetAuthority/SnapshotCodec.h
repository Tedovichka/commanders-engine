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

// Delta compressed snapshots of a view, each against the snapshot before, for streams that lose
// nothing: the broadcast for spectators and the view traces of the tests. The players' connections
// send their views with ViewStream.h, which sends each change once over datagrams that may be lost.
//
// Snapshot layout, all integers as variable length integers:
//   sequence, baseline sequence (0 for a full snapshot), logic frame, flags (SNAPSHOT_COMPLETE)
//   removed count, removed ids
//   created count, for each: id, delta against a default EntityState
//   updated count, for each: id, delta against the baseline state
// Ids in each list are ascending and stored as the difference to the previous id.
//

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <vector>

#include "EntityState.h"

namespace NetAuthority
{

/// The snapshot carries every difference: the client's view equals the server's.
const uint32_t SNAPSHOT_COMPLETE = 1;

/// Rebuilds the view from the snapshots of a stream.
class SnapshotReceiver
{
public:
	enum Result
	{
		RESULT_APPLIED,
		RESULT_STALE,              ///< Older than the newest applied snapshot, ignored
		RESULT_MISSING_BASELINE,   ///< The baseline is unknown, ignored
		RESULT_MALFORMED           ///< Invalid data, ignored
	};

	explicit SnapshotReceiver(size_t historySize = 64);

	Result receive(const uint8_t* data, size_t size);

	const EntityMap& getView() const;
	uint32_t getLatestSequence() const { return m_latestSequence; }
	uint32_t getLatestFrame() const { return m_latestFrame; }
	/// Whether the newest snapshot carried every difference. Until then objects may still be on their way.
	bool isLatestComplete() const { return m_latestComplete; }

	/// Changes made by the last applied snapshot, for the game to create, update and destroy its objects.
	const std::vector<EntityId>& getCreated() const { return m_created; }
	const std::vector<EntityId>& getUpdated() const { return m_updated; }
	const std::vector<EntityId>& getRemoved() const { return m_removed; }

private:
	struct ReceivedSnapshot
	{
		uint32_t sequence;
		EntityMap view;
	};

	const EntityMap* findReceived(uint32_t sequence) const;

	std::deque<ReceivedSnapshot> m_history;
	size_t m_historySize;
	uint32_t m_latestSequence;
	uint32_t m_latestFrame;
	bool m_latestComplete;
	std::vector<EntityId> m_created;
	std::vector<EntityId> m_updated;
	std::vector<EntityId> m_removed;
};

/// Writes a snapshot with every difference of the view against the baseline, for a stream that
/// loses nothing, like the broadcast: its receiver always has the snapshot before. A full snapshot
/// has baseline sequence 0 and an empty baseline. SnapshotReceiver reads both.
void writeCompleteSnapshot(ByteWriter& writer, uint32_t sequence, uint32_t baselineSequence, uint32_t frame,
	const EntityMap& baseline, const EntityMap& view);

} // namespace NetAuthority
