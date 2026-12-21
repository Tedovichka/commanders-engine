/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// AI.cpp
// The Artificial Intelligence system
// Author: Michael S. Booth, November 2000
#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/CRCDebug.h"
#include "Common/GameState.h"
#include "Common/PerfTimer.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
#include "GameNetwork/NetAuthorityEngine.h"
#endif
#include "Common/ThingTemplate.h"
#include "Common/Xfer.h"
#include "Common/XferCRC.h"

#include "GameLogic/AI.h"
#include "GameLogic/PartitionManager.h"
#include "GameLogic/Module/AIUpdate.h"
#include "GameLogic/Module/ContainModule.h"
#include "GameLogic/ScriptEngine.h"
#include "GameLogic/SidesList.h"
#include "GameLogic/AIPathfind.h"
#include "GameLogic/Weapon.h"

extern void addIcon(const Coord3D *pos, Real width, Int numFramesDuration, RGBColor color);


///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE CLASS ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
void TAiData::addSideInfo(AISideInfo *infoToAdd)
{
	infoToAdd->m_next = m_sideInfo;
	m_sideInfo = infoToAdd;
}

void TAiData::addFactionBuildList(AISideBuildList *buildList)
{

	AISideBuildList *info = m_sideBuildLists;
	while (info) {
		if (buildList->m_side == info->m_side) {
			deleteInstance(info->m_buildList);
			info->m_buildList = buildList->m_buildList;
			buildList->m_buildList = nullptr;
			buildList->m_next = nullptr;
			deleteInstance(buildList);
			return;
		}
		info = info->m_next;
	}
	buildList->m_next = m_sideBuildLists;
	m_sideBuildLists = buildList;
}

TAiData::~TAiData()
{
	AISideInfo *info = m_sideInfo;
	m_sideInfo = nullptr;
	while (info) {
		AISideInfo *cur = info;
		info = info->m_next;
		deleteInstance(cur);
	}

	AISideBuildList *build = m_sideBuildLists;
	m_sideBuildLists = nullptr;
	while (build) {
		AISideBuildList *cur = build;
		build = build->m_next;
		deleteInstance(cur);
	}

}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE CLASS ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
AISideBuildList::AISideBuildList( AsciiString side ) :
	m_side(side),
	m_buildList(nullptr),
	m_next(nullptr)
{
}

AISideBuildList::~AISideBuildList()
{
	deleteInstance(m_buildList); // note - deletes all in the list.
	m_buildList = nullptr;
}

void AISideBuildList::addInfo(BuildListInfo *info)
{
	// Add to the end of the list.
	if (m_buildList == nullptr) {
		m_buildList = info;
	} else {
		BuildListInfo *cur = m_buildList;
		while (cur && cur->getNext()) {
			cur = cur->getNext();
		}
		DEBUG_ASSERTCRASH(cur && cur->getNext()==nullptr, ("Logic error."));
		cur->setNextBuildList(info);
	}
	info->setNextBuildList(nullptr); // should be at the end of the list.
}

///////////////////////////////////////////////////////////////////////////////////////////////////
// PRIVATE DATA ///////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////////////////////////
static const FieldParse TheAIFieldParseTable[] =
{

	{ "StructureSeconds",				INI::parseReal,nullptr,		offsetof( TAiData, m_structureSeconds ) },
	{ "TeamSeconds",						INI::parseReal,nullptr,		offsetof( TAiData, m_teamSeconds ) },
	{ "Wealthy",								INI::parseInt,nullptr,			offsetof( TAiData, m_resourcesWealthy ) },
	{ "Poor",										INI::parseInt,nullptr,		  offsetof( TAiData, m_resourcesPoor ) },
	{ "ForceIdleMSEC",					INI::parseDurationUnsignedInt,nullptr,offsetof( TAiData, m_forceIdleFramesCount )	},
	{ "StructuresWealthyRate",	INI::parseReal,nullptr,		offsetof( TAiData, m_structuresWealthyMod ) },
	{ "TeamsWealthyRate",				INI::parseReal,nullptr,		offsetof( TAiData, m_teamWealthyMod ) },
	{ "StructuresPoorRate",			INI::parseReal,nullptr,		offsetof( TAiData, m_structuresPoorMod ) },
	{ "TeamsPoorRate",					INI::parseReal,nullptr,		offsetof( TAiData, m_teamPoorMod ) },
	{ "TeamResourcesToStart",		INI::parseReal,nullptr,		offsetof( TAiData, m_teamResourcesToBuild ) },
	{ "GuardInnerModifierAI",		INI::parseReal,nullptr,		offsetof( TAiData, m_guardInnerModifierAI ) },
	{ "GuardOuterModifierAI",		INI::parseReal,nullptr,		offsetof( TAiData, m_guardOuterModifierAI ) },
	{ "GuardInnerModifierHuman",INI::parseReal,nullptr,		offsetof( TAiData, m_guardInnerModifierHuman ) },
	{ "GuardOuterModifierHuman",INI::parseReal,nullptr,		offsetof( TAiData, m_guardOuterModifierHuman ) },
	{ "GuardChaseUnitsDuration",				INI::parseDurationUnsignedInt,nullptr,		offsetof( TAiData, m_guardChaseUnitFrames ) },
	{ "GuardEnemyScanRate",				INI::parseDurationUnsignedInt,nullptr,		offsetof( TAiData, m_guardEnemyScanRate ) },
	{ "GuardEnemyReturnScanRate",				INI::parseDurationUnsignedInt,nullptr,		offsetof( TAiData, m_guardEnemyReturnScanRate ) },
	{ "SkirmishGroupFudgeDistance",	INI::parseReal,nullptr,		offsetof( TAiData, m_skirmishGroupFudgeValue ) },

	{ "RepulsedDistance",				INI::parseReal,nullptr,		offsetof( TAiData, m_repulsedDistance ) },
	{ "EnableRepulsors",				INI::parseBool,nullptr,		offsetof( TAiData, m_enableRepulsors ) },

	{	"AlertRangeModifier",			INI::parseReal,nullptr,		offsetof( TAiData, m_alertRangeModifier)	},
	{	"AggressiveRangeModifier",INI::parseReal,nullptr,		offsetof( TAiData, m_aggressiveRangeModifier)	},

	{ "ForceSkirmishAI",				INI::parseBool,nullptr,		offsetof( TAiData, m_forceSkirmishAI ) },
	{ "RotateSkirmishBases",		INI::parseBool,nullptr,		offsetof( TAiData, m_rotateSkirmishBases ) },

	{ "AttackUsesLineOfSight",	INI::parseBool,nullptr,		offsetof( TAiData, m_attackUsesLineOfSight ) },
	{ "AttackIgnoreInsignificantBuildings",	INI::parseBool,nullptr,		offsetof( TAiData, m_attackIgnoreInsignificantBuildings ) },


	{ "AttackPriorityDistanceModifier", INI::parseReal,nullptr, offsetof( TAiData, m_attackPriorityDistanceModifier) },
 	{ "MaxRecruitRadius",				INI::parseReal,nullptr,		offsetof( TAiData, m_maxRecruitDistance ) },
	{ "SkirmishBaseDefenseExtraDistance",	INI::parseReal,nullptr,	offsetof( TAiData, m_skirmishBaseDefenseExtraDistance ) },

 	{ "WallHeight",							INI::parseReal,nullptr,		offsetof( TAiData, m_wallHeight ) },

	{ "SideInfo",			AI::parseSideInfo,			nullptr, 0 },


	{ "SkirmishBuildList",			AI::parseSkirmishBuildList,			nullptr, 0 },


 	{ "MinInfantryForGroup",		INI::parseInt,nullptr,			offsetof( TAiData, m_minInfantryForGroup ) },
 	{ "MinVehiclesForGroup",		INI::parseInt,nullptr,			offsetof( TAiData, m_minVehiclesForGroup ) },

 	{ "MinDistanceForGroup",		INI::parseReal,nullptr,			offsetof( TAiData, m_minDistanceForGroup ) },
 	{ "DistanceRequiresGroup",	INI::parseReal,nullptr,			offsetof( TAiData, m_distanceRequiresGroup ) },
 	{ "MinClumpDensity",				INI::parseReal,nullptr,			offsetof( TAiData, m_minClumpDensity ) },

 	{ "InfantryPathfindDiameter",		INI::parseInt,nullptr,			offsetof( TAiData, m_infantryPathfindDiameter ) },
 	{ "VehiclePathfindDiameter",		INI::parseInt,nullptr,			offsetof( TAiData, m_vehiclePathfindDiameter ) },
 	{ "RebuildDelayTimeSeconds",		INI::parseInt,nullptr,			offsetof( TAiData, m_rebuildDelaySeconds ) },
 	{ "SupplyCenterSafeRadius",			INI::parseReal,nullptr,			offsetof( TAiData, m_supplyCenterSafeRadius ) },

 	{ "AIDozerBoredRadiusModifier",	INI::parseReal,nullptr,			offsetof( TAiData, m_aiDozerBoredRadiusModifier ) },
 	{ "AICrushesInfantry",	INI::parseBool,nullptr,			offsetof( TAiData, m_aiCrushesInfantry ) },

 	{ "MaxRetaliationDistance",	INI::parseReal,nullptr,			offsetof( TAiData, m_maxRetaliateDistance ) },
 	{ "RetaliationFriendsRadius",	INI::parseReal,nullptr,			offsetof( TAiData, m_retaliateFriendsRadius ) },


	{ nullptr,					nullptr,						nullptr,						0 }

};

