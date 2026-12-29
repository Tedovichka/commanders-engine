// The macOS app on the engine's own device: what web/device/native/NativeDevice.cpp is to the Windows engine. The
// Direct3D 8 device of the browser port (web/device: WebD3D8.cpp and its WebGPU half, WebGpuDevice.cpp) is written
// against webgpu.h, which Dawn has natively: here over its Metal backend, as libwebgpu_dawn.dylib in the app
// (macos/tools/build-dawn.sh). This file is what the page and Emscripten were to that device: the adapter and the device
// of WebGPU, the surface of the window's CAMetalLayer, the present, the clock, the picture of a frame.
//
//   COMMANDERS_GPU_VSYNC=1                      present with the display (by default at once, as a benchmark wants)
//   COMMANDERS_SNAPSHOT_SECONDS=20,24           the frames at those seconds after the device started, as
//                                               snapshot-<seconds>.png in the folder of MacDevice_setSnapshotFolder
//   COMMANDERS_GPU_BACKEND=null                 Dawn's backend that draws nothing, for a run of the engine alone
//
// A headless run (MacDevice_setHeadless) has no surface: the frames end in the back buffer of the device, and a
// snapshot reads one back.
//
// The device runs under the render thread of dx8threaded.cpp as on Windows: made on the engine's thread, then every
// queued call on the render thread, and what the engine waits for on its own thread once the render thread has made
// every call before it. Both threads drain a pool of Objective-C's objects at each frame's end: Metal hands out
// autoreleased objects, and neither thread has a run loop to drain them.
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <webgpu/webgpu.h>

#include <mach/mach_time.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "MacPlatform.h"

extern "C" void web_snapshot();	// WebD3D8.cpp: asks the device for the picture of the next frame
extern "C" double emscripten_get_now(void);
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);

namespace
{

bool theHeadless = false;
std::string theSnapshotFolder = "/tmp";
WGPUInstance theInstance = nullptr;
WGPUAdapter theAdapter = nullptr;
WGPUDevice theNativeDevice = nullptr;
WGPUSurface theNativeSurface = nullptr;
WGPUTextureFormat theSurfaceFormat = WGPUTextureFormat_BGRA8Unorm;
WGPUPresentMode thePresentMode = WGPUPresentMode_Fifo;
uint32_t theSurfaceWidth = 0;
uint32_t theSurfaceHeight = 0;
bool theStarted = false;
bool theFailed = false;
int theErrors = 0;
double theStartedAt = 0.0;
std::vector<double> theSnapshotSeconds;
double theSnapshotOf = 0.0;	// the seconds of the snapshot that is asked for

// A headless run: the frames whose commands the GPU has not finished yet.
std::atomic<int> theFramesWithGpu { 0 };
// What the surface took since MacDevice_surfaceTimes read it, in microseconds, and its presents.
std::atomic<uint64_t> theTextureWaitMicros { 0 };
std::atomic<uint64_t> thePresentMicros { 0 };
std::atomic<int> thePresents { 0 };
std::atomic<int> theNoTexture { 0 };
// The pool of a thread that calls the device, open from one of its frames' end to the next (MacDevice_endFrame).
thread_local void* theFramePool = nullptr;

std::string str(WGPUStringView view)
{
	if (view.data == nullptr)
		return "";
	return view.length == WGPU_STRLEN ? std::string(view.data) : std::string(view.data, view.length);
}

WGPUStringView text(const char* value)
{
	return { value, WGPU_STRLEN };
}

struct Request
{
	bool done = false;
	bool ok = false;
	WGPUAdapter adapter = nullptr;
	WGPUDevice device = nullptr;
	std::string message;
};

void onAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1, void*)
{
	Request* request = static_cast<Request*>(userdata1);
	request->ok = status == WGPURequestAdapterStatus_Success && adapter != nullptr;
	request->adapter = adapter;
	request->message = str(message);
	request->done = true;
}

void onDevice(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata1, void*)
{
	Request* request = static_cast<Request*>(userdata1);
	request->ok = status == WGPURequestDeviceStatus_Success && device != nullptr;
	request->device = device;
	request->message = str(message);
	request->done = true;
}

