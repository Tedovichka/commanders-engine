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

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#ifdef RTS_HAS_AUTHORITATIVE_SERVER

#include "GameNetwork/ServerReplay.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__linux__)
#include <cerrno>
#include <csignal>
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "gitinfo.h"

#include "Common/GlobalData.h"
#include "Common/Recorder.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/NetAuthorityEngine.h"

namespace
{

/// The notes of the live match, while it writes its replay.
FILE* s_liveNotes = nullptr;
/// The replay that plays, for the stops of its queue of path searches.
const NetAuthority::ReplayNotes* s_playedNotes = nullptr;

bool readFile(const std::string& path, std::string& out)
{
	FILE* file = std::fopen(path.c_str(), "rb");
	if (file == nullptr)
		return false;
	char buffer[16 * 1024];
	size_t read;
	while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
		out.append(buffer, read);
	std::fclose(file);
	return true;
}

/// The same build: one commit given at least as far as the shorter of the two.
bool sameBuild(const std::string& a, const std::string& b)
{
	const size_t shorter = a.size() < b.size() ? a.size() : b.size();
	return shorter >= 7 && a.compare(0, shorter, b, 0, shorter) == 0;
}

uint64_t steadyMs()
{
	return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now().time_since_epoch()).count());
}

/// How long the steps of the logic ahead take of one frame of the server, which goes on with the relay and the control.
const uint64_t SEEK_MS_PER_FRAME = 40;
/// How often a seek tells the spectator how far it is.
const uint64_t SEEK_PROGRESS_MS = 200;
/// What going on elsewhere takes before its first step of the logic: from a snapshot, and from a key, which it loads.
const double SNAPSHOT_MS = 30.0;
const double KEY_MS = 700.0;
/// The snapshots of a playback that has keys: those nearest to where it plays.
const unsigned SNAPSHOTS_BESIDE_KEYS = 4;

#if defined(__linux__)
/// The exit of a server that went on in a snapshot, and of a snapshot whose first process went away: neither ends the game.
const int EXIT_PLAYS_ON = 113;
const int EXIT_SNAPSHOT = 114;

struct SnapshotFifo
{
	unsigned frame;
	int pid;
	std::string path;
};

/// The snapshots of the folder by their frames: <frame of 10 digits>-<pid>, a FIFO each.
std::vector<SnapshotFifo> listSnapshots(const std::string& folder)
{
	std::vector<SnapshotFifo> out;
	DIR* dir = opendir(folder.c_str());
	if (dir == nullptr)
		return out;
	while (dirent* entry = readdir(dir))
	{
		unsigned frame;
		int pid;
		if (std::sscanf(entry->d_name, "%10u-%d", &frame, &pid) != 2 || pid <= 0)
			continue;
		SnapshotFifo snapshot;
		snapshot.frame = frame;
		snapshot.pid = pid;
		snapshot.path = folder + "/" + entry->d_name;
		out.push_back(snapshot);
	}
	closedir(dir);
	std::sort(out.begin(), out.end(), [](const SnapshotFifo& a, const SnapshotFifo& b) { return a.frame < b.frame; });
	return out;
}

struct ReplayKey
{
	unsigned frame;
	int position;
};

/// The keys of the folder. They may come while the replay plays: the node fetches them after it.
std::vector<ReplayKey> listKeys(const std::string& folder)
{
	std::vector<ReplayKey> out;
	DIR* dir = opendir(folder.c_str());
	if (dir == nullptr)
		return out;
	while (dirent* entry = readdir(dir))
	{
		ReplayKey key;
		int length = 0;
		if (std::sscanf(entry->d_name, "%10u-%10d.key%n", &key.frame, &key.position, &length) == 2 && length > 0
			&& entry->d_name[length] == '\0' && key.position >= 0)
			out.push_back(key);
	}
	closedir(dir);
	std::sort(out.begin(), out.end(), [](const ReplayKey& a, const ReplayKey& b) { return a.frame < b.frame; });
	return out;
}

/// Writes one line into a FIFO that a waiting process reads; false when nobody does.
bool tellFifo(const std::string& path, const std::string& line)
{
	const int fifo = ::open(path.c_str(), O_WRONLY | O_NONBLOCK);
	if (fifo < 0)
		return false;
	// A process that ends meanwhile must not end this server with SIGPIPE, which a game of the host of game servers takes.
	void (*before)(int) = std::signal(SIGPIPE, SIG_IGN);
	const bool sent = ::write(fifo, line.data(), line.size()) == static_cast<ssize_t>(line.size());
	std::signal(SIGPIPE, before);
	::close(fifo);
	return sent;
}
#endif

} // namespace

