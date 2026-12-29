// The Android app: the sound of web/device/WebAudio.cpp, which the page plays with WebAudio in the browser, mixed here and
// played with AAudio. The engine hands each file over once: WAV as samples of 16 bits, decoded by WebAudio.cpp; MP3 as it
// is, decoded here by the system's MediaCodec on a thread of its own, as the page decodes it. Then it says what to play,
// how loud and at which side, and hears when a sound ended (web_audio_ended, on the engine's thread at its next frame).
#include "AndroidAudio.h"

#include <aaudio/AAudio.h>
#include <android/log.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "CommandersEngine", __VA_ARGS__)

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

/// TheSuperHackers @performance tedovichka 15/11/2026 The voices mixed at once, the loudest: as many as the samples that
/// WebAudio.cpp says the game has (32 for the interface, 48 in the world). A big battle plays hundreds at once (764 in the
/// benchmark recording), whose mixing took half a core of the tablet; the others go on unheard, as the game's sounds did
/// for which Miles had no sample left.
const size_t MIXED_VOICES = 80;

std::mutex theMutex;
std::map<std::string, std::shared_ptr<Pcm>> theSounds;
std::map<int, Voice> theVoices;
std::vector<int> theEnded;
AAudioStream* theStream = nullptr;
int theOutputRate = 48000;
bool theReopen = false;
// The mixer's work over the last report: its CPU time, the callbacks and the most voices it mixed at once.
double theMixSeconds = 0.0;
int theMixCalls = 0;
size_t theMostVoices = 0;

double threadSeconds()
{
	timespec now = {};
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now);
	return static_cast<double>(now.tv_sec) + now.tv_nsec * 1e-9;
}

/// Equal-power gains of a side, -1 left to 1 right, as WebAudio's StereoPannerNode gives a mono sound.
void panGains(float pan, float& left, float& right)
{
	const float x = (std::max(-1.0f, std::min(1.0f, pan)) + 1.0f) * 0.25f * static_cast<float>(M_PI);
	left = std::cos(x);
	right = std::sin(x);
}