void AI::parseSideInfo(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	const char* c = ini->getNextToken();
	AsciiString side(c);

	static const FieldParse myFieldParse[] =
		{
			{ "ResourceGatherersEasy",				INI::parseInt,						nullptr, offsetof( AISideInfo, m_easy ) },
			{ "ResourceGatherersNormal",			INI::parseInt,						nullptr, offsetof( AISideInfo, m_normal ) },
      { "ResourceGatherersHard",				INI::parseInt,						nullptr, offsetof( AISideInfo, m_hard ) },
      { "BaseDefenseStructure1",				INI::parseAsciiString,		nullptr, offsetof( AISideInfo, m_baseDefenseStructure1 ) },
			{ "SkillSet1",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet1 ) },
			{ "SkillSet2",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet2 ) },
			{ "SkillSet3",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet3 ) },
			{ "SkillSet4",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet4 ) },
			{ "SkillSet5",										AI::parseSkillSet,				nullptr, offsetof( AISideInfo, m_skillSet5 ) },
			{ nullptr,							nullptr,											nullptr, 0 }
		};

	AISideInfo *resourceInfo = ((TAiData*)instance)->m_sideInfo;
	while (resourceInfo) {
		if (side == resourceInfo->m_side) {
			break;
		}
		resourceInfo = resourceInfo->m_next;
	}
	if (resourceInfo==nullptr)
	{
		resourceInfo = newInstance(AISideInfo);
		((TAiData*)instance)->addSideInfo(resourceInfo);
	}
	resourceInfo->m_side = side;
	ini->initFromINI(resourceInfo, myFieldParse);

}

void AI::parseSkillSet(INI *ini, void *instance, void* store, const void* /*userData*/)
{
	static const FieldParse myFieldParse[] =
		{
			{ "Science",											AI::parseScience,					nullptr, 0 },
			{ nullptr,							nullptr,											nullptr, 0 }
		};

	TSkillSet *skillset = ((TSkillSet*)store);
	skillset->m_numSkills = 0;
	ini->initFromINI(store, myFieldParse);
}

void AI::parseScience(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	TSkillSet *skillset = ((TSkillSet*)instance);
	if (skillset->m_numSkills>=MAX_AI_UPGRADES) {
#ifdef DEBUG_CRASHING
		const char* c = ini->getNextToken();
		DEBUG_CRASH(("Too many SCIENCE skills in skillset. Skill = %s, max is %d", c, MAX_AI_UPGRADES));
#endif
		return;
	}
	skillset->m_skills[skillset->m_numSkills] = SCIENCE_INVALID;
	INI::parseScience(ini, instance, skillset->m_skills+skillset->m_numSkills, nullptr);
	ScienceType science = skillset->m_skills[skillset->m_numSkills];
	if (science != SCIENCE_INVALID) {
		if (TheScienceStore->getSciencePurchaseCost(science)==0) {
			DEBUG_CRASH(("Science %s is not purchaseable, can't be bought.",
				TheScienceStore->getInternalNameForScience(science).str()));
			return;
		}
		skillset->m_numSkills++;
	}
}

void AI::parseSkirmishBuildList(INI *ini, void *instance, void* /*store*/, const void* /*userData*/)
{
	const char* c = ini->getNextToken();
	AsciiString faction(c);

	static const FieldParse myFieldParse[] =
		{
			{ "Structure",			BuildListInfo::parseStructure,			nullptr, 0 },
			{ nullptr,							nullptr,											nullptr, 0 }
		};

	AISideBuildList *build = newInstance(AISideBuildList)(faction);
	ini->initFromINI(build, myFieldParse);
	((TAiData*)instance)->addFactionBuildList(build);

}

