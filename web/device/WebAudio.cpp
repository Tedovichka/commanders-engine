// The sound of the browser port. WebAudio lives on the page, not in a worker: the worker sends the page
// each file once, and then what to play, stop and how loud (web_library.js, main.js). The WAV files of
// the game (PCM of 16 bits and IMA ADPCM, which browsers do not decode) go as samples of 16 bits, decoded
// here; the music, MP3, goes as it is, for the page to decode. The page tells when a sound has ended: a
// looping sound and the music play again, speech and the rest end. Positional sounds fade with their
// distance from the microphone of the game and pan with their side of it.
#include "PreRTS.h"

#include <emscripten.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "Common/AudioAffect.h"
#include "Common/AudioEventInfo.h"
#include "Common/AudioEventRTS.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/AudioRequest.h"
#include "Common/AudioSettings.h"
#include "Common/file.h"
#include "Common/FileSystem.h"
#include "Common/GameAudio.h"

extern "C" {
// web_library.js
void web_audio_load_pcm(const char* name, const int16_t* samples, int frames, int channels, int rate);
void web_audio_load_encoded(const char* name, const uint8_t* data, int length);
void web_audio_play(int handle, const char* name, float volume, float pan, float rate);
void web_audio_stop(int handle);
void web_audio_set(int handle, float volume, float pan);
}

namespace
{

// ----------------------------------------------------------------------------------------------
// WAV files
// ----------------------------------------------------------------------------------------------
const int IMA_INDEX[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
const int IMA_STEP[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
	130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
	1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
	7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};

inline int16_t imaNibble(int nibble, int& predictor, int& index)
{
	const int step = IMA_STEP[index];
	int diff = step >> 3;
	if (nibble & 1) diff += step >> 2;
	if (nibble & 2) diff += step >> 1;
	if (nibble & 4) diff += step;
	predictor += (nibble & 8) ? -diff : diff;
	predictor = predictor < -32768 ? -32768 : predictor > 32767 ? 32767 : predictor;
	index += IMA_INDEX[nibble & 7];
	index = index < 0 ? 0 : index > 88 ? 88 : index;
	return (int16_t)predictor;
}

uint16_t read16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t read32(const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)); }

// The samples of a WAV of PCM of 8 or 16 bits or of IMA ADPCM, interleaved.
bool decodeWav(const std::vector<uint8_t>& file, std::vector<int16_t>& samples, int& channels, int& rate)
{
	if (file.size() < 12 || memcmp(file.data(), "RIFF", 4) != 0 || memcmp(file.data() + 8, "WAVE", 4) != 0)
		return false;
	int format = 0, bits = 0, blockAlign = 0;
	const uint8_t* data = nullptr;
	size_t dataSize = 0;
	for (size_t at = 12; at + 8 <= file.size();)
	{
		const uint32_t size = read32(&file[at + 4]);
		const uint8_t* chunk = &file[at + 8];
		const size_t available = std::min<size_t>(size, file.size() - at - 8);
		if (memcmp(&file[at], "fmt ", 4) == 0 && available >= 16)
		{
			format = read16(chunk);
			channels = read16(chunk + 2);
			rate = (int)read32(chunk + 4);
			blockAlign = read16(chunk + 12);
			bits = read16(chunk + 14);
		}
		else if (memcmp(&file[at], "data", 4) == 0)
		{
			data = chunk;
			dataSize = available;
		}
		at += 8 + size + (size & 1);
	}
	if (data == nullptr || channels < 1 || channels > 2 || rate <= 0)
		return false;

	if (format == 1 && bits == 16)
	{
		samples.resize(dataSize / 2);
		memcpy(samples.data(), data, samples.size() * 2);
		return true;
	}
	if (format == 1 && bits == 8)
	{
		samples.resize(dataSize);
		for (size_t i = 0; i < dataSize; ++i)
			samples[i] = (int16_t)((data[i] - 128) << 8);
		return true;
	}
	if (format == 0x11 && bits == 4 && blockAlign > 4 * channels)
	{
		// Blocks of IMA ADPCM: a header of each channel (the first sample and the step index), then words
		// of eight samples of four bits, a word of each channel in turn.
		const int framesPerBlock = (blockAlign - 4 * channels) * 2 / channels + 1;
		samples.clear();
		samples.reserve((dataSize / blockAlign + 1) * framesPerBlock * channels);
		for (size_t block = 0; block + blockAlign <= dataSize; block += blockAlign)
		{
			const uint8_t* p = data + block;
			int predictor[2], index[2];
			for (int c = 0; c < channels; ++c)
			{
				predictor[c] = (int16_t)read16(p + c * 4);
				index[c] = p[c * 4 + 2] > 88 ? 88 : p[c * 4 + 2];
			}
			const size_t first = samples.size();
			samples.resize(first + (size_t)framesPerBlock * channels);
			int16_t* out = &samples[first];
			for (int c = 0; c < channels; ++c)
				out[c] = (int16_t)predictor[c];
			const uint8_t* nibbles = p + 4 * channels;
			const int words = (blockAlign - 4 * channels) / (4 * channels);
			for (int w = 0; w < words; ++w)
			{
				for (int c = 0; c < channels; ++c)
				{
					const uint8_t* word = nibbles + (w * channels + c) * 4;
					for (int b = 0; b < 4; ++b)
					{
						const int frame = 1 + w * 8 + b * 2;
						out[frame * channels + c] = imaNibble(word[b] & 15, predictor[c], index[c]);
						out[(frame + 1) * channels + c] = imaNibble(word[b] >> 4, predictor[c], index[c]);
					}
				}
			}
		}
		return true;
	}
	return false;
}