void onError(WGPUDevice const*, WGPUErrorType type, WGPUStringView message, void*, void*)
{
	if (++theErrors <= 40)
		printf("MacDevice: an error of the device, type %d: %s\n", (int)type, str(message).c_str());
	fflush(stdout);
}

void onLost(WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView message, void*, void*)
{
	printf("MacDevice: the device is lost, reason %d: %s\n", (int)reason, str(message).c_str());
	fflush(stdout);
}

bool wait(const bool& done)
{
	const double started = emscripten_get_now();
	while (!done)
	{
		wgpuInstanceProcessEvents(theInstance);
		if (done)
			break;
		if (emscripten_get_now() - started > 60000.0)
			return false;
		usleep(1000);
	}
	return true;
}

const char* backendName(WGPUBackendType type)
{
	switch (type)
	{
	case WGPUBackendType_Vulkan: return "Vulkan";
	case WGPUBackendType_Metal: return "Metal";
	case WGPUBackendType_Null: return "Null";
	default: return "?";
	}
}

// The instance, the adapter and the device, once.
bool start()
{
	if (theStarted || theFailed)
		return theStarted;
	theFailed = true;
	theStartedAt = emscripten_get_now();
	@autoreleasepool
	{
		WGPUInstanceDescriptor instanceDesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
		theInstance = wgpuCreateInstance(&instanceDesc);
		if (theInstance == nullptr)
		{
			printf("MacDevice: no instance of WebGPU\n");
			return false;
		}

		WGPURequestAdapterOptions options = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
		options.powerPreference = WGPUPowerPreference_HighPerformance;
		options.backendType = WGPUBackendType_Metal;
		const char* asked = getenv("COMMANDERS_GPU_BACKEND");
		if (asked != nullptr && !strcmp(asked, "null"))
			options.backendType = WGPUBackendType_Null;
		Request adapter;
		WGPURequestAdapterCallbackInfo adapterCallback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
		adapterCallback.mode = WGPUCallbackMode_AllowProcessEvents;
		adapterCallback.callback = onAdapter;
		adapterCallback.userdata1 = &adapter;
		wgpuInstanceRequestAdapter(theInstance, &options, adapterCallback);
		if (!wait(adapter.done) || !adapter.ok)
		{
			printf("MacDevice: no adapter of WebGPU: %s\n", adapter.done ? adapter.message.c_str() : "no answer in 60 s");
			return false;
		}
		theAdapter = adapter.adapter;
		WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
		if (wgpuAdapterGetInfo(theAdapter, &info) == WGPUStatus_Success)
		{
			printf("MacDevice: %s on %s, %s (vendor %04x, device %04x)\n", str(info.device).c_str(), backendName(info.backendType),
				str(info.description).c_str(), (unsigned)info.vendorID, (unsigned)info.deviceID);
			wgpuAdapterInfoFreeMembers(info);
		}

		// What the page asks its device for (engine-worker.js): the textures of DXT, and the timestamps for the GPU's time.
		std::vector<WGPUFeatureName> features;
		if (wgpuAdapterHasFeature(theAdapter, WGPUFeatureName_TextureCompressionBC))
			features.push_back(WGPUFeatureName_TextureCompressionBC);
		if (wgpuAdapterHasFeature(theAdapter, WGPUFeatureName_TimestampQuery))
			features.push_back(WGPUFeatureName_TimestampQuery);
		WGPUDeviceDescriptor deviceDesc = WGPU_DEVICE_DESCRIPTOR_INIT;
		deviceDesc.label = text("the engine's device");
		deviceDesc.requiredFeatureCount = features.size();
		deviceDesc.requiredFeatures = features.empty() ? nullptr : features.data();
		deviceDesc.uncapturedErrorCallbackInfo.callback = onError;
		deviceDesc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowProcessEvents;
		deviceDesc.deviceLostCallbackInfo.callback = onLost;
		Request device;
		WGPURequestDeviceCallbackInfo deviceCallback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
		deviceCallback.mode = WGPUCallbackMode_AllowProcessEvents;
		deviceCallback.callback = onDevice;
		deviceCallback.userdata1 = &device;
		wgpuAdapterRequestDevice(theAdapter, &deviceDesc, deviceCallback);
		if (!wait(device.done) || !device.ok)
		{
			printf("MacDevice: no device of WebGPU: %s\n", device.done ? device.message.c_str() : "no answer in 60 s");
			return false;
		}
		theNativeDevice = device.device;
	}

	const char* seconds = getenv("COMMANDERS_SNAPSHOT_SECONDS");
	while (seconds != nullptr && *seconds != 0)
	{
		char* end = nullptr;
		const double value = strtod(seconds, &end);
		if (end == seconds)
			break;
		theSnapshotSeconds.push_back(value);
		seconds = *end == ',' ? end + 1 : end;
	}
	theStarted = true;
	theFailed = false;
	fflush(stdout);
	return true;
}