bool ServerReplay::startNotes(const std::string& replayPath, const std::string& logicSettings)
{
	stopNotes();
	const std::string path = replayPath + ".notes";
	s_liveNotes = std::fopen(path.c_str(), "w");
	if (s_liveNotes == nullptr)
		return false;
	const std::string header = NetAuthority::ReplayNotes::header(GitShortSHA1, logicSettings);
	std::fputs(header.c_str(), s_liveNotes);
	std::fflush(s_liveNotes);
	Pathfinder::setQueueStops(noteStop, nullptr);
	return true;
}

void ServerReplay::stopNotes()
{
	if (s_liveNotes == nullptr)
		return;
	Pathfinder::setQueueStops(nullptr, nullptr);
	std::fclose(s_liveNotes);
	s_liveNotes = nullptr;
}

// A stop goes to the disk at once, as the orders of the frame did: a server that is killed leaves notes that go as far as
// its replay.
void ServerReplay::noteStop(unsigned frame, unsigned call, unsigned taken)
{
	if (s_liveNotes == nullptr)
		return;
	const std::string line = NetAuthority::ReplayNotes::stopLine(frame, call, taken);
	std::fputs(line.c_str(), s_liveNotes);
	std::fflush(s_liveNotes);
}

int ServerReplay::playedStop(unsigned frame, unsigned call)
{
	if (s_playedNotes == nullptr)
		return -1;
	return static_cast<int>(s_playedNotes->stopOf(frame, call));
}

ServerReplay::ServerReplay()
	: m_hasNotes(false)
	, m_frames(0)
	, m_open(false)
	, m_started(false)
	, m_wasInGame(false)
	, m_watched(false)
	, m_heldFrames(0)
	, m_seekCountDone(0)
	, m_seeking(false)
	, m_seekTarget(0)
	, m_ended(false)
	, m_keyframeWanted(false)
	, m_stateChanged(false)
	, m_controlReadMs(0)
	, m_snapshotFrames(0)
	, m_maxSnapshots(0)
	, m_nextSnapshot(0)
	, m_snapshotsBegun(false)
	, m_loader(false)
	, m_keyPosition(-1)
	, m_stepMs(0.0)
	, m_progressToldMs(0)
	, m_lifeRead(-1)
	, m_lifeWrite(-1)
	, m_lifeCheckedMs(0)
{
}

ServerReplay::~ServerReplay()
{
	close();
}

bool ServerReplay::open(const std::string& path, const std::string& logicSettings, std::string& error)
{
	close();
	RecorderClass::ReplayHeader header;
	if (!TheRecorder->readReplayHeader(header, AsciiString(path.c_str()), FALSE))
	{
		error = "\"" + path + "\" is no replay of a match of this game";
		return false;
	}
	// The world of the replay is the one its orders make out of the data it was played with.
	if (header.iniCRC != TheGlobalData->m_iniCRC)
	{
		char text[160];
		std::snprintf(text, sizeof(text), "the replay was played with other data of the game, of the checksum %08X, not %08X",
			static_cast<unsigned>(header.iniCRC), static_cast<unsigned>(TheGlobalData->m_iniCRC));
		error = text;
		return false;
	}
	std::string text;
	m_hasNotes = readFile(path + ".notes", text);
	if (m_hasNotes)
	{
		m_notes = NetAuthority::ReplayNotes();
		std::string problem;
		if (!m_notes.parse(text, problem))
		{
			error = "the notes of the replay are broken: " + problem;
			return false;
		}
		if (!sameBuild(m_notes.getBuild(), GitShortSHA1))
		{
			error = "the replay was played by the build " + m_notes.getBuild() + ", this is " + GitShortSHA1;
			return false;
		}
		if (m_notes.getSettings() != logicSettings)
		{
			error = "the match ran with other settings of the logic than this config: " + m_notes.getSettings();
			return false;
		}
		AuthorityLog("the replay was played by build %s, its time stopped the queue of path searches %u times",
			m_notes.getBuild().c_str(), static_cast<unsigned>(m_notes.getStopCount()));
	}
	else
	{
		AuthorityLog("the replay has no notes: its build and settings are not checked, and the game may go otherwise where the "
			"time of the live server stopped the queue of path searches");
	}
	m_path = path;
	m_frames = header.frameCount;
	m_open = true;
	return true;
}