//--------------------------------------------------------------------------------------------------------

/// The AI system singleton
AI *TheAI = nullptr;


/**
 * Constructor for the AI system
 */
AI::AI()
{
	m_aiData = NEW TAiData;
	m_pathfinder = NEW Pathfinder;
	m_nextFormationID = NO_FORMATION_ID;
}

/**
 * Initialize the AI system
 */
void AI::init()
{
	m_nextGroupID = 0;
}

/**
 * Reset the AI system in preparation for a new map
 */
void AI::reset()
{
	m_pathfinder->reset();
	while (m_aiData && m_aiData->m_next) {
		TAiData *cur = m_aiData;
		m_aiData = m_aiData->m_next;
		delete cur;
	}

#if RETAIL_COMPATIBLE_AIGROUP
	while (!m_groupList.empty())
	{
		AIGroup *groupToRemove = m_groupList.front();
		if (groupToRemove)
		{
			destroyGroup(groupToRemove);
		}
		else
		{
			m_groupList.pop_front(); // nullptr group, just kill from list.  Shouldn't really happen, but just in case.
		}
	}
#else
	DEBUG_ASSERTCRASH(m_groupList.empty(), ("AI::m_groupList is expected empty already"));

	m_groupList.clear(); // Clear just in case...
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	m_groupPlaces.clear();
#endif
#endif

	m_nextGroupID = 0;
	m_nextFormationID = NO_FORMATION_ID;
	getNextFormationID(); // increment once past NO_FORMATION_ID.  jba.
}

/**
 * Update the AI system
 */
void AI::update()
{
	// Do pathfinding.
	m_pathfinder->processPathfindQueue();

	// run player updates
	{
		ThePlayerList->UPDATE();
	}

}

/**
 * Destroy the AI system
 */
AI::~AI()
{
	delete m_pathfinder;
	m_pathfinder = nullptr;

	while (m_aiData)
	{
		TAiData *cur = m_aiData;
		m_aiData = m_aiData->m_next;
		delete cur;
	}
}


void AI::newOverride()
{
	TAiData *cur = m_aiData;
	m_aiData = NEW TAiData;
	*m_aiData = *cur;
	m_aiData->m_sideInfo = nullptr;
	AISideInfo *info = cur->m_sideInfo;
	while (info) {
		AISideInfo *newInfo = newInstance(AISideInfo);
		*newInfo = *info;
		newInfo->m_next = nullptr;
		addSideInfo(newInfo);
		info = info->m_next;
	}
	m_aiData->m_sideBuildLists = nullptr;
	AISideBuildList *build = cur->m_sideBuildLists;
	while (build) {
		AISideBuildList *newbuild = newInstance(AISideBuildList)(build->m_side);
		newbuild->m_next = nullptr;
		newbuild->m_buildList = build->m_buildList->duplicate();
		m_aiData->addFactionBuildList(newbuild);
		build = build->m_next;
	}
	m_aiData->m_next = cur;
}

void AI::addSideInfo(AISideInfo *infoToAdd)
{
	m_aiData->addSideInfo(infoToAdd);

}

//-------------------------------------------------------------------------------------------------
/** Parse GameData entry */
//-------------------------------------------------------------------------------------------------
void AI::parseAiDataDefinition( INI* ini )
{
	if( TheAI )
	{

		//
		// if the type of loading we're doing creates override data, we need to
		// be loading into a new override item
		//
		if( ini->getLoadType() == INI_LOAD_CREATE_OVERRIDES )
			TheAI->newOverride();

		// parse the ini weapon definition
		ini->initFromINI( TheAI->m_aiData, TheAIFieldParseTable );

	}
}




//--------------------------------------------------------------------------------------------------------
/**
 * Create a new AI Group
 */
AIGroupPtr AI::createGroup()
{
	// create a new instance
#if RETAIL_COMPATIBLE_AIGROUP
	AIGroup *group = newInstance(AIGroup);
#else
	AIGroupPtr group;
	group.Assign_No_Add_Ref(newInstance(AIGroup));
#endif

	// add it to the list
//	DEBUG_LOG(("***AIGROUP %x is being added to m_groupList.", group ));
#if RETAIL_COMPATIBLE_AIGROUP
	m_groupList.push_back( group );
#else
	m_groupList.push_back( group.Peek() );
#endif
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	m_groupPlaces[m_groupList.back()] = std::prev(m_groupList.end());
#endif

	return group;
}

/**
 * Destroy the given AI Group
 */
void AI::destroyGroup( AIGroup *group )
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	// Every group of the list has its place, and only those: createGroup adds both, this erases
	// both, reset clears both. A group without a place is not in the list, as when ~AIGroup ->
	// removeAll lets go of its last reference and calls this for itself once more.
	const std::unordered_map<AIGroup *, std::list<AIGroup *>::iterator>::iterator place = m_groupPlaces.find(group);
	if (place == m_groupPlaces.end())
		return;
	std::list<AIGroup *>::iterator i = place->second;
	m_groupPlaces.erase(place);
#else
	std::list<AIGroup *>::iterator i = std::find( m_groupList.begin(), m_groupList.end(), group );
#endif

	// make sure group is actually in the list
	if (i == m_groupList.end())
		return;

	DEBUG_ASSERTCRASH(group != nullptr, ("A null group made its way into the AIGroup list.. jkmcd"));

	// remove it
//	DEBUG_LOG(("***AIGROUP %x is being removed from m_groupList.", group ));
	m_groupList.erase( i );

	// destroy group
	deleteInstance(group);
}

/**
 * Given an ID, return the associated AIGroup
 */
AIGroup *AI::findGroup( UnsignedInt id )
{
	/// @todo Optimize this (MSB)
	std::list<AIGroup *>::iterator i;
	for( i=m_groupList.begin(); i!=m_groupList.end(); ++i )
		if ((*i)->getID() == id)
			return (*i);

	return nullptr;
}

Bool AI::doesGroupExist(AIGroup* group) const
{
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
	return m_groupPlaces.find(group) != m_groupPlaces.end();
#else
	return std::find(m_groupList.begin(), m_groupList.end(), group) != m_groupList.end();
#endif
}

