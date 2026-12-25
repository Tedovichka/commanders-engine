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

// The waits of a match frame by frame: what the browser cases wait-early, wait-kick, wait-timeout, wait-four, wait-times
// and two-pause checked in real matches of a minute or three, here in milliseconds.

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "MatchWaits.h"

using namespace NetAuthority;

namespace
{

const uint32_t FPS = 30;

// The short times of a test stand of the suite.
WaitTimes standTimes()
{
	WaitTimes times;
	times.framesPerSecond = FPS;
	times.rejoinWindowSeconds = 20;
	times.voteWaitSeconds = 10;
	times.pauseSeconds = 10;
	times.pauseRequestSeconds = 5;
	return times;
}

class Recorder : public MatchWaitsHost
{
public:
	virtual void log(const std::string& line) override { lines.push_back(line); }
	virtual void selfDestruct(int slot) override { destroyed.push_back(slot); }

	bool said(const std::string& part) const
	{
		return std::any_of(lines.begin(), lines.end(), [&part](const std::string& line) { return line.find(part) != std::string::npos; });
	}

	std::vector<std::string> lines;
	std::vector<int> destroyed;
};

// A match of some players, all in the game and connected, run frame by frame.
struct Match
{
	explicit Match(int players, const WaitTimes& times = standTimes())
		: inGame(static_cast<size_t>(players), true)
		, facts(static_cast<size_t>(players))
		, waits(players, times, host)
		, playerSlots(players)
	{
		for (MatchWaits::SlotFacts& fact : facts)
			fact.connected = true;
	}

	void frames(uint32_t count)
	{
		for (uint32_t i = 0; i < count; ++i)
			waits.update(facts, playerSlots, inGame);
	}

	void seconds(uint32_t count) { frames(count * FPS); }

	/// The slot goes silent: the server counts it lost after its lostAfter, which these frames start from.
	void silent(int slot) { facts[static_cast<size_t>(slot)].lost = true; }

	/// The server timed the silent slot out: its connection ended.
	void timedOut(int slot)
	{
		facts[static_cast<size_t>(slot)].connected = false;
		facts[static_cast<size_t>(slot)].lost = false;
		waits.onDisconnected(slot, false, false, inGame);
	}

	void back(int slot)
	{
		facts[static_cast<size_t>(slot)].connected = true;
		facts[static_cast<size_t>(slot)].lost = false;
	}

	const MatchWaits::Waiting* waiting(int slot) const
	{
		for (const MatchWaits::Waiting& waited : waits.getWaiting())
			if (waited.slot == slot)
				return &waited;
		return nullptr;
	}

	uint32_t secondsLeft(int slot) const
	{
		const MatchWaits::Waiting* waited = waiting(slot);
		return waited != nullptr ? (waited->framesLeft + FPS - 1) / FPS : 0;
	}

	Recorder host;
	std::vector<bool> inGame;
	std::vector<MatchWaits::SlotFacts> facts;
	MatchWaits waits;
	int playerSlots;
};

} // namespace

