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

// TheSuperHackers @feature tedovichka 21/12/2026 The replay of a match, played by the game server as a match without players
// that spectators watch: playReplay=<file> in its config. The server takes the orders from the replay instead of from players,
// at the speed of the game, sends its broadcast as for any match, and ends with the replay. It holds the game at its start,
// with the world of its first frame in the broadcast, until a spectator watches: the lobby, or its game node, writes
// <config>.watched once its relay has one. A server that held the game for waitForPlayersSeconds ends it.
//
// The game is that of the match only on the build that recorded it, with the same data and settings of the logic. The live
// server that writes the replay of a match writes notes beside it (NetAuthority/ReplayNotes.h): its build, those settings,
// and where its time stopped the queue of path searches. The playback refuses another build, other data or other settings,
// and stops the queue where the live server did.
//
// TheSuperHackers @feature tedovichka 22/12/2026 The spectator pauses the playback, plays it 2, 4 or 8 times as fast, and goes
// to any moment of it (NetAuthority/PlaybackControl.h, <config>.control). Faster, each frame of the server steps the logic
// that many times and the broadcast shows the last of them. Ahead, the server steps the logic alone, as fast as it can, and
// the broadcast stands until it is there, then goes on with a keyframe. Back, the Linux server goes on from a snapshot:
// every playbackSnapshotSeconds of the game a fork of the server stops at that moment and waits, its memory shared with the
// server until either changes it. The server that plays sends the snapshot at or before the moment the order to play on,
// and ends; the snapshot forks the server that plays on from there, which connects to the relay again and runs the logic
// ahead to the moment, while the snapshot waits on. The first process, which the node or the lobby watches, is the snapshot
// of the start: it ends, and with it every snapshot, when the server that plays ends. A playback that keeps snapshots stands
// at its end until its spectator goes back or the lobby ends it. Elsewhere it goes ahead only, and ends at its end.
//
// TheSuperHackers @feature tedovichka 28/12/2026 Stepping the logic of half an hour takes a minute or more, late in a big match
// 5 ms a step. So the match keeps each of its autosaves (ServerSaves.h) as a key of its replay, <replay>.keys/<logic frame>-<where
// the orders go on in the file of the replay>.key, and a playback that has them goes on from the key before the moment, half a
// minute of the game away at most. A load needs a process without a game: the loader, a fork that waits from before the game
// of the replay starts, with the data of the game loaded, and forks a server for each key it is told to play on from. Of the
// place where the playback stands, its snapshots and the keys, a seek takes the one it reaches the moment from first.

#pragma once

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "PlaybackControl.h"
#include "ReplayNotes.h"

class ServerReplay
{
public:
	/// The live match that writes its replay to replayPath writes its notes to <replayPath>.notes, from here on. The settings
	/// are the lines of its config that the logic runs with, "key=value\n" each.
	static bool startNotes(const std::string& replayPath, const std::string& logicSettings);
	static void stopNotes();

	ServerReplay();
	~ServerReplay();

	/// The replay at path, with its notes beside it: false with why when it does not play here, or not with these settings.
	bool open(const std::string& path, const std::string& logicSettings, std::string& error);
	bool isOpen() const { return m_open; }
	/// The settings of the logic of the match, as its notes give them; empty without notes.
	const std::string& getSettings() const { return m_notes.getSettings(); }
	/// Starts the game of the replay, as RecorderClass::startLiveGame starts a live one: the next update of the logic loads it.
	bool start();

	/// The folder of the keys of a replay, and the key of a logic frame in it, whose orders go on at that place of its file.
	static std::string keyFolderOf(const std::string& replayPath) { return replayPath + ".keys"; }
	static std::string keyNameOf(unsigned frame, int orderPosition);
	/// Before start: forks the loader, where there are snapshots. Returns true in a server that the loader forked to play on
	/// from a key: it loads getKeyPath() after start, and calls startedFromKey once the world is there, keyFailed when it is not.
	bool forkLoader();
	const std::string& getKeyPath() const { return m_keyPath; }
	bool startedFromKey();
	/// The key is broken: it goes, and the playback goes on from the next best place. Does not return.
	void keyFailed();
	/// Once a frame of the server, before the update of the logic: whether the game stands at its start, waiting for a
	/// spectator. It looks for <configPath>.watched once a second.
	bool isHeld(const std::string& configPath, unsigned serverFrame, unsigned framesPerSecond);
	/// The frames of the server it has stood so far.
	unsigned getHeldFrames() const { return m_heldFrames; }
	/// The game of the replay is over: the replay ended it, or its orders ran out and the logic reached the length that its
	/// header gives, which the header of the replay of a server that was killed has from up to 30 seconds before.
	bool hasEnded();
	/// The logic frames of the match as the header of its replay gives them, 0 when it does not.
	unsigned getLength() const { return m_frames; }
	void close();