// TheSuperHackers @performance tedovichka 15/11/2026 The voices in positions of fixed point and a loop of their own for
// mono and for stereo sounds, each without a branch per frame: the mixer of doubles took 40% of a core in a big battle.
aaudio_data_callback_result_t mix(AAudioStream*, void*, void* audioData, int32_t numFrames)
{
	const double started = threadSeconds();
	float* out = static_cast<float*>(audioData);
	memset(out, 0, sizeof(float) * 2 * static_cast<size_t>(numFrames));
	std::lock_guard<std::mutex> lock(theMutex);
	theMostVoices = std::max(theMostVoices, theVoices.size());
	static std::vector<std::pair<float, Voice*>> loud;
	loud.clear();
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
		const uint64_t step = static_cast<uint64_t>(static_cast<double>(voice.rate) * pcm.rate / theOutputRate * 4294967296.0);
		// The frames of this callback before the sound's last frame, which the interpolation reads beside each one.
		const uint64_t last = frames >= 2 ? static_cast<uint64_t>(frames - 1) << 32 : 0;
		const uint64_t left = last > voice.position && step > 0 ? (last - voice.position + step - 1) / step : 0;
		const int32_t count = left < static_cast<uint64_t>(numFrames) ? static_cast<int32_t>(left) : numFrames;
		const bool ended = count < numFrames;
		// A silent sound (the volumes of the options at 0, a sound far away), or one of the quietest, only goes on.
		if (voice.volume > 0.0001f && !voice.unheard)
		{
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
	for (int32_t i = 0; i < 2 * numFrames; ++i)
		out[i] = std::max(-1.0f, std::min(1.0f, out[i]));
	theMixSeconds += threadSeconds() - started;
	++theMixCalls;
	return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

void streamError(AAudioStream*, void*, aaudio_result_t error)
{
	// The device changed (headphones, Bluetooth): the stream is opened again at the next frame of the engine.
	LOG("Audio: the stream stopped (%s), it opens again", AAudio_convertResultToText(error));
	std::lock_guard<std::mutex> lock(theMutex);
	theReopen = true;
}

void openStream()
{
	AAudioStreamBuilder* builder = nullptr;
	if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK)
		return;
	AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
	AAudioStreamBuilder_setChannelCount(builder, 2);
	// Bursts of the system's usual size (some 10-20 ms): a game's sounds need no lower latency, and a callback each 2 ms of
	// the low-latency mode took half a core of the tablet's.
	AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
	AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
	AAudioStreamBuilder_setDataCallback(builder, mix, nullptr);
	AAudioStreamBuilder_setErrorCallback(builder, streamError, nullptr);
	AAudioStream* stream = nullptr;
	const aaudio_result_t result = AAudioStreamBuilder_openStream(builder, &stream);
	AAudioStreamBuilder_delete(builder);
	if (result != AAUDIO_OK)
	{
		LOG("Audio: no stream (%s)", AAudio_convertResultToText(result));
		return;
	}
	theOutputRate = AAudioStream_getSampleRate(stream);
	AAudioStream_requestStart(stream);
	theStream = stream;
	LOG("Audio: AAudio at %d Hz, %d frames a burst", theOutputRate, AAudioStream_getFramesPerBurst(stream));
}

/// MP3 (or any format of the system) into samples of 16 bits, by the system's decoder.
std::shared_ptr<Pcm> decode(const std::vector<uint8_t>& bytes, const std::string& name)
{
	// The bytes in a file of memory, which the extractor reads as a file.
	const int fd = static_cast<int>(syscall(__NR_memfd_create, "commanders-sound", 0));
	if (fd < 0)
		return nullptr;
	for (size_t written = 0; written < bytes.size();)
	{
		const ssize_t count = write(fd, bytes.data() + written, bytes.size() - written);
		if (count <= 0)
		{
			close(fd);
			return nullptr;
		}
		written += static_cast<size_t>(count);
	}
	auto pcm = std::make_shared<Pcm>();
	AMediaExtractor* extractor = AMediaExtractor_new();
	AMediaCodec* codec = nullptr;
	bool ok = false;
	if (AMediaExtractor_setDataSourceFd(extractor, fd, 0, static_cast<off64_t>(bytes.size())) == AMEDIA_OK
		&& AMediaExtractor_getTrackCount(extractor) > 0)
	{
		AMediaFormat* format = AMediaExtractor_getTrackFormat(extractor, 0);
		const char* mime = nullptr;
		int32_t rate = 0, channels = 0;
		AMediaFormat_getString(format, AMEDIAFORMAT_KEY_MIME, &mime);
		AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_SAMPLE_RATE, &rate);
		AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &channels);
		pcm->rate = rate > 0 ? rate : 44100;
		pcm->channels = channels > 0 ? channels : 2;
		AMediaExtractor_selectTrack(extractor, 0);
		codec = mime != nullptr ? AMediaCodec_createDecoderByType(mime) : nullptr;
		if (codec != nullptr && AMediaCodec_configure(codec, format, nullptr, nullptr, 0) == AMEDIA_OK && AMediaCodec_start(codec) == AMEDIA_OK)
		{
			bool inputDone = false;
			for (;;)
			{
				if (!inputDone)
				{
					const ssize_t index = AMediaCodec_dequeueInputBuffer(codec, 10000);
					if (index >= 0)
					{
						size_t capacity = 0;
						uint8_t* buffer = AMediaCodec_getInputBuffer(codec, static_cast<size_t>(index), &capacity);
						const ssize_t size = AMediaExtractor_readSampleData(extractor, buffer, capacity);
						if (size < 0)
						{
							AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
							inputDone = true;
						}
						else
						{
							AMediaCodec_queueInputBuffer(codec, static_cast<size_t>(index), 0, static_cast<size_t>(size),
								AMediaExtractor_getSampleTime(extractor), 0);
							AMediaExtractor_advance(extractor);
						}
					}
				}
				AMediaCodecBufferInfo info;
				const ssize_t out = AMediaCodec_dequeueOutputBuffer(codec, &info, 10000);
				if (out >= 0)
				{
					size_t capacity = 0;
					const uint8_t* buffer = AMediaCodec_getOutputBuffer(codec, static_cast<size_t>(out), &capacity);
					if (buffer != nullptr && info.size > 0)
					{
						const int16_t* samples = reinterpret_cast<const int16_t*>(buffer + info.offset);
						pcm->samples.insert(pcm->samples.end(), samples, samples + info.size / 2);
					}
					AMediaCodec_releaseOutputBuffer(codec, static_cast<size_t>(out), false);
					if ((info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0)
					{
						ok = true;
						break;
					}
				}
				else if (out == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED)
				{
					AMediaFormat* changed = AMediaCodec_getOutputFormat(codec);
					if (AMediaFormat_getInt32(changed, AMEDIAFORMAT_KEY_SAMPLE_RATE, &rate) && rate > 0)
						pcm->rate = rate;
					if (AMediaFormat_getInt32(changed, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &channels) && channels > 0)
						pcm->channels = channels;
					AMediaFormat_delete(changed);
				}
				else if (out != AMEDIACODEC_INFO_TRY_AGAIN_LATER && out != AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
					break;
			}
			AMediaCodec_stop(codec);
		}
		AMediaFormat_delete(format);
	}
	if (codec != nullptr)
		AMediaCodec_delete(codec);
	AMediaExtractor_delete(extractor);
	close(fd);
	if (!ok || pcm->samples.empty())
	{
		LOG("Audio: %s could not be decoded", name.c_str());
		return nullptr;
	}
	return pcm;
}
} // namespace

void AndroidAudio_update()
{
	std::vector<int> ended;
	bool reopen = false;
	{
		std::lock_guard<std::mutex> lock(theMutex);
		ended.swap(theEnded);
		reopen = theReopen;
		theReopen = false;
	}
	if (reopen || theStream == nullptr)
	{
		if (theStream != nullptr)
		{
			AAudioStream_close(theStream);
			theStream = nullptr;
		}
		openStream();
	}
	for (int handle : ended)
		web_audio_ended(handle);
}

void AndroidAudio_report()
{
	std::lock_guard<std::mutex> lock(theMutex);
	if (theMixCalls > 0)
		printf("Audio: %d mixes, %.1f ms of CPU, up to %zu voices at once\n", theMixCalls, theMixSeconds * 1000.0, theMostVoices);
	theMixSeconds = 0.0;
	theMixCalls = 0;
	theMostVoices = 0;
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