//--------------------------------------------------------------------------------------------------------
/**
 * Get the next formation id.
 */
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
//-----------------------------------------------------------------------------
void AI::friend_getGroups(std::vector<SavedGroup>& out, UnsignedInt& nextGroupID, Int& nextFormationID) const
{
	out.clear();
	for (std::list<AIGroup *>::const_iterator it = m_groupList.begin(); it != m_groupList.end(); ++it)
	{
		const AIGroup *group = *it;
		if (group == nullptr)
			continue;
		SavedGroup saved;
		saved.id = group->m_id;
		saved.speed = group->m_speed;
		saved.dirty = group->m_dirty;
		for (std::list<Object *>::const_iterator member = group->m_memberList.begin(); member != group->m_memberList.end(); ++member)
		{
			if (*member != nullptr)
				saved.members.push_back((*member)->getID());
		}
		out.push_back(saved);
	}
	nextGroupID = m_nextGroupID;
	nextFormationID = static_cast<Int>(m_nextFormationID);
}

//-----------------------------------------------------------------------------
Int AI::friend_setGroups(const std::vector<SavedGroup>& groups, UnsignedInt nextGroupID, Int nextFormationID)
{
	Int missing = 0;
	for (size_t i = 0; i < groups.size(); ++i)
	{
		const SavedGroup& saved = groups[i];
		AIGroupPtr group = createGroup();
		group->m_id = saved.id;
		for (size_t k = 0; k < saved.members.size(); ++k)
		{
			Object *obj = TheGameLogic->findObjectByID(saved.members[k]);
			if (obj == nullptr)
			{
				++missing;
				continue;
			}
			const Int before = group->getCount();
			group->add(obj);
			if (group->getCount() == before)
				++missing;
		}
		group->m_speed = saved.speed;
		group->m_dirty = saved.dirty;
	}
	m_nextGroupID = nextGroupID;
	m_nextFormationID = static_cast<FormationID>(nextFormationID);
	return missing;
}
#endif

FormationID AI::getNextFormationID()
{
	FormationID nextVal = m_nextFormationID;
	m_nextFormationID = (FormationID) (nextVal+1);
	return nextVal;
}

//-----------------------------------------------------------------------------
class PartitionFilterLiveMapEnemies : public PartitionFilter
{
private:
	const Object *m_obj;
public:
	PartitionFilterLiveMapEnemies(const Object *obj) : m_obj(obj) { }

	virtual Bool allow(Object *objOther) override
	{
		// this is way fast (bit test) so do it first.
		if (objOther->isEffectivelyDead())
			return false;

		// this is also way fast (bit test) so do it next.
		if (objOther->isOffMap() != m_obj->isOffMap())
			return false;

		Relationship r = m_obj->getRelationship(objOther);
		if (r != ENEMIES)
			return false;

		return true;
	}

#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterLiveMapEnemies"; }
#endif
};

#ifdef RTS_HAS_AUTHORITATIVE_SERVER
//-----------------------------------------------------------------------------
/**
 * The players whose objects PartitionFilterLiveMapEnemies may let through for me, one bit a player
 * index: my relationship to an object depends on the player of the object alone, unless my team or
 * my player has a relationship to a particular team, when it is every player.
 */
static UnsignedInt64 playersOfPossibleEnemies(const Object *me)
{
	return PartitionFilterRelationship::possibleOwners(me, PartitionFilterRelationship::ALLOW_ENEMIES);
}


/// What the check of the bounded search needs to see where it differs from the full one.
static void describeTarget(const char *what, const Object *me, const Object *target, const AttackPriorityInfo *info)
{
	if (target == nullptr)
	{
		AuthorityLog("    %s: none", what);
		return;
	}
	const Player *owner = target->getControllingPlayer();
	const PartitionData *pd = target->friend_getConstPartitionData();
	Int cellX = -1, cellY = -1;
	ThePartitionManager->worldToCell(target->getPosition()->x, target->getPosition()->y, &cellX, &cellY);
	const PartitionCell *cell = ThePartitionManager->getCellAt(cellX, cellY);
	AuthorityLog("    %s: %s %u of player %d, counted for %d, cell (%d,%d) owners %llx, distance %.1f, priority %d, relationship %d, dead %d, offmap %d",
		what, target->getTemplate()->getName().str(), (unsigned)target->getID(), owner != nullptr ? owner->getPlayerIndex() : -1,
		pd != nullptr ? pd->getPresenceOwner() : -2, cellX, cellY, cell != nullptr ? (unsigned long long)const_cast<PartitionCell *>(cell)->getOwnerMask() : 0ull,
		sqrtf(ThePartitionManager->getDistanceSquared(me, target, FROM_BOUNDINGSPHERE_2D)), info->getPriority(target->getTemplate()),
		(Int)me->getRelationship(target), target->isEffectivelyDead() ? 1 : 0, target->isOffMap() ? 1 : 0);
}

static void logPriorityDisagreement(const Object *me, const AttackPriorityInfo *info, const Object *bounded, const Object *full, const char *against)
{
	static Int s_logged = 0;
	if (s_logged >= 60)
		return;
	++s_logged;
	const Player *player = me->getControllingPlayer();
	AuthorityLog("priority search differs from %s: %s %u of player %d at (%.0f,%.0f), enemies of players %llx",
		against, me->getTemplate()->getName().str(), (unsigned)me->getID(), player != nullptr ? player->getPlayerIndex() : -1,
		me->getPosition()->x, me->getPosition()->y, (unsigned long long)playersOfPossibleEnemies(me));
	describeTarget("bounded", me, bounded, info);
	describeTarget(against, me, full, info);
}

#endif
//-----------------------------------------------------------------------------
class PartitionFilterWithinAttackRange : public PartitionFilter
{
private:
	const Object* m_obj;
public:
	PartitionFilterWithinAttackRange(const Object* obj) : m_obj(obj) { }

	virtual Bool allow(Object* objOther) override
	{
		for (Int i = 0; i < WEAPONSLOT_COUNT;	i++ )
		{
			// ignore empty slots.
			const Weapon* w = m_obj->getWeaponInWeaponSlot((WeaponSlotType)i);
			if (w == nullptr)
				continue;

			if (w->isWithinAttackRange(m_obj, objOther))
			{
				return true;
			}
		}
		return false;
	}

#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterWithinAttackRange"; }
#endif
};


typedef struct
{
	Int priority;
	const AttackPriorityInfo *info;
} TPriorityInfo;

static void priorityFunc(Object *obj, void *userData)
{
	TPriorityInfo *dp;
	dp = (TPriorityInfo*)userData;
	Int curPriority = dp->info->getPriority(obj->getTemplate());
	if (curPriority>dp->priority) {
		dp->priority = curPriority;
	}
}


