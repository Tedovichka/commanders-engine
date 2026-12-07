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

// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer: the devices that have its draws, its switch, and
// the frame's table of light sets. See dx8modern.h.

#include "dx8modern.h"

#include "dx8wrapper.h"
#include "ww3d.h"
#include "lightenvironment.h"
#include "htree.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace DX8Modern
{

Stats TheStats = {};
unsigned TheCurrentPhase = PHASE_OTHER;
unsigned ThePhaseDraws[PHASE_COUNT] = {};
bool TheOccludedPass = false;
unsigned TheOccludedDraws = 0;
unsigned ThePassStamp = 0;
unsigned TheDirectStamp = 0;

namespace
{

// The devices that have the draws: the device of the page, and the one that queues its calls for the render thread.
struct Registered
{
	IDirect3DDevice8* d3d;
	Device* device;
};
const int MAX_REGISTERED = 4;
Registered theRegistered[MAX_REGISTERED] = {};
std::mutex theRegisteredMutex;
// Counts every change of the registry, so that Enabled() looks up again only then.
unsigned theRegistryVersion = 1;

unsigned theWanted = 1;		// every part
bool theWantedAsked = false;	// the environment was read, or the switch set

// The table of the frame.
struct Table
{
	std::vector<LightSet> sets;
	std::vector<uint32_t> hashes;
	// Open addressing over the hashes: the index of a set plus one, 0 for a free slot.
	std::vector<uint32_t> slots;
	unsigned frame = ~0u;
	unsigned stamp = 0;		// what the environments remember their index for
	unsigned flushed = 0;	// the sets that the device has

	void reset(unsigned newFrame)
	{
		if (!sets.empty())
		{
			TheStats.lightSets += (unsigned)sets.size();
			++TheStats.frames;
		}
		sets.clear();
		hashes.clear();
		if (slots.empty())
			slots.resize(1024);
		std::fill(slots.begin(), slots.end(), 0u);
		frame = newFrame;
		flushed = 0;
		// Never 0, which an environment has that is in no table.
		if (++stamp == 0)
			stamp = 1;
	}

	void grow()
	{
		slots.assign(slots.size() * 2, 0u);
		const uint32_t mask = (uint32_t)slots.size() - 1;
		for (size_t index = 0; index < sets.size(); ++index)
		{
			uint32_t slot = hashes[index] & mask;
			while (slots[slot] != 0)
				slot = (slot + 1) & mask;
			slots[slot] = (uint32_t)index + 1;
		}
	}

	// Room for more sets with nothing allocated as they come: the threads of a pass add theirs (Light_Set_Of_Apart),
	// and memory is the engine's thread's to ask for.
	void room(unsigned more)
	{
		const size_t need = sets.size() + more;
		sets.reserve(need);
		hashes.reserve(need);
		while (need * 2 > slots.size())
			grow();
	}

	unsigned find(const LightSet& set, uint32_t hash)
	{
		const uint32_t mask = (uint32_t)slots.size() - 1;
		uint32_t slot = hash & mask;
		while (slots[slot] != 0)
		{
			const uint32_t index = slots[slot] - 1;
			if (hashes[index] == hash && memcmp(&sets[index], &set, sizeof(LightSet)) == 0)
				return index;
			slot = (slot + 1) & mask;
		}
		sets.push_back(set);
		hashes.push_back(hash);
		slots[slot] = (uint32_t)sets.size();
		if (sets.size() * 2 > slots.size())
			grow();
		return (unsigned)sets.size() - 1;
	}
};
Table theTable;
// Held by a thread of a pass that looks a set up in the table, or adds it (Light_Set_Of_Apart).
std::mutex theTableMutex;

// The bones of the frame, 12 floats each, and where the bones of each hierarchy start.
struct BoneTable
{
	std::vector<float> bones;			// room for more than count of them
	std::atomic<unsigned> count{0};		// the bones in use; the threads of a pass take theirs from it (Take_Bones)
	std::unordered_map<const HTreeClass*, unsigned> first;
	unsigned frame = ~0u;
	unsigned flushed = 0;	// the bones that the device has

	void begin(unsigned newFrame)
	{
		if (frame == newFrame)
			return;
		count = 0;
		first.clear();
		frame = newFrame;
		flushed = 0;
	}
	void room(unsigned more)
	{
		const size_t need = ((size_t)count + more) * 12;
		if (bones.size() < need)
			bones.resize(need + need / 2);
	}
};
BoneTable theBones;

// The instances of the frame that the passes prepared (Reserve_Instances), and how many meshes queued to be drawn from
// their slots still wait: the places start again from 0 when none does.
std::vector<Instance> theInstances;
unsigned theInstanceCount = 0;
unsigned theSlotsQueued = 0;
unsigned thePassCounter = 0;

inline uint32_t Hash(const LightSet& set)
{
	// The words of the set that its lights use: the others are zero in every set.
	const int lights = (int)set.count;
	const int words = 4 + lights * (int)(sizeof(Light) / 4);
	const uint32_t* word = reinterpret_cast<const uint32_t*>(&set);
	uint32_t h = 0x811C9DC5u;
	for (int i = 0; i < words; ++i)
	{
		h = (h ^ word[i]) * 0x9E3779B1u;
		h = (h << 13) | (h >> 19);
	}
	return h ^ (h >> 15);
}

// The lights of an environment as DX8Wrapper::Set_Light_Environment gives them to Direct3D.
void Build(LightSet& set, const LightEnvironmentClass& env)
{
	memset(&set, 0, sizeof(set));
	// The ambient light is a render state of Direct3D, a color of 8 bits a channel.
	const unsigned color = DX8Wrapper::Convert_Color(env.Get_Equivalent_Ambient(), 0.0f);
	set.ambient[0] = ((color >> 16) & 0xFF) / 255.0f;
	set.ambient[1] = ((color >> 8) & 0xFF) / 255.0f;
	set.ambient[2] = (color & 0xFF) / 255.0f;
	int count = env.Get_Light_Count();
	if (count > MAX_LIGHTS)
		count = MAX_LIGHTS;
	set.count = (float)count;
	for (int l = 0; l < count; ++l)
	{
		Light& light = set.lights[l];
		if (env.isPointLight(l))
		{
			const Vector3& diffuse = env.getPointDiffuse(l);
			const Vector3& ambient = env.getPointAmbient(l);
			const Vector3& center = env.getPointCenter(l);
			light.diffuse[0] = diffuse.X; light.diffuse[1] = diffuse.Y; light.diffuse[2] = diffuse.Z;
			light.ambient[0] = ambient.X; light.ambient[1] = ambient.Y; light.ambient[2] = ambient.Z;
			light.vector[0] = center.X; light.vector[1] = center.Y; light.vector[2] = center.Z;
			// Inverse linear light 1/(1+D), with the factors of Set_Light_Environment.
			const double b = env.getPointOrad(l);
			const double a = env.getPointIrad(l);
			const float range = env.getPointOrad(l);
			light.range = range > 0.0f ? range : 1e30f;
			light.attenuation1 = fabs(a - b) < 1e-5 ? 0.0f : (float)(0.1 / a);
			light.attenuation2 = (float)(8.0f / (b * b));
		}
		else
		{
			const Vector3& diffuse = env.Get_Light_Diffuse(l);
			const Vector3& direction = env.Get_Light_Direction(l);
			light.diffuse[0] = diffuse.X; light.diffuse[1] = diffuse.Y; light.diffuse[2] = diffuse.Z;
			light.vector[0] = direction.X; light.vector[1] = direction.Y; light.vector[2] = direction.Z;
			// range 0: a directional light.
		}
	}
}

} // namespace

void Register(IDirect3DDevice8* d3d, Device* device)
{
	std::lock_guard<std::mutex> lock(theRegisteredMutex);
	++theRegistryVersion;
	for (Registered& entry : theRegistered)
	{
		if (entry.d3d == d3d)
		{
			entry.device = device;
			if (device == nullptr)
				entry.d3d = nullptr;
			return;
		}
	}
	if (device == nullptr)
		return;
	for (Registered& entry : theRegistered)
	{
		if (entry.d3d == nullptr)
		{
			entry.d3d = d3d;
			entry.device = device;
			return;
		}
	}
}

Device* Find(IDirect3DDevice8* d3d)
{
	if (d3d == nullptr)
		return nullptr;
	std::lock_guard<std::mutex> lock(theRegisteredMutex);
	for (const Registered& entry : theRegistered)
	{
		if (entry.d3d == d3d)
			return entry.device;
	}
	return nullptr;
}

void Set_Wanted(unsigned parts)
{
	theWanted = parts;
	theWantedAsked = true;
}

#if RTS_LINUX_SERVER

// The game server draws nothing.
Device* Current() { return nullptr; }
bool Enabled(unsigned) { return false; }
bool Wanted(unsigned) { return false; }
unsigned Light_Set_Of(const LightEnvironmentClass&) { return 0; }
void Flush_Light_Sets() {}
unsigned Bones_Of(const HTreeClass&) { return 0; }
void Flush_Bones() {}
unsigned Begin_Pass() { return 0; }
void End_Pass() {}
unsigned Reserve_Instances(unsigned) { return 0; }
Instance& Frame_Instance(unsigned) { static Instance none; return none; }
void Slots_Queued(unsigned) {}
void Slots_Drawn(unsigned) {}
unsigned Light_Set_Of_Apart(const LightEnvironmentClass&) { return 0; }
void Reserve_Light_Sets(unsigned) {}
void Reserve_Bones(unsigned) {}
float* Take_Bones(unsigned, unsigned& first) { static float none[12]; first = 0; return none; }

#else

// Looked up when the device of DX8Wrapper or the registry changed.
Device* Current()
{
	static IDirect3DDevice8* cachedFor = nullptr;
	static unsigned cachedVersion = 0;
	static Device* cached = nullptr;
	IDirect3DDevice8* d3d = DX8Wrapper::_Get_D3D_Device8();
	if (d3d != cachedFor || cachedVersion != theRegistryVersion)
	{
		cachedFor = d3d;
		cachedVersion = theRegistryVersion;
		cached = Find(d3d);
	}
	return cached;
}

// The parts that are switched on, by their bits.
static unsigned Parts()
{
	if (!theWantedAsked)
	{
		theWantedAsked = true;
		const char* asked = getenv("COMMANDERS_MODERN");
		if (asked != nullptr && asked[0] != 0)
			theWanted = (unsigned)atoi(asked);
	}
	// 1 is every part; otherwise the parts by their bits.
	return theWanted == 1 ? (unsigned)FEATURE_ALL : theWanted;
}

bool Wanted(unsigned feature)
{
	return (Parts() & feature) != 0;
}

bool Enabled(unsigned feature)
{
	return (Parts() & feature) != 0 && Current() != nullptr;
}

unsigned Begin_Pass()
{
	// The table of the light sets is the frame's before any thread asks it.
	Table& table = theTable;
	const unsigned frame = WW3D::Get_Frame_Count();
	if (frame != table.frame || table.stamp == 0)
		table.reset(frame);
	// Never 0, which nothing is marked with.
	if (++thePassCounter == 0)
		thePassCounter = 1;
	ThePassStamp = thePassCounter;
	TheDirectStamp = 0;
	++TheStats.passes;
	return ThePassStamp;
}

void End_Pass()
{
	ThePassStamp = 0;
	TheDirectStamp = 0;
}

unsigned Reserve_Instances(unsigned count)
{
	if (theSlotsQueued == 0)
		theInstanceCount = 0;
	const unsigned first = theInstanceCount;
	theInstanceCount += count;
	if (theInstances.size() < theInstanceCount)
		theInstances.resize(theInstanceCount + theInstanceCount / 2);
	return first;
}

Instance& Frame_Instance(unsigned slot)
{
	return theInstances[slot];
}

void Slots_Queued(unsigned count)
{
	theSlotsQueued += count;
}

void Slots_Drawn(unsigned count)
{
	theSlotsQueued -= count;
}

unsigned Light_Set_Of_Apart(const LightEnvironmentClass& env)
{
	// Begin_Pass made the table the frame's: its stamp stays while the threads run.
	Table& table = theTable;
	if (env.ModernStamp == table.stamp)
		return env.ModernSet;
	LightSet set;
	Build(set, env);
	const uint32_t hash = Hash(set);
	unsigned index;
	{
		std::lock_guard<std::mutex> lock(theTableMutex);
		index = table.find(set, hash);
	}
	env.ModernSet = index;
	env.ModernStamp = table.stamp;
	return index;
}

void Reserve_Light_Sets(unsigned count)
{
	theTable.room(count);
}

void Reserve_Bones(unsigned count)
{
	BoneTable& table = theBones;
	table.begin(WW3D::Get_Frame_Count());
	table.room(count);
}

float* Take_Bones(unsigned count, unsigned& first)
{
	BoneTable& table = theBones;
	first = table.count.fetch_add(count);
	return &table.bones[(size_t)first * 12];
}


unsigned Light_Set_Of(const LightEnvironmentClass& env)
{
	Table& table = theTable;
	const unsigned frame = WW3D::Get_Frame_Count();
	if (frame != table.frame || table.stamp == 0)
		table.reset(frame);
	if (env.ModernStamp == table.stamp)
		return env.ModernSet;
	LightSet set;
	Build(set, env);
	const unsigned index = table.find(set, Hash(set));
	env.ModernSet = index;
	env.ModernStamp = table.stamp;
	return index;
}

void Flush_Light_Sets()
{
	Table& table = theTable;
	if (table.flushed >= table.sets.size())
		return;
	Device* device = Current();
	if (device != nullptr)
		device->Set_Light_Sets(table.flushed, (unsigned)table.sets.size() - table.flushed, &table.sets[table.flushed]);
	table.flushed = (unsigned)table.sets.size();
}

unsigned Bones_Of(const HTreeClass& tree)
{
	BoneTable& table = theBones;
	table.begin(WW3D::Get_Frame_Count());
	const auto found = table.first.find(&tree);
	if (found != table.first.end())
		return found->second;
	const int pivots = tree.Num_Pivots();
	table.room((unsigned)pivots);
	const unsigned first = table.count;
	float* out = &table.bones[(size_t)first * 12];
	static_assert(sizeof(Matrix3D) == 12 * sizeof(float), "a bone is the rows of a Matrix3D");
	for (int pivot = 0; pivot < pivots; ++pivot, out += 12)
		memcpy(out, &tree.Get_Transform(pivot), 12 * sizeof(float));
	table.count = first + (unsigned)pivots;
	table.first.emplace(&tree, first);
	return first;
}

void Flush_Bones()
{
	BoneTable& table = theBones;
	const unsigned count = table.count;
	if (table.flushed >= count)
		return;
	Device* device = Current();
	if (device != nullptr)
		device->Set_Bones(table.flushed, count - table.flushed, &table.bones[(size_t)table.flushed * 12]);
	TheStats.bones += count - table.flushed;
	table.flushed = count;
}

#endif

} // namespace DX8Modern