bool ServerReplay::start()
{
	if (!m_open || m_started)
		return false;
	if (!TheRecorder->simulateReplay(AsciiString(m_path.c_str())))
		return false;
	// The queue stops where it stopped in the match: a stop the notes do not have is no stop of the time.
	s_playedNotes = &m_notes;
	Pathfinder::setQueueStops(nullptr, playedStop);
	m_started = true;
	return true;
}

bool ServerReplay::isHeld(const std::string& configPath, unsigned serverFrame, unsigned framesPerSecond)
{
	if (!m_started || m_watched)
		return false;
	// The first updates load the map: the world of the start is what the broadcast shows while the game stands.
	if (!TheGameLogic->isInGame())
		return false;
	if (m_heldFrames == 0 || (framesPerSecond > 0 && serverFrame % framesPerSecond == 0))
	{
		const std::string path = configPath + ".watched";
		if (FILE* file = std::fopen(path.c_str(), "r"))
		{
			std::fclose(file);
			m_watched = true;
			AuthorityLog("a spectator watches after %.1f s, the replay plays", framesPerSecond > 0 ? static_cast<double>(m_heldFrames) / framesPerSecond : 0.0);
			return false;
		}
	}
	if (m_heldFrames == 0)
		AuthorityLog("the replay stands at its start until a spectator watches");
	++m_heldFrames;
	return true;
}

bool ServerReplay::atEnd() const
{
	// The orders ran out: the game goes on to the length of the match, as it went on without orders then.
	return TheGameLogic->isInGame() && !TheRecorder->isPlaybackInProgress() && TheGameLogic->getFrame() >= m_frames;
}

bool ServerReplay::hasEnded()
{
	if (!m_started)
		return false;
	if (TheGameLogic->isInGame())
	{
		m_wasInGame = true;
		if (!atEnd())
			return false;
		// With snapshots the spectator may go back from the end: it stands there.
		if (m_snapshotsBegun)
		{
			if (!m_ended)
			{
				AuthorityLog("the replay stands at its end, logic frame %u", static_cast<unsigned>(TheGameLogic->getFrame()));
				m_ended = true;
				m_stateChanged = true;
			}
			return false;
		}
		return true;
	}
	return m_wasInGame;
}

void ServerReplay::setSnapshots(unsigned framesApart, unsigned most, const std::function<void()>& snapshot,
	const std::function<uint32_t()>& sequence, const std::function<void(uint32_t)>& resume)
{
	m_snapshotFrames = framesApart;
	m_maxSnapshots = most;
	m_onSnapshot = snapshot;
	m_sequence = sequence;
	m_onResume = resume;
}

bool ServerReplay::snapshotsOn() const
{
#if defined(__linux__)
	return m_snapshotFrames > 0 && m_maxSnapshots > 0;
#else
	return false;
#endif
}

void ServerReplay::readControl(const std::string& configPath)
{
	const uint64_t now = steadyMs();
	if (now - m_controlReadMs < 100)
		return;
	m_controlReadMs = now;
	std::string text;
	if (!readFile(configPath + ".control", text))
		return;
	NetAuthority::PlaybackControl control = m_control;
	control.parse(text);
	if (control == m_control)
		return;
	if (control.paused != m_control.paused || control.speed != m_control.speed)
	{
		AuthorityLog("the spectator %s the replay at %u times its speed", control.paused ? "paused" : "plays", static_cast<unsigned>(control.speed));
		m_stateChanged = true;
	}
	m_control = control;
	if (control.seekCount != m_seekCountDone)
	{
		m_seekCountDone = control.seekCount;
		seekTo(control.seekFrame);
	}
}

void ServerReplay::seekTo(unsigned frame)
{
	if (m_frames > 0 && frame > m_frames)
		frame = m_frames;
	const unsigned now = TheGameLogic->getFrame();
	AuthorityLog("the spectator goes from logic frame %u to %u", now, frame);
	m_stateChanged = true;
	m_progressToldMs = steadyMs();
	// A server that hands over to a snapshot or a key ends in handOver.
	handOver(frame, frame >= now);
	if (frame < now)
	{
		AuthorityLog("the replay cannot go back: it goes on from logic frame %u", now);
		m_seeking = false;
		m_keyframeWanted = true;
		return;
	}
	m_ended = m_ended && frame == now;
	m_seekTarget = frame;
	m_seeking = frame > now;
	if (!m_seeking)
		m_keyframeWanted = true;
}

