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

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "UpgradeSync.h"

using namespace NetAuthority;

namespace
{

// The object upgrades of the GLA Worker's toggles, and one that no module takes away.
const int FAKE = 1;   // Upgrade_GLAWorkerFakeCommandSet
const int REAL = 2;   // Upgrade_GLAWorkerRealCommandSet
const int SHOES = 3;  // an object upgrade that stays, like Upgrade_GLAWorkerShoes

/// A CommandSetUpgrade: its trigger, what it takes away, the command set it gives.
struct Module
{
	int trigger;
	std::vector<int> removes;
	std::string commandSet;
};

/// An object with upgrade modules that act as the game's: giving an upgrade runs the modules it triggers, which take
/// their upgrades away first (UpgradeMux::giveSelfUpgrade) and then change the command set; taking an upgrade away
/// undoes nothing (Object::removeUpgrade).
class Worker
{
public:
	Worker()
	{
		// GLAInfantryWorker: ModuleTag_14 and ModuleTag_15 of the game's INI.
		m_modules.push_back({ FAKE, { REAL }, "GLAWorkerFakeBuildingsCommandSet" });
		m_modules.push_back({ REAL, { FAKE, REAL }, "GLAWorkerCommandSet" });
	}

	bool has(int upgrade) const { return std::find(m_upgrades.begin(), m_upgrades.end(), upgrade) != m_upgrades.end(); }

	void give(int upgrade)
	{
		if (!has(upgrade))
			m_upgrades.push_back(upgrade);
		for (const Module& module : m_modules)
		{
			if (module.trigger != upgrade || !has(upgrade))
				continue;
			for (int removed : module.removes)
				remove(removed);
			commandSet = module.commandSet;
		}
	}

	void remove(int upgrade) { m_upgrades.erase(std::remove(m_upgrades.begin(), m_upgrades.end(), upgrade), m_upgrades.end()); }

	int remover(int upgrade, const std::vector<int>& wanted) const
	{
		for (const Module& module : m_modules)
		{
			if (std::find(module.removes.begin(), module.removes.end(), upgrade) == module.removes.end())
				continue;
			const int trigger = module.trigger;
			if (trigger != upgrade && !has(trigger) && std::find(wanted.begin(), wanted.end(), trigger) == wanted.end())
				return trigger;
		}
		return 0;
	}

	/// What the server lists for it: its upgrades in the order of all.
	std::vector<int> listed() const
	{
		std::vector<int> list;
		for (int upgrade : ALL)
		{
			if (has(upgrade))
				list.push_back(upgrade);
		}
		return list;
	}

	std::string commandSet = "GLAWorkerCommandSet";
	static const std::vector<int> ALL;

private:
	std::vector<Module> m_modules;
	std::vector<int> m_upgrades;
};

const std::vector<int> Worker::ALL = { FAKE, REAL, SHOES };

} // namespace

// The player presses the toggle to the fake buildings, then the one back, twice: the server runs the modules, the
// client gets the server's list after each. The way back takes itself away as it runs, so the list never names it.
TEST(NetAuthorityUpgradeSync, TheWorkerSwitchesToItsFakeBuildingsAndBack)
{
	Worker server;
	Worker client;
	const int presses[] = { FAKE, REAL, FAKE, REAL };
	for (int pressed : presses)
	{
		server.give(pressed);
		applyObjectUpgrades(client, Worker::ALL, server.listed());
		EXPECT_EQ(client.commandSet, server.commandSet) << "after the toggle " << pressed;
		EXPECT_EQ(client.listed(), server.listed()) << "after the toggle " << pressed;
	}
	EXPECT_EQ(client.commandSet, "GLAWorkerCommandSet");
	EXPECT_TRUE(client.listed().empty());
}

// An upgrade that no module takes away goes as the list says, and nothing else is given for it.
TEST(NetAuthorityUpgradeSync, AnUpgradeNoModuleTakesAwayJustGoes)
{
	Worker client;
	client.give(SHOES);
	const std::vector<int> none;
	EXPECT_TRUE(applyObjectUpgrades(client, Worker::ALL, none));
	EXPECT_TRUE(client.listed().empty());
	EXPECT_EQ(client.commandSet, "GLAWorkerCommandSet");
	EXPECT_FALSE(applyObjectUpgrades(client, Worker::ALL, none));
}

// The upgrades given are those of the list, for the announcement of a finished upgrade: not the way back that the client
// gave itself to run its module.
TEST(NetAuthorityUpgradeSync, OnlyTheListedUpgradesCountAsGiven)
{
	Worker client;
	std::vector<int> given;
	const std::vector<int> fake = { FAKE };
	applyObjectUpgrades(client, Worker::ALL, fake, &given);
	EXPECT_EQ(given, fake);
	given.clear();
	const std::vector<int> shoes = { SHOES };
	applyObjectUpgrades(client, Worker::ALL, shoes, &given);
	EXPECT_EQ(given, shoes);
	EXPECT_EQ(client.commandSet, "GLAWorkerCommandSet");
	EXPECT_EQ(client.listed(), shoes);
}