void configure(uint32_t width, uint32_t height)
{
	if (theNativeSurface == nullptr || width == 0 || height == 0)
		return;
	WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
	config.device = theNativeDevice;
	config.format = theSurfaceFormat;
	// The back buffer is copied into the texture of the surface, or drawn into it through the gamma ramp.
	config.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopyDst;
	config.width = width;
	config.height = height;
	config.alphaMode = WGPUCompositeAlphaMode_Opaque;
	config.presentMode = thePresentMode;
	wgpuSurfaceConfigure(theNativeSurface, &config);
	theSurfaceWidth = width;
	theSurfaceHeight = height;
}

} // namespace

void MacDevice_setHeadless(bool headless)
{
	theHeadless = headless;
}

bool MacDevice_headless()
{
	return theHeadless;
}

void MacDevice_endFrame()
{
	if (theFramePool != nullptr)
		objc_autoreleasePoolPop(theFramePool);
	theFramePool = objc_autoreleasePoolPush();
}

void MacDevice_setSnapshotFolder(const char* folder)
{
	theSnapshotFolder = folder != nullptr && folder[0] != 0 ? folder : "/tmp";
}

// ----------------------------------------------------------------------------------------------
// What the device asks of the page and of Emscripten
// ----------------------------------------------------------------------------------------------
extern "C" {

double emscripten_get_now(void)
{
	static mach_timebase_info_data_t base = {};
	if (base.denom == 0)
		mach_timebase_info(&base);
	return (double)mach_absolute_time() * (double)base.numer / (double)base.denom / 1000000.0;
}

WGPUDevice emscripten_webgpu_get_device(void)
{
	return start() ? theNativeDevice : nullptr;
}

int web_gpu_available()
{
	return start() ? 1 : 0;
}

// The surface of the window's layer, configured for the device. None in a headless run, whose format is BGRA too.
WGPUSurface web_gpu_surface(int width, int height, int* bgra)
{
	*bgra = 1;
	void* layer = MacWindow_layer();
	if (!start() || theHeadless || layer == nullptr)
		return nullptr;
	@autoreleasepool
	{
		if (theNativeSurface == nullptr)
		{
			WGPUSurfaceSourceMetalLayer source = WGPU_SURFACE_SOURCE_METAL_LAYER_INIT;
			source.layer = layer;
			WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
			desc.nextInChain = &source.chain;
			desc.label = text("the game's window");
			theNativeSurface = wgpuInstanceCreateSurface(theInstance, &desc);
			if (theNativeSurface == nullptr)
			{
				printf("MacDevice: no surface for the window\n");
				return nullptr;
			}
			WGPUSurfaceCapabilities capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
			if (wgpuSurfaceGetCapabilities(theNativeSurface, theAdapter, &capabilities) != WGPUStatus_Success || capabilities.formatCount == 0)
			{
				printf("MacDevice: the surface of the window has no format for this adapter\n");
				return nullptr;
			}
			// The back buffer has the format of the surface, as the canvas of the page: one copies into the other.
			bool hasBgra = false, hasRgba = false;
			for (size_t i = 0; i < capabilities.formatCount; ++i)
			{
				hasBgra = hasBgra || capabilities.formats[i] == WGPUTextureFormat_BGRA8Unorm;
				hasRgba = hasRgba || capabilities.formats[i] == WGPUTextureFormat_RGBA8Unorm;
			}
			if (!hasBgra && !hasRgba)
			{
				printf("MacDevice: the surface has neither bgra8unorm nor rgba8unorm (its first format is %d)\n", (int)capabilities.formats[0]);
				return nullptr;
			}
			theSurfaceFormat = hasBgra ? WGPUTextureFormat_BGRA8Unorm : WGPUTextureFormat_RGBA8Unorm;
			// The layer shows its frames with the display's (docs/macos/PLAN.md, "Frames in a window on the screen"): frames
			// shown at once came to a window on the screen as the window server got on with them, fewer than the display
			// has in the heavy parts. COMMANDERS_GPU_DISPLAY_SYNC=0 shows them at once all the same, to try. How many
			// frames the engine draws is the window's matter (MacWindow.mm): as many as it can, or the display's.
			const char* sync = getenv("COMMANDERS_GPU_DISPLAY_SYNC");
			thePresentMode = WGPUPresentMode_Fifo;
			if (sync != nullptr && sync[0] == '0')
			{
				bool immediate = false;
				for (size_t i = 0; i < capabilities.presentModeCount; ++i)
					immediate = immediate || capabilities.presentModes[i] == WGPUPresentMode_Immediate;
				if (immediate)
					thePresentMode = WGPUPresentMode_Immediate;
			}
			printf("MacDevice: the surface is %s, its frames show %s; the engine draws %s\n", hasBgra ? "bgra8unorm" : "rgba8unorm",
				thePresentMode == WGPUPresentMode_Immediate ? "at once" : "with the display's",
				MacWindow_waitsForDisplay() ? "the display's frames" : "as fast as it can, the newest frame for each of the display's");
			wgpuSurfaceCapabilitiesFreeMembers(capabilities);
		}
		configure((uint32_t)width, (uint32_t)height);
	}
	*bgra = theSurfaceFormat == WGPUTextureFormat_BGRA8Unorm ? 1 : 0;
	fflush(stdout);
	return theNativeSurface;
}

// The page's canvas takes the size of the back buffer; so does the surface of the window, which the layer stretches
// over the view.
void web_gl_resize(int width, int height)
{
	MacWindow_setGameSize(width, height);
	if (theNativeSurface != nullptr && ((uint32_t)width != theSurfaceWidth || (uint32_t)height != theSurfaceHeight))
	{
		@autoreleasepool
		{
			configure((uint32_t)width, (uint32_t)height);
		}
	}
}

int web_gl_create(int, int)
{
	return 0;	// no WebGL here
}

// The picture of a frame, rows of RGBA from the top: a PNG in the folder of the snapshots.
void web_snapshot_ready(const uint8_t* rgba, int width, int height)
{
	@autoreleasepool
	{
		// Opaque: the alpha that the draws leave in the back buffer is not the picture's.
		std::vector<uint8_t> pixels((size_t)width * height * 4);
		for (size_t i = 0; i < (size_t)width * height; ++i)
		{
			pixels[i * 4 + 0] = rgba[i * 4 + 0];
			pixels[i * 4 + 1] = rgba[i * 4 + 1];
			pixels[i * 4 + 2] = rgba[i * 4 + 2];
			pixels[i * 4 + 3] = 255;
		}
		char name[64];
		snprintf(name, sizeof(name), "snapshot-%g.png", theSnapshotOf);
		const std::string path = theSnapshotFolder + "/" + name;
		CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
		CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, pixels.data(), pixels.size(), nullptr);
		CGImageRef image = CGImageCreate((size_t)width, (size_t)height, 8, 32, (size_t)width * 4, space,
			(CGBitmapInfo)kCGImageAlphaNoneSkipLast | kCGBitmapByteOrderDefault, provider, nullptr, false, kCGRenderingIntentDefault);
		NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
		CGImageDestinationRef destination = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.png"), 1, nullptr);
		bool written = false;
		if (destination != nullptr && image != nullptr)
		{
			CGImageDestinationAddImage(destination, image, nullptr);
			written = CGImageDestinationFinalize(destination);
		}
		if (destination != nullptr)
			CFRelease(destination);
		CGImageRelease(image);
		CGDataProviderRelease(provider);
		CGColorSpaceRelease(space);
		printf("MacDevice: %s, %dx%d%s\n", path.c_str(), width, height, written ? "" : " could not be written");
		fflush(stdout);
	}
}

} // extern "C"