// wait-early, wait-times: the game waits for a silent player at once with the whole rejoin window, and through the
// timeout of his connection; each vote to wait adds the vote's seconds; back, he plays on.
TEST(NetAuthorityMatchWaits, TheGameWaitsWithTheRejoinWindowAndAVoteToWaitAddsItsSeconds)
{
	Match match(2);
	match.frames(10);
	EXPECT_TRUE(match.waits.getWaiting().empty());

	match.silent(1);
	match.frames(1);
	const MatchWaits::Waiting* waited = match.waiting(1);
	ASSERT_NE(waited, nullptr);
	EXPECT_EQ(match.secondsLeft(1), 20u);
	EXPECT_EQ(waited->votesNeeded, 1u);
	EXPECT_EQ(waited->waitNeeded, 1u);
	EXPECT_EQ(match.waits.getVoters(), std::set<int>({ 0 }));

	// His connection times out after a while: the game goes on waiting, with the time it had left.
	match.seconds(3);
	match.timedOut(1);
	EXPECT_TRUE(match.host.said("slot 1 lost the connection, the game waits up to 16 more seconds"));
	match.frames(1);
	EXPECT_EQ(match.secondsLeft(1), 17u);

	// The host votes to wait: +10 s at once, the 1. time.
	match.waits.onVote(0, MatchWaits::VOTE_WAIT, 1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.secondsLeft(1), 27u);
	EXPECT_TRUE(match.host.said("the players vote to wait 10 more seconds for slot 1, the 1. time"));
	// Again, as often as the players like.
	match.waits.onVote(0, MatchWaits::VOTE_WAIT, 1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.secondsLeft(1), 37u);
	EXPECT_TRUE(match.host.said("the 2. time"));

	// He comes back: the game no longer waits, and he plays on.
	match.back(1);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 1 is back"));
	EXPECT_TRUE(match.waits.getWaiting().empty());
	EXPECT_TRUE(match.inGame[1]);
	EXPECT_TRUE(match.host.destroyed.empty());
	// He votes again from the next frame on.
	match.frames(1);
	EXPECT_EQ(match.waits.getVoters(), std::set<int>({ 0, 1 }));
}

// wait-timeout: nobody votes; the rejoin window runs out to the frame, "did not come back in time", and his base
// blows up (the engine then gives the others VICTORY).
TEST(NetAuthorityMatchWaits, ARejoinWindowThatRunsOutEndsThePlayer)
{
	Match match(2);
	match.silent(1);
	match.frames(1);
	match.timedOut(1);
	match.frames(20 * FPS - 2);
	EXPECT_EQ(match.secondsLeft(1), 1u);
	EXPECT_TRUE(match.inGame[1]);
	match.frames(1);
	EXPECT_EQ(match.waits.getPauseLeft(1), 0u);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 1 did not come back in time"));
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 1 }));
	EXPECT_FALSE(match.inGame[1]);
	EXPECT_TRUE(match.waits.getWaiting().empty());

	// A connection that ends with no waiting time left is a departure at once.
	Match spent(2);
	spent.silent(1);
	spent.seconds(21);
	EXPECT_TRUE(spent.waits.getWaiting().empty());
	spent.timedOut(1);
	EXPECT_TRUE(spent.host.said("slot 1 left the game"));
	EXPECT_EQ(spent.host.destroyed, std::vector<int>({ 1 }));
}

// wait-kick: one who stays alone votes the lost one out, 1 of 1.
TEST(NetAuthorityMatchWaits, OneAloneKicksTheLostOne)
{
	Match match(2);
	match.silent(1);
	match.frames(1);
	match.waits.onVote(0, MatchWaits::VOTE_KICK, 1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 1 was voted out by 1 of 1 players"));
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 1 }));
	EXPECT_FALSE(match.inGame[1]);
	EXPECT_TRUE(match.waits.getWaiting().empty());
}

// wait-four: of four, one lost; three vote. The first wait takes a majority (2 of 3), a wait after it all three, a kick
// a majority. The lost one's own votes, and a vote about one the game does not wait for, count for nothing.
TEST(NetAuthorityMatchWaits, OfFourTheMajoritiesOfWaitAndKick)
{
	Match match(4);
	match.silent(3);
	match.frames(1);
	ASSERT_NE(match.waiting(3), nullptr);
	EXPECT_EQ(match.waits.getVoters(), std::set<int>({ 0, 1, 2 }));
	EXPECT_EQ(match.waiting(3)->votesNeeded, 2u);
	EXPECT_EQ(match.waiting(3)->waitNeeded, 2u);

	// The lost one votes for himself, and to kick another: neither counts.
	match.waits.onVote(3, MatchWaits::VOTE_WAIT, 3, match.inGame);
	match.waits.onVote(3, MatchWaits::VOTE_KICK, 0, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.waiting(3)->waitVoters.empty());

	// The first wait: 1 of 3 is not enough, 2 of 3 are.
	const uint32_t before = match.secondsLeft(3);
	match.waits.onVote(0, MatchWaits::VOTE_WAIT, 3, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waiting(3)->waitVoters, std::set<int>({ 0 }));
	EXPECT_LE(match.secondsLeft(3), before);
	match.waits.onVote(1, MatchWaits::VOTE_WAIT, 3, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.secondsLeft(3), before + 10);
	EXPECT_TRUE(match.host.said("the 1. time"));

	// The second wait takes all three.
	match.frames(1);
	EXPECT_EQ(match.waiting(3)->waitNeeded, 3u);
	match.waits.onVote(0, MatchWaits::VOTE_WAIT, 3, match.inGame);
	match.waits.onVote(1, MatchWaits::VOTE_WAIT, 3, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waiting(3)->waitVoters.size(), 2u);
	EXPECT_FALSE(match.host.said("the 2. time"));
	match.waits.onVote(2, MatchWaits::VOTE_WAIT, 3, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("the 2. time"));

	// A kick: 1 of 3 is not enough, 2 of 3 are; the three play on.
	match.waits.onVote(0, MatchWaits::VOTE_KICK, 3, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.inGame[3]);
	match.waits.onVote(2, MatchWaits::VOTE_KICK, 3, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 3 was voted out by 2 of 3 players"));
	EXPECT_FALSE(match.inGame[3]);
	EXPECT_TRUE(match.waits.getWaiting().empty());
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 3 }));
}

