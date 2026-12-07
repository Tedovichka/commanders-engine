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

#include "ViewStream.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <utility>

namespace NetAuthority
{

namespace
{

/// The client lost track of a base and the server starts again against nothing.
const uint32_t SNAPSHOT_RESET = 2;

/// Reads the next id of an ascending list. The first id may be zero, every following id must grow.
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

/// Rejects counts that cannot fit into the remaining bytes, so malformed data cannot make us allocate.
bool readCount(ByteReader& reader, size_t totalSize, uint32_t& out)
{
	if (!reader.readVarU32(out))
		return false;
	return out <= totalSize - reader.getPosition();
}

} // namespace

// ------------------------------------------------------------------------------------------------
ViewSender::ViewSender(size_t maxBytes)
	: m_gone(0)
	, m_maxBytes(maxBytes)
	, m_nextSequence(1)
	, m_lastAcknowledged(0)
	, m_resumeAt(0)
	, m_behind(false)
	, m_resetPending(false)
	, m_resetSequence(0)
	, m_lostSnapshots(0)
	, m_objectsSentAgain(0)
{
}

namespace
{

/// Calls f for every known object of the two lists in the order of the ids.
template <typename Known, typename F>
void inOrder(const std::vector<Known>& a, const std::vector<Known>& b, F f)
{
	size_t i = 0;
	size_t j = 0;
	while (i < a.size() || j < b.size())
		f(j == b.size() || (i < a.size() && a[i].id < b[j].id) ? a[i++] : b[j++]);
}

} // namespace

ViewSender::Known* ViewSender::findKnown(EntityId id)
{
	const auto below = [](const Known& known, EntityId key) { return known.id < key; };
	for (std::vector<Known>* list : { &m_known, &m_extra })
	{
		const std::vector<Known>::iterator it = std::lower_bound(list->begin(), list->end(), id, below);
		if (it != list->end() && it->id == id)
			return it->gone ? nullptr : &*it;
	}
	return nullptr;
}

void ViewSender::fold()
{
	std::vector<Known> folded;
	folded.reserve(m_known.size() + m_extra.size() - m_gone);
	size_t i = 0;
	size_t j = 0;
	while (i < m_known.size() || j < m_extra.size())
	{
		Known& known = j == m_extra.size() || (i < m_known.size() && m_known[i].id < m_extra[j].id) ? m_known[i++] : m_extra[j++];
		if (!known.gone)
			folded.push_back(std::move(known));
	}
	m_known.swap(folded);
	m_extra.clear();
	m_gone = 0;
}

void ViewSender::forget(Known& known)
{
	known.gone = true;
	known.missing.clear();
	++m_gone;
}

std::vector<uint8_t> ViewSender::buildSnapshot(uint32_t frame, const EntityMap& view)
{
	const uint32_t sequence = m_nextSequence++;
	const EntityState defaultState;
	const size_t NONE = SIZE_MAX;

	// The forgotten places go once they are many, and the extra objects join the others once they are.
	if ((m_gone > 64 && m_gone * 8 > m_known.size() + m_extra.size()) || m_extra.size() > 64 + m_known.size() / 16)
		fold();

	// What differs from what was sent: objects of the view that changed or are new, each as its delta
	// against what the client most likely or surely has, and objects sent that the view no longer has.
	// The view and what is known lie in the order of the ids, and one walk over both finds them all, in
	// the order of the ids too.
	struct Difference
	{
		EntityId id;
		bool removal;
		bool onTrust;
		uint32_t base;
		size_t known;                 ///< Its place, see knownAt(), NONE for an object new to the client
		const EntityState* state;     ///< In the view
		size_t offset;
		size_t size;
	};
	std::vector<Difference> differences;
	ByteWriter deltas;
	// The next of the known objects in the order of the ids, from either list.
	size_t k = 0;
	size_t e = 0;
	const auto next = [this, &k, &e, NONE]() -> size_t
	{
		if (k < m_known.size() && (e == m_extra.size() || m_known[k].id < m_extra[e].id))
			return k;
		return e < m_extra.size() ? e | EXTRA : NONE;
	};
	const auto pass = [&k, &e](size_t place) { if ((place & EXTRA) != 0) ++e; else ++k; };
	const auto removal = [&differences](const Known& known, size_t place)
	{
		const bool removalOnItsWay = !known.sentPresent && known.sentSequence > known.confirmedSequence;
		if (!known.gone && (known.sentPresent || known.mayHave) && !removalOnItsWay)
			differences.push_back({ known.id, true, false, 0, place, nullptr, 0, 0 });
	};
	for (EntityMap::const_iterator it = view.begin(); it != view.end(); ++it)
	{
		size_t place = next();
		for (; place != NONE && knownAt(place).id < it->first; place = next())
		{
			removal(knownAt(place), place);
			pass(place);
		}
		if (place != NONE && knownAt(place).id == it->first)
			pass(place);
		else
			place = NONE;
		const Known* known = place != NONE && !knownAt(place).gone ? &knownAt(place) : nullptr;
		if (known != nullptr && known->sentPresent && !known->sendAgain && known->sent == it->second)
			continue;
		// Against what was sent last when it is still on its way: the client most likely gets it, and the
		// step from the state just before is the smallest. Else against what the client surely has.
		Difference difference = { it->first, false, false, 0, place, &it->second, deltas.getSize(), 0 };
		const EntityState* base = &defaultState;
		if (known != nullptr)
		{
			if (known->sentPresent && known->sentSequence > known->confirmedSequence && !known->sendAgain)
			{
				base = &known->sent;
				difference.base = known->sentSequence;
				difference.onTrust = true;
			}
			else if (known->confirmedPresent)
			{
				base = &known->confirmed;
				difference.base = known->confirmedSequence;
			}
		}
		writeEntityDelta(deltas, *base, it->second);
		difference.size = deltas.getSize() - difference.offset;
		differences.push_back(difference);
	}
	for (size_t place = next(); place != NONE; place = next())
	{
		removal(knownAt(place), place);
		pass(place);
	}

	// Removals are cheap and go first, the rest from where the last snapshot stopped, so that nothing waits forever.
	std::vector<uint8_t> carried(differences.size(), 0);
	size_t bytes = 32; // Header and list counts, at most five bytes each
	m_behind = false;
	size_t removals = 0;
	for (size_t i = 0; i < differences.size(); ++i)
	{
		if (differences[i].removal)
		{
			carried[i] = 1;
			bytes += 5;
			++removals;
		}
	}
	size_t updates = 0;
	size_t start = 0;
	if (m_maxBytes != 0)
		while (start < differences.size() && differences[start].id < m_resumeAt)
			++start;
	for (size_t n = 0; n < differences.size(); ++n)
	{
		const size_t i = (start + n) % differences.size();
		if (carried[i])
			continue;
		const size_t cost = 10 + differences[i].size;
		if (m_maxBytes != 0 && bytes + cost > m_maxBytes)
		{
			m_behind = true;
			m_resumeAt = differences[i].id;
			break;
		}
		carried[i] = 1;
		bytes += cost;
		++updates;
	}
	if (!m_behind)
		m_resumeAt = 0;

	ByteWriter writer;
	writer.writeVarU64(sequence);
	writer.writeVarU64(frame);
	writer.writeVarU64((m_behind ? 0 : SNAPSHOT_COMPLETE) | (m_resetPending ? SNAPSHOT_RESET : 0));
	writer.writeVarU64(m_lastAcknowledged);
	if (m_resetPending)
	{
		m_resetPending = false;
		m_resetSequence = sequence;
	}

	InFlight flight;
	flight.sequence = sequence;
	flight.carried.reserve(removals + updates);
	writer.writeVarU64(removals);
	EntityId previous = 0;
	for (size_t i = 0; i < differences.size(); ++i)
	{
		if (!carried[i] || !differences[i].removal)
			continue;
		writer.writeVarU64(differences[i].id - previous);
		previous = differences[i].id;
		Known& known = knownAt(differences[i].known);
		known.sentPresent = false;
		known.sentSequence = sequence;
		known.sentOnTrust = false;
		flight.carried.push_back({ differences[i].id, false, 0, false, EntityState() });
	}
	writer.writeVarU64(updates);
	previous = 0;
	std::vector<Known> newcomers;
	size_t newCount = 0;
	for (size_t i = 0; i < differences.size(); ++i)
		newCount += carried[i] && !differences[i].removal && differences[i].known == NONE ? 1 : 0;
	newcomers.reserve(newCount);
	for (size_t i = 0; i < differences.size(); ++i)
	{
		if (!carried[i] || differences[i].removal)
			continue;
		const Difference& difference = differences[i];
		writer.writeVarU64(difference.id - previous);
		previous = difference.id;
		writer.writeVarU64(difference.base == 0 ? 0 : static_cast<uint64_t>(sequence - difference.base) * 2 + (difference.onTrust ? 1 : 0));
		writer.writeBytes(deltas.getBytes().data() + difference.offset, difference.size);
		// A forgotten place of the same id is taken again; an id new to the client comes after the walk.
		Known* known;
		if (difference.known != NONE)
		{
			known = &knownAt(difference.known);
			if (known->gone)
			{
				*known = Known();
				known->id = difference.id;
				--m_gone;
			}
		}
		else
		{
			newcomers.push_back(Known());
			known = &newcomers.back();
			known->id = difference.id;
		}
		known->sent = *difference.state;
		known->sentPresent = true;
		known->sentSequence = sequence;
		known->presentSequence = sequence;
		known->mayHave = true;
		known->sendAgain = false;
		known->sentOnTrust = difference.onTrust;
		flight.carried.push_back({ difference.id, true, difference.base, difference.onTrust, *difference.state });
	}
	m_inFlight.push_back(std::move(flight));

	// The newcomers, in the order of the ids: new objects have the highest ids, and go at the end; the others
	// to the extra ones, which are few.
	if (!newcomers.empty())
	{
		const auto below = [](const Known& a, const Known& b) { return a.id < b.id; };
		std::vector<Known>::iterator high = newcomers.begin();
		if (!m_known.empty())
			while (high != newcomers.end() && high->id < m_known.back().id)
				++high;
		if (high != newcomers.begin())
		{
			std::vector<Known> merged;
			merged.reserve(m_extra.size() + static_cast<size_t>(high - newcomers.begin()));
			std::merge(std::make_move_iterator(m_extra.begin()), std::make_move_iterator(m_extra.end()),
				std::make_move_iterator(newcomers.begin()), std::make_move_iterator(high), std::back_inserter(merged), below);
			m_extra.swap(merged);
		}
		m_known.insert(m_known.end(), std::make_move_iterator(high), std::make_move_iterator(newcomers.end()));
	}

	// For the sync checks: what the client has after this snapshot if it got every one before.
	if (sequence % SYNC_SNAPSHOTS == 0)
	{
		m_sentViews.push_back(SentView());
		m_sentViews.back().sequence = sequence;
		EntityMap& sentView = m_sentViews.back().view;
		sentView.swap(m_spare);
		sentView.clear();
		if (!m_behind)
			sentView = view;
		else
		{
			sentView.reserve(view.size());
			inOrder(m_known, m_extra, [&sentView](const Known& known)
			{
				if (!known.gone && known.sentPresent)
					sentView.pushBack(known.id, known.sent);
			});
		}
		while (m_sentViews.size() > SENT_VIEWS)
		{
			m_spare.swap(m_sentViews.front().view);
			m_sentViews.pop_front();
		}
	}
	return writer.getBytes();
}

void ViewSender::acknowledge(uint32_t sequence, uint32_t receivedBefore, uint32_t partial)
{
	// Acknowledgements may come out of order: an older one tells nothing new.
	if (sequence <= m_lastAcknowledged || sequence >= m_nextSequence)
		return;
	m_lastAcknowledged = sequence;
	while (!m_inFlight.empty() && m_inFlight.front().sequence <= sequence)
	{
		const InFlight& flight = m_inFlight.front();
		const uint32_t back = sequence - flight.sequence;
		const bool arrived = back == 0 || (back <= 32 && ((receivedBefore >> (back - 1)) & 1u) != 0);
		const bool someUnread = back < 32 && ((partial >> back) & 1u) != 0;
		if (!arrived)
			++m_lostSnapshots;
		for (size_t i = 0; i < flight.carried.size(); ++i)
		{
			const Carried& carried = flight.carried[i];
			Known* found = findKnown(carried.id);
			if (found == nullptr)
				continue;
			Known& known = *found;
			// A delta against a state the client does not have, it could not read: as good as lost.
			const bool readable = !carried.onTrust
				|| (!someUnread && std::find(known.missing.begin(), known.missing.end(), carried.base) == known.missing.end());
			if (arrived && readable)
			{
				if (flight.sequence > known.confirmedSequence)
				{
					known.confirmed = carried.state;
					known.confirmedPresent = carried.present;
					known.confirmedSequence = flight.sequence;
					// The removal arrived, and it is the newest news: nothing older can bring the object back.
					if (!carried.present && known.sentSequence <= flight.sequence && known.presentSequence < flight.sequence)
						known.mayHave = false;
				}
			}
			else
			{
				// The client lacks this state of the object, and what went against it.
				known.missing.push_back(flight.sequence);
				// Lost with the last news of the object, or with news that went against it: it goes again.
				if (known.sentSequence == flight.sequence || (known.sentOnTrust && known.sentSequence > flight.sequence))
				{
					known.sent = known.confirmed;
					known.sentPresent = known.confirmedPresent;
					known.sentSequence = known.confirmedSequence;
					known.sentOnTrust = false;
					known.sendAgain = true;
					++m_objectsSentAgain;
				}
			}
			// What is older than the confirmed state no delta goes against any more.
			if (!known.missing.empty())
				known.missing.erase(std::remove_if(known.missing.begin(), known.missing.end(),
					[&known](uint32_t s) { return s < known.confirmedSequence; }), known.missing.end());
			if (!known.confirmedPresent && !known.sentPresent && !known.mayHave && known.sentSequence <= sequence)
				forget(known);
		}
		m_inFlight.pop_front();
	}
}

void ViewSender::requestReset(uint32_t acknowledged)
{
	// Once per snapshot that started again: acknowledgements before the client saw it still ask.
	if (m_resetPending || (m_resetSequence != 0 && acknowledged < m_resetSequence))
		return;
	m_known.clear();
	m_extra.clear();
	m_gone = 0;
	m_inFlight.clear();
	m_resumeAt = 0;
	m_resetPending = true;
}

const EntityMap* ViewSender::getSentView(uint32_t sequence) const
{
	for (std::deque<SentView>::const_iterator it = m_sentViews.begin(); it != m_sentViews.end(); ++it)
	{
		if (it->sequence == sequence)
			return &it->view;
	}
	return nullptr;
}

EntityMap ViewSender::getCurrentSentView() const
{
	EntityMap view;
	inOrder(m_known, m_extra, [&view](const Known& known)
	{
		if (!known.gone && known.sentPresent)
			view.pushBack(known.id, known.sent);
	});
	return view;
}

// ------------------------------------------------------------------------------------------------
ViewReceiver::ViewReceiver()
	: m_latestSequence(0)
	, m_latestFrame(0)
	, m_latestConfirmed(0)
	, m_highestConfirmed(0)
	, m_latestFlags(0)
	, m_resetSequence(0)
	, m_latestComplete(false)
	, m_wantsReset(false)
	, m_snapshotsSinceSweep(0)
{
}

bool ViewReceiver::received(uint32_t sequence) const
{
	return std::binary_search(m_arrived.begin(), m_arrived.end(), sequence) && !std::binary_search(m_partial.begin(), m_partial.end(), sequence);
}

uint32_t ViewReceiver::getAcknowledgedSequence() const
{
	return m_arrived.empty() ? 0 : m_arrived.back();
}

uint32_t ViewReceiver::getReceivedBefore() const
{
	uint32_t mask = 0;
	const uint32_t newest = getAcknowledgedSequence();
	for (size_t i = 0; i + 1 < m_arrived.size(); ++i)
	{
		const uint32_t back = newest - m_arrived[i];
		if (back >= 1 && back <= 32)
			mask |= 1u << (back - 1);
	}
	return mask;
}

uint32_t ViewReceiver::getPartial() const
{
	uint32_t mask = 0;
	const uint32_t newest = getAcknowledgedSequence();
	for (size_t i = 0; i < m_partial.size(); ++i)
	{
		const uint32_t back = newest - m_partial[i];
		if (back < 32)
			mask |= 1u << back;
	}
	return mask;
}

bool ViewReceiver::isComplete() const
{
	if ((m_latestFlags & SNAPSHOT_COMPLETE) == 0 || m_latestSequence == 0)
		return false;
	for (uint32_t sequence = m_latestConfirmed + 1; sequence <= m_latestSequence; ++sequence)
	{
		if (!received(sequence))
			return false;
	}
	return true;
}

ViewReceiver::Result ViewReceiver::receive(const uint8_t* data, size_t size)
{
	ByteReader reader(data, size);

	uint32_t sequence;
	uint32_t frame;
	uint32_t flags;
	uint32_t confirmed;
	if (!reader.readVarU32(sequence) || !reader.readVarU32(frame) || !reader.readVarU32(flags) || !reader.readVarU32(confirmed))
		return RESULT_MALFORMED;
	if ((flags & ~(SNAPSHOT_COMPLETE | SNAPSHOT_RESET)) != 0 || sequence == 0 || confirmed >= sequence)
		return RESULT_MALFORMED;
	// Again, too old to place, settled by the server already, or from before the server started again.
	if (std::binary_search(m_arrived.begin(), m_arrived.end(), sequence) || (sequence < m_latestSequence && m_latestSequence - sequence > 32)
		|| sequence <= m_highestConfirmed
		|| sequence < m_resetSequence)
		return RESULT_STALE;
	const bool reset = (flags & SNAPSHOT_RESET) != 0;
	if (reset && sequence < m_latestSequence)
		return RESULT_STALE;

	uint32_t count;
	EntityId previous = 0;
	std::vector<EntityId> removed;
	if (!readCount(reader, size, count))
		return RESULT_MALFORMED;
	for (uint32_t i = 0; i < count; ++i)
	{
		EntityId id;
		if (!readNextId(reader, i == 0, previous, id))
			return RESULT_MALFORMED;
		removed.push_back(id);
	}

	struct Update
	{
		EntityId id;
		uint32_t base;
		bool onTrust;
		bool skip;
		EntityState state;
	};
	std::vector<Update> updates;
	const EntityState defaultState;
	previous = 0;
	if (!readCount(reader, size, count))
		return RESULT_MALFORMED;
	for (uint32_t i = 0; i < count; ++i)
	{
		Update update;
		uint32_t code;
		if (!readNextId(reader, i == 0, previous, update.id) || !reader.readVarU32(code) || code / 2 >= sequence || (code != 0 && code / 2 == 0))
			return RESULT_MALFORMED;
		update.base = code == 0 ? 0 : sequence - code / 2;
		update.onTrust = (code & 1) != 0;
		update.skip = false;
		const EntityState* base = &defaultState;
		if (update.base != 0 && !reset)
		{
			base = nullptr;
			const std::unordered_map<EntityId, std::vector<State> >::const_iterator states = m_states.find(update.id);
			if (states != m_states.end())
			{
				for (size_t s = 0; s < states->second.size(); ++s)
				{
					if (states->second[s].sequence == update.base && states->second[s].present)
						base = &states->second[s].state;
				}
			}
			if (base == nullptr && update.onTrust)
			{
				// Its base was lost: the server learns it and sends the object again. The delta is read past.
				update.skip = true;
				base = &defaultState;
			}
			else if (base == nullptr)
			{
				// Of an old snapshot it is no loss; of a new one the client asks to start again.
				if (sequence < m_latestSequence)
					return RESULT_STALE;
				m_wantsReset = true;
				return RESULT_MISSING_BASE;
			}
		}
		else if (update.base != 0)
			return RESULT_MALFORMED; // A snapshot that starts again has no bases
		if (update.skip ? !skipEntityDelta(reader) : !readEntityDelta(reader, *base, update.state))
			return RESULT_MALFORMED;
		updates.push_back(update);
	}
	if (!reader.isAtEnd())
		return RESULT_MALFORMED;

	// Every base was there: the snapshot applies. A snapshot that starts again forgets the rest.
	if (reset)
	{
		m_states.clear();
		m_view.clear();
		m_wantsReset = false;
		m_resetSequence = sequence;
	}
	std::vector<std::pair<EntityId, const EntityState*> > changes;
	const auto keep = [this, sequence, &changes](EntityId id, bool present, const EntityState& state, uint32_t base)
	{
		std::vector<State>& states = m_states[id];
		// Older than the base the server takes now, a state is never asked for again.
		if (base != 0)
			states.erase(std::remove_if(states.begin(), states.end(), [base](const State& s) { return s.sequence < base; }), states.end());
		std::vector<State>::iterator at = states.begin();
		while (at != states.end() && at->sequence < sequence)
			++at;
		const bool newest = at == states.end();
		at = states.insert(at, State{ sequence, present, state });
		if (states.size() > MAX_STATES_PER_OBJECT)
			states.erase(states.begin());
		if (newest)
			changes.push_back(std::make_pair(id, present ? &states.back().state : nullptr));
	};
	for (size_t i = 0; i < removed.size(); ++i)
		keep(removed[i], false, defaultState, 0);
	// Only a confirmed base tells that the older states are done with: one on trust may still be lost.
	for (size_t i = 0; i < updates.size(); ++i)
		if (!updates[i].skip)
			keep(updates[i].id, true, updates[i].state, updates[i].onTrust ? 0 : updates[i].base);
	std::sort(changes.begin(), changes.end(),
		[](const std::pair<EntityId, const EntityState*>& a, const std::pair<EntityId, const EntityState*>& b) { return a.first < b.first; });

	// One walk over the view and the changes, which are both in the order of the ids.
	if (!changes.empty())
	{
		EntityMap view;
		view.reserve(m_view.size() + changes.size());
		size_t c = 0;
		for (EntityMap::const_iterator it = m_view.begin(); it != m_view.end(); ++it)
		{
			for (; c < changes.size() && changes[c].first < it->first; ++c)
			{
				if (changes[c].second != nullptr)
					view.pushBack(changes[c].first, *changes[c].second);
			}
			if (c < changes.size() && changes[c].first == it->first)
			{
				if (changes[c].second != nullptr)
					view.pushBack(it->first, *changes[c].second);
				++c;
				continue;
			}
			view.pushBack(it->first, it->second);
		}
		for (; c < changes.size(); ++c)
		{
			if (changes[c].second != nullptr)
				view.pushBack(changes[c].first, *changes[c].second);
		}
		m_view.swap(view);
	}

	// A snapshot with a delta it could not read came all the same: the server learns which, and sends again.
	bool whole = true;
	for (size_t i = 0; i < updates.size(); ++i)
		whole = whole && !updates[i].skip;
	m_arrived.insert(std::upper_bound(m_arrived.begin(), m_arrived.end(), sequence), sequence);
	if (!whole)
		m_partial.insert(std::upper_bound(m_partial.begin(), m_partial.end(), sequence), sequence);
	while (!m_arrived.empty() && m_arrived.back() - m_arrived.front() >= 64)
		m_arrived.erase(m_arrived.begin());
	while (!m_partial.empty() && m_arrived.back() - m_partial.front() >= 64)
		m_partial.erase(m_partial.begin());
	Result result = RESULT_STALE;
	if (sequence > m_latestSequence)
	{
		m_latestSequence = sequence;
		m_latestFrame = frame;
		m_latestConfirmed = confirmed;
		m_latestFlags = flags;
		result = RESULT_APPLIED;
	}
	m_highestConfirmed = std::max(m_highestConfirmed, confirmed);
	m_latestComplete = isComplete();

	// Now and then the objects removed longer ago than a late snapshot can come: one that carried the object
	// before its removal must find the removal still there, or it would bring the object back.
	if (++m_snapshotsSinceSweep >= 64)
	{
		m_snapshotsSinceSweep = 0;
		for (std::unordered_map<EntityId, std::vector<State> >::iterator it = m_states.begin(); it != m_states.end();)
		{
			if (!it->second.empty() && !it->second.back().present && it->second.back().sequence + 32 < m_latestSequence)
				it = m_states.erase(it);
			else
				++it;
		}
	}
	return result;
}

} // namespace NetAuthority
