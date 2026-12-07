// The game engine of the browser port: the subsystems of Win32GameEngine, with the files of the
// standard library (the folder of the game, mounted by the worker), the BIG archives, the W3D client
// and logic, the sound of WebAudio.cpp. The page has no window messages to pump: its events come in
// between the frames (WebInput.cpp).
#include "PreRTS.h"

#include "Common/BIGFileSystem.h"
#include "Common/GameEngine.h"
#include "GameClient/ParticleSys.h"
#include "StdDevice/Common/StdLocalFileSystem.h"
#include "W3DDevice/Common/W3DFunctionLexicon.h"
#include "W3DDevice/Common/W3DModuleFactory.h"
#include "W3DDevice/Common/W3DRadar.h"
#include "W3DDevice/Common/W3DThingFactory.h"
#include "W3DDevice/GameClient/W3DGameClient.h"
#include "W3DDevice/GameClient/W3DParticleSys.h"
#include "W3DDevice/GameLogic/W3DGameLogic.h"

AudioManager* CreateWebAudioManager();

namespace
{

class WebGameEngine : public GameEngine
{
public:
	virtual void serviceWindowsOS() override {}

protected:
	virtual LocalFileSystem* createLocalFileSystem() override { return NEW StdLocalFileSystem; }
	virtual ArchiveFileSystem* createArchiveFileSystem() override { return NEW BIGFileSystem; }
	virtual GameLogic* createGameLogic() override { return NEW W3DGameLogic; }
	virtual GameClient* createGameClient() override { return NEW W3DGameClient; }
	virtual ModuleFactory* createModuleFactory() override { return NEW W3DModuleFactory; }
	virtual ThingFactory* createThingFactory() override { return NEW W3DThingFactory; }
	virtual FunctionLexicon* createFunctionLexicon() override { return NEW W3DFunctionLexicon; }
	virtual Radar* createRadar(Bool dummy) override
	{
		if (dummy)
			return NEW RadarDummy;
		return NEW W3DRadar;
	}
	virtual WebBrowser* createWebBrowser() override { return nullptr; }
	virtual ParticleSystemManager* createParticleSystemManager(Bool dummy) override
	{
		if (dummy)
			return NEW ParticleSystemManagerDummy;
		return NEW W3DParticleSystemManager;
	}
	virtual AudioManager* createAudioManager(Bool) override { return CreateWebAudioManager(); }
};

} // namespace

GameEngine* CreateGameEngine()
{
	return NEW WebGameEngine;
}