// two-pause, wait-four: a pause takes two thirds of the players (3 of 4), lasts pauseSeconds unless all of them want
// to go on before, and one asked for and not agreed to in time goes away.
TEST(NetAuthorityMatchWaits, APauseTakesTwoThirdsLastsItsTimeAndEndsWhenAllWantToGoOn)
{
	Match match(4);
	match.waits.onVote(0, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 0 asks for a pause"));
	EXPECT_EQ(match.waits.getPauseRequestSlot(), 0);
	EXPECT_EQ(match.waits.getPauseNeeded(), 3u);
	match.waits.onVote(1, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_EQ(match.waits.getPauseApprovals(), std::set<int>({ 0, 1 }));
	match.waits.onVote(2, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("3 of 4 players agree to the pause that slot 0 asked for"));
	EXPECT_EQ(match.waits.getPausedBySlot(), 0);
	EXPECT_EQ(match.waits.getPauseRequestSlot(), -1);

	// Three want to go on: not enough; the fourth: it ends at once.
	for (int voter = 0; voter < 3; ++voter)
		match.waits.onVote(voter, MatchWaits::VOTE_RESUME, -1, match.inGame);
	match.frames(1);
	EXPECT_GT(match.waits.getAgreedPauseFramesLeft(), 0u);
	match.waits.onVote(3, MatchWaits::VOTE_RESUME, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("every player wants to go on"));
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_EQ(match.waits.getPausedBySlot(), -1);

	// Agreed again, nobody wants to go on: it lasts its 10 s to the frame.
	for (int voter = 0; voter < 3; ++voter)
		match.waits.onVote(voter, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	ASSERT_EQ(match.waits.getAgreedPauseFramesLeft(), 10 * FPS - 1);
	match.frames(10 * FPS - 2);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 1u);
	match.frames(1);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);

	// Asked for and agreed to by too few: gone after the 5 s to agree.
	match.waits.onVote(2, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(5 * FPS - 1);
	EXPECT_EQ(match.waits.getPauseRequestSlot(), 2);
	match.frames(1);
	EXPECT_TRUE(match.host.said("too few players agreed to the pause that slot 2 asked for"));
	EXPECT_EQ(match.waits.getPauseRequestSlot(), -1);
}

// two-pause: of two, both are two thirds; one alone is not.
TEST(NetAuthorityMatchWaits, OfTwoAPauseTakesBoth)
{
	Match match(2);
	match.waits.onVote(0, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getPauseNeeded(), 2u);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	match.waits.onVote(1, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("2 of 2 players agree to the pause that slot 0 asked for"));
	EXPECT_GT(match.waits.getAgreedPauseFramesLeft(), 0u);
}

// Leaving on purpose, and giving the match up in the lobby, are surrenders, never waited for.
TEST(NetAuthorityMatchWaits, LeavingOnPurposeIsASurrender)
{
	Match match(3);
	match.facts[1].connected = false;
	match.waits.onDisconnected(1, true, false, match.inGame);
	EXPECT_TRUE(match.host.said("slot 1 left the game"));
	match.waits.onGaveUp(2, match.inGame);
	EXPECT_TRUE(match.host.said("slot 2 gave the match up in the lobby"));
	match.frames(1);
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 1, 2 }));
	EXPECT_FALSE(match.inGame[1]);
	EXPECT_FALSE(match.inGame[2]);
	EXPECT_TRUE(match.waits.getWaiting().empty());
	EXPECT_EQ(match.waits.getVoters(), std::set<int>({ 0 }));
}