#if !RETAIL_COMPATIBLE_CRC
namespace
{
Bool s_boundedPrioritySearch = TRUE;
Bool s_checkPrioritySearch = FALSE;
AI::PrioritySearchStats s_prioritySearchStats = { 0, 0, 0, 0 };

// The enemy with the best attack priority, less one for each AttackPriorityDistanceModifier of
// distance but at least 1. Of enemies alike in that, the one with the higher priority of its own,
// then the nearer one: as the search over every enemy from near to far chooses.
class PriorityTargetChooser : public PartitionRingVisitor
{
public:
	PriorityTargetChooser(const Object *me, const AttackPriorityInfo *info, Real distanceModifier)
		: m_me(me), m_info(info), m_distanceModifier(distanceModifier), m_maxPriority(info->getMaxPriority()),
		m_best(nullptr), m_effectivePriority(0), m_actualPriority(0), m_bestDistSqr(0.0f), m_weighed(0)
	{
	}

	virtual void visit(Object *theEnemy) override
	{
		++m_weighed;
		Int curPriority = m_info->getPriority(theEnemy->getTemplate());
		if (curPriority == 0)
			return; // don't attack 0 priority targets.

		/* check for garrisoned buildings/vehicles & see if a higher priority unit is inside. */
		ContainModuleInterface* contain = theEnemy->getContain();
		if (contain)
		{
			TPriorityInfo priorityInfo;
			priorityInfo.priority = curPriority;
			priorityInfo.info = m_info;
			contain->iterateContained( priorityFunc, &priorityInfo, false );
			if (priorityInfo.priority > curPriority)
				curPriority = priorityInfo.priority;
		}

		const Real distSqr = ThePartitionManager->getDistanceSquared(m_me, theEnemy, FROM_BOUNDINGSPHERE_2D);
		Int modPriority = curPriority - (Int)WWMath::Div_Safe(WWMath::Sqrtf(distSqr), m_distanceModifier);
		if (modPriority < 1)
			modPriority = 1;
		const Bool better = m_best == nullptr || modPriority > m_effectivePriority
			|| (modPriority == m_effectivePriority && (curPriority > m_actualPriority || (curPriority == m_actualPriority && distSqr < m_bestDistSqr)));
		if (better)
		{
			m_best = theEnemy;
			m_effectivePriority = modPriority;
			m_actualPriority = curPriority;
			m_bestDistSqr = distSqr;
		}
	}

	virtual Bool needsFarther(Real minDist) const override
	{
		if (m_best == nullptr)
			return TRUE;
		Int reachable = m_maxPriority - (Int)WWMath::Div_Safe(minDist, m_distanceModifier);
		if (reachable < 1)
			reachable = 1;
		// A farther ring can still hold an enemy as good and nearer than the best: a ring holds
		// what is at least minDist away, which can be less than the distance of the best.
		return reachable > m_effectivePriority
			|| (reachable == m_effectivePriority && (m_maxPriority > m_actualPriority || minDist * minDist < m_bestDistSqr));
	}

	// TheSuperHackers @performance tedovichka 01/11/2026 False only if visit(theEnemy), now, would leave
	// the choice as it is: with the priority it has, raised to the highest of the set if it contains
	// anything (its contents raise it no higher), at the same distance; the modified priority does not
	// fall as the priority rises, and visit chooses by both. It spares the losers the dearest filters.
	Bool mayBeBetter(Object *theEnemy) const
	{
		if (m_best == nullptr)
			return TRUE;
		Int curPriority = m_info->getPriority(theEnemy->getTemplate());
		if (curPriority == 0)
			return FALSE; // visit chooses no 0 priority target
		if (theEnemy->getContain() != nullptr && m_maxPriority > curPriority)
			curPriority = m_maxPriority;
		const Real distSqr = ThePartitionManager->getDistanceSquared(m_me, theEnemy, FROM_BOUNDINGSPHERE_2D);
		Int modPriority = curPriority - (Int)WWMath::Div_Safe(WWMath::Sqrtf(distSqr), m_distanceModifier);
		if (modPriority < 1)
			modPriority = 1;
		return modPriority > m_effectivePriority
			|| (modPriority == m_effectivePriority && (curPriority > m_actualPriority || (curPriority == m_actualPriority && distSqr < m_bestDistSqr)));
	}

	Object *getBest() const { return m_best; }
	UnsignedInt getWeighed() const { return m_weighed; }

private:
	const Object *m_me;
	const AttackPriorityInfo *m_info;
	Real m_distanceModifier;
	Int m_maxPriority;
	Object *m_best;
	Int m_effectivePriority;
	Int m_actualPriority;
	Real m_bestDistSqr;
	UnsignedInt m_weighed;
};

// Lets through what may change the choice of the chooser so far (see PriorityTargetChooser::mayBeBetter).
class PartitionFilterMayBeBetter : public PartitionFilter
{
public:
	PartitionFilterMayBeBetter(const PriorityTargetChooser& chooser) : m_chooser(chooser) { }
	virtual Bool allow(Object *objOther) override { return m_chooser.mayBeBetter(objOther); }
#if defined(RTS_DEBUG)
	virtual const char* debugGetName() override { return "PartitionFilterMayBeBetter"; }
#endif
private:
	const PriorityTargetChooser& m_chooser;
};
}

void AI::setPrioritySearch(Bool bounded, Bool check)
{
	s_boundedPrioritySearch = bounded;
	s_checkPrioritySearch = check;
}

AI::PrioritySearchStats AI::takePrioritySearchStats()
{
	const PrioritySearchStats stats = s_prioritySearchStats;
	s_prioritySearchStats.searches = 0;
	s_prioritySearchStats.enemiesWeighed = 0;
	s_prioritySearchStats.disagreements = 0;
	s_prioritySearchStats.maskDisagreements = 0;
	return stats;
}
#endif

//-----------------------------------------------------------------------------
/**
 * Return the closest enemy, according to the qualifiers.
 */