// ----------------------------------------------------------------------------------------------
// The manager
// ----------------------------------------------------------------------------------------------
std::set<AudioHandle> theEndedSounds;

class WebAudioManager : public AudioManager
{
public:
#if defined(RTS_DEBUG)
	virtual void audioDebugDisplay(DebugDisplayInterface*, void*, FILE*) override {}
#endif

	virtual void update() override
	{
		AudioManager::update();
		for (AudioRequest* request : m_audioRequests)
		{
			switch (request->m_request)
			{
			case AR_Play: play(request); break;
			case AR_Stop: stop(request->m_handleToInteractOn); break;
			case AR_Pause: stop(request->m_handleToInteractOn); break;
			}
			releaseAudioRequest(request);
		}
		m_audioRequests.clear();

		// What the page has finished: again for loops and music, else done.
		for (AudioHandle handle : theEndedSounds)
		{
			auto found = m_playing.find(handle);
			if (found == m_playing.end())
				continue;
			Playing& playing = found->second;
			AudioEventRTS* event = playing.event.Peek();
			const AudioEventInfo* info = event->getAudioEventInfo();
			++playing.completed;
			bool again = false;
			if (info->m_soundType == AT_Music)
				again = true;
			else if ((info->m_control & AC_LOOP) && !playing.stopLooping)
			{
				event->decreaseLoopCount();
				again = event->hasMoreLoops();
			}
			if (again && !playing.name.empty())
				web_audio_play(handle, playing.name.c_str(), volumeOf(event), panOf(event), event->getPitchShift());
			else
				m_playing.erase(found);
		}
		theEndedSounds.clear();

		// Positional sounds follow the microphone, and all of them the volumes of the options and of
		// the scripts, as Miles adjusts what plays when they change.
		const bool volumeChanged = m_volumeHasChanged;
		m_volumeHasChanged = false;
		if (volumeChanged)
			printf("WebAudio: the volumes are music %.2f, sounds %.2f, positional sounds %.2f, speech %.2f\n",
				m_musicVolume, m_soundVolume, m_sound3DVolume, m_speechVolume);
		for (auto& entry : m_playing)
		{
			Playing& playing = entry.second;
			if (!volumeChanged && !playing.event->isPositionalAudio())
				continue;
			const float volume = volumeOf(playing.event.Peek());
			const float pan = panOf(playing.event.Peek());
			if (std::fabs(volume - playing.volume) > 0.01f || std::fabs(pan - playing.pan) > 0.02f)
			{
				web_audio_set(entry.first, volume, pan);
				playing.volume = volume;
				playing.pan = pan;
			}
		}
	}

