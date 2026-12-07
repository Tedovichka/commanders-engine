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

// TheSuperHackers @bugfix tedovichka 05/11/2026 How the client of the authoritative server gives an object of its player
// the object upgrades that the server lists for it (ENGINE_EVENT_OWNED_OBJECT) and takes away those it does not list: on
// its own, so that a test can run it against a model of the upgrade modules
// (Tests/Google/Core/Libraries/NetAuthority/NetAuthorityUpgradeSyncTest.cpp).

#pragma once

#include <algorithm>
#include <vector>

namespace NetAuthority
{

/// Gives the object the upgrades of the server's list that it lacks, and takes away those it has that the list lacks.
/// An upgrade whose own module takes it away again as it runs never reaches the client. The GLA Worker's way back to its
/// real buildings (Upgrade_GLAWorkerRealCommandSet) switches the command set and removes itself and the fake one, so
/// the list only lacks the fake one: a client that only took that away kept the fake buildings, and the button back did
/// nothing (04/11). So before it takes an upgrade away, the client gives the object the upgrade on which a module of the
/// object removes it, when neither the object nor the list has that one: the module runs as it ran on the server, and
/// removes what it removed there. Object is the client's side, with its own type of upgrade, which tests false for none:
///   has(upgrade)               whether the object has it
///   give(upgrade)              gives it: the modules of the object run, and may take other upgrades away (RemovesUpgrades)
///   remove(upgrade)            takes it away, without undoing what its modules did
///   remover(upgrade, wanted)   an upgrade on which a module of the object takes this one away, or none
/// all is every object upgrade. Returns whether the upgrades of the object changed; given gets the upgrades of the list
/// that it gave.
template <class Object, class Upgrade>
bool applyObjectUpgrades(Object& object, const std::vector<Upgrade>& all, const std::vector<Upgrade>& wanted,
	std::vector<Upgrade>* given = nullptr)
{
	const auto listed = [&wanted](const Upgrade& upgrade) { return std::find(wanted.begin(), wanted.end(), upgrade) != wanted.end(); };
	bool changed = false;
	// What the list lacks, through the module that took it away on the server, where one does.
	for (const Upgrade& upgrade : all)
	{
		if (listed(upgrade) || !object.has(upgrade))
			continue;
		const Upgrade remover = object.remover(upgrade, wanted);
		if (remover && !listed(remover) && !object.has(remover))
		{
			object.give(remover);
			changed = true;
		}
	}
	// Then the list as it is: what is still missing, and still too much (a remover whose module kept it, too).
	for (const Upgrade& upgrade : all)
	{
		const bool want = listed(upgrade);
		const bool have = object.has(upgrade);
		if (want && !have)
		{
			object.give(upgrade);
			if (given != nullptr)
				given->push_back(upgrade);
			changed = true;
		}
		else if (!want && have)
		{
			object.remove(upgrade);
			changed = true;
		}
	}
	return changed;
}

} // namespace NetAuthority
