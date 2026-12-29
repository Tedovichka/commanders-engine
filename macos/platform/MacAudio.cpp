// The macOS app: the sound of web/device/WebAudio.cpp, which the page plays with WebAudio in the browser, mixed here and
// played with CoreAudio. The mixer is the Android app's (android/device/AndroidAudio.cpp), with the system's default
// output unit in place of AAudio and AudioToolbox in place of MediaCodec. The engine hands each file over once: WAV as
// samples of 16 bits, decoded by WebAudio.cpp; MP3 as it is, decoded here on a thread of its own, as the page decodes
// it. Then it says what to play, how loud and at which side, and hears when a sound ended (web_audio_ended, on the
// engine's thread at its next frame).
//
// A silent run (MacAudio_setSilent: a headless run, which must not be heard by the person at the Mac) opens no
// output: the sounds go on by the clock of the engine's frames and end when they would have, heard by nobody.
//
// How loud the output is goes into the engine's log with the mixer's other numbers (MacAudio_report): a player who
// hears nothing has the volumes of his settings near nothing, or an output that plays what nobody hears, and the log
// tells which. COMMANDERS_AUDIO_MEASURE=1 has a silent run mix all the same, into a buffer that nothing plays, so that
// the level can be measured with no sound at all.
#include "MacPlatform.h"

#include <AudioToolbox/AudioToolbox.h>
#include <AudioUnit/AudioUnit.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" void web_audio_ended(int handle);