	virtual void reset() override
	{
		AudioManager::reset();
		stopAll(AudioAffect_All);
		removeAllAudioRequests();
		removeLevelSpecificAudioEventInfos();
	}

	virtual Bool isCurrentlyPlaying(AudioHandle handle) override
	{
		return m_playing.find(handle) != m_playing.end();
	}

	virtual void stopAudio(AudioAffect which) override { stopAll(which); }
	virtual void pauseAudio(AudioAffect which) override { stopAll(which); }
	virtual void resumeAudio(AudioAffect) override {}
	virtual void pauseAmbient(Bool) override {}
	virtual void killAudioEventImmediately(AudioHandle handle) override { stop(handle); }

	virtual AsciiString nextMusicTrack() override { return changeTrack(true); }
	virtual AsciiString prevMusicTrack() override { return changeTrack(false); }
	virtual Bool isMusicPlaying() const override { return findMusic(nullptr) != nullptr; }
	virtual Bool hasMusicTrackCompleted(const AsciiString& track, Int times) const override
	{
		const Playing* playing = findMusic(&track);
		return playing != nullptr && playing->completed >= times;
	}

	virtual void openDevice() override {}
	virtual void closeDevice() override {}
	virtual void* getDevice() override { return nullptr; }
	virtual void notifyOfAudioCompletion(UnsignedInt, UnsignedInt) override {}
	virtual UnsignedInt getProviderCount() const override { return 1; }
	virtual AsciiString getProviderName(UnsignedInt) const override { return "WebAudio"; }
	virtual UnsignedInt getProviderIndex(AsciiString) const override { return 0; }
	virtual void selectProvider(UnsignedInt) override {}
	virtual void unselectProvider() override {}
	virtual UnsignedInt getSelectedProvider() const override { return 0; }
	virtual void setSpeakerType(UnsignedInt) override {}
	virtual UnsignedInt getSpeakerType() override { return 0; }
	virtual UnsignedInt getNum2DSamples() const override { return 32; }
	virtual UnsignedInt getNum3DSamples() const override { return 48; }
	virtual UnsignedInt getNumStreams() const override { return 4; }
	virtual UnsignedInt getNumAvailable2DSamples() const override { return 32; }
	virtual UnsignedInt getNumAvailable3DSamples() const override { return 48; }

	virtual Bool doesViolateLimit(AudioEventRTS* event) const override
	{
		const Int limit = event->getAudioEventInfo()->m_limit;
		return limit > 0 && countPlaying(event->getEventName()) >= limit;
	}
	virtual Bool isPlayingLowerPriority(AudioEventRTS*) const override { return false; }
	virtual Bool isPlayingAlready(AudioEventRTS* event) const override { return countPlaying(event->getEventName()) > 0; }
	virtual Bool isObjectPlayingVoice(UnsignedInt objectID) const override
	{
		for (const auto& entry : m_playing)
		{
			AudioEventRTS* event = entry.second.event.Peek();
			if (event->getObjectID() == objectID && (event->getAudioEventInfo()->m_type & ST_VOICE))
				return true;
		}
		return false;
	}
	virtual void adjustVolumeOfPlayingAudio(AsciiString name, Real volume) override
	{
		for (auto& entry : m_playing)
		{
			if (entry.second.event->getEventName() == name)
			{
				entry.second.event->setVolume(volume);
				web_audio_set(entry.first, volumeOf(entry.second.event.Peek()), panOf(entry.second.event.Peek()));
			}
		}
	}
	virtual void removePlayingAudio(AsciiString name) override
	{
		std::vector<AudioHandle> handles;
		for (const auto& entry : m_playing)
			if (entry.second.event->getEventName() == name)
				handles.push_back(entry.first);
		for (AudioHandle handle : handles)
			stop(handle);
	}
	virtual void removeAllDisabledAudio() override {}
	virtual void* getHandleForBink() override { return nullptr; }
	virtual void releaseHandleForBink() override {}
	virtual void friend_forcePlayAudioEventRTS(const AudioEventRTS* event) override
	{
		AudioEventRTS copy = *event;
		addAudioEvent(&copy);
	}
	virtual void setPreferredProvider(AsciiString) override {}
	virtual void setPreferredSpeaker(AsciiString) override {}
	virtual Real getFileLengthMS(AsciiString) const override { return 0.0f; }
	virtual void closeAnySamplesUsingFile(const void*) override {}
	virtual void setDeviceListenerPosition() override {}

private:
	struct Playing
	{
		RefCountPtr<DynamicAudioEventRTS> event;
		std::string name;
		Int completed = 0;
		Bool stopLooping = FALSE;
		float volume = -1.0f;
		float pan = 0.0f;
	};

