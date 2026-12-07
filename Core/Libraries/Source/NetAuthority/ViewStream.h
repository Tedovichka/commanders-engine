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

// The view of a player over unreliable datagrams, each change sent once (protocol 13).
//
// The server keeps for every object of a client's view the state the client surely has, from a snapshot
// that the client acknowledged, with the sequence of that snapshot, and the state it last sent. A
// snapshot carries an object only when its state differs from the one last sent, as the delta against
// the state it last sent, which names its snapshot: the client most likely has it, and the delta to the
// state just before is the smallest. Should that snapshot be lost, the client cannot read the delta and
// leaves it, and the server, which learns of the loss, does not count it and sends the object again
// against the state the client surely has. A lost snapshot gives its objects back the
// state the client surely has, unless a later snapshot carried them again, and they go with the next one.
// Nothing is carried again only because it was not acknowledged yet, which the scheme of Quake 3 does:
// a round trip of six snapshots sent every change six times.
//
// The client keeps the states of each object by snapshot until the server takes a newer one as the base,
// and never goes back: a snapshot that arrives after a newer one gives only what that one did not change.
// One that arrives after the server settled it, which then took it for lost, gives nothing: what it carried
// went again, or the server went back to what the client had before.
// It acknowledges its newest snapshot with a mask of the 32 before it.
//
// Snapshot layout, all integers as variable length integers:
//   sequence, frame, flags (SNAPSHOT_COMPLETE), confirmed: every snapshot up to it the client acknowledged
//   or lost, and what it lost went again later
//   removed count, ids as the steps from the one before
//   updated count, for each: id step, base (0: against a default state; else the sequence minus the
//   sequence of the base, times two, plus one when the client may lack the base), the delta (writeEntityDelta)
// A snapshot flagged complete carried every difference. The client's view is then the server's if it
// received every snapshot after the confirmed one.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <vector>

#include "EntityState.h"
#include "SnapshotCodec.h"

namespace NetAuthority
{

/// The snapshots whose sequence is a multiple of this are where the client checks its world, and the server
/// keeps what they left the client with: copying the whole view for every snapshot cost more than the rest.
const uint32_t SYNC_SNAPSHOTS = 16;

/// Server side. One instance per connected client.
class ViewSender
{
public:
	/// The views of the snapshots of the sync checks that the server keeps.
	static constexpr size_t SENT_VIEWS = 4;

	/// maxBytes limits the size of a snapshot, 0 for no limit: the rest goes with the next ones.
	explicit ViewSender(size_t maxBytes = 0);

	/// Encodes what of the view, which must hold only what the client may know, the client lacks.
	std::vector<uint8_t> buildSnapshot(uint32_t frame, const EntityMap& view);
	/// Whether the last snapshot left differences for later ones.
	bool isBehind() const { return m_behind; }

	/// The client received the snapshot of this sequence, and those of the bits of receivedBefore: bit 0
	/// the one before it, up to 32 back. Those before it that are not there were lost. Bit i of partial: the
	/// snapshot i before the newest came with deltas on trust that the client could not read.
	void acknowledge(uint32_t sequence, uint32_t receivedBefore, uint32_t partial = 0);
	/// The client lost a base, with its newest acknowledged snapshot: the next snapshot starts again against
	/// nothing, with everything. Asked again before the client saw that snapshot, it does nothing.
	void requestReset(uint32_t acknowledged);

	uint32_t getLastAcknowledged() const { return m_lastAcknowledged; }
	/// The sequence of the last snapshot built, 0 before the first.
	uint32_t getNewestSequence() const { return m_nextSequence - 1; }
	/// What the client has after applying this snapshot if it got all before, for the snapshots of the sync
	/// checks while they are kept.
	const EntityMap* getSentView(uint32_t sequence) const;
	/// The same after the newest snapshot, made now.
	EntityMap getCurrentSentView() const;

