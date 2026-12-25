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

// The waits of a match for its players and the pauses the players ask for, frame by frame: how long the game waits for
// a player who lost the connection, the votes to wait longer for him or to kick him, and the pause that a player asks
// for, which two thirds agree to and all together can end. The authoritative server runs them once a frame with what
// it knows of each slot; the frames are their clock, so that they are tested without waiting.
// In a match of one human against computer players nobody else waits for his pause: it lasts until he goes on, at most
// soloPauseSeconds, and he may go away and come back meanwhile. A pause that runs that time out ends the match, as if he
// had left it, so that a pause cannot hold the game slot of the server for ever.

#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace NetAuthority
{

/// The times of the waits, as the config of the server sets them.
struct WaitTimes
{
	uint32_t framesPerSecond = 30;
	uint32_t rejoinWindowSeconds = 180;  ///< The waiting time of each player for lost connections, for the whole game
	uint32_t voteWaitSeconds = 60;       ///< What a vote to wait adds
	uint32_t pauseSeconds = 60;          ///< The pause the players agreed to
	uint32_t soloPauseSeconds = 86400;   ///< The longest pause of a match of one human against computer players
	uint32_t pauseRequestSeconds = 30;   ///< The time to agree to a pause that a player asked for
	uint32_t soloSaveSeconds = 10;       ///< The time to write the save of a solo match whose player went away
};

/// What the waits do to the game: the lines for the log, and the slots whose bases blow up as they leave.
class MatchWaitsHost
{
public:
	virtual ~MatchWaitsHost() {}
	virtual void log(const std::string& line) = 0;
	virtual void selfDestruct(int slot) = 0;
};

class MatchWaits
{
public:
	/// What the server knows of a slot in this frame.
	struct SlotFacts
	{
		bool connected = false;
		bool lost = false;       ///< Connected, but silent for longer than the server's lostAfter
		bool defeated = false;
	};

	/// A player the game waits for this frame, and the votes about him.
	struct Waiting
	{
		int slot = -1;
		uint32_t framesLeft = 0;
		std::set<int> kickVoters;
		std::set<int> waitVoters;
		uint32_t votesNeeded = 0;  ///< The vote to kick passes with this many; 0: nobody can vote
		uint32_t waitNeeded = 0;   ///< The vote to wait: most of the players the first time, every one of them after
		uint32_t waitedFrames = 0; ///< How long the game waited for him in all, this time and every time before
	};

	MatchWaits(int slots, const WaitTimes& times, MatchWaitsHost& host);

	/// The match has one human player, the others are computer players: his pause lasts until he goes on, at most
	/// soloPauseSeconds, and does not end by itself after pauseSeconds. Set before the first update().
	void setSolo(bool solo) { m_solo = solo; }
	bool isSolo() const { return m_solo; }
	/// Whether a solo match has gone on long enough to be worth a save when its player goes away.
	void setSoloSaveWorth(bool worth) { m_soloSaveWorth = worth; }

	/// A connection of a player in the game ended. Leaving on purpose is surrender, so is a connection lost with no
	/// waiting time left or by a defeated player; otherwise the game waits for him to connect again.
	void onDisconnected(int slot, bool requested, bool defeated, std::vector<bool>& inGame);
	/// A player gave the match up in the lobby: a surrender.
	void onGaveUp(int slot, std::vector<bool>& inGame);
	/// The player of a solo match, who is away, starts another one: this one ends as saved. A match of more people, which is
	/// not his to end, takes it for giving up.
	void onLeftForAnother(int slot, bool defeated, std::vector<bool>& inGame);

	enum Vote
	{
		VOTE_KICK,
		VOTE_WAIT,
		VOTE_PAUSE,   ///< Ask for a pause, or agree to the one another player asked for
		VOTE_RESUME,  ///< Go on before the pause is over
		VOTE_SAVE_EXIT, ///< Ask to save the game and end the match as saved, or agree to it: it takes every player
	};
	/// A vote of a player; target is the slot a vote to kick or to wait is about, -1 when unknown.
	void onVote(int voter, Vote vote, int target, const std::vector<bool>& inGame);

	/// One frame: who is back, who did not come back in time or was voted out, the votes that passed, and the pauses.
	/// facts has one entry per slot; voters are the slots below playerSlots.
	void update(const std::vector<SlotFacts>& facts, int playerSlots, std::vector<bool>& inGame);

	/// The players the game waits for after the last update().
	const std::vector<Waiting>& getWaiting() const { return m_waiting; }
	/// Those who can vote after the last update(): in the game, here, and still playing.
	const std::set<int>& getVoters() const { return m_voters; }

	/// The pause a player asked for, -1 when none.
	int getPauseRequestSlot() const { return m_pauseRequestSlot; }
	uint32_t getPauseRequestFramesLeft() const { return m_pauseRequestLeft; }
	const std::set<int>& getPauseApprovals() const { return m_pauseApprovals; }
	/// Two thirds of the voters.
	uint32_t getPauseNeeded() const { return m_pauseNeeded; }

	/// The pause the players agreed to, -1 when none.
	int getPausedBySlot() const { return m_agreedPauseLeft > 0 ? m_pausedBySlot : -1; }
	uint32_t getAgreedPauseFramesLeft() const { return m_agreedPauseLeft; }
	const std::set<int>& getResumeVotes() const { return m_resumeVotes; }
	/// The pause of a solo match ran soloPauseSeconds out: its player left the match, which the server ends now.
	bool hasSoloPauseRunOut() const { return m_soloPauseRanOut; }

	/// The save and exit a player asked for, -1 when none; it takes every voter within pauseRequestSeconds.
	int getSaveExitRequestSlot() const { return m_saveExitRequestSlot; }
	uint32_t getSaveExitRequestFramesLeft() const { return m_saveExitRequestLeft; }
	const std::set<int>& getSaveExitApprovals() const { return m_saveExitApprovals; }
	/// Every player agreed: the slot who asked, -1 while not. The server saves the game and ends the match as saved; no other
	/// is asked for meanwhile. So ends a solo match too whose player does not come back in time, for him to go on with it
	/// from his saves; a save that fails or does not come in soloSaveSeconds ends it as one that he left.
	int getSaveExitAgreedBy() const { return m_saveExitAgreedBy; }
	/// The save of the agreed save and exit could not be made: the match goes on, and another may be asked for.
	void saveExitFailed() { m_saveExitAgreedBy = -1; }

	bool isAwaitingRejoin(int slot) const { return m_awaitingRejoin[static_cast<size_t>(slot)]; }
	uint32_t getPauseLeft(int slot) const { return m_pauseLeft[static_cast<size_t>(slot)]; }

private:
	void logf(const char* format, ...);
	/// Asks for the save that ends the solo match of the slot; false when the match is not solo or had its one try.
	bool saveSolo(int slot);

	WaitTimes m_times;
	MatchWaitsHost& m_host;
	std::vector<uint32_t> m_pauseLeft;       ///< The waiting time left of each player, in frames
	std::vector<uint32_t> m_waitedFrames;
	/// How often the players voted to wait for him: the first time takes most of them, every time after all of them, so
	/// that the friends of a player who lags on purpose do not keep the game waiting for him.
	std::vector<uint32_t> m_waitExtensions;
	std::vector<bool> m_awaitingRejoin;      ///< His connection ended; the game waits for a new one
	std::vector<std::set<int> > m_kickVotes;
	std::vector<std::set<int> > m_waitVotes;
	int m_pauseRequestSlot = -1;
	uint32_t m_pauseRequestLeft = 0;
	std::set<int> m_pauseApprovals;
	uint32_t m_pauseNeeded = 0;
	int m_pausedBySlot = -1;
	uint32_t m_agreedPauseLeft = 0;
	std::set<int> m_resumeVotes;
	bool m_solo = false;
	bool m_soloPauseRanOut = false;
	int m_saveExitRequestSlot = -1;
	uint32_t m_saveExitRequestLeft = 0;
	std::set<int> m_saveExitApprovals;
	int m_saveExitAgreedBy = -1;
	bool m_soloSaveWorth = true;
	bool m_soloSaveTried = false;
	uint32_t m_soloSaveLeft = 0;             ///< The time left for the save that ends a solo match, in frames
	std::set<int> m_voters;
	std::vector<Waiting> m_waiting;
};

} // namespace NetAuthority