	static Int affectOf(const AudioEventRTS* event)
	{
		const AudioEventInfo* info = const_cast<AudioEventRTS*>(event)->getAudioEventInfo();
		switch (info->m_soundType)
		{
		case AT_Music: return AudioAffect_Music;
		case AT_Streaming: return AudioAffect_Speech;
		default: return const_cast<AudioEventRTS*>(event)->isPositionalAudio() ? AudioAffect_Sound3D : AudioAffect_Sound;
		}
	}

	// The volume as Miles has it (MilesAudioManager::getEffectiveVolume): of the event, of its kind, and
	// of its distance for a positional sound.
	float volumeOf(AudioEventRTS* event) const
	{
		Real volume = event->getVolume() * event->getVolumeShift();
		const AudioEventInfo* info = event->getAudioEventInfo();
		switch (info->m_soundType)
		{
		case AT_Music: volume *= m_musicVolume; break;
		case AT_Streaming: volume *= m_speechVolume; break;
		default:
			if (event->isPositionalAudio())
			{
				volume *= m_sound3DVolume;
				const Coord3D* position = event->getCurrentPosition();
				if (position != nullptr)
				{
					Coord3D distance = m_listenerPosition;
					distance.sub(*position);
					const bool global = (info->m_type & ST_GLOBAL) != 0;
					const Real minimum = global ? getAudioSettings()->m_globalMinRange : info->m_minDistance;
					const Real maximum = global ? getAudioSettings()->m_globalMaxRange : info->m_maxDistance;
					const Real length = distance.length();
					if (length >= maximum)
						volume = 0.0f;
					else if (length > minimum && maximum > minimum)
						volume *= 1.0f - (length - minimum) / (maximum - minimum);
				}
				volume *= m_zoomVolume;
			}
			else
				volume *= m_soundVolume;
			break;
		}
		return volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume;
	}

	// Left -1 to right 1, by the side of the microphone the sound is on.
	float panOf(AudioEventRTS* event) const
	{
		if (!event->isPositionalAudio())
			return 0.0f;
		const Coord3D* position = event->getCurrentPosition();
		if (position == nullptr)
			return 0.0f;
		Coord3D toSound = *position;
		toSound.sub(m_listenerPosition);
		const Real length = std::sqrt(toSound.x * toSound.x + toSound.y * toSound.y);
		if (length < 1.0f)
			return 0.0f;
		// The right of the microphone, which looks along its orientation on the ground.
		const Real rightX = m_listenerOrientation.y;
		const Real rightY = -m_listenerOrientation.x;
		const Real side = (toSound.x * rightX + toSound.y * rightY) / length;
		return side < -1.0f ? -1.0f : side > 1.0f ? 1.0f : side * 0.8f;
	}

