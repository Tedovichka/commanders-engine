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
#include <map>
#include <utility>
#include <vector>

#include "ContainerSync.h"
#include "EntityState.h"

using namespace NetAuthority;

namespace
{

/// An object of the client, with what the containers do to it.
struct Thing
{
	EntityId id = 0;
	EntityId in = 0;           ///< Its container, or 0
	bool contains = false;     ///< Can contain
	bool riderChange = false;  ///< A RiderChangeContain, like a Combat Cycle
	std::vector<EntityId> riders;
	bool unselectable = false; ///< OBJECT_STATUS_UNSELECTABLE
	bool held = false;         ///< DISABLED_HELD
	bool destroyed = false;
};

/// The objects of a puppet client, whose contain modules act as they do there: the client runs no logic update, so a
/// RiderChangeContain never makes its payload (m_payloadCreated stays FALSE).
class Puppet
{
public:
	Thing& make(EntityId id, bool contains = false, bool riderChange = false)
	{
		Thing& thing = m_things[id];
		thing.id = id;
		thing.contains = contains;
		thing.riderChange = riderChange;
		return thing;
	}

	Thing& operator[](EntityId id) { return m_things.at(id); }

	Thing* find(EntityId id)
	{
		const std::map<EntityId, Thing>::iterator it = m_things.find(id);
		return it != m_things.end() && !it->second.destroyed ? &it->second : nullptr;
	}

	Thing* containerOf(Thing& thing) { return thing.in != 0 ? &m_things.at(thing.in) : nullptr; }
	EntityId idOf(Thing& thing) const { return thing.id; }
	bool hasContain(Thing& thing) const { return thing.contains; }
	bool isRiderChange(Thing& thing) const { return thing.riderChange; }

	void remove(Thing& container, Thing& rider, bool swap)
	{
		container.riders.erase(std::find(container.riders.begin(), container.riders.end(), rider.id));
		rider.in = 0;
		if (container.riderChange)
		{
			// RiderChangeContain::onRemoving: not within a swap of riders (m_containing), the bike is scuttled. It
			// lets the rider go (TransportContain::onRemoving) only once its payload is made.
			if (!swap)
				container.unselectable = true;
		}
		else
		{
			rider.held = false; // TransportContain::onRemoving
		}
	}

	void release(Thing& rider) { rider.held = false; }

	void add(Thing& container, Thing& rider)
	{
		// TransportContain::onContaining holds the rider. RiderChangeContain::onContaining evacuates the rider it had
		// only once its payload is made.
		container.riders.push_back(rider.id);
		rider.in = container.id;
		rider.held = true;
	}

	void changed(EntityId id) { m_changed.push_back(id); }

	std::vector<EntityId> m_changed;

private:
	std::map<EntityId, Thing> m_things;
};

/// A view of the server: each object and its container.
EntityMap viewOf(const std::vector<std::pair<EntityId, EntityId> >& containers)
{
	EntityMap view;
	for (const std::pair<EntityId, EntityId>& entry : containers)
		view[entry.first].container = entry.second;
	return view;
}

const EntityId BIKE = 91;
const EntityId REBEL = 93;
const EntityId JARMEN = 94;

/// A Combat Cycle with a Rebel on it, the Rebel got on by a view.
void makeBikeWithRebel(Puppet& puppet)
{
	puppet.make(BIKE, true, true);
	puppet.make(REBEL);
	puppet.make(JARMEN);
	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, BIKE }, { JARMEN, 0 } }));
	puppet.m_changed.clear();
}

} // namespace

TEST(NetAuthorityContainerSync, RiderGetsOnBike)
{
	Puppet puppet;
	puppet.make(BIKE, true, true);
	puppet.make(REBEL);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, BIKE } }));

	EXPECT_EQ(puppet[REBEL].in, BIKE);
	EXPECT_TRUE(puppet[REBEL].held);
	EXPECT_EQ(puppet[BIKE].riders, std::vector<EntityId>({ REBEL }));
	EXPECT_FALSE(puppet[BIKE].unselectable);
	EXPECT_EQ(puppet.m_changed, std::vector<EntityId>({ REBEL }));
}

TEST(NetAuthorityContainerSync, SameViewChangesNothing)
{
	Puppet puppet;
	makeBikeWithRebel(puppet);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, BIKE }, { JARMEN, 0 } }));

	EXPECT_EQ(puppet[REBEL].in, BIKE);
	EXPECT_TRUE(puppet.m_changed.empty());
}