namespace
{

// A match of one human in slot 0 against computer players, which the waits do not know: their slots are not in the
// game. The pause of the solo match lasts 1 hour, as a stand may set soloPauseSeconds.
struct SoloMatch : Match
{
	static WaitTimes soloTimes()
	{
		WaitTimes times = standTimes();
		times.soloPauseSeconds = 3600;
		return times;
	}

	SoloMatch()
		: Match(4, soloTimes())
	{
		for (size_t slot = 1; slot < inGame.size(); ++slot)
		{
			inGame[slot] = false;
			facts[slot].connected = false;
		}
		waits.setSolo(true);
	}

	void pause()
	{
		waits.onVote(0, MatchWaits::VOTE_PAUSE, -1, inGame);
		frames(1);
	}
};

} // namespace

// One human against computer players: his pause is agreed at once, and does not end by itself after pauseSeconds. It
// lasts until he goes on.
TEST(NetAuthorityMatchWaits, TheSoloPauseLastsUntilThePlayerGoesOn)
{
	SoloMatch match;
	match.pause();
	EXPECT_TRUE(match.host.said("1 of 1 players agree to the pause that slot 0 asked for"));
	EXPECT_TRUE(match.host.said("the pause of the solo match lasts until its player goes on, at most 3600 seconds"));
	EXPECT_EQ(match.waits.getPausedBySlot(), 0);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 3600 * FPS - 1);

	// Far beyond the pauseSeconds of the others, 10 s, it goes on.
	match.seconds(10 * 60);
	EXPECT_EQ(match.waits.getPausedBySlot(), 0);
	EXPECT_GT(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_TRUE(match.inGame[0]);

	// He goes on: it ends at once, and he plays on.
	match.waits.onVote(0, MatchWaits::VOTE_RESUME, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("every player wants to go on"));
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_EQ(match.waits.getPausedBySlot(), -1);
	EXPECT_FALSE(match.waits.hasSoloPauseRunOut());
	EXPECT_TRUE(match.inGame[0]);
	EXPECT_TRUE(match.host.destroyed.empty());
}

// The player of a solo match who does not come back in time keeps his game: the match ends as saved, his base stands.
TEST(NetAuthorityMatchWaits, ASoloMatchWhosePlayerDoesNotComeBackEndsAsSaved)
{
	SoloMatch match;
	match.timedOut(0);
	match.seconds(20);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), -1);
	EXPECT_TRUE(match.inGame[0]);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), 0);
	EXPECT_TRUE(match.host.said("the solo match of slot 0, who is away, ends as saved"));
	match.frames(5);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), 0);
	EXPECT_TRUE(match.inGame[0]);
	EXPECT_TRUE(match.host.destroyed.empty());

	// So it is for one who loses the connection with no waiting time left.
	SoloMatch spent;
	spent.silent(0);
	spent.seconds(21);
	EXPECT_EQ(spent.waits.getSaveExitAgreedBy(), -1);
	spent.timedOut(0);
	EXPECT_EQ(spent.waits.getSaveExitAgreedBy(), 0);
	EXPECT_TRUE(spent.host.destroyed.empty());
}