bool ServerReplay::advance(const std::string& configPath, unsigned serverFrame, const std::function<void(bool keepState)>& step)
{
	(void)serverFrame;
	if (!m_started || !TheGameLogic->isInGame())
		return true;
	// A fork that plays on from a snapshot comes back out of beginSnapshots or makeSnapshotIfDue, with the state of the
	// server that handed over to it.
	if (snapshotsOn() && !m_snapshotsBegun)
		beginSnapshots();
	checkSupervisor();
	readControl(configPath);
	makeSnapshotIfDue();
	if (m_seeking)
	{
		const uint64_t start = steadyMs();
		unsigned steps = 0;
		while (m_seeking && TheGameLogic->getFrame() + 1 < m_seekTarget && steadyMs() - start < SEEK_MS_PER_FRAME)
		{
			makeSnapshotIfDue();
			if (!m_seeking)
				break;
			step(false);
			++steps;
			if (atEnd())
				m_seekTarget = TheGameLogic->getFrame();
		}
		if (steps > 0)
		{
			const double each = static_cast<double>(steadyMs() - start) / steps;
			m_stepMs = m_stepMs > 0.0 ? m_stepMs * 0.9 + each * 0.1 : each;
		}
		if (steadyMs() - m_progressToldMs >= SEEK_PROGRESS_MS)
		{
			m_progressToldMs = steadyMs();
			m_stateChanged = true;
		}
		makeSnapshotIfDue();
		if (!m_seeking)
			return !m_control.paused && !m_ended;
		if (TheGameLogic->getFrame() + 1 < m_seekTarget)
			return false;
		AuthorityLog("the replay is at logic frame %u", static_cast<unsigned>(m_seekTarget));
		m_seeking = false;
		m_keyframeWanted = true;
		m_stateChanged = true;
		// The last step of the seek is the step of this frame, which the broadcast shows; a seek to where it stands has none.
		return TheGameLogic->getFrame() < m_seekTarget;
	}
	if (m_control.paused || m_ended)
		return false;
	for (uint32_t i = 1; i < m_control.speed && !atEnd(); ++i)
	{
		step(true);
		makeSnapshotIfDue();
		if (m_seeking || m_control.paused)
			return false;
	}
	return !atEnd() || !m_snapshotsBegun;
}

bool ServerReplay::takeKeyframeWanted()
{
	const bool wanted = m_keyframeWanted && !m_seeking;
	if (wanted)
		m_keyframeWanted = false;
	return wanted;
}

bool ServerReplay::takeStateChanged()
{
	const bool changed = m_stateChanged;
	m_stateChanged = false;
	return changed;
}

void ServerReplay::writeStateEvent(std::vector<uint8_t>& out) const
{
	ReplicatedPlayback playback;
	playback.length = m_frames;
	playback.speed = m_control.speed;
	playback.paused = m_control.paused;
	playback.ended = m_ended;
	playback.seeking = m_seeking;
	playback.canGoBack = m_snapshotsBegun;
	playback.seekFrame = m_seeking ? m_seekTarget : 0;
	playback.seekAt = m_seeking ? TheGameLogic->getFrame() : 0;
	WritePlaybackEvent(playback, out);
}

std::string ServerReplay::statusJson() const
{
	char text[192];
	std::snprintf(text, sizeof(text), "{\"frame\":%u,\"length\":%u,\"speed\":%u,\"paused\":%s,\"ended\":%s,\"seeking\":%s,\"back\":%s}",
		static_cast<unsigned>(TheGameLogic->getFrame()), m_frames, static_cast<unsigned>(m_control.speed), m_control.paused ? "true" : "false",
		m_ended ? "true" : "false", m_seeking ? "true" : "false", m_snapshotsBegun ? "true" : "false");
	return text;
}

std::string ServerReplay::keyNameOf(unsigned frame, int orderPosition)
{
	char name[40];
	std::snprintf(name, sizeof(name), "%010u-%010d.key", frame, orderPosition);
	return name;
}

bool ServerReplay::isNearShown() const
{
	const unsigned NEAR_FRAMES = 5 * LOGICFRAMES_PER_SECOND;
	return !m_seeking || TheGameLogic->getFrame() + NEAR_FRAMES >= m_seekTarget;
}

double ServerReplay::stepMs() const
{
	// A replay that was not stepped yet: what the logic of a match takes in its first half.
	return m_stepMs > 0.0 ? std::max(0.2, m_stepMs) : 2.0;
}

#if defined(__linux__)

