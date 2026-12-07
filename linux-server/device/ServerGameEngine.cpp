// The game engine of the Linux server: the subsystems of Win32GameEngine as the server runs them
// headless, without Windows, Miles, Bink or a browser. The logic, the client, the modules and the
// things are those of W3D, whose data code the logic needs (models, terrain, bridges) and whose
// drawing headless mode never reaches. Files come from the standard local file system and the
// BIG archives.
#include "PreRTS.h"

#include "Common/AudioEventRTS.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/BIGFileSystem.h"
#include "Common/GameAudio.h"
#include "Common/GameEngine.h"
#include "GameClient/ParticleSys.h"
#include "GameNetwork/AuthoritativeServer.h"
#include "StdDevice/Common/StdLocalFileSystem.h"
#include "W3DDevice/Common/W3DFunctionLexicon.h"
#include "W3DDevice/Common/W3DModuleFactory.h"
#include "W3DDevice/Common/W3DRadar.h"
#include "W3DDevice/Common/W3DThingFactory.h"
#include "W3DDevice/GameClient/W3DGameClient.h"
#include "W3DDevice/GameLogic/W3DGameLogic.h"

namespace
{

// The sounds of the game, which the server plays to nobody: it records them for the clients, as
// RecordingAudioManager of the Windows server does, and keeps no device.
class ServerAudioManager : public AudioManager
{
public:
#if defined(RTS_DEBUG)
	virtual void audioDebugDisplay(DebugDisplayInterface*, void*, FILE*) override {}
#endif
	virtual AudioHandle addAudioEvent(const AudioEventRTS* eventToAdd) override
	{
		if (eventToAdd == nullptr || eventToAdd->getEventName().isEmpty() || eventToAdd->getEventName() == "NoSound")
			return AHSV_NoSound;
		AudioManager::addAudioEvent(eventToAdd); // fills in the event's info
		const AudioHandle handle = allocateNewHandle();
		AuthoritativeServer::recordAudioEvent(*eventToAdd, handle);
		return handle;
	}
	virtual void removeAudioEvent(AudioHandle audioEvent) override
	{
		AuthoritativeServer::recordAudioStop(audioEvent);
		AudioManager::removeAudioEvent(audioEvent);
	}
	virtual Bool isCurrentlyPlaying(AudioHandle handle) override { return AuthoritativeServer::isAudioPlaying(handle); }

	// The requests that a device would play: nobody plays them, so they go each frame.
	virtual void update() override
	{
		AudioManager::update();
		removeAllAudioRequests();
	}
	virtual void reset() override
	{
		AudioManager::reset();
		removeAllAudioRequests();
		removeLevelSpecificAudioEventInfos();
	}

	virtual void stopAudio(AudioAffect) override {}
	virtual void pauseAudio(AudioAffect) override {}
	virtual void resumeAudio(AudioAffect) override {}
	virtual void pauseAmbient(Bool) override {}
	virtual void killAudioEventImmediately(AudioHandle) override {}
	virtual AsciiString nextMusicTrack() override { return AsciiString::TheEmptyString; }
	virtual AsciiString prevMusicTrack() override { return AsciiString::TheEmptyString; }
	virtual Bool isMusicPlaying() const override { return false; }
	virtual Bool hasMusicTrackCompleted(const AsciiString&, Int) const override { return false; }
	virtual void openDevice() override {}
	virtual void closeDevice() override {}
	virtual void* getDevice() override { return nullptr; }
	virtual void notifyOfAudioCompletion(UnsignedInt, UnsignedInt) override {}
	virtual UnsignedInt getProviderCount() const override { return 0; }
	virtual AsciiString getProviderName(UnsignedInt) const override { return AsciiString::TheEmptyString; }
	virtual UnsignedInt getProviderIndex(AsciiString) const override { return 0; }
	virtual void selectProvider(UnsignedInt) override {}
	virtual void unselectProvider() override {}
	virtual UnsignedInt getSelectedProvider() const override { return 0; }
	virtual void setSpeakerType(UnsignedInt) override {}
	virtual UnsignedInt getSpeakerType() override { return 0; }
	virtual UnsignedInt getNum2DSamples() const override { return 0; }
	virtual UnsignedInt getNum3DSamples() const override { return 0; }
	virtual UnsignedInt getNumStreams() const override { return 0; }
	virtual UnsignedInt getNumAvailable2DSamples() const override { return 0; }
	virtual UnsignedInt getNumAvailable3DSamples() const override { return 0; }
	virtual Bool doesViolateLimit(AudioEventRTS*) const override { return false; }
	virtual Bool isPlayingLowerPriority(AudioEventRTS*) const override { return false; }
	virtual Bool isPlayingAlready(AudioEventRTS*) const override { return false; }
	virtual Bool isObjectPlayingVoice(UnsignedInt) const override { return false; }
	virtual void adjustVolumeOfPlayingAudio(AsciiString, Real) override {}
	virtual void removePlayingAudio(AsciiString) override {}
	virtual void removeAllDisabledAudio() override {}
	virtual void* getHandleForBink() override { return nullptr; }
	virtual void releaseHandleForBink() override {}
	virtual void friend_forcePlayAudioEventRTS(const AudioEventRTS*) override {}
	virtual void setPreferredProvider(AsciiString) override {}
	virtual void setPreferredSpeaker(AsciiString) override {}
	virtual Real getFileLengthMS(AsciiString) const override { return 0.0f; }
	virtual void closeAnySamplesUsingFile(const void*) override {}
	virtual void setDeviceListenerPosition() override {}
};

class ServerGameEngine : public GameEngine
{
protected:
	virtual LocalFileSystem* createLocalFileSystem() override { return NEW StdLocalFileSystem; }
	virtual ArchiveFileSystem* createArchiveFileSystem() override { return NEW BIGFileSystem; }
	virtual GameLogic* createGameLogic() override { return NEW W3DGameLogic; }
	virtual GameClient* createGameClient() override { return NEW W3DGameClient; }
	virtual ModuleFactory* createModuleFactory() override { return NEW W3DModuleFactory; }
	virtual ThingFactory* createThingFactory() override { return NEW W3DThingFactory; }
	virtual FunctionLexicon* createFunctionLexicon() override { return NEW W3DFunctionLexicon; }
	virtual Radar* createRadar(Bool) override { return NEW RadarDummy; }
	virtual WebBrowser* createWebBrowser() override { return nullptr; }
	virtual ParticleSystemManager* createParticleSystemManager(Bool) override { return NEW ParticleSystemManagerDummy; }
	virtual AudioManager* createAudioManager(Bool) override { return NEW ServerAudioManager; }
};

} // namespace

GameEngine* CreateGameEngine()
{
	return NEW ServerGameEngine;
}