// The save fails, or does not come: he left the match, once, as before.
TEST(NetAuthorityMatchWaits, ASoloMatchWithoutItsSaveEndsAsOneHeLeft)
{
	SoloMatch failed;
	failed.timedOut(0);
	failed.seconds(21);
	ASSERT_EQ(failed.waits.getSaveExitAgreedBy(), 0);
	failed.waits.saveExitFailed();
	failed.frames(1);
	EXPECT_EQ(failed.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(failed.host.destroyed, std::vector<int>({ 0 }));
	EXPECT_FALSE(failed.inGame[0]);

	SoloMatch never;
	never.timedOut(0);
	never.seconds(20 + 9);
	EXPECT_EQ(never.waits.getSaveExitAgreedBy(), 0);
	never.seconds(2);
	EXPECT_TRUE(never.host.said("the save that ends the solo match did not come"));
	EXPECT_EQ(never.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(never.host.destroyed, std::vector<int>({ 0 }));

	// A match that only began is not worth one.
	SoloMatch young;
	young.waits.setSoloSaveWorth(false);
	young.timedOut(0);
	young.seconds(21);
	EXPECT_EQ(young.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(young.host.destroyed, std::vector<int>({ 0 }));
}

// Leaving on purpose and giving up stay a surrender, a defeated player leaves nothing to go on with, and a match of two
// people ends for the one who is away as before.
TEST(NetAuthorityMatchWaits, OnlyTheOneAwayFromASoloMatchHasItSaved)
{
	SoloMatch left;
	left.waits.onDisconnected(0, true, false, left.inGame);
	EXPECT_EQ(left.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(left.host.destroyed, std::vector<int>({ 0 }));

	SoloMatch gaveUp;
	gaveUp.timedOut(0);
	gaveUp.waits.onGaveUp(0, gaveUp.inGame);
	gaveUp.frames(1);
	EXPECT_EQ(gaveUp.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(gaveUp.host.destroyed, std::vector<int>({ 0 }));

	SoloMatch beaten;
	beaten.timedOut(0);
	beaten.facts[0].defeated = true;
	beaten.frames(1);
	EXPECT_EQ(beaten.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(beaten.host.destroyed, std::vector<int>({ 0 }));

	Match two(2);
	two.timedOut(1);
	two.seconds(21);
	EXPECT_EQ(two.waits.getSaveExitAgreedBy(), -1);
	EXPECT_EQ(two.host.destroyed, std::vector<int>({ 1 }));
	two.waits.onLeftForAnother(0, false, two.inGame);
	EXPECT_EQ(two.host.destroyed, std::vector<int>({ 1, 0 }));
}

// The player of a solo pause starts another match while he is away: this one ends as saved at once, its day not waited for.
TEST(NetAuthorityMatchWaits, ANewMatchOfThePlayerEndsHisSoloMatchAsSaved)
{
	SoloMatch match;
	match.pause();
	match.timedOut(0);
	match.seconds(60);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), -1);
	match.waits.onLeftForAnother(0, false, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), 0);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_TRUE(match.host.destroyed.empty());
	match.waits.saveExitFailed();
	match.frames(1);
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 0 }));
}

// The pause of a solo match that runs its soloPauseSeconds out ends the match as saved.
TEST(NetAuthorityMatchWaits, ASoloPauseThatRunsItsTimeOutEndsTheMatchAsSaved)
{
	SoloMatch match;
	match.pause();
	match.frames(3600 * FPS - 1);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), 0);
	EXPECT_FALSE(match.waits.hasSoloPauseRunOut());
	EXPECT_TRUE(match.host.destroyed.empty());
	EXPECT_TRUE(match.inGame[0]);
}

// One that is not worth a save ends as if he had left: his base blows up, he is out of the game, and the server learns
// that it ends the match.
TEST(NetAuthorityMatchWaits, ASoloPauseThatRunsItsTimeOutEndsTheMatch)
{
	SoloMatch match;
	match.waits.setSoloSaveWorth(false);
	match.pause();
	match.frames(3600 * FPS - 2);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 1u);
	EXPECT_FALSE(match.waits.hasSoloPauseRunOut());
	EXPECT_TRUE(match.inGame[0]);
	match.frames(1);
	EXPECT_TRUE(match.host.said("the pause of the solo match ran its 3600 seconds out: slot 0 leaves the match"));
	EXPECT_TRUE(match.waits.hasSoloPauseRunOut());
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_EQ(match.waits.getPausedBySlot(), -1);
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 0 }));
	EXPECT_FALSE(match.inGame[0]);
	EXPECT_TRUE(match.waits.getVoters().empty());

	// The default is a day.
	EXPECT_EQ(WaitTimes().soloPauseSeconds, 24u * 60 * 60);
}

