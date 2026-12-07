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
	if (requested || m_pauseLeft[index] == 0 || defeated)
	{
		// Leaving on purpose is surrender. So is running out of waiting time.
		logf("slot %d left the game", slot);
		m_host.selfDestruct(slot);
		inGame[index] = false;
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

void MatchWaits::onVote(int voter, Vote vote, int target, const std::vector<bool>& inGame)
{
	const bool player = voter >= 0 && static_cast<size_t>(voter) < inGame.size() && inGame[static_cast<size_t>(voter)];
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
		const bool waitFor = (m_awaitingRejoin[index] || fact.lost) && m_pauseLeft[index] > 0 && !fact.defeated;
		if (!waitFor)
		{
			m_kickVotes[index].clear();
			m_waitVotes[index].clear();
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
			m_agreedPauseLeft = m_times.pauseSeconds * m_times.framesPerSecond;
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
	// The pause runs its time, unless every player wants to go on before.
	if (m_agreedPauseLeft > 0)
	{
		for (std::set<int>::iterator it = m_resumeVotes.begin(); it != m_resumeVotes.end();)
			it = m_voters.count(*it) != 0 ? std::next(it) : m_resumeVotes.erase(it);
		if (!m_voters.empty() && m_resumeVotes.size() >= m_voters.size())
		{
			logf("every player wants to go on");
			m_agreedPauseLeft = 0;
		}
		else
		{
			--m_agreedPauseLeft;
		}
		if (m_agreedPauseLeft == 0)
		{
			m_pausedBySlot = -1;
			m_resumeVotes.clear();
		}
	}
}

} // namespace NetAuthority