	Int countPlaying(const AsciiString& name) const
	{
		Int count = 0;
		for (const auto& entry : m_playing)
			if (entry.second.event->getEventName() == name)
				++count;
		return count;
	}

	const Playing* findMusic(const AsciiString* track) const
	{
		for (const auto& entry : m_playing)
		{
			AudioEventRTS* event = entry.second.event.Peek();
			if (event->getAudioEventInfo()->m_soundType == AT_Music && (track == nullptr || event->getEventName() == *track))
				return &entry.second;
		}
		return nullptr;
	}

	AsciiString changeTrack(bool next)
	{
		AsciiString track;
		if (const Playing* playing = findMusic(nullptr))
			track = playing->event->getEventName();
		removeAudioEvent(AHSV_StopTheMusic);
		track = next ? nextTrackName(track) : prevTrackName(track);
		AudioEventRTS newTrack(track);
		addAudioEvent(&newTrack);
		return track;
	}

	// The file of the sound, sent to the page the first time.
	bool load(const AsciiString& filename)
	{
		std::string name = filename.str();
		if (m_loaded.count(name) != 0)
			return true;
		if (m_missing.count(name) != 0)
			return false;
		File* file = TheFileSystem->openFile(filename.str(), File::READ | File::BINARY);
		if (file == nullptr)
		{
			printf("WebAudio: the sound %s is not there\n", filename.str());
			m_missing.insert(name);
			return false;
		}
		std::vector<uint8_t> bytes(file->size());
		const Int read = file->read(bytes.data(), (Int)bytes.size());
		file->close();
		bytes.resize(read > 0 ? read : 0);
		std::vector<int16_t> samples;
		int channels = 0, rate = 0;
		if (decodeWav(bytes, samples, channels, rate))
			web_audio_load_pcm(name.c_str(), samples.data(), (int)(samples.size() / channels), channels, rate);
		else
			web_audio_load_encoded(name.c_str(), bytes.data(), (int)bytes.size());
		m_loaded.insert(name);
		return true;
	}

	void play(AudioRequest* request)
	{
		AudioEventRTS* event = request->m_pendingEvent.Peek();
		if (event == nullptr || event->getAudioEventInfo() == nullptr)
			return;
		const AudioHandle kill = event->getHandleToKill();
		if (kill != 0)
			stop(kill);
		if (event->getAudioEventInfo()->m_soundType == AT_Music)
			stopAll(AudioAffect_Music);
		const AsciiString filename = event->getFilename();
		if (filename.isEmpty() || !load(filename))
			return;
		const AudioHandle handle = event->getPlayingHandle();
		Playing& playing = m_playing[handle];
		playing.event = request->m_pendingEvent;
		playing.name = filename.str();
		playing.stopLooping = request->m_requestStop;
		playing.volume = volumeOf(event);
		playing.pan = panOf(event);
		web_audio_play(handle, playing.name.c_str(), playing.volume, playing.pan, event->getPitchShift());
	}

	void stop(AudioHandle handle)
	{
		if (handle == AHSV_StopTheMusic || handle == AHSV_StopTheMusicFade)
		{
			stopAll(AudioAffect_Music);
			return;
		}
		auto found = m_playing.find(handle);
		if (found == m_playing.end())
			return;
		web_audio_stop(handle);
		m_playing.erase(found);
	}

	void stopAll(Int which)
	{
		std::vector<AudioHandle> handles;
		for (const auto& entry : m_playing)
			if (affectOf(entry.second.event.Peek()) & which)
				handles.push_back(entry.first);
		for (AudioHandle handle : handles)
			stop(handle);
	}

	std::map<AudioHandle, Playing> m_playing;
	std::set<std::string> m_loaded;
	std::set<std::string> m_missing;
};

} // namespace

AudioManager* CreateWebAudioManager()
{
	return NEW WebAudioManager;
}

extern "C" {
// The page has finished playing a sound.
EMSCRIPTEN_KEEPALIVE void web_audio_ended(int handle)
{
	theEndedSounds.insert((AudioHandle)handle);
}
}