Object *AI::findClosestEnemy( const Object *me, Real range, UnsignedInt qualifiers,
														 const AttackPriorityInfo *info, PartitionFilter *optionalFilter)
{

	if ((qualifiers & CAN_ATTACK) && !me->isAbleToAttack())
	{
		/*
			PartitionFilterPossibleToAttack would filter out everything anyway,
			so just punt here.
		*/
		return nullptr;
	}

	// only consider live, on-map enemies.
	// since this gets called a ton, I made a special custom filter to
	// combine several canned ones, in the name of speed (srj)
	PartitionFilterLiveMapEnemies filterObvious(me);

	PartitionFilterWithinAttackRange filterWithinAttackRange(me);

	// never target buildings (unless they can attack)
	PartitionFilterRejectBuildings filterBldgs(me);

	// and only stuff that isn't stealthed (and not detected)
	// (note that stealthed allies aren't hidden from us, but we're only looking for enemies here)
	// *** This doesn't cut it anymore. Bombtrucks can be disguised as an enemy member meaning we
	//     still want to acquire it -- however this old filter fails because the unit is stealthed.
	//PartitionFilterRejectByObjectStatus filterStealth(OBJECT_STATUS_STEALTHED, OBJECT_STATUS_DETECTED);
	// *** Use this new filter
	PartitionFilterStealthedAndUndetected filterStealth( me, false );

	// (optional) only stuff we can see.
	PartitionFilterLineOfSight	filterLOS(me);

	// (optional) only stuff we can attack
	PartitionFilterPossibleToAttack filterAttack(ATTACK_NEW_TARGET, me, CMD_FROM_AI);

	// (optional) only stuff that is significant
	PartitionFilterInsignificantBuildings filterInsignificant(true, false);

	// (optional) only stuff clear of fog
	PartitionFilterFreeOfFog filterFogged(me->getControllingPlayer()->getPlayerIndex());

	PartitionFilter *filters[16];
	Int numFilters = 0;
	Int dearFilter = -1;	// the first of the filters that look farther than the enemy itself

	// Important note: the filters are called in order, and once one rejects an object,
	// the remaining ones are not called, so you should endeavor to
	// arrange them such that the most-coarse (ie, the ones that will usually REJECT
	// the most objects) should come first.
	//
	// srj sez: I actually did profiling on USA04 (enabling FILTER_PROFILING in partition mgr)
	// to determine the order of these. some observations:
	//
	// -- filterTeam is BY FAR the best to put first (since most things near you tend to be nonenemies).
	// -- filterLOS tends to reject a very large number, but is computationally expensive
	// -- filterStealth is BY FAR the least common to be useful, so it goes last.
	// GS Fog check used to be inside can attack, so it feels right to be right after it

	filters[numFilters++] = &filterObvious;

	if( !(qualifiers & ATTACK_BUILDINGS) )
		filters[numFilters++] = &filterBldgs;

	if (qualifiers & WITHIN_ATTACK_RANGE)
		filters[numFilters++] = &filterWithinAttackRange;

	if (qualifiers & CAN_SEE)
	{
		if (dearFilter < 0)
			dearFilter = numFilters;
		filters[numFilters++] = &filterLOS;
	}

	if (qualifiers & CAN_ATTACK)
	{
		if (dearFilter < 0)
			dearFilter = numFilters;
		filters[numFilters++] = &filterAttack;
	}

	if (qualifiers & UNFOGGED)
		filters[numFilters++] = &filterFogged;

	if (qualifiers & IGNORE_INSIGNIFICANT_BUILDINGS)
		filters[numFilters++] = &filterInsignificant;

	filters[numFilters++] = &filterStealth;

	if (optionalFilter)
	{
		filters[numFilters++] = optionalFilter;
	}

	filters[numFilters] = nullptr;

	if (info == nullptr || info == TheScriptEngine->getDefaultAttackInfo())
	{
		// No additional attack info, so just return the closest one.
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		Object* o = ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters, nullptr, nullptr, playersOfPossibleEnemies(me) );
#else
		Object* o = ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters );
#endif
		return o;
	}

#if !RETAIL_COMPATIBLE_CRC
	Object *boundedChoice = nullptr;
	if (s_boundedPrioritySearch)
	{
		++s_prioritySearchStats.searches;
		PriorityTargetChooser chooser(me, info, getAiData()->m_attackPriorityDistanceModifier);
		// TheSuperHackers @performance tedovichka 01/11/2026 An enemy that cannot change the choice so far
		// is passed over before the line of sight and whether we can attack it, the dearest filters. Those
		// and the ones after them only read: LOS, PossibleToAttack, InsignificantBuildings, Stealth and the
		// area. PossibleToAttack may run a search of its own, getClosestObjects for a contact weapon against
		// a structure, which only marks the objects it saw; its marks only make this search see an enemy
		// again, which changes no choice. FreeOfFog is not a mere read: with UNFOGGED, every enemy meets it.
		PartitionFilter *boundedFilters[17];
		PartitionFilterMayBeBetter filterMayBeBetter(chooser);
		PartitionFilter **searchFilters = filters;
		if (dearFilter >= 0 && !(qualifiers & UNFOGGED))
		{
			for (Int i = 0; i < dearFilter; ++i)
				boundedFilters[i] = filters[i];
			boundedFilters[dearFilter] = &filterMayBeBetter;
			for (Int i = dearFilter; i <= numFilters; ++i)
				boundedFilters[i + 1] = filters[i];
			searchFilters = boundedFilters;
		}
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		ThePartitionManager->visitObjectsOutwards(me, range, searchFilters, chooser, playersOfPossibleEnemies(me));
#else
		ThePartitionManager->visitObjectsOutwards(me, range, searchFilters, chooser);
#endif
		s_prioritySearchStats.enemiesWeighed += chooser.getWeighed();
		if (!s_checkPrioritySearch)
			return chooser.getBest();
		boundedChoice = chooser.getBest();
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
		// The same search through every cell: the masks must change nothing.
		PriorityTargetChooser everyCell(me, info, getAiData()->m_attackPriorityDistanceModifier);
		ThePartitionManager->visitObjectsOutwards(me, range, filters, everyCell);
		if (everyCell.getBest() != boundedChoice)
		{
			++s_prioritySearchStats.maskDisagreements;
			logPriorityDisagreement(me, info, boundedChoice, everyCell.getBest(), "every cell");
		}
#endif
	}
#endif

	Object *bestEnemy = nullptr;
	Int			effectivePriority=0;
	Int			actualPriority=0;
	ObjectIterator *iter = ThePartitionManager->iterateObjectsInRange(me, range, FROM_BOUNDINGSPHERE_2D, filters, ITER_SORTED_NEAR_TO_FAR);
	MemoryPoolObjectHolder holder(iter);
#if !RETAIL_COMPATIBLE_CRC
	if (!s_boundedPrioritySearch)
		++s_prioritySearchStats.searches;
