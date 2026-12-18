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

// TheSuperHackers @feature tedovichka 04/11/2026 How the client of the authoritative server puts the riders of a view
// into their containers and takes them out, as the server did: on its own, so that a test can run it against a model
// of the containers (Tests/Google/Core/Libraries/NetAuthority/NetAuthorityContainerSyncTest.cpp).

#pragma once

#include "EntityState.h"

#include <map>

namespace NetAuthority
{

/// Puts each rider of the view into its container or takes it out, like the server did; the client
/// (AuthoritativeClient::matchWorldToView) runs it once all objects of the view exist, since containers can come later
/// in the view than their riders. World is the client's side, with its own type of object:
///   find(EntityId)              the object of that id that the client has and has not destroyed, or null
///   containerOf(object)         what contains it now, or null
///   idOf(object)                its id
///   hasContain(object)          whether it can contain
///   isRiderChange(container)    a RiderChangeContain, like a Combat Cycle: one rider, whom a new one takes the place of
///   remove(container, rider, swap)  takes the rider out; swap: as the server's swap of riders, which neither scuttles
///                               the bike (unselectable for good, a status that no snapshot carries) nor moves the
///                               selection
///   release(rider)              lets a rider go whom a RiderChangeContain held while he rode
///   add(container, rider)       puts the rider in
///   changed(EntityId)           the rider's state is to be applied again: the container changed where and how it shows
/// releaseVanishedRider below uses the same World.
template <class World>
void applyContainers(World& world, const EntityMap& view)
{
	// The riders that the view puts in each container tell a rider whom another took the place of from one who only
	// got out.
	std::map<EntityId, int> riders;
	for (const EntityMap::value_type& entry : view)
	{
		if (entry.second.container != 0)
			++riders[entry.second.container];
	}
	for (const EntityMap::value_type& entry : view)
	{
		const EntityId id = entry.first;
		const EntityId containerId = entry.second.container;
		auto* rider = world.find(id);
		if (rider == nullptr)
			continue;
		auto* current = world.containerOf(*rider);
		const EntityId currentId = current != nullptr ? world.idOf(*current) : 0;
		if (currentId == containerId)
			continue;

		if (current != nullptr && world.hasContain(*current))
		{
			// A rider whom another took the place of on a bike the server evacuated within the new one's entry, which
			// does not scuttle the bike. The client makes no payload, so the entry evacuates nothing there: he goes out
			// here, as the same swap while the view keeps a rider in the bike. A rider is held while he rides, and
			// TransportContain::onRemoving lets him go, which RiderChangeContain calls only once its payload is made:
			// never on the client.
			const bool riderChange = world.isRiderChange(*current);
			const std::map<EntityId, int>::const_iterator kept = riders.find(currentId);
			world.remove(*current, *rider, riderChange && kept != riders.end() && kept->second > 0);
			if (riderChange)
				world.release(*rider);
		}

		if (containerId != 0 && world.containerOf(*rider) == nullptr)
		{
			auto* container = world.find(containerId);
			if (container != nullptr && world.hasContain(*container))
				world.add(*container, *rider);
		}
		world.changed(id);
	}
}

/// TheSuperHackers @bugfix tedovichka 18/12/2026 Before the client destroys an object that the view no longer has: a
/// rider of a RiderChangeContain leaves it as in a swap of riders, which does not scuttle the bike. Mods switch the
/// mode of a unit by its rider, an object of their own that a special power or a weapon makes inside the unit, like
/// the jump of a Widow or the shield of an Omega Cannon in Contra: the new rider's entry evacuates the old one, who
/// dies outside within a frame or two, out of the hold of the transport. No view showed him out, so the client
/// destroyed him while he rode, and its RiderChangeContain::onRemoving scuttled the unit, which made it unselectable
/// for good: the server never scuttled it, so its status never told the client to clear it. A bike that the server
/// scuttled is unselectable by the status that the server sends (since protocol 16).
template <class World, class Thing>
void releaseVanishedRider(World& world, Thing& rider)
{
	auto* container = world.containerOf(rider);
	if (container != nullptr && world.hasContain(*container) && world.isRiderChange(*container))
		world.remove(*container, rider, true);
}

} // namespace NetAuthority