// ----------------------------------------------------------------------------------------------
// The present, which the browser makes by itself at the end of a frame of the page
// ----------------------------------------------------------------------------------------------
// WebGpuDevice.cpp, after the commands of the frame are submitted: the texture of the surface goes to the window, and
// the callbacks of the library run (the maps of the buffers that were read back).
void WebGpuNativePresent(bool drawn)
{
	if (drawn && theNativeSurface != nullptr)
	{
		const double start = emscripten_get_now();
		wgpuSurfacePresent(theNativeSurface);
		thePresentMicros += static_cast<uint64_t>((emscripten_get_now() - start) * 1000.0);
		++thePresents;
	}
	wgpuInstanceProcessEvents(theInstance);
	if (theHeadless || !drawn || !MacWindow_waitsForDisplay())
	{
		// Nothing holds the engine to what the GPU draws when it does not wait for a texture of the window (a headless
		// run, a window that is not on the screen, an engine that draws as fast as it can): here it waits while more
		// than two frames are still with the GPU.
		static WGPUQueue queue = wgpuDeviceGetQueue(theNativeDevice);
		++theFramesWithGpu;
		WGPUQueueWorkDoneCallbackInfo done = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
		done.mode = WGPUCallbackMode_AllowProcessEvents;
		done.callback = [](WGPUQueueWorkDoneStatus, WGPUStringView, void*, void*) { --theFramesWithGpu; };
		wgpuQueueOnSubmittedWorkDone(queue, done);
		const double since = emscripten_get_now();
		while (theFramesWithGpu > 2 && emscripten_get_now() - since < 2000.0)
		{
			usleep(50);
			wgpuInstanceProcessEvents(theInstance);
		}
	}
	if (!theHeadless && !drawn && theNativeSurface != nullptr && MacWindow_offScreen())
	{
		// A window that is not on the screen shows nobody its frames: 30 a second at most, so that a game under another
		// window does not warm the Mac for nothing. The logic goes on at its own rate.
		static double last = 0;
		const double wait = last + 1000.0 / 30.0 - emscripten_get_now();
		if (wait > 0)
			usleep(static_cast<useconds_t>(wait * 1000.0));
		last = emscripten_get_now();
	}
	if (!theSnapshotSeconds.empty() && (emscripten_get_now() - theStartedAt) / 1000.0 >= theSnapshotSeconds.front())
	{
		theSnapshotOf = theSnapshotSeconds.front();
		theSnapshotSeconds.erase(theSnapshotSeconds.begin());
		web_snapshot();
	}
	MacDevice_endFrame();
}

void MacDevice_countTextureWait(double milliseconds)
{
	theTextureWaitMicros += static_cast<uint64_t>(milliseconds * 1000.0);
}

void MacDevice_countNoTexture()
{
	++theNoTexture;
}

bool MacDevice_surfaceTimes(MacSurfaceTimes* times)
{
	const int frames = thePresents.exchange(0);
	const int notShown = theNoTexture.exchange(0);
	const uint64_t texture = theTextureWaitMicros.exchange(0);
	const uint64_t present = thePresentMicros.exchange(0);
	if (frames <= 0 && notShown <= 0)
		return false;
	times->frames = frames;
	times->notShown = notShown;
	times->textureMs = frames > 0 ? texture / 1000.0 / frames : 0.0;
	times->presentMs = frames > 0 ? present / 1000.0 / frames : 0.0;
	return true;
}

// The surface gave no texture for the frame (the window changed): configured again for the next one. A headless run
// has no surface to give one.
void WebGpuNativeSurfaceLost()
{
	// No texture because the window is not on the screen: the surface is as it was.
	if (theNativeSurface == nullptr || MacWindow_withheldTexture())
		return;
	@autoreleasepool
	{
		configure(theSurfaceWidth, theSurfaceHeight);
	}
}