// 22f24d9c, 81fca939: Jarmen Kell takes the Rebel's place on the bike. The Rebel, whose id is lower, goes out first.
TEST(NetAuthorityContainerSync, SwapKeepsBikeSelectable)
{
	Puppet puppet;
	makeBikeWithRebel(puppet);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, 0 }, { JARMEN, BIKE } }));

	EXPECT_FALSE(puppet[BIKE].unselectable);
	EXPECT_EQ(puppet[BIKE].riders, std::vector<EntityId>({ JARMEN }));
	EXPECT_EQ(puppet[JARMEN].in, BIKE);
	EXPECT_TRUE(puppet[JARMEN].held);
	EXPECT_EQ(puppet[REBEL].in, 0u);
	EXPECT_FALSE(puppet[REBEL].held);
	EXPECT_EQ(puppet.m_changed, std::vector<EntityId>({ REBEL, JARMEN }));
}

// The same swap when the new rider's id is the lower one: he gets on before the old one goes out.
TEST(NetAuthorityContainerSync, SwapWithNewRiderFirstKeepsBikeSelectable)
{
	const EntityId jarmen = 92;
	Puppet puppet;
	makeBikeWithRebel(puppet);
	puppet.make(jarmen);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { jarmen, BIKE }, { REBEL, 0 }, { JARMEN, 0 } }));

	EXPECT_FALSE(puppet[BIKE].unselectable);
	EXPECT_EQ(puppet[BIKE].riders, std::vector<EntityId>({ jarmen }));
	EXPECT_TRUE(puppet[jarmen].held);
	EXPECT_EQ(puppet[REBEL].in, 0u);
	EXPECT_FALSE(puppet[REBEL].held);
}

// Riders swap back and forth: the bike stays selectable, and whoever is off is free.
TEST(NetAuthorityContainerSync, SwapsBackAndForth)
{
	Puppet puppet;
	makeBikeWithRebel(puppet);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, 0 }, { JARMEN, BIKE } }));
	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, BIKE }, { JARMEN, 0 } }));

	EXPECT_FALSE(puppet[BIKE].unselectable);
	EXPECT_EQ(puppet[BIKE].riders, std::vector<EntityId>({ REBEL }));
	EXPECT_TRUE(puppet[REBEL].held);
	EXPECT_EQ(puppet[JARMEN].in, 0u);
	EXPECT_FALSE(puppet[JARMEN].held);
}

// 81fca939: the rider gets off. The bike is scuttled, as on the server, and the rider is not held.
TEST(NetAuthorityContainerSync, RiderGetsOffFree)
{
	Puppet puppet;
	makeBikeWithRebel(puppet);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, 0 }, { JARMEN, 0 } }));

	EXPECT_EQ(puppet[REBEL].in, 0u);
	EXPECT_FALSE(puppet[REBEL].held);
	EXPECT_TRUE(puppet[BIKE].riders.empty());
	EXPECT_TRUE(puppet[BIKE].unselectable);
	EXPECT_EQ(puppet.m_changed, std::vector<EntityId>({ REBEL }));
}

// The rider of a swap gets off afterwards: free, and the bike is scuttled only then.
TEST(NetAuthorityContainerSync, SwappedRiderGetsOffFree)
{
	Puppet puppet;
	makeBikeWithRebel(puppet);

	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, 0 }, { JARMEN, BIKE } }));
	EXPECT_FALSE(puppet[BIKE].unselectable);
	applyContainers(puppet, viewOf({ { BIKE, 0 }, { REBEL, 0 }, { JARMEN, 0 } }));

	EXPECT_FALSE(puppet[JARMEN].held);
	EXPECT_FALSE(puppet[REBEL].held);
	EXPECT_TRUE(puppet[BIKE].unselectable);
}

// A transport that is no RiderChangeContain lets its passengers go itself, and swaps nothing.
TEST(NetAuthorityContainerSync, TransportUnloads)
{
	const EntityId humvee = 50;
	const EntityId first = 51;
	const EntityId second = 52;
	Puppet puppet;
	puppet.make(humvee, true);
	puppet.make(first);
	puppet.make(second);
	applyContainers(puppet, viewOf({ { humvee, 0 }, { first, humvee }, { second, humvee } }));
	EXPECT_EQ(puppet[humvee].riders, std::vector<EntityId>({ first, second }));

	applyContainers(puppet, viewOf({ { humvee, 0 }, { first, 0 }, { second, humvee } }));

	EXPECT_EQ(puppet[first].in, 0u);
	EXPECT_FALSE(puppet[first].held);
	EXPECT_TRUE(puppet[second].held);
	EXPECT_FALSE(puppet[humvee].unselectable);
}

// A rider whose container the client does not have (yet) stays where he is; neither is changed.
TEST(NetAuthorityContainerSync, MissingContainer)
{
	Puppet puppet;
	puppet.make(REBEL);

	applyContainers(puppet, viewOf({ { REBEL, BIKE }, { JARMEN, BIKE } }));

	EXPECT_EQ(puppet[REBEL].in, 0u);
	EXPECT_FALSE(puppet[REBEL].held);
	EXPECT_EQ(puppet.m_changed, std::vector<EntityId>({ REBEL }));
}