	/// For the log.
	uint64_t getLostSnapshots() const { return m_lostSnapshots; }
	uint64_t getObjectsSentAgain() const { return m_objectsSentAgain; }

private:
	/// What the server knows of what the client has of an object. They lie in the order of the ids, as
	/// the views do: one walk over both finds what changed.
	struct Known
	{
		EntityId id = 0;
		bool gone = false;                ///< Nothing of it with the client or on the way: forgotten, the place is taken again
		EntityState sent;                 ///< What it was sent last, if sentPresent: compared with the view every snapshot
		EntityState confirmed;            ///< What the client surely has, if confirmedPresent
		uint32_t confirmedSequence = 0;   ///< The snapshot of the confirmed state, 0 for none
		uint32_t sentSequence = 0;        ///< The snapshot of the sent state or removal
		/// The last snapshot that carried the object, not its removal. It stays when what was sent goes back to
		/// the confirmed state: that snapshot may still come.
		uint32_t presentSequence = 0;
		bool confirmedPresent = false;
		bool sentPresent = false;
		/// The client may have the object: a snapshot carried it, and no removal is confirmed since. A
		/// snapshot taken for lost may still come, late, so the object goes on being removed until then.
		bool mayHave = false;
		/// A snapshot taken for lost carried its last news: the object goes again even as the client has it,
		/// so that the lost snapshot, should it come late after all, is older than the news.
		bool sendAgain = false;
		/// The last sent went against a state that the client may not have yet.
		bool sentOnTrust = false;
		/// Snapshots whose state of the object the client does not have: lost, or against a base it did not have.
		std::vector<uint32_t> missing;
	};
	struct Carried
	{
		EntityId id;
		bool present;
		uint32_t base;                  ///< The snapshot of the state it went against, 0 for none
		bool onTrust;                   ///< Against a state not confirmed yet
		EntityState state;
	};
	struct InFlight
	{
		uint32_t sequence;
		std::vector<Carried> carried;
	};
	struct SentView
	{
		uint32_t sequence;
		EntityMap view;
	};

	Known* findKnown(EntityId id);
	void forget(Known& known);
	/// A place in m_known, or with EXTRA in m_extra.
	static constexpr size_t EXTRA = (SIZE_MAX >> 1) + 1;
	Known& knownAt(size_t place) { return (place & EXTRA) != 0 ? m_extra[place & ~EXTRA] : m_known[place]; }
	/// Puts m_extra into m_known and drops the forgotten places.
	void fold();

	std::vector<Known> m_known;   ///< In the order of the ids
	/// Objects new to the client whose ids are not above those of m_known, like an enemy that comes into
	/// sight, in the order of the ids too. They go into m_known only now and then: a merge every snapshot
	/// moved all that the client knows.
	std::vector<Known> m_extra;
	size_t m_gone;                ///< Forgotten places in m_known and m_extra
	std::deque<InFlight> m_inFlight;
	std::deque<SentView> m_sentViews;
	EntityMap m_spare;
	size_t m_maxBytes;
	uint32_t m_nextSequence;
	uint32_t m_lastAcknowledged;
	EntityId m_resumeAt;          ///< Where the next snapshot starts when the last one left differences out
	bool m_behind;
	bool m_resetPending;
	uint32_t m_resetSequence;     ///< The last snapshot that started again
	uint64_t m_lostSnapshots;
	uint64_t m_objectsSentAgain;
};

/// Client side. Rebuilds the view from the snapshots of the server.
class ViewReceiver
{
public:
	enum Result
	{
		RESULT_APPLIED,
		RESULT_STALE,              ///< Older than the newest snapshot: it gave what the newer ones did not change
		RESULT_MISSING_BASE,       ///< A base is unknown: nothing applied, the client asks to start again
		RESULT_MALFORMED           ///< Invalid data, ignored
	};

	/// The states of an object the client keeps before it drops the oldest.
	static constexpr size_t MAX_STATES_PER_OBJECT = 64;

	ViewReceiver();

	Result receive(const uint8_t* data, size_t size);

	const EntityMap& getView() const { return m_view; }
	uint32_t getLatestSequence() const { return m_latestSequence; }
	uint32_t getLatestFrame() const { return m_latestFrame; }
	/// Whether the view is the server's: the newest snapshot carried every difference, and every snapshot
	/// that the server did not know arrived came.
	bool isLatestComplete() const { return m_latestComplete; }
	/// The newest snapshot that came, and of the 32 before it the ones that did, bit 0 the one before: what
	/// the client acknowledges. Bit i of getPartial(): the snapshot i before the newest had a delta on trust
	/// that the client could not read, which the server then sends again.
	uint32_t getAcknowledgedSequence() const;
	uint32_t getReceivedBefore() const;
	uint32_t getPartial() const;
	/// Set after a missing base until the server starts again.
	bool wantsReset() const { return m_wantsReset; }

private:
	struct State
	{
		uint32_t sequence;
		bool present;
		EntityState state;
	};

	bool received(uint32_t sequence) const;
	bool isComplete() const;

	std::unordered_map<EntityId, std::vector<State> > m_states;   ///< By snapshot, oldest first
	EntityMap m_view;
	uint32_t m_latestSequence;
	uint32_t m_latestFrame;
	uint32_t m_latestConfirmed;
	uint32_t m_highestConfirmed;  ///< The server settled every snapshot up to it: one that comes only now it took for lost
	uint32_t m_latestFlags;
	std::vector<uint32_t> m_arrived;    ///< The snapshots that came, of the newest 64, ascending
	std::vector<uint32_t> m_partial;    ///< Those of them with a delta that could not be read
	uint32_t m_resetSequence;     ///< The last snapshot that started again: those before it are gone
	bool m_latestComplete;
	bool m_wantsReset;
	uint32_t m_snapshotsSinceSweep;
};

} // namespace NetAuthority