// During the pause of a solo match its player may close the game and come back while it lasts: his rejoin window
// stands, even spent. Away when it runs out, he leaves the match all the same.
TEST(NetAuthorityMatchWaits, ThePlayerOfASoloPauseMayGoAwayWhileItLasts)
{
	SoloMatch match;
	match.pause();
	match.facts[0].connected = false;
	match.waits.onDisconnected(0, false, false, match.inGame);
	EXPECT_TRUE(match.host.said("slot 0 lost the connection during the pause of the solo match"));
	EXPECT_TRUE(match.waits.isAwaitingRejoin(0));

	// Far beyond his rejoin window of 20 s, the match waits for him, his time standing.
	match.seconds(30 * 60);
	ASSERT_NE(match.waiting(0), nullptr);
	EXPECT_EQ(match.secondsLeft(0), 20u);
	EXPECT_TRUE(match.inGame[0]);
	EXPECT_GT(match.waits.getAgreedPauseFramesLeft(), 0u);

	// Back, he goes on.
	match.back(0);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 0 is back"));
	match.waits.onVote(0, MatchWaits::VOTE_RESUME, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_TRUE(match.inGame[0]);
	EXPECT_TRUE(match.host.destroyed.empty());

	// Away again in a new pause, with his rejoin window spent: it waits for him; he does not come back in time.
	SoloMatch spent;
	spent.waits.setSoloSaveWorth(false);
	spent.silent(0);
	spent.seconds(21);
	EXPECT_EQ(spent.waits.getPauseLeft(0), 0u);
	spent.back(0);
	spent.frames(1);
	spent.pause();
	spent.facts[0].connected = false;
	spent.waits.onDisconnected(0, false, false, spent.inGame);
	EXPECT_FALSE(spent.host.said("slot 0 left the game"));
	spent.frames(3600 * FPS - 2);
	ASSERT_NE(spent.waiting(0), nullptr);
	EXPECT_TRUE(spent.inGame[0]);
	spent.frames(1);
	EXPECT_TRUE(spent.host.said("slot 0 leaves the match"));
	EXPECT_TRUE(spent.waits.hasSoloPauseRunOut());
	EXPECT_EQ(spent.host.destroyed, std::vector<int>({ 0 }));
	EXPECT_FALSE(spent.inGame[0]);
	EXPECT_EQ(spent.waiting(0), nullptr);
}

// The player of a solo match who leaves on purpose during its pause surrenders: nobody is left, the pause ends at once,
// and the server ends the match as one that every player left.
TEST(NetAuthorityMatchWaits, TheSoloPauseEndsWhenItsPlayerLeaves)
{
	SoloMatch match;
	match.pause();
	match.facts[0].connected = false;
	match.waits.onDisconnected(0, true, false, match.inGame);
	EXPECT_TRUE(match.host.said("slot 0 left the game"));
	match.frames(1);
	EXPECT_TRUE(match.host.said("the player of the solo match left it during its pause, which ends"));
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_FALSE(match.waits.hasSoloPauseRunOut());
	EXPECT_EQ(match.host.destroyed, std::vector<int>({ 0 }));
}

// Two humans: nothing of the solo match. Their pause takes both and lasts pauseSeconds, also when one of them goes away
// and the other is the only one who can vote; the rejoin window of the one away runs as before.
TEST(NetAuthorityMatchWaits, OfTwoHumansThePauseStillLastsItsSeconds)
{
	Match match(2);
	EXPECT_FALSE(match.waits.isSolo());
	match.waits.onVote(0, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.waits.onVote(1, MatchWaits::VOTE_PAUSE, -1, match.inGame);
	match.frames(1);
	ASSERT_EQ(match.waits.getAgreedPauseFramesLeft(), 10 * FPS - 1);
	EXPECT_FALSE(match.host.said("solo match"));

	// One goes away: one voter is left, the pause still lasts its 10 s, and his rejoin window runs meanwhile.
	match.facts[1].connected = false;
	match.waits.onDisconnected(1, false, false, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getVoters(), std::set<int>({ 0 }));
	match.frames(10 * FPS - 3);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 1u);
	EXPECT_EQ(match.secondsLeft(1), 11u);
	match.frames(1);
	EXPECT_EQ(match.waits.getAgreedPauseFramesLeft(), 0u);
	EXPECT_EQ(match.waits.getPausedBySlot(), -1);
	EXPECT_FALSE(match.waits.hasSoloPauseRunOut());
	EXPECT_TRUE(match.inGame[0]);
	EXPECT_TRUE(match.inGame[1]);
	EXPECT_TRUE(match.host.destroyed.empty());

	// The default of the pause of two or more stays a minute.
	EXPECT_EQ(WaitTimes().pauseSeconds, 60u);
}

// Save and exit takes every player who plays, in the time to agree; the slot who asked is known once all agree.
TEST(NetAuthorityMatchWaits, SaveAndExitTakesEveryPlayer)
{
	Match match(3);
	match.waits.onVote(1, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("slot 1 asks to save and exit"));
	EXPECT_EQ(match.waits.getSaveExitRequestSlot(), 1);
	match.waits.onVote(0, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitApprovals(), std::set<int>({ 0, 1 }));
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), -1);
	match.waits.onVote(2, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_TRUE(match.host.said("every player agrees to save and exit, as slot 1 asked"));
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), 1);
	EXPECT_EQ(match.waits.getSaveExitRequestSlot(), -1);
	// Nobody leaves or blows up: the server ends the match as saved.
	EXPECT_TRUE(match.host.destroyed.empty());
	EXPECT_EQ(match.inGame, std::vector<bool>(3, true));

	// Meanwhile no other is asked for; one whose save failed lets the next be asked for.
	match.waits.onVote(0, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitRequestSlot(), -1);
	match.waits.saveExitFailed();
	match.waits.onVote(0, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitRequestSlot(), 0);
}

