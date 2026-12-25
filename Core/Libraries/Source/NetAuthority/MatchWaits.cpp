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

#include "MatchWaits.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <iterator>

namespace NetAuthority
{

MatchWaits::MatchWaits(int slots, const WaitTimes& times, MatchWaitsHost& host)
	: m_times(times)
	, m_host(host)
	, m_pauseLeft(static_cast<size_t>(slots), times.rejoinWindowSeconds * times.framesPerSecond)
	, m_waitedFrames(static_cast<size_t>(slots), 0)
	, m_waitExtensions(static_cast<size_t>(slots), 0)
	, m_awaitingRejoin(static_cast<size_t>(slots), false)
	, m_kickVotes(static_cast<size_t>(slots))
	, m_waitVotes(static_cast<size_t>(slots))
{
}

void MatchWaits::logf(const char* format, ...)
{
	char line[512];
	va_list args;
	va_start(args, format);
	std::vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	m_host.log(line);
}

void MatchWaits::onDisconnected(int slot, bool requested, bool defeated, std::vector<bool>& inGame)
{
	const size_t index = static_cast<size_t>(slot);
	if (slot < 0 || index >= inGame.size() || !inGame[index])
		return;
	// The player of a solo match may go away while his pause lasts, with or without waiting time left.
	const bool soloPause = m_solo && m_agreedPauseLeft > 0;
	if (!requested && !defeated && !soloPause && m_pauseLeft[index] == 0 && saveSolo(slot))
	{
		m_awaitingRejoin[index] = true;
		return;
	}
	if (requested || (m_pauseLeft[index] == 0 && !soloPause) || defeated)
	{
		// Leaving on purpose is surrender. So is running out of waiting time.
		logf("slot %d left the game", slot);
		m_host.selfDestruct(slot);
		inGame[index] = false;
	}
	else if (soloPause)
	{
		m_awaitingRejoin[index] = true;
		logf("slot %d lost the connection during the pause of the solo match, which waits for him up to %u more seconds", slot,
			static_cast<unsigned>(m_agreedPauseLeft / m_times.framesPerSecond));
	}
	else
	{
		m_awaitingRejoin[index] = true;
		logf("slot %d lost the connection, the game waits up to %u more seconds", slot,
			static_cast<unsigned>(m_pauseLeft[index] / m_times.framesPerSecond));
	}
}

void MatchWaits::onGaveUp(int slot, std::vector<bool>& inGame)
{
	const size_t index = static_cast<size_t>(slot);
	if (slot < 0 || index >= inGame.size() || !inGame[index])
		return;
	logf("slot %d gave the match up in the lobby", slot);
	m_host.selfDestruct(slot);
	inGame[index] = false;
	m_awaitingRejoin[index] = false;
}

void MatchWaits::onLeftForAnother(int slot, bool defeated, std::vector<bool>& inGame)
{
	const size_t index = static_cast<size_t>(slot);
	if (slot < 0 || index >= inGame.size() || !inGame[index])
		return;
	if (defeated || !m_awaitingRejoin[index] || !saveSolo(slot))
	{
		onGaveUp(slot, inGame);
		return;
	}
	logf("slot %d starts another match", slot);
	// The pause of the match ends with it.
	m_agreedPauseLeft = 0;
	m_pauseLeft[index] = 0;
	m_pausedBySlot = -1;
	m_resumeVotes.clear();
}

bool MatchWaits::saveSolo(int slot)
{
	if (!m_solo || !m_soloSaveWorth || m_soloSaveTried)
		return false;
	m_soloSaveTried = true;
	m_soloSaveLeft = m_times.soloSaveSeconds * m_times.framesPerSecond;
	m_saveExitAgreedBy = slot;
	m_saveExitRequestSlot = -1;
	m_saveExitApprovals.clear();
	logf("the solo match of slot %d, who is away, ends as saved", slot);
	return true;
}

void MatchWaits::onVote(int voter, Vote vote, int target, const std::vector<bool>& inGame)
{
	const bool player = voter >= 0 && static_cast<size_t>(voter) < inGame.size() && inGame[static_cast<size_t>(voter)];
	if (vote == VOTE_SAVE_EXIT)
	{
		if (player && m_saveExitAgreedBy < 0)
		{
			if (m_saveExitRequestSlot < 0)
			{
				m_saveExitRequestSlot = voter;
				m_saveExitRequestLeft = m_times.pauseRequestSeconds * m_times.framesPerSecond;
				m_saveExitApprovals.clear();
				logf("slot %d asks to save and exit", voter);
			}
			m_saveExitApprovals.insert(voter);
		}
		return;
	}
	if (vote == VOTE_PAUSE || vote == VOTE_RESUME)
	{
		if (vote == VOTE_PAUSE && player && m_agreedPauseLeft == 0)
		{
			if (m_pauseRequestSlot < 0)
			{
				m_pauseRequestSlot = voter;
				m_pauseRequestLeft = m_times.pauseRequestSeconds * m_times.framesPerSecond;
				m_pauseApprovals.clear();
				logf("slot %d asks for a pause", voter);
			}
			m_pauseApprovals.insert(voter);
		}
		else if (vote == VOTE_RESUME && player && m_agreedPauseLeft > 0)
		{
			m_resumeVotes.insert(voter);
		}
		return;
	}
	// The vote to wait comes at any time while the game waits for a player, as often as the players like:
	// each that passes adds its time, so that they may wait for him as long as his computer takes to start again.
	if (target >= 0 && static_cast<size_t>(target) < inGame.size() && target != voter && voter >= 0
		&& static_cast<size_t>(voter) < inGame.size() && inGame[static_cast<size_t>(target)])
	{
		(vote == VOTE_KICK ? m_kickVotes : m_waitVotes)[static_cast<size_t>(target)].insert(voter);
		logf("slot %d votes to %s slot %d", voter, vote == VOTE_KICK ? "kick" : "wait for", target);
	}
}

void MatchWaits::update(const std::vector<SlotFacts>& facts, int playerSlots, std::vector<bool>& inGame)
{
	const int slots = static_cast<int>(inGame.size());
	// Those who can vote: the players in the game who are here and still play.
	m_voters.clear();
	for (int slot = 0; slot < slots && slot < playerSlots; ++slot)
	{
		const size_t index = static_cast<size_t>(slot);
		const SlotFacts& fact = facts[index];
		if (inGame[index] && fact.connected && !fact.lost && !m_awaitingRejoin[index] && !fact.defeated)
			m_voters.insert(slot);
	}
	const uint32_t votesNeeded = m_voters.empty() ? 0 : static_cast<uint32_t>(m_voters.size() / 2 + 1);
	// The save that ends a solo match comes at once, or not at all, as in a game that is over: then he left the match.
	if (m_soloSaveLeft > 0 && m_saveExitAgreedBy >= 0 && --m_soloSaveLeft == 0)
	{
		logf("the save that ends the solo match did not come");
		m_saveExitAgreedBy = -1;
	}
	// While the pause of a solo match lasts, its player may be away: his waiting time neither runs nor needs to be left.
	const bool soloPause = m_solo && m_agreedPauseLeft > 0;

	// The game waits for players who lost the connection or went silent, while they have waiting time left, and until
	// the players vote to kick them. A vote to wait gives a player more time.
	m_waiting.clear();
	for (int slot = 0; slot < slots; ++slot)
	{
		const size_t index = static_cast<size_t>(slot);
		const SlotFacts& fact = facts[index];
		if (!inGame[index])
		{
			m_kickVotes[index].clear();
			m_waitVotes[index].clear();
			continue;
		}
		if (m_awaitingRejoin[index] && fact.connected)
		{
			m_awaitingRejoin[index] = false;
			logf("slot %d is back", slot);
		}
		const bool waitFor = (m_awaitingRejoin[index] || fact.lost) && (m_pauseLeft[index] > 0 || soloPause) && !fact.defeated;
		if (!waitFor)
		{
			m_kickVotes[index].clear();
			m_waitVotes[index].clear();
			// The match of one player ends as saved, for him to go on with; it does so within the frame of the save.
			if (m_awaitingRejoin[index] && !fact.defeated && ((m_solo && m_saveExitAgreedBy >= 0) || saveSolo(slot)))
				continue;
			if (m_awaitingRejoin[index])
			{
				logf("slot %d did not come back in time", slot);
				m_host.selfDestruct(slot);
				inGame[index] = false;
				m_awaitingRejoin[index] = false;
			}
			continue;
		}
		// Only the votes of those who can vote count.
		for (std::set<int>* votes : { &m_kickVotes[index], &m_waitVotes[index] })
			for (std::set<int>::iterator it = votes->begin(); it != votes->end();)
				it = m_voters.count(*it) != 0 ? std::next(it) : votes->erase(it);
		if (votesNeeded > 0 && m_kickVotes[index].size() >= votesNeeded)
		{
			logf("slot %d was voted out by %u of %u players", slot, static_cast<unsigned>(m_kickVotes[index].size()),
				static_cast<unsigned>(m_voters.size()));
			m_host.selfDestruct(slot);
			inGame[index] = false;
			m_awaitingRejoin[index] = false;
			m_kickVotes[index].clear();
			m_waitVotes[index].clear();
			continue;
		}
		const uint32_t waitNeeded = m_waitExtensions[index] == 0 ? votesNeeded : static_cast<uint32_t>(m_voters.size());
		if (waitNeeded > 0 && m_waitVotes[index].size() >= waitNeeded)
		{
			m_pauseLeft[index] += m_times.voteWaitSeconds * m_times.framesPerSecond;
			++m_waitExtensions[index];
			m_waitVotes[index].clear();
			logf("the players vote to wait %u more seconds for slot %d, the %u. time, who was waited for %u seconds",
				static_cast<unsigned>(m_times.voteWaitSeconds), slot, static_cast<unsigned>(m_waitExtensions[index]),
				static_cast<unsigned>(m_waitedFrames[index] / m_times.framesPerSecond));
		}
		if (!soloPause)
			--m_pauseLeft[index];
		++m_waitedFrames[index];
		Waiting waiting;
		waiting.slot = slot;
		waiting.framesLeft = m_pauseLeft[index];
		waiting.kickVoters = m_kickVotes[index];
		waiting.waitVoters = m_waitVotes[index];
		waiting.votesNeeded = votesNeeded;
		waiting.waitNeeded = waitNeeded;
		waiting.waitedFrames = m_waitedFrames[index];
		m_waiting.push_back(waiting);
	}

	// The pause that a player asked for comes when two thirds of the players agree to it in time.
	m_pauseNeeded = static_cast<uint32_t>((m_voters.size() * 2 + 2) / 3);
	for (std::set<int>::iterator it = m_pauseApprovals.begin(); it != m_pauseApprovals.end();)
		it = m_voters.count(*it) != 0 ? std::next(it) : m_pauseApprovals.erase(it);
	if (m_pauseRequestSlot >= 0)
	{
		if (m_pauseNeeded > 0 && m_pauseApprovals.size() >= m_pauseNeeded)
		{
			logf("%u of %u players agree to the pause that slot %d asked for", static_cast<unsigned>(m_pauseApprovals.size()),
				static_cast<unsigned>(m_voters.size()), m_pauseRequestSlot);
			m_pausedBySlot = m_pauseRequestSlot;
			m_agreedPauseLeft = (m_solo ? m_times.soloPauseSeconds : m_times.pauseSeconds) * m_times.framesPerSecond;
			if (m_solo)
				logf("the pause of the solo match lasts until its player goes on, at most %u seconds",
					static_cast<unsigned>(m_times.soloPauseSeconds));
			m_resumeVotes.clear();
			m_pauseRequestSlot = -1;
			m_pauseApprovals.clear();
		}
		else if (m_pauseRequestLeft <= 1)
		{
			logf("too few players agreed to the pause that slot %d asked for", m_pauseRequestSlot);
			m_pauseRequestSlot = -1;
			m_pauseApprovals.clear();
		}
		else
		{
			--m_pauseRequestLeft;
		}
	}
	// The save and exit that a player asked for comes when every player agrees to it in time; otherwise nothing ends.
	for (std::set<int>::iterator it = m_saveExitApprovals.begin(); it != m_saveExitApprovals.end();)
		it = m_voters.count(*it) != 0 ? std::next(it) : m_saveExitApprovals.erase(it);
	if (m_saveExitRequestSlot >= 0)
	{
		if (!m_voters.empty() && m_saveExitApprovals.size() >= m_voters.size())
		{
			logf("every player agrees to save and exit, as slot %d asked", m_saveExitRequestSlot);
			m_saveExitAgreedBy = m_saveExitRequestSlot;
			m_saveExitRequestSlot = -1;
			m_saveExitApprovals.clear();
		}
		else if (m_saveExitRequestLeft <= 1)
		{
			logf("not every player agreed to save and exit, as slot %d asked", m_saveExitRequestSlot);
			m_saveExitRequestSlot = -1;
			m_saveExitApprovals.clear();
		}
		else
		{
			--m_saveExitRequestLeft;
		}
	}
	// The pause runs its time, unless every player wants to go on before.
	if (m_agreedPauseLeft > 0)
	{
		for (std::set<int>::iterator it = m_resumeVotes.begin(); it != m_resumeVotes.end();)
			it = m_voters.count(*it) != 0 ? std::next(it) : m_resumeVotes.erase(it);
		bool playerInGame = false;
		for (int slot = 0; slot < slots && slot < playerSlots; ++slot)
			playerInGame |= inGame[static_cast<size_t>(slot)];
		if (!m_voters.empty() && m_resumeVotes.size() >= m_voters.size())
		{
			logf("every player wants to go on");
			m_agreedPauseLeft = 0;
		}
		else if (m_solo && !playerInGame)
		{
			// Nobody is left to go on: the match ends as one that every player left.
			logf("the player of the solo match left it during its pause, which ends");
			m_agreedPauseLeft = 0;
		}
		else if (--m_agreedPauseLeft == 0 && m_solo)
		{
			// The pause of a solo match does not end by itself: its player leaves the match, which ends as saved.
			bool saved = false;
			for (int slot = 0; slot < slots && slot < playerSlots; ++slot)
			{
				const size_t index = static_cast<size_t>(slot);
				if (!inGame[index])
					continue;
				if (!facts[index].defeated && saveSolo(slot))
				{
					saved = true;
					continue;
				}
				logf("the pause of the solo match ran its %u seconds out: slot %d leaves the match",
					static_cast<unsigned>(m_times.soloPauseSeconds), slot);
				m_host.selfDestruct(slot);
				inGame[index] = false;
				m_awaitingRejoin[index] = false;
				m_kickVotes[index].clear();
				m_waitVotes[index].clear();
				m_waiting.erase(std::remove_if(m_waiting.begin(), m_waiting.end(),
					[slot](const Waiting& waiting) { return waiting.slot == slot; }), m_waiting.end());
				m_voters.erase(slot);
			}
			m_soloPauseRanOut = !saved;
		}
		if (m_agreedPauseLeft == 0)
		{
			m_pausedBySlot = -1;
			m_resumeVotes.clear();
		}
	}
}

} // namespace NetAuthority