namespace
{
struct Pcm
{
	std::vector<int16_t> samples; ///< interleaved
	int channels = 1;
	int rate = 22050;
	size_t frames() const { return channels > 0 ? samples.size() / static_cast<size_t>(channels) : 0; }
};

struct Voice
{
	int handle = 0;
	std::string name;
	std::shared_ptr<Pcm> pcm; ///< null while its MP3 is being decoded
	uint64_t position = 0;    ///< in frames of the sound, 32 bits of them and 32 of a fraction
	float rate = 1.0f;
	float volume = 1.0f;
	float pan = 0.0f;
	bool unheard = false;     ///< not among the loudest of this mix (MIXED_VOICES)
};

/// The voices mixed at once, the loudest: as many as the samples that WebAudio.cpp says the game has (32 for the
/// interface, 48 in the world). A big battle plays hundreds at once; the others go on unheard, as the game's sounds did
/// for which Miles had no sample left.
const size_t MIXED_VOICES = 80;
const int OUTPUT_RATE = 48000;

std::mutex theMutex;
std::map<std::string, std::shared_ptr<Pcm>> theSounds;
std::map<int, Voice> theVoices;
std::vector<int> theEnded;
AudioUnit theUnit = nullptr;
bool theSilent = false;
bool theOpenFailed = false;
double theSilentClock = 0.0;
// The mixer's work over the last report: its CPU time, the callbacks and the most voices it mixed at once.
double theMixSeconds = 0.0;
int theMixCalls = 0;
size_t theMostVoices = 0;
// The level of what the mixer gave over the last report, before the limit of the output: the squares of its samples,
// the largest of them, those over the limit, and the loudest voice that was mixed.
double theLevelSquares = 0.0;
uint64_t theLevelSamples = 0;
float theLevelPeak = 0.0f;
uint64_t theOverLimit = 0;
float theLoudestVoice = 0.0f;
std::vector<float> theMeasureBuffer;

bool measuredWhenSilent()
{
	static const bool wanted = getenv("COMMANDERS_AUDIO_MEASURE") != nullptr && getenv("COMMANDERS_AUDIO_MEASURE")[0] == '1';
	return wanted;
}

void measure(const float* out, size_t samples)
{
	for (size_t i = 0; i < samples; ++i)
	{
		const float level = std::fabs(out[i]);
		theLevelSquares += static_cast<double>(level) * level;
		if (level > theLevelPeak)
			theLevelPeak = level;
		if (level > 1.0f)
			++theOverLimit;
	}
	theLevelSamples += samples;
}

double threadSeconds()
{
	timespec now = {};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return static_cast<double>(now.tv_sec) + now.tv_nsec * 1e-9;
}

double clockSeconds()
{
	static mach_timebase_info_data_t base = {};
	if (base.denom == 0)
		mach_timebase_info(&base);
	return static_cast<double>(mach_absolute_time()) * base.numer / base.denom * 1e-9;
}

/// Equal-power gains of a side, -1 left to 1 right, as WebAudio's StereoPannerNode gives a mono sound.
void panGains(float pan, float& left, float& right)
{
	const float x = (std::max(-1.0f, std::min(1.0f, pan)) + 1.0f) * 0.25f * static_cast<float>(M_PI);
	left = std::cos(x);
	right = std::sin(x);
}

/// The voices over the next frames of the output, into out (stereo floats) or, without one, only on in time. Under
/// theMutex.
void mix(float* out, int32_t numFrames)
{
	theMostVoices = std::max(theMostVoices, theVoices.size());
	static std::vector<std::pair<float, Voice*>> loud;
	loud.clear();
	if (out != nullptr)
	{
		for (auto& entry : theVoices)
			if (entry.second.pcm && entry.second.volume > 0.0001f)
				loud.emplace_back(entry.second.volume, &entry.second);
		if (loud.size() > MIXED_VOICES)
		{
			std::nth_element(loud.begin(), loud.begin() + MIXED_VOICES, loud.end(),
				[](const std::pair<float, Voice*>& a, const std::pair<float, Voice*>& b) { return a.first > b.first; });
			for (size_t i = MIXED_VOICES; i < loud.size(); ++i)
				loud[i].second->unheard = true;
		}
	}
	const float fraction = 1.0f / 4294967296.0f;
	for (auto it = theVoices.begin(); it != theVoices.end();)
	{
		Voice& voice = it->second;
		if (!voice.pcm)
		{
			++it;
			continue;
		}
		const Pcm& pcm = *voice.pcm;
		const size_t frames = pcm.frames();
		const uint64_t step = static_cast<uint64_t>(static_cast<double>(voice.rate) * pcm.rate / OUTPUT_RATE * 4294967296.0);
		// The frames of this callback before the sound's last frame, which the interpolation reads beside each one.
		const uint64_t last = frames >= 2 ? static_cast<uint64_t>(frames - 1) << 32 : 0;
		const uint64_t left = last > voice.position && step > 0 ? (last - voice.position + step - 1) / step : 0;
		const int32_t count = left < static_cast<uint64_t>(numFrames) ? static_cast<int32_t>(left) : numFrames;
		const bool ended = count < numFrames;
		// A silent sound (the volumes of the options at 0, a sound far away), or one of the quietest, only goes on.
		if (out != nullptr && voice.volume > 0.0001f && !voice.unheard)
		{
			theLoudestVoice = std::max(theLoudestVoice, voice.volume);
			uint64_t position = voice.position;
			const int16_t* samples = pcm.samples.data();
			if (pcm.channels == 1)
			{
				float gainLeft, gainRight;
				panGains(voice.pan, gainLeft, gainRight);
				gainLeft *= voice.volume / 32768.0f;
				gainRight *= voice.volume / 32768.0f;
				for (int32_t i = 0; i < count; ++i)
				{
					const size_t at = static_cast<size_t>(position >> 32);
					const float t = static_cast<float>(static_cast<uint32_t>(position)) * fraction;
					const float a = samples[at];
					const float sample = a + (samples[at + 1] - a) * t;
					out[2 * i] += sample * gainLeft;
					out[2 * i + 1] += sample * gainRight;
					position += step;
				}
			}
			else
			{
				// A stereo sound keeps its sides; the side of the sound moves it as the panner of the page does.
				const size_t channels = static_cast<size_t>(pcm.channels);
				const float gainLeft = voice.volume * (voice.pan > 0.0f ? 1.0f - voice.pan : 1.0f) / 32768.0f;
				const float gainRight = voice.volume * (voice.pan < 0.0f ? 1.0f + voice.pan : 1.0f) / 32768.0f;
				for (int32_t i = 0; i < count; ++i)
				{
					const size_t a = static_cast<size_t>(position >> 32) * channels;
					const float t = static_cast<float>(static_cast<uint32_t>(position)) * fraction;
					const float l = samples[a] + (samples[a + channels] - samples[a]) * t;
					const float r = samples[a + 1] + (samples[a + channels + 1] - samples[a + 1]) * t;
					out[2 * i] += l * gainLeft;
					out[2 * i + 1] += r * gainRight;
					position += step;
				}
			}
		}
		voice.position += step * static_cast<uint64_t>(count);
		voice.unheard = false;
		if (ended)
		{
			theEnded.push_back(voice.handle);
			it = theVoices.erase(it);
		}
		else
			++it;
	}
}

OSStatus render(void*, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 frames, AudioBufferList* data)
{
	const double started = threadSeconds();
	float* out = static_cast<float*>(data->mBuffers[0].mData);
	memset(out, 0, sizeof(float) * 2 * frames);
	std::lock_guard<std::mutex> lock(theMutex);
	mix(out, static_cast<int32_t>(frames));
	measure(out, 2 * static_cast<size_t>(frames));
	for (UInt32 i = 0; i < 2 * frames; ++i)
		out[i] = std::max(-1.0f, std::min(1.0f, out[i]));
	theMixSeconds += threadSeconds() - started;
	++theMixCalls;
	return noErr;
}

/// The default output of the system, stereo floats at OUTPUT_RATE: the unit follows the device the person chooses.
void openOutput()
{
	AudioComponentDescription description = {};
	description.componentType = kAudioUnitType_Output;
	description.componentSubType = kAudioUnitSubType_DefaultOutput;
	description.componentManufacturer = kAudioUnitManufacturer_Apple;
	AudioComponent component = AudioComponentFindNext(nullptr, &description);
	AudioUnit unit = nullptr;
	if (component == nullptr || AudioComponentInstanceNew(component, &unit) != noErr)
	{
		printf("Audio: no output unit of the system\n");
		theOpenFailed = true;
		return;
	}
	AudioStreamBasicDescription format = {};
	format.mSampleRate = OUTPUT_RATE;
	format.mFormatID = kAudioFormatLinearPCM;
	format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
	format.mChannelsPerFrame = 2;
	format.mBitsPerChannel = 32;
	format.mBytesPerFrame = 8;
	format.mBytesPerPacket = 8;
	format.mFramesPerPacket = 1;
	AURenderCallbackStruct callback = { render, nullptr };
	OSStatus status = AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, sizeof(format));
	if (status == noErr)
		status = AudioUnitSetProperty(unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, sizeof(callback));
	if (status == noErr)
		status = AudioUnitInitialize(unit);
	if (status == noErr)
		status = AudioOutputUnitStart(unit);
	if (status != noErr)
	{
		printf("Audio: the output did not start (%d)\n", static_cast<int>(status));
		AudioComponentInstanceDispose(unit);
		theOpenFailed = true;
		return;
	}
	theUnit = unit;
	printf("Audio: CoreAudio, the default output at %d Hz\n", OUTPUT_RATE);
}