// Not agreed to by every player in time: nothing ends, and it goes away.
TEST(NetAuthorityMatchWaits, SaveAndExitNotAgreedInTimeEndsNothing)
{
	Match match(2);
	match.waits.onVote(0, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(5 * FPS - 1);
	EXPECT_EQ(match.waits.getSaveExitRequestSlot(), 0);
	match.frames(1);
	EXPECT_TRUE(match.host.said("not every player agreed to save and exit, as slot 0 asked"));
	EXPECT_EQ(match.waits.getSaveExitRequestSlot(), -1);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), -1);
	EXPECT_TRUE(match.host.destroyed.empty());
}

// Those who cannot vote do not count: a defeated player, one who is away. One who left on purpose cannot ask.
TEST(NetAuthorityMatchWaits, SaveAndExitCountsThoseWhoPlay)
{
	Match match(3);
	match.facts[2].defeated = true;
	match.waits.onVote(0, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.waits.onVote(2, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitApprovals(), std::set<int>({ 0 }));
	match.waits.onVote(1, MatchWaits::VOTE_SAVE_EXIT, -1, match.inGame);
	match.frames(1);
	EXPECT_EQ(match.waits.getSaveExitAgreedBy(), 0);

	Match left(2);
	left.facts[1].connected = false;
	left.waits.onDisconnected(1, true, false, left.inGame);
	left.waits.onVote(1, MatchWaits::VOTE_SAVE_EXIT, -1, left.inGame);
	left.frames(1);
	EXPECT_EQ(left.waits.getSaveExitRequestSlot(), -1);
	// The one left plays alone: his own vote is every player's.
	left.waits.onVote(0, MatchWaits::VOTE_SAVE_EXIT, -1, left.inGame);
	left.frames(1);
	EXPECT_EQ(left.waits.getSaveExitAgreedBy(), 0);
}
