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

// Plays the snapshots of a connection to the game server at the steady pace of the client, one
// frame of the server per logic frame of the client.
//
// The server sends a snapshot every frame, but they arrive unevenly: a few milliseconds early or
// late, and now and then in a bunch after a hiccup of the network. A client that showed the newest
// snapshot at each of its frames would find no new one at some and two at the next, and its units
// would stop and jump. The playout holds the snapshots back by as little as it can. It starts with
// none, and a frame whose snapshot is late shows the frame before again, so that the snapshots
// after it wait one frame longer: a frame to spare. A frame that was to spare for a while it gives
// back by playing two at once. When the spare frame was needed again soon after, it keeps the next
// one longer. Events play with the snapshot that was the newest when they came.
//
// The states hold the tracks of the motion (EntityState.h): the view of a frame puts every object where
// its track has it in that frame. The server may send a snapshot only every few frames, and a snapshot
// may be lost. A frame without its own snapshot, once the next snapshot came, takes the track of an
// object from the next snapshot if the track started by then, else from the snapshot before, which is
// where the server had it within its tolerance; everything else stays as the snapshot before has it.
// Waiting for the next snapshot costs a frame of delay, which the spare frame above gives.
//
// A client whose frames do not keep the pace of the server, like a browser that cannot, plays by the clock:
// each call the frames of the server that the time since the last call is worth, every one as a call above.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "Broadcast.h"
#include "EntityState.h"
#include "FrameClock.h"

namespace NetAuthority
{

class SnapshotPlayout
{
public:
	// The times of the playout, in calls of play() of a client that keeps the pace of the server, which steps
	// framesPerSecond frames a second.
	/// Two frames to spare for this many calls in a row, half a second, and one goes back.
	static constexpr uint32_t surplusCalls(uint32_t framesPerSecond) { return framesPerSecond / 2; }
	/// One frame to spare for this many calls in a row, four seconds, and it goes back...
	static constexpr uint32_t spareCalls(uint32_t framesPerSecond) { return 4 * framesPerSecond; }
	/// ...or longer, up to a minute, after a spare frame that went back was needed again soon.
	static constexpr uint32_t maxSpareCalls(uint32_t framesPerSecond) { return 60 * framesPerSecond; }
	/// With more frames waiting, a second, as after the client itself stalled, all but one play at once.
	static constexpr uint32_t skipAbove(uint32_t framesPerSecond) { return framesPerSecond; }

	explicit SnapshotPlayout(uint32_t framesPerSecond = DEFAULT_GAME_FRAMES_PER_SECOND);

	/// The frames of the server a second, from its welcome, before the first snapshot plays.
	void setFramesPerSecond(uint32_t framesPerSecond);
	uint32_t getFramesPerSecond() const { return m_framesPerSecond; }

	/// Off, each call of play() plays the newest snapshot that came, at once.
	void setEnabled(bool enabled) { m_enabled = enabled; }
	bool isEnabled() const { return m_enabled; }

	/// A snapshot that the connection applied, with the view it left. Frames come in increasing order.
	void pushSnapshot(uint32_t sequence, uint32_t frame, bool complete, const EntityMap& view);
	/// Events that came now, in order. They play with the newest snapshot that came before them.
	void pushEvents(std::vector<std::vector<uint8_t> >& events);

	/// Once per logic frame of the client: plays the next frame of the server, more than one to
	/// give a spare frame back or to catch up, or none when the next one is late.
	void play();
	/// The same by the clock, in milliseconds of a steady clock: the frames that are due since the last
	/// call, none when the client draws faster than the server plays.
	void play(uint64_t nowMs);
	/// Plays everything that came, as when the connection ended.
	void flush();

	/// True once after a call of play() or flush() that changed the view.
	bool takeViewChanged();
	/// The ids whose state in getView() changed or that came into it since the last call, and those that went,
	/// each sorted, so that the client need not compare all it shows. An id that went and came back is in both:
	/// getView() says which is true now. False when they were too many to keep since the last call, as when
	/// nothing took them for long: then the client compares all it shows once.
	bool takeShownChanges(std::vector<EntityId>& changed, std::vector<EntityId>& removed);
	/// The events that played since the last call, in order.
	EventList takeEvents();

	bool hasView() const { return m_hasView; }
	/// The view of the frame that plays, every object where its track has it then.
	const EntityMap& getView() const { return m_shown; }
	/// The sequence of the newest snapshot that played, whose states with their tracks getSnapshotView() is.
	uint32_t getSequence() const { return m_sequence; }
	const EntityMap& getSnapshotView() const { return m_view; }
	/// Whether the view that plays was drawn between two snapshots, not sent by the server.
	bool isBetweenSnapshots() const { return m_between; }
	/// The frame of the server that plays, which may be newer than the view when its snapshot was lost.
	uint32_t getFrame() const { return m_playFrame; }
	bool isComplete() const { return m_complete; }

	/// Frames of the server that came and wait to be played.
	uint32_t getWaitingFrames() const { return m_newestFrame > m_playFrame ? m_newestFrame - m_playFrame : 0; }
	/// Frames that showed the frame before again, because the next snapshot was late.
	uint32_t getStalls() const { return m_stalls; }
	/// Spare frames given back, and frames that played at once to catch up.
	uint32_t getFramesGivenBack() const { return m_framesGivenBack; }
	uint32_t getFramesSkipped() const { return m_framesSkipped; }
	/// How many calls a single spare frame must last before it goes back.
	uint32_t getSpareCalls() const { return m_spareCalls; }

private:
	struct Snapshot
	{
		uint32_t sequence = 0;
		uint32_t frame = 0;
		bool complete = false;
		EntityMap view;
	};

	struct Event
	{
		uint32_t frame = 0;
		std::vector<uint8_t> bytes;
	};

	/// The frames of a call: each gives a spare frame back, catches up or stalls as one call of play().
	void playFrames(uint32_t frames);
	void playUpTo(uint32_t frame);
	/// Builds the view of the frame that plays and notes what changed in it.
	void showAt(const EntityMap* next, uint32_t frame);
	void releaseEvents(bool all);

	bool m_enabled;
	std::deque<Snapshot> m_queue;
	std::deque<Event> m_waitingEvents;
	EventList m_events;

	bool m_hasView;
	EntityMap m_view;              ///< The view of the newest snapshot that played
	uint32_t m_viewFrame;          ///< Its frame
	EntityMap m_shown;             ///< The view of the frame that plays
	EntityMap m_shownBefore;       ///< The one before, kept to note the changes
	std::vector<EntityId> m_shownChanged;
	std::vector<EntityId> m_shownRemoved;
	bool m_shownOverflow;          ///< More changes came than kept since the last takeShownChanges()
	bool m_between;                ///< A frame between that snapshot and the next
	uint32_t m_sequence;
	bool m_complete;
	bool m_viewChanged;

	uint32_t m_playFrame;
	uint32_t m_newestFrame;
	bool m_stalled;
	uint32_t m_spareRun;          ///< Calls in a row that left a frame to spare
	uint32_t m_surplusRun;        ///< Calls in a row that left two frames to spare
	uint32_t m_spareCalls;
	uint32_t m_callsSinceGiveBack;
	uint32_t m_framesPerSecond;
	PlayClock m_clock;

	uint32_t m_stalls;
	uint32_t m_framesGivenBack;
	uint32_t m_framesSkipped;
};

} // namespace NetAuthority