struct Memory
{
	const uint8_t* data;
	SInt64 size;
};

OSStatus readMemory(void* client, SInt64 position, UInt32 count, void* buffer, UInt32* actual)
{
	const Memory* memory = static_cast<const Memory*>(client);
	const SInt64 left = position < memory->size ? memory->size - position : 0;
	const UInt32 take = left < count ? static_cast<UInt32>(left) : count;
	memcpy(buffer, memory->data + position, take);
	*actual = take;
	return noErr;
}

SInt64 sizeOfMemory(void* client)
{
	return static_cast<const Memory*>(client)->size;
}

/// MP3 (or any format of the system) into samples of 16 bits, by the system's decoder.
std::shared_ptr<Pcm> decode(const std::vector<uint8_t>& bytes, const std::string& name)
{
	Memory memory = { bytes.data(), static_cast<SInt64>(bytes.size()) };
	AudioFileID file = nullptr;
	if (AudioFileOpenWithCallbacks(&memory, readMemory, nullptr, sizeOfMemory, nullptr, kAudioFileMP3Type, &file) != noErr
		&& AudioFileOpenWithCallbacks(&memory, readMemory, nullptr, sizeOfMemory, nullptr, 0, &file) != noErr)
	{
		printf("Audio: %s is no sound the system reads\n", name.c_str());
		return nullptr;
	}
	auto pcm = std::make_shared<Pcm>();
	ExtAudioFileRef reader = nullptr;
	bool ok = false;
	if (ExtAudioFileWrapAudioFileID(file, false, &reader) == noErr)
	{
		AudioStreamBasicDescription source = {};
		UInt32 size = sizeof(source);
		if (ExtAudioFileGetProperty(reader, kExtAudioFileProperty_FileDataFormat, &size, &source) == noErr)
		{
			pcm->rate = source.mSampleRate > 0 ? static_cast<int>(source.mSampleRate) : 44100;
			pcm->channels = source.mChannelsPerFrame >= 2 ? 2 : 1;
			AudioStreamBasicDescription client = {};
			client.mSampleRate = pcm->rate;
			client.mFormatID = kAudioFormatLinearPCM;
			client.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
			client.mChannelsPerFrame = static_cast<UInt32>(pcm->channels);
			client.mBitsPerChannel = 16;
			client.mBytesPerFrame = 2 * client.mChannelsPerFrame;
			client.mBytesPerPacket = client.mBytesPerFrame;
			client.mFramesPerPacket = 1;
			if (ExtAudioFileSetProperty(reader, kExtAudioFileProperty_ClientDataFormat, sizeof(client), &client) == noErr)
			{
				std::vector<int16_t> block(static_cast<size_t>(16384) * pcm->channels);
				ok = true;
				for (;;)
				{
					AudioBufferList list = {};
					list.mNumberBuffers = 1;
					list.mBuffers[0].mNumberChannels = client.mChannelsPerFrame;
					list.mBuffers[0].mDataByteSize = static_cast<UInt32>(block.size() * sizeof(int16_t));
					list.mBuffers[0].mData = block.data();
					UInt32 frames = 16384;
					if (ExtAudioFileRead(reader, &frames, &list) != noErr)
					{
						ok = false;
						break;
					}
					if (frames == 0)
						break;
					pcm->samples.insert(pcm->samples.end(), block.begin(), block.begin() + static_cast<size_t>(frames) * pcm->channels);
				}
			}
		}
		ExtAudioFileDispose(reader);
	}
	AudioFileClose(file);
	if (!ok || pcm->samples.empty())
	{
		printf("Audio: %s could not be decoded\n", name.c_str());
		return nullptr;
	}
	return pcm;
}
} // namespace