#endif
	for (Object *theEnemy = iter->first(); theEnemy; theEnemy = iter->next())
	{
#if !RETAIL_COMPATIBLE_CRC
		if (!s_boundedPrioritySearch)
			++s_prioritySearchStats.enemiesWeighed;
#endif
		Int curPriority = info->getPriority(theEnemy->getTemplate());
		if (curPriority == 0)
			continue; // don't attack 0 priority targets.

		/* check for garrisoned buildings/vehicles & see if a higher priority unit is inside. */
		ContainModuleInterface* contain = theEnemy->getContain();
		if (contain) {
			TPriorityInfo priorityInfo;
			priorityInfo.priority = curPriority;
			priorityInfo.info = info;
			contain->iterateContained( priorityFunc, &priorityInfo, false ) ;
			if (priorityInfo.priority > curPriority) {
				curPriority = priorityInfo.priority;
			}
		}

		Real distSqr = ThePartitionManager->getDistanceSquared(me, theEnemy, FROM_BOUNDINGSPHERE_2D);
		Real dist = WWMath::Sqrtf(distSqr);
		Int modifier = (Int)WWMath::Div_Safe(dist, getAiData()->m_attackPriorityDistanceModifier);
		Int modPriority = curPriority-modifier;
		if (modPriority < 1)
			modPriority = 1;
		if (modPriority > effectivePriority)
		{
			effectivePriority = modPriority;
			actualPriority = curPriority;
			bestEnemy = theEnemy;
		}
		if (modPriority == effectivePriority && curPriority > actualPriority)
		{
			effectivePriority = modPriority;
			actualPriority = curPriority;
			bestEnemy = theEnemy;
		}
	}
	if (bestEnemy) {
		//DEBUG_LOG(("Find closest found %s, hunter %s, info %s", bestEnemy->getTemplate()->getName().str(),
		//	me->getTemplate()->getName().str(), info->getName().str()));
	}
#if !RETAIL_COMPATIBLE_CRC
	if (s_boundedPrioritySearch && s_checkPrioritySearch)
	{
		// Two enemies at the very same distance may come in either order from the sort.
		if (boundedChoice != bestEnemy && (boundedChoice == nullptr || bestEnemy == nullptr
			|| ThePartitionManager->getDistanceSquared(me, boundedChoice, FROM_BOUNDINGSPHERE_2D) != ThePartitionManager->getDistanceSquared(me, bestEnemy, FROM_BOUNDINGSPHERE_2D)))
		{
			++s_prioritySearchStats.disagreements;
#ifdef RTS_HAS_AUTHORITATIVE_SERVER
			logPriorityDisagreement(me, info, boundedChoice, bestEnemy, "the full search");
#endif
		}
		return boundedChoice;
	}
#endif
	return bestEnemy;
}




 /////////////////////////////
/**
 * Return the closest ally, according to the qualifiers.
 */
Object *AI::findClosestAlly( const Object *me, Real range, UnsignedInt qualifiers)
{
	// never target buildings (unless they can attack)
	PartitionFilterRejectBuildings		filterBldgs(me);

	// only consider allies.
	PartitionFilterRelationship	filterTeam(me, PartitionFilterRelationship::ALLOW_ALLIES);

	// and only stuff that is not dead
	PartitionFilterAlive filterAlive;

	// and on map (or not)
	PartitionFilterSameMapStatus filterMapStatus(me);

	// (optional) only stuff we can see.
	PartitionFilterLineOfSight	filterLOS(me);

	PartitionFilter *filters[16];
	Int numFilters = 0;

	filters[numFilters++] = &filterBldgs;
	filters[numFilters++] = &filterTeam;
	filters[numFilters++] = &filterAlive;
	filters[numFilters++] = &filterMapStatus;

	if (qualifiers & CAN_SEE)
		filters[numFilters++] = &filterLOS;

	filters[numFilters] = nullptr;

	return ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters );
}
/////////////////////////////



 /////////////////////////////
/**
 * Return the closest repulsor.
 */
Object *AI::findClosestRepulsor( const Object *me, Real range)
{

	if (!getAiData()->m_enableRepulsors) {
		return nullptr;
	}

	// never target buildings (unless they can attack)
	PartitionFilterRepulsor		filter(me);

	// and only stuff that isn't stealthed (and not detected)
	// (note that stealthed allies aren't hidden from us, but that's ok. jba.)
	PartitionFilterRejectByObjectStatus filterStealth( MAKE_OBJECT_STATUS_MASK( OBJECT_STATUS_STEALTHED ),
																										 MAKE_OBJECT_STATUS_MASK2( OBJECT_STATUS_DETECTED, OBJECT_STATUS_DISGUISED ) );

	PartitionFilter *filters[16];
	Int numFilters = 0;

	filters[numFilters++] = &filter;
	filters[numFilters++] = &filterStealth;
	filters[numFilters] = nullptr;

	return ThePartitionManager->getClosestObject( me, range, FROM_BOUNDINGSPHERE_2D, filters );
}
/////////////////////////////

Real AI::getAdjustedVisionRangeForObject(const Object *object, Int factorsToConsider)
{
	Real originalRange = object->getVisionRange();
	const AIUpdateInterface *ai = object->getAI();
	const TAiData *aiData = TheAI->getAiData();

	if (!ai)
	{
		DEBUG_CRASH(("Unit without AI ('%s') calling AI::getAdjustedVisionRangeForObject. Notify jkmcd.", object->getTemplate()->getName().str()));
		return 0.0f;
	}

	UnsignedInt moodMatrixVal = ai->getMoodMatrixValue();

	if (factorsToConsider & AI_VISIONFACTOR_OWNERTYPE)
	{
		Bool playerIsHuman = (moodMatrixVal & MM_Controller_Player) != 0;

		if (playerIsHuman)
		{
			if (factorsToConsider & AI_VISIONFACTOR_GUARDINNER)
				originalRange *= aiData->m_guardInnerModifierHuman;
			else
				originalRange *= aiData->m_guardOuterModifierHuman;
		}
		else
		{
			if (factorsToConsider & AI_VISIONFACTOR_GUARDINNER)
				originalRange *= aiData->m_guardInnerModifierAI;
			else
				originalRange *= aiData->m_guardOuterModifierAI;
		}
	}

	if (object->getContainedBy() != nullptr)
	{
		originalRange = object->getLargestWeaponRange();
	}
	else
	{
		if ((factorsToConsider & AI_VISIONFACTOR_MOOD) && ((moodMatrixVal & MM_Controller_Player) == 0) )
		{
			switch(moodMatrixVal & MM_Mood_Bitmask)
			{
				case MM_Mood_Sleep:
					return 0.0f;

				case MM_Mood_Passive:
				case MM_Mood_Normal:
					break;

				case MM_Mood_Alert:
					originalRange *= TheAI->getAiData()->m_alertRangeModifier;
					break;

				case MM_Mood_Aggressive:
					originalRange *= TheAI->getAiData()->m_aggressiveRangeModifier;
					break;
			}
		}
	}

#if defined(RTS_DEBUG)
	if (TheGlobalData->m_debugVisibility)
	{
		// ICK. This really nasty statement is used so that we only initialize this color once.
		// It should be exactly double the intensity of its targettable brother.
		static RGBColor theAdjustedVisionColor = {
			(TheGlobalData->m_debugVisibilityTargettableColor.red * 2 <= 1.0f ?
				TheGlobalData->m_debugVisibilityTargettableColor.red * 2 :
				1.0f),
			(TheGlobalData->m_debugVisibilityTargettableColor.green * 2 <= 1.0f ?
				TheGlobalData->m_debugVisibilityTargettableColor.green * 2 :
				1.0f),
			(TheGlobalData->m_debugVisibilityTargettableColor.blue * 2 <= 1.0f ?
				TheGlobalData->m_debugVisibilityTargettableColor.blue * 2 :
				1.0f)
		};

		Vector3 pos(originalRange, 0, 0);
		for (int i = 0; i < TheGlobalData->m_debugVisibilityTileCount; ++i)
		{
			pos.Rotate_Z(1.0f * i / TheGlobalData->m_debugVisibilityTileCount * 2 * PI);
			Coord3D coord = { pos.X + object->getPosition()->x, pos.Y + object->getPosition()->y, pos.Z + object->getPosition()->z };

			addIcon(&coord, TheGlobalData->m_debugVisibilityTileWidth,
											TheGlobalData->m_debugVisibilityTileDuration,
											theAdjustedVisionColor);
		}
	}
#endif
	return originalRange;
}