bool ServerReplay::forkLoader()
{
	if (!snapshotsOn() || !m_open || m_started)
		return false;
	m_snapshotFolder = m_path + ".snapshots";
	mkdir(m_snapshotFolder.c_str(), 0700);
	const std::string path = m_snapshotFolder + "/loader";
	unlink(path.c_str());
	int life[2];
	if (mkfifo(path.c_str(), 0600) != 0 || pipe(life) != 0)
	{
		AuthorityLog("no loader for the keys of the replay: %s", std::strerror(errno));
		return false;
	}
	std::fflush(nullptr);
	const pid_t pid = fork();
	if (pid < 0)
	{
		AuthorityLog("no loader for the keys of the replay: cannot fork, %s", std::strerror(errno));
		::close(life[0]);
		::close(life[1]);
		return false;
	}
	m_loader = true;
	m_lifeRead = life[0];
	if (pid > 0)
	{
		m_lifeWrite = life[1];
		return false;
	}
	::close(life[1]);
	if (m_onSnapshot)
		m_onSnapshot();
	serveLoader();
	return true;
}

void ServerReplay::serveLoader()
{
	const std::string path = m_snapshotFolder + "/loader";
	const int fifo = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
	if (fifo < 0)
		_exit(EXIT_SNAPSHOT);
	std::string orders;
	for (;;)
	{
		pollfd fds[2];
		fds[0].fd = fifo;
		fds[0].events = POLLIN;
		fds[0].revents = 0;
		fds[1].fd = m_lifeRead;
		fds[1].events = POLLIN;
		fds[1].revents = 0;
		poll(fds, 2, 1000);
		if ((fds[1].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
			_exit(EXIT_SNAPSHOT);
		int status = 0;
		while (waitpid(-1, &status, WNOHANG) > 0)
		{
		}
		if ((fds[0].revents & POLLIN) == 0)
			continue;
		char buffer[256];
		const ssize_t read = ::read(fifo, buffer, sizeof(buffer));
		if (read > 0)
			orders.append(buffer, static_cast<size_t>(read));
		size_t end;
		while ((end = orders.find('\n')) != std::string::npos)
		{
			const std::string line = orders.substr(0, end);
			orders.erase(0, end + 1);
			unsigned frame = 0;
			int position = 0;
			int length = 0;
			if (std::sscanf(line.c_str(), "key %u %d %n", &frame, &position, &length) != 2 || length <= 0)
				continue;
			std::fflush(nullptr);
			if (fork() != 0)
				continue;
			::close(fifo);
			m_keyPath = keyFolderOf(m_path) + "/" + keyNameOf(frame, position);
			m_keyPosition = position;
			m_keyOrder = line.substr(static_cast<size_t>(length));
			return;
		}
	}
}

bool ServerReplay::startedFromKey()
{
	if (!TheRecorder->continuePlaybackAt(m_keyPosition, TheGameLogic->getFrame()))
		return false;
	m_watched = true;
	m_wasInGame = true;
	m_snapshotsBegun = true;
	AuthorityLog("playing on from the key of logic frame %u", static_cast<unsigned>(TheGameLogic->getFrame()));
	takeOrder(m_keyOrder);
	return true;
}

void ServerReplay::keyFailed()
{
	AuthorityLog("the key \"%s\" is broken: it goes", m_keyPath.c_str());
	unlink(m_keyPath.c_str());
	// The order as it was, without a place of this server: the next best key or a snapshot takes it.
	unsigned sequence = 0;
	unsigned paused = 0;
	unsigned speed = 1;
	std::sscanf(m_keyOrder.c_str(), "go %u %u %u %u %u", &m_seekTarget, &sequence, &m_seekCountDone, &paused, &speed);
	m_control.paused = paused != 0;
	m_control.speed = NetAuthority::playbackSpeedOf(speed);
	m_sequence = [sequence]() { return static_cast<uint32_t>(sequence); };
	m_snapshotsBegun = true;
	handOver(m_seekTarget, false);
	AuthorityLog("the replay cannot go on from anywhere");
	std::fflush(nullptr);
	_exit(1);
}

void ServerReplay::beginSnapshots()
{
	m_snapshotsBegun = true;
	m_snapshotFolder = m_path + ".snapshots";
	for (const SnapshotFifo& old : listSnapshots(m_snapshotFolder))
		unlink(old.path.c_str());
	mkdir(m_snapshotFolder.c_str(), 0700);
	int life[2];
	// The loader has the end of the pipe that reads already.
	const bool piped = m_lifeWrite >= 0;
	life[0] = m_lifeRead;
	life[1] = m_lifeWrite;
	if (prctl(PR_SET_CHILD_SUBREAPER, 1) != 0 || (!piped && pipe(life) != 0))
	{
		AuthorityLog("no snapshots of the replay: %s", std::strerror(errno));
		m_snapshotsBegun = false;
		m_snapshotFrames = 0;
		return;
	}
	const unsigned frame = TheGameLogic->getFrame();
	const int position = TheRecorder->getPlaybackFilePosition();
	std::fflush(nullptr);
	const pid_t pid = fork();
	if (pid < 0)
	{
		AuthorityLog("no snapshots of the replay: cannot fork, %s", std::strerror(errno));
		::close(life[0]);
		::close(life[1]);
		m_lifeRead = -1;
		m_lifeWrite = -1;
		m_snapshotsBegun = false;
		m_snapshotFrames = 0;
		return;
	}
	if (pid == 0)
	{
		// The server that plays. The first process keeps the end of the pipe that writes, and ends it when it ends.
		::close(life[1]);
		m_lifeRead = life[0];
		m_lifeWrite = -1;
		m_nextSnapshot = frame + m_snapshotFrames;
		m_stateChanged = true;
		AuthorityLog("snapshots of the replay every %u logic frames, %u at most, in %s", m_snapshotFrames, m_maxSnapshots, m_snapshotFolder.c_str());
		return;
	}
	// The first process stays the snapshot of the start, and ends with the server that plays.
	m_lifeRead = life[0];
	m_lifeWrite = life[1];
	if (m_onSnapshot)
		m_onSnapshot();
	serveSnapshot(frame, position, true);
}

void ServerReplay::makeSnapshotIfDue()
{
	if (!m_snapshotsBegun || m_lifeWrite >= 0 || TheGameLogic->getFrame() < m_nextSnapshot)
		return;
	const unsigned frame = TheGameLogic->getFrame();
	m_nextSnapshot = (frame / m_snapshotFrames + 1) * m_snapshotFrames;
	// After a seek back the playback comes by moments it has snapshots of already.
	for (const SnapshotFifo& snapshot : listSnapshots(m_snapshotFolder))
	{
		if (snapshot.frame + m_snapshotFrames / 2 > frame && snapshot.frame < frame + m_snapshotFrames / 2)
			return;
	}
	const int position = TheRecorder->getPlaybackFilePosition();
	std::fflush(nullptr);
	const pid_t pid = fork();
	if (pid < 0)
	{
		AuthorityLog("no snapshot of logic frame %u: cannot fork, %s", frame, std::strerror(errno));
		return;
	}
	if (pid > 0)
	{
		dropSnapshots(false);
		return;
	}
	if (m_onSnapshot)
		m_onSnapshot();
	serveSnapshot(frame, position, false);
}

void ServerReplay::serveSnapshot(unsigned frame, int filePosition, bool supervisor)
{
	char name[48];
	std::snprintf(name, sizeof(name), "/%010u-%d", frame, static_cast<int>(getpid()));
	const std::string path = m_snapshotFolder + name;
	if (mkfifo(path.c_str(), 0600) != 0 && !supervisor)
		_exit(EXIT_SNAPSHOT);
	const int fifo = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
	if (fifo < 0 && !supervisor)
		_exit(EXIT_SNAPSHOT);
	std::string order;
	for (;;)
	{
		pollfd fds[2];
		fds[0].fd = fifo;
		fds[0].events = POLLIN;
		fds[0].revents = 0;
		fds[1].fd = m_lifeRead;
		fds[1].events = POLLIN;
		fds[1].revents = 0;
		poll(fds, supervisor ? 1 : 2, supervisor ? 200 : 1000);
		// The first process went away: the node or the lobby ended the game.
		if (!supervisor && (fds[1].revents & (POLLIN | POLLHUP | POLLERR)) != 0)
			_exit(EXIT_SNAPSHOT);
		int status = 0;
		pid_t done;
		while ((done = waitpid(-1, &status, WNOHANG)) > 0)
		{
			if (!supervisor)
				continue;
			// A server that played on elsewhere, or a snapshot, ends without the game; any other end of a server is its end.
			const bool aside = (WIFEXITED(status) && (WEXITSTATUS(status) == EXIT_PLAYS_ON || WEXITSTATUS(status) == EXIT_SNAPSHOT))
				|| (WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
			if (aside)
				continue;
			const int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
			m_lifeWrite = -1;
			dropSnapshots(true);
			if (fifo >= 0)
				::close(fifo);
			unlink(path.c_str());
			unlink((m_snapshotFolder + "/loader").c_str());
			rmdir(m_snapshotFolder.c_str());
			_exit(code);
		}
		if (fifo < 0 || (fds[0].revents & POLLIN) == 0)
			continue;
		char buffer[256];
		const ssize_t read = ::read(fifo, buffer, sizeof(buffer));
		if (read > 0)
			order.append(buffer, static_cast<size_t>(read));
		size_t end;
		while ((end = order.find('\n')) != std::string::npos)
		{
			const std::string line = order.substr(0, end);
			order.erase(0, end + 1);
			std::fflush(nullptr);
			const pid_t child = fork();
			if (child == 0)
			{
				::close(fifo);
				resumeFrom(filePosition, line);
				return;
			}
		}
	}
}

void ServerReplay::resumeFrom(int filePosition, const std::string& order)
{
	// The fork of a snapshot plays on: it holds no end of the pipe that writes, and its file of the replay is its own.
	if (m_lifeWrite >= 0)
	{
		::close(m_lifeWrite);
		m_lifeWrite = -1;
	}
	if (!TheRecorder->reopenPlaybackFile(filePosition))
	{
		AuthorityLog("the snapshot of logic frame %u cannot read its replay again", static_cast<unsigned>(TheGameLogic->getFrame()));
		_exit(1);
	}
	AuthorityLog("playing on from the snapshot of logic frame %u", static_cast<unsigned>(TheGameLogic->getFrame()));
	takeOrder(order);
}

/// What the server that handed over to this one was asked: the moment to go to, and how the playback plays.
void ServerReplay::takeOrder(const std::string& order)
{
	unsigned target = 0;
	unsigned sequence = 0;
	unsigned seekCount = 0;
	unsigned paused = 0;
	unsigned speed = 1;
	std::sscanf(order.c_str(), "go %u %u %u %u %u", &target, &sequence, &seekCount, &paused, &speed);
	m_control.paused = paused != 0;
	m_control.speed = NetAuthority::playbackSpeedOf(speed);
	m_control.seekFrame = target;
	m_control.seekCount = seekCount;
	m_seekCountDone = seekCount;
	m_controlReadMs = 0;
	m_ended = false;
	const unsigned frame = TheGameLogic->getFrame();
	m_seekTarget = target;
	m_seeking = target > frame;
	m_keyframeWanted = true;
	m_stateChanged = true;
	m_lifeCheckedMs = 0;
	m_nextSnapshot = (frame / m_snapshotFrames + 1) * m_snapshotFrames;
	m_progressToldMs = steadyMs();
	if (m_onResume)
		m_onResume(sequence);
}

bool ServerReplay::handOver(unsigned frame, bool canStay)
{
	if (!m_snapshotsBegun || m_lifeWrite >= 0)
		return false;
	char order[96];
	std::snprintf(order, sizeof(order), "go %u %u %u %u %u\n", frame, m_sequence ? static_cast<unsigned>(m_sequence()) : 0u,
		static_cast<unsigned>(m_seekCountDone), m_control.paused ? 1u : 0u, static_cast<unsigned>(m_control.speed));
	const unsigned now = TheGameLogic->getFrame();
	std::vector<SnapshotFifo> snapshots = listSnapshots(m_snapshotFolder);
	std::vector<ReplayKey> keys;
	if (m_loader)
		keys = listKeys(keyFolderOf(m_path));
	const auto after = [frame](const auto& place) { return place.frame > frame; };
	snapshots.erase(std::remove_if(snapshots.begin(), snapshots.end(), after), snapshots.end());
	keys.erase(std::remove_if(keys.begin(), keys.end(), after), keys.end());
	// The last of each is the nearest before the frame; one that does not answer goes, and the next is tried.
	while (!snapshots.empty() || !keys.empty())
	{
		const double never = 1e30;
		const double bySnapshot = snapshots.empty() ? never : SNAPSHOT_MS + (frame - snapshots.back().frame) * stepMs();
		const double byKey = keys.empty() ? never : KEY_MS + (frame - keys.back().frame) * stepMs();
		if (canStay && frame >= now && (frame - now) * stepMs() <= std::min(bySnapshot, byKey))
			return false;
		if (bySnapshot <= byKey)
		{
			const SnapshotFifo snapshot = snapshots.back();
			snapshots.pop_back();
			if (!tellFifo(snapshot.path, order))
			{
				unlink(snapshot.path.c_str());
				continue;
			}
			AuthorityLog("going to logic frame %u from the snapshot of logic frame %u", frame, snapshot.frame);
		}
		else
		{
			const ReplayKey key = keys.back();
			keys.pop_back();
			char line[160];
			std::snprintf(line, sizeof(line), "key %u %d %s", key.frame, key.position, order);
			if (!tellFifo(m_snapshotFolder + "/loader", line))
			{
				// Without its loader no key plays on.
				keys.clear();
				m_loader = false;
				continue;
			}
			AuthorityLog("going to logic frame %u from the key of logic frame %u", frame, key.frame);
		}
		std::fflush(nullptr);
		_exit(EXIT_PLAYS_ON);
	}
	return false;
}

void ServerReplay::dropSnapshots(bool all)
{
	std::vector<SnapshotFifo> snapshots = listSnapshots(m_snapshotFolder);
	if (all)
	{
		for (const SnapshotFifo& snapshot : snapshots)
		{
			if (snapshot.pid != static_cast<int>(getpid()))
				kill(snapshot.pid, SIGKILL);
			unlink(snapshot.path.c_str());
		}
		return;
	}
	// Beside keys the playback needs those for a short way back only, and each takes memory: the farthest from here go.
	if (m_loader && !listKeys(keyFolderOf(m_path)).empty())
	{
		const unsigned now = TheGameLogic->getFrame();
		const auto away = [now](const SnapshotFifo& snapshot) { return snapshot.frame > now ? snapshot.frame - now : now - snapshot.frame; };
		while (snapshots.size() > std::min(m_maxSnapshots, SNAPSHOTS_BESIDE_KEYS) + 1)
		{
			// The first is the start, which stays.
			const size_t drop = away(snapshots[1]) > away(snapshots.back()) ? 1 : snapshots.size() - 1;
			kill(snapshots[drop].pid, SIGKILL);
			unlink(snapshots[drop].path.c_str());
			snapshots.erase(snapshots.begin() + static_cast<std::ptrdiff_t>(drop));
		}
		return;
	}
	// The first is the start, which stays; of the others the one whose neighbours are nearest goes, until few enough are left.
	while (snapshots.size() > m_maxSnapshots + 1)
	{
		size_t drop = 1;
		unsigned smallest = ~0u;
		for (size_t i = 1; i + 1 < snapshots.size(); ++i)
		{
			const unsigned gap = snapshots[i + 1].frame - snapshots[i - 1].frame;
			if (gap < smallest)
			{
				smallest = gap;
				drop = i;
			}
		}
		kill(snapshots[drop].pid, SIGKILL);
		unlink(snapshots[drop].path.c_str());
		snapshots.erase(snapshots.begin() + static_cast<std::ptrdiff_t>(drop));
	}
}

void ServerReplay::checkSupervisor()
{
	if (m_lifeRead < 0)
		return;
	const uint64_t now = steadyMs();
	if (now - m_lifeCheckedMs < 1000)
		return;
	m_lifeCheckedMs = now;
	// The snapshots that went, and those dropped, end as children of the server that made them.
	int status = 0;
	while (waitpid(-1, &status, WNOHANG) > 0)
	{
	}
	pollfd life;
	life.fd = m_lifeRead;
	life.events = POLLIN;
	life.revents = 0;
	if (poll(&life, 1, 0) > 0 && (life.revents & (POLLIN | POLLHUP | POLLERR)) != 0)
	{
		AuthorityLog("the first process of the playback went away: it ends");
		std::fflush(nullptr);
		_exit(1);
	}
}

#else

void ServerReplay::beginSnapshots() {}
void ServerReplay::makeSnapshotIfDue() {}
void ServerReplay::serveSnapshot(unsigned, int, bool) {}
void ServerReplay::resumeFrom(int, const std::string&) {}
bool ServerReplay::handOver(unsigned, bool) { return false; }
bool ServerReplay::forkLoader() { return false; }
void ServerReplay::serveLoader() {}
bool ServerReplay::startedFromKey() { return false; }
void ServerReplay::keyFailed() {}
void ServerReplay::takeOrder(const std::string&) {}
void ServerReplay::dropSnapshots(bool) {}
void ServerReplay::checkSupervisor() {}

#endif

void ServerReplay::close()
{
	if (s_playedNotes == &m_notes)
	{
		Pathfinder::setQueueStops(nullptr, nullptr);
		s_playedNotes = nullptr;
	}
	m_open = false;
	m_started = false;
	m_wasInGame = false;
	m_watched = false;
	m_heldFrames = 0;
	m_frames = 0;
	m_control = NetAuthority::PlaybackControl();
	m_seekCountDone = 0;
	m_seeking = false;
	m_ended = false;
}

#endif // RTS_HAS_AUTHORITATIVE_SERVER