void MacAudio_setSilent(bool silent)
{
	std::lock_guard<std::mutex> lock(theMutex);
	theSilent = silent;
}

void MacAudio_update()
{
	std::vector<int> ended;
	{
		std::lock_guard<std::mutex> lock(theMutex);
		if (theSilent)
		{
			// No output asks for the sounds: they go on by this clock, a quarter of a second a frame at most.
			const double now = clockSeconds();
			const double passed = theSilentClock > 0.0 ? std::min(0.25, now - theSilentClock) : 0.0;
			theSilentClock = now;
			const int32_t frames = static_cast<int32_t>(passed * OUTPUT_RATE);
			if (frames > 0 && measuredWhenSilent())
			{
				theMeasureBuffer.assign(2 * static_cast<size_t>(frames), 0.0f);
				mix(theMeasureBuffer.data(), frames);
				measure(theMeasureBuffer.data(), theMeasureBuffer.size());
				++theMixCalls;
			}
			else if (frames > 0)
				mix(nullptr, frames);
		}
		ended.swap(theEnded);
	}
	for (int handle : ended)
		web_audio_ended(handle);
}

void MacAudio_report()
{
	std::lock_guard<std::mutex> lock(theMutex);
	if (theMixCalls > 0)
	{
		printf("Audio: %d mixes, %.1f ms of CPU, up to %zu voices at once\n", theMixCalls, theMixSeconds * 1000.0, theMostVoices);
		// 0 dB is the loudest the output takes. A mix whose loudest voice is at a few hundredths is the player's volumes.
		if (theLevelSamples > 0 && theLevelPeak > 0.0f)
			printf("Audio: the output at %.1f dB on average, %.1f dB at its loudest, %llu samples over its limit; the loudest voice at %.2f of its sound\n",
				10.0 * std::log10(theLevelSquares / static_cast<double>(theLevelSamples)), 20.0 * std::log10(static_cast<double>(theLevelPeak)),
				static_cast<unsigned long long>(theOverLimit), theLoudestVoice);
		else
			printf("Audio: the output is silent: no voice was mixed\n");
	}
	theMixSeconds = 0.0;
	theMixCalls = 0;
	theMostVoices = 0;
	theLevelSquares = 0.0;
	theLevelSamples = 0;
	theLevelPeak = 0.0f;
	theOverLimit = 0;
	theLoudestVoice = 0.0f;
}