//-------------------------------------------------------------------------------------------------
TAiData::TAiData() :
m_next(nullptr),
m_sideInfo(nullptr),
m_attackIgnoreInsignificantBuildings(false),
m_skirmishGroupFudgeValue(0.0f),
m_structureSeconds(0),
m_teamSeconds(0),
m_resourcesWealthy(0),
m_resourcesPoor(0),
m_forceIdleFramesCount(1),
m_structuresWealthyMod(0),
m_teamPoorMod(0),
m_teamResourcesToBuild(0),
m_guardInnerModifierAI(0),
m_guardOuterModifierAI(0),
m_guardInnerModifierHuman(0),
m_guardOuterModifierHuman(0),
m_guardChaseUnitFrames(0),
m_guardEnemyScanRate(LOGICFRAMES_PER_SECOND/2),
m_guardEnemyReturnScanRate(LOGICFRAMES_PER_SECOND),
m_wallHeight(0),
m_alertRangeModifier(0),
m_aggressiveRangeModifier(0),
m_attackPriorityDistanceModifier(0),
m_maxRecruitDistance(0),
m_skirmishBaseDefenseExtraDistance(0),
m_repulsedDistance(0),
m_enableRepulsors(false),
m_forceSkirmishAI(false),
m_rotateSkirmishBases(false),
m_attackUsesLineOfSight(true),
m_minInfantryForGroup(3),
m_minVehiclesForGroup(4),
m_minDistanceForGroup(100),
m_minClumpDensity(0.5f),
m_infantryPathfindDiameter(6),
m_vehiclePathfindDiameter(6),
m_supplyCenterSafeRadius(250),
m_rebuildDelaySeconds(10),
m_distanceRequiresGroup(0.0f),
m_sideBuildLists(nullptr),
m_structuresPoorMod(0.0f),
m_teamWealthyMod(0.0f),
m_aiDozerBoredRadiusModifier(2.0),
m_aiCrushesInfantry(true),
m_maxRetaliateDistance(210.0f),
m_retaliateFriendsRadius(120.0f)
{
}

//-------------------------------------------------------------------------------------------------
void TAiData::crc( Xfer *xfer )
{
	xfer->xferReal( &m_structureSeconds );
	xfer->xferReal( &m_teamSeconds );
	xfer->xferInt( &m_resourcesWealthy );
	xfer->xferInt( &m_resourcesPoor );
	xfer->xferUnsignedInt( &m_forceIdleFramesCount );
	xfer->xferReal( &m_structuresWealthyMod );
	xfer->xferReal( &m_teamWealthyMod );
	xfer->xferReal( &m_structuresPoorMod );
	xfer->xferReal( &m_teamPoorMod );
	xfer->xferReal( &m_teamResourcesToBuild );
	xfer->xferReal( &m_guardInnerModifierAI );
	xfer->xferReal( &m_guardOuterModifierAI );
	xfer->xferReal( &m_guardInnerModifierHuman );
	xfer->xferReal( &m_guardOuterModifierHuman );
	xfer->xferUnsignedInt( &m_guardChaseUnitFrames );
	xfer->xferUnsignedInt( &m_guardEnemyScanRate );
	xfer->xferUnsignedInt( &m_guardEnemyReturnScanRate );
	xfer->xferReal( &m_alertRangeModifier );
	xfer->xferReal( &m_aggressiveRangeModifier );
	xfer->xferReal( &m_attackPriorityDistanceModifier );
	xfer->xferReal( &m_maxRecruitDistance );
	xfer->xferReal( &m_skirmishBaseDefenseExtraDistance );
	xfer->xferReal( &m_repulsedDistance );
	xfer->xferBool( &m_enableRepulsors );
	CRCGEN_LOG(("CRC after AI TAiData for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

}

//-----------------------------------------------------------------------------
void TAiData::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

}

//-----------------------------------------------------------------------------
void TAiData::loadPostProcess()
{

}

//-----------------------------------------------------------------------------
void AI::crc( Xfer *xfer )
{

	xfer->xferSnapshot( m_pathfinder );
	CRCGEN_LOG(("CRC after AI pathfinder for frame %d is 0x%8.8X", TheGameLogic->getFrame(), ((XferCRC *)xfer)->getCRC()));

	AsciiString marker;
	TAiData *aiData = m_aiData;
	while (aiData)
	{
		marker = "MARKER:TAiData";
		xfer->xferAsciiString(&marker);
		xfer->xferSnapshot( aiData );
		aiData = aiData->m_next;
	}

	for (std::list<AIGroup *>::iterator groupIt = m_groupList.begin(); groupIt != m_groupList.end(); ++groupIt)
	{
		if (*groupIt)
		{
			marker = "MARKER:AIGroup";
			xfer->xferAsciiString(&marker);
			xfer->xferSnapshot( (*groupIt) );
		}
	}

}

//-----------------------------------------------------------------------------
void AI::xfer( Xfer *xfer )
{

	// version
	XferVersion currentVersion = 1;
	XferVersion version = currentVersion;
	xfer->xferVersion( &version, currentVersion );

}

//-----------------------------------------------------------------------------
void AI::loadPostProcess()
{

}


