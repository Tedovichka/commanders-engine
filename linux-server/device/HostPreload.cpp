// The host of game servers loads the models and the animations of all things once, before it starts its games
// (AuthoritativeServer::runHost): its games share them, as they share the rest of the loaded game, instead of
// each loading those of its armies and its map into memory of its own. The games keep them: they leave out the
// purge of the assets before the map (GameLogic, doSmartAssetPurgeAndPreload).
#include "PreRTS.h"

#include <cstdio>

#include "Common/ThingFactory.h"
#include "Common/ThingTemplate.h"
#include "W3DDevice/GameClient/Module/W3DModelDraw.h"
#include "W3DDevice/GameClient/W3DAssetManager.h"
#include "W3DDevice/GameClient/W3DDisplay.h"
#include "WW3D2/hanim.h"

namespace
{
struct Preloaded
{
	Int models = 0;
	Int animations = 0;
};

void preloadState(const ModelConditionInfo& state, Preloaded& preloaded)
{
	if (!state.m_modelName.isEmpty())
	{
		TheDisplay->preloadModelAssets(state.m_modelName);
		++preloaded.models;
	}
	for (const W3DAnimationInfo& animation : state.m_animations)
	{
		// The asset manager keeps it after this reference goes.
		if (HAnimClass* handle = W3DDisplay::m_assetManager->Get_HAnim(animation.getName().str()))
		{
			handle->Release_Ref();
			++preloaded.animations;
		}
	}
}
} // namespace

void PreloadHostAssets()
{
	if (TheDisplay == nullptr || W3DDisplay::m_assetManager == nullptr)
		return;
	Preloaded preloaded;
	for (const ThingTemplate* thing = TheThingFactory->firstTemplate(); thing != nullptr; thing = thing->friend_getNextTemplate())
	{
		const ModuleInfo& draws = thing->getDrawModuleInfo();
		for (Int i = 0; i < draws.getCount(); ++i)
		{
			const ModuleData* data = draws.getNthData(i);
			const W3DModelDrawModuleData* draw = data != nullptr ? data->getAsW3DModelDrawModuleData() : nullptr;
			if (draw == nullptr)
				continue;
			for (const ModelConditionInfo& state : draw->m_conditionStates)
				preloadState(state, preloaded);
			for (const TransitionMap::value_type& transition : draw->m_transitionMap)
				preloadState(transition.second, preloaded);
		}
	}
	std::printf("[host] preloaded the models of %d states and %d animations\n", preloaded.models, preloaded.animations);
	std::fflush(stdout);
}