extern "C" {

void web_audio_load_pcm(const char* name, const int16_t* samples, int frames, int channels, int rate)
{
	auto pcm = std::make_shared<Pcm>();
	pcm->channels = channels > 0 ? channels : 1;
	pcm->rate = rate > 0 ? rate : 22050;
	pcm->samples.assign(samples, samples + static_cast<size_t>(frames) * pcm->channels);
	std::lock_guard<std::mutex> lock(theMutex);
	theSounds[name] = pcm;
}

void web_audio_load_encoded(const char* name, const uint8_t* data, int length)
{
	std::string key = name;
	{
		std::lock_guard<std::mutex> lock(theMutex);
		if (theSounds.count(key) != 0)
			return;
		theSounds[key] = nullptr; // being decoded
	}
	std::vector<uint8_t> bytes(data, data + length);
	std::thread([key, bytes = std::move(bytes)]()
	{
		std::shared_ptr<Pcm> pcm = decode(bytes, key);
		std::lock_guard<std::mutex> lock(theMutex);
		theSounds[key] = pcm;
		// The voices that waited for it start now; those of a file that could not be decoded end.
		for (auto& entry : theVoices)
			if (entry.second.name == key && !entry.second.pcm)
			{
				if (pcm)
					entry.second.pcm = pcm;
				else
					theEnded.push_back(entry.first);
			}
	}).detach();
}

void web_audio_play(int handle, const char* name, float volume, float pan, float rate)
{
	std::lock_guard<std::mutex> lock(theMutex);
	// The output opens with the first sound: an engine without sound never asks the system for one.
	if (theUnit == nullptr && !theSilent && !theOpenFailed)
		openOutput();
	const auto found = theSounds.find(name);
	if (found == theSounds.end())
	{
		theEnded.push_back(handle);
		return;
	}
	Voice voice;
	voice.handle = handle;
	voice.name = name;
	voice.pcm = found->second;
	voice.volume = volume;
	voice.pan = pan;
	voice.rate = rate > 0.0f ? rate : 1.0f;
	theVoices[handle] = voice;
}

void web_audio_stop(int handle)
{
	std::lock_guard<std::mutex> lock(theMutex);
	theVoices.erase(handle);
}

void web_audio_set(int handle, float volume, float pan)
{
	std::lock_guard<std::mutex> lock(theMutex);
	const auto found = theVoices.find(handle);
	if (found != theVoices.end())
	{
		found->second.volume = volume;
		found->second.pan = pan;
	}
}

} // extern "C"