	/// What the game server does for the snapshots (Linux): snapshot, in the fork that becomes one, lets the connection to
	/// the relay go; sequence gives the sequence of the broadcast; resume, in the fork that plays on from a snapshot,
	/// continues the broadcast after that sequence. framesApart: the logic frames between two snapshots, 0 for none; most:
	/// the snapshots kept at once, beside the one of the start: more go, those that leave the smallest gap first.
	void setSnapshots(unsigned framesApart, unsigned most, const std::function<void()>& snapshot,
		const std::function<uint32_t()>& sequence, const std::function<void(uint32_t)>& resume);
	/// Once a frame of the server, before the update of the logic, once a spectator watches: reads what he asks from
	/// <configPath>.control (ten times a second), makes the snapshots, and runs the logic ahead. Returns whether the logic
	/// steps once more in this frame, as in any game: false while the playback pauses, stands at its end, or seeks a moment
	/// ahead. step runs one step of the logic that the broadcast does not show: with keepState the events of the state of
	/// the game go out with the next frame of the broadcast, without it none. A server that goes back ends here, and its
	/// snapshot, or the loader with a key, plays on.
	bool advance(const std::string& configPath, unsigned serverFrame, const std::function<void(bool keepState)>& step);
	/// The playback seeks a moment ahead: the broadcast stands, without keyframes.
	bool isSeeking() const { return m_seeking; }
	/// The spectator sees this frame, or one of the next seconds: false while a seek is far from where it goes.
	bool isNearShown() const;
	/// Once after a seek, and in a server that plays on from a snapshot: a keyframe is due.
	bool takeKeyframeWanted();
	/// Once after what the spectator sees of the playback changed: the event of the broadcast that tells it (ReplicatedPlayback).
	bool takeStateChanged();
	void writeStateEvent(std::vector<uint8_t>& out) const;
	/// For the status of the game: {"frame":..,"length":..,"speed":..,"paused":..,"ended":..,"seeking":..,"back":..}.
	std::string statusJson() const;

private:
	static void noteStop(unsigned frame, unsigned call, unsigned taken);
	static int playedStop(unsigned frame, unsigned call);

	void readControl(const std::string& configPath);
	void seekTo(unsigned frame);
	/// How long one more step of the logic takes here, as the steps of the last seeks and faster stretches took.
	double stepMs() const;
	bool atEnd() const;
	bool snapshotsOn() const;
	void beginSnapshots();
	void makeSnapshotIfDue();
	/// The process stops here as a snapshot of the frame and waits. Returns only in a fork that plays on from it.
	void serveSnapshot(unsigned frame, int filePosition, bool supervisor);
	void resumeFrom(int filePosition, const std::string& order);
	void takeOrder(const std::string& order);
	/// The loader waits for the orders of the servers that go to a key. Returns only in a fork that plays on from one.
	void serveLoader();
	/// Hands over to the snapshot or the key that reaches the frame first, and ends; false for none, or when this server
	/// reaches it before them (canStay: it stands before the frame).
	bool handOver(unsigned frame, bool canStay);
	void dropSnapshots(bool all);
	void checkSupervisor();

	std::string m_path;
	NetAuthority::ReplayNotes m_notes;
	bool m_hasNotes;
	unsigned m_frames;
	bool m_open;
	bool m_started;
	bool m_wasInGame;
	bool m_watched;
	unsigned m_heldFrames;

	NetAuthority::PlaybackControl m_control;   ///< What the spectator asked last
	uint32_t m_seekCountDone;
	bool m_seeking;
	unsigned m_seekTarget;
	bool m_ended;                ///< It stands at its end
	bool m_keyframeWanted;
	bool m_stateChanged;
	uint64_t m_controlReadMs;
	unsigned m_snapshotFrames;   ///< Between two snapshots, 0 for none
	unsigned m_maxSnapshots;
	unsigned m_nextSnapshot;
	bool m_snapshotsBegun;
	std::string m_snapshotFolder;
	bool m_loader;               ///< The loader waits, for the keys
	std::string m_keyPath;       ///< The key that this server plays on from
	int m_keyPosition;
	std::string m_keyOrder;
	double m_stepMs;
	uint64_t m_progressToldMs;
	int m_lifeRead;              ///< Ends with the snapshot of the start: then every other process ends too
	int m_lifeWrite;             ///< Held by the snapshot of the start alone
	uint64_t m_lifeCheckedMs;
	std::function<void()> m_onSnapshot;
	std::function<uint32_t()> m_sequence;
	std::function<void(uint32_t)> m_onResume;
};

#endif // RTS_HAS_AUTHORITATIVE_SERVER
