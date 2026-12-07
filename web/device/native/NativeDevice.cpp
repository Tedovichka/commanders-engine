// TheSuperHackers @feature tedovichka 17/11/2026 The Windows engine on the engine's own device: step (f) of
// docs/modern-render/PLAN.md. The Direct3D 8 device of the browser port (web/device: WebD3D8.cpp and its WebGPU half,
// WebGpuDevice.cpp) is written against webgpu.h, which a native library has too: Dawn, built for the engine's 32-bit
// target as one DLL (libwebgpu_dawn.dll beside the engine). This file is what the page and Emscripten were to that
// device: the adapter and the device of WebGPU, the surface of the game's window, the present, the clock.
//
// Which device draws (DX8Wrapper::Init asks Wanted below):
//   COMMANDERS_DEVICE=webgpu     this device
//   COMMANDERS_DEVICE=d3d8       d3d8.dll
//   no COMMANDERS_DEVICE         this device: on Windows by OWN_DEVICE_ON_WINDOWS below (on, before a test
//                                on a real Windows), and under Wine on Linux (the Linux app
//                                runs the engine under Proton); d3d8.dll under Wine on a Mac, and under gamescope's
//                                layer for Vulkan when the game's window lives in the app's (gamescopeLayer below:
//                                the Linux app turns that layer off for its engine)
// Nobody has run this device on a real Windows, so its start gives way to d3d8.dll wherever it can tell that it
// should (start and web_gpu_surface below; docs/modern-render/PLAN.md, "The release", has the table):
// - the library is not beside the engine, or does not load (an older Windows);
// - no instance, no adapter, an adapter that draws on the CPU, no device;
// - the device does not draw its proof: one triangle into a window of its own that is never shown, with a shader
//   compiled and a pipeline made for it, presented, and no error of the device in all that;
// - no surface for the game's window, or a surface that gives no texture (the window takes no swap chain).
// What the start made is let go then, and d3d8.dll draws in that same start. The game's window is left alone until
// the proof is drawn: by Microsoft's description of the flip model, a window that Direct3D 12 presented to once
// cannot be presented to in the older way, d3d8.dll's, after it.
// - a start that never ended (the engine crashed or hung in the library or the driver): it leaves
//   device-starting.txt beside the engine, and while that file is there d3d8.dll draws. A start that hangs is ended
//   by the engine itself after 30 seconds (startWatch), with its reason for the shell, as a crash is.
// A device that is lost in a match (the driver took it away) ends the engine as a crash that the shell reports, and
// leaves device-lost.txt beside the engine: while that file is there d3d8.dll draws. COMMANDERS_DEVICE=webgpu asks
// for this device whatever files are there.
// The code of the device for WebGL2 compiles against headers that do nothing (GLES3/gl3.h here) and never runs:
// Direct3DCreate8 of the device starts WebGPU first.
//
//   COMMANDERS_GPU_BACKEND=vulkan|d3d12|d3d11   the backend of the library; Vulkan under Wine and Proton by default
//                                               (Dawn's own choice there, D3D12 through vkd3d-proton, does not end
//                                               cleanly), the library's choice on Windows
//   COMMANDERS_GPU_VSYNC=1                      present with the display (by default at once, as a benchmark wants)
//   COMMANDERS_SNAPSHOT_SECONDS=20,24           the frames at those seconds after the device started, as
//                                               snapshot-<seconds>.bmp in the folder of the engine
//   COMMANDERS_DEVICE_LOSE_AFTER=30             a test: the device is lost on purpose so many seconds after it started
//   COMMANDERS_DEVICE_FAIL=<step>               a test: the start fails at that step, as if the system had refused it:
//                                               library, instance, adapter, software, device, proof, surface,
//                                               texture; crash ends the engine in the middle of the start, hang
//                                               stops it there
//   COMMANDERS_DEVICE_START_SECONDS=30          how long the start may take before the engine ends itself
//
// With COMMANDERS_RENDER_THREAD=1 the device runs under the render thread of dx8threaded.cpp, which has what the device
// asks of a thread (DX8Threaded::RunOnThread, DeferToThread, Device). The gamma of the game's options is the device's
// own work on WebGPU (its Present draws the picture through the ramp). Not here: the cursor of Direct3D, which the game
// of Windows does not use (it has the cursors of Windows, or its own drawn in the scene).
#include "../WebD3D8.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" void web_snapshot();	// WebD3D8.cpp: asks the device for the picture of the next frame

namespace
{

// The device of an engine on Windows whose environment names none: this one switch. On, before a test on a real
// Windows. Under Wine on Linux the engine's own device draws whatever it says.
const bool OWN_DEVICE_ON_WINDOWS = true;

HWND theWindow = nullptr;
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
std::atomic<bool> theLost{ false };
double theLoseAfter = 0.0;	// COMMANDERS_DEVICE_LOSE_AFTER, seconds; 0 for none
std::vector<double> theSnapshotSeconds;
double theSnapshotOf = 0.0;	// the seconds of the snapshot that is asked for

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
		printf("NativeDevice: an error of the device, type %d: %s\n", (int)type, str(message).c_str());
	fflush(stdout);
}

// A file beside the engine, as the snapshots: the folder of a build of the engine, which the next build does not share.
std::string besideEngine(const char* file)
{
	char name[MAX_PATH + 64] = "";
	GetModuleFileNameA(nullptr, name, MAX_PATH);
	char* slash = strrchr(name, '\\');
	snprintf(slash != nullptr ? slash + 1 : name, 64, "%s", file);
	return name;
}

const char* const LOST_FILE = "device-lost.txt";
// Left beside the engine while the device starts: a start that never ended leaves it there.
const char* const STARTING_FILE = "device-starting.txt";

void onLost(WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView message, void*, void*)
{
	// The device that the engine itself let go of at its end is no loss.
	if (reason == WGPUDeviceLostReason_Destroyed || reason == WGPUDeviceLostReason_CallbackCancelled)
		return;
	printf("NativeDevice: the device is lost, reason %d: %s\n", (int)reason, str(message).c_str());
	fflush(stdout);
	// A device that was never made is the start's own failure (start below), which d3d8.dll answers at once.
	if (reason == WGPUDeviceLostReason_FailedCreation || theLost.exchange(true))
		return;
	// The next start of this build draws through d3d8.dll (Wanted).
	if (FILE* file = fopen(besideEngine(LOST_FILE).c_str(), "w"))
	{
		SYSTEMTIME now;
		GetLocalTime(&now);
		fprintf(file, "%04d-%02d-%02d %02d:%02d:%02d: the engine's device of WebGPU was lost, reason %d: %s\n"
			"While this file is here the engine draws through d3d8.dll. Delete it to try the device again.\n",
			now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, (int)reason, str(message).c_str());
		fclose(file);
	}
}

bool wait(const bool& done)
{
	const DWORD started = GetTickCount();
	while (!done)
	{
		wgpuInstanceProcessEvents(theInstance);
		if (done)
			break;
		if (GetTickCount() - started > 20000)
			return false;
		Sleep(1);
	}
	return true;
}

const char* backendName(WGPUBackendType type)
{
	switch (type)
	{
	case WGPUBackendType_D3D11: return "D3D11";
	case WGPUBackendType_D3D12: return "D3D12";
	case WGPUBackendType_Vulkan: return "Vulkan";
	case WGPUBackendType_OpenGL: return "OpenGL";
	case WGPUBackendType_OpenGLES: return "OpenGL ES";
	case WGPUBackendType_Metal: return "Metal";
	case WGPUBackendType_Null: return "Null";
	default: return "?";
	}
}

bool underWine()
{
	const HMODULE ntdll = GetModuleHandleA("ntdll.dll");
	return ntdll != nullptr && GetProcAddress(ntdll, "wine_get_version") != nullptr;
}

// gamescope's layer for Vulkan (VkLayer_FROG_gamescope_wsi) is on for what runs under gamescope
// (ENABLE_GAMESCOPE_WSI=1, which Wine hands on to its programs) unless DISABLE_GAMESCOPE_WSI=1 turns it off. It gives a
// swap chain to a window at the top only, whose whole picture it takes. The game's window inside the app's
// (-parentWindow, LobbyFrontend) loses its surface there once the app has taken it in, a new surface is refused
// ("Failed to get Wayland objects"), and Dawn loses its device over either: the suite's native-linux, 17 Nov 2026,
// "CreateSwapChain failed with VK_ERROR_SURFACE_LOST_KHR" 0.3 s after the engine came up, at every start. There
// d3d8.dll draws, as before this device. With the layer off (Vulkan through X11, as on a desktop) the device draws
// in that window; a game that is the window at the top (the benchmark by itself) has the device with the layer too.
// The Linux app gives its engine DISABLE_GAMESCOPE_WSI=1 (native/shell, PlatformLinux.cpp, withoutGamescopeLayer),
// so the device draws under gamescope too: what is left for d3d8.dll here is an app of
// before that, and a DISABLE_GAMESCOPE_WSI of the player's own that is not 1.
bool gamescopeLayer()
{
	const char* on = getenv("ENABLE_GAMESCOPE_WSI");
	const char* off = getenv("DISABLE_GAMESCOPE_WSI");
	return on != nullptr && !strcmp(on, "1") && !(off != nullptr && !strcmp(off, "1"));
}

bool insideTheApp()
{
	const char* line = GetCommandLineA();
	return line != nullptr && strstr(line, "-parentWindow") != nullptr;
}

// The system that Wine runs on, as Wine names it: "Linux" under Proton, "Darwin" on a Mac. Empty without Wine, or
// with a Wine that does not say.
std::string wineHost()
{
	const HMODULE ntdll = GetModuleHandleA("ntdll.dll");
	if (ntdll == nullptr)
		return "";
	typedef void (__cdecl *HostVersion)(const char** sysname, const char** release);
	const HostVersion host = (HostVersion)(void*)GetProcAddress(ntdll, "wine_get_host_version");
	const char* sysname = nullptr;
	const char* release = nullptr;
	if (host != nullptr)
		host(&sysname, &release);
	return sysname != nullptr ? sysname : "";
}

// Why the device did not start, for the engine's log.
std::string theWhyNot;

// The start of the device hung in the library or the driver: the engine cannot get out of the call, so it ends, as a
// crash would end it, with its reason where the shell reads it (the output of the engine, "Release crash: ..."). The
// file of the start stays beside the engine, and the next start draws through d3d8.dll. Without this the shell waits
// three minutes for an engine that does not come up.
HANDLE theStartEnded = nullptr;
DWORD theStartLimitMs = 30000;

DWORD WINAPI startWatch(LPVOID)
{
	if (WaitForSingleObject(theStartEnded, theStartLimitMs) == WAIT_TIMEOUT)
	{
		printf("NativeDevice: the start of the device did not end in %lu s: the engine ends, and its next start draws through d3d8.dll\n",
			theStartLimitMs / 1000);
		fflush(stdout);
		fprintf(stderr, "Release crash: The graphics device did not start in %lu seconds. The game draws through Direct3D 8 from its next start.\n",
			theStartLimitMs / 1000);
		fflush(stderr);
		TerminateProcess(GetCurrentProcess(), 4);
	}
	return 0;
}

void startEnded()
{
	if (theStartEnded != nullptr)
		SetEvent(theStartEnded);
}

// COMMANDERS_DEVICE_FAIL: a test of the start's ways out.
bool failsAt(const char* step)
{
	const char* asked = getenv("COMMANDERS_DEVICE_FAIL");
	return asked != nullptr && !strcmp(asked, step);
}

// What the start made is let go, and the engine draws through d3d8.dll: the device is not asked for again in this run.
bool giveUp(const std::string& why)
{
	theWhyNot = why;
	printf("NativeDevice: %s: d3d8.dll draws\n", why.c_str());
	if (theNativeSurface != nullptr)
	{
		wgpuSurfaceUnconfigure(theNativeSurface);
		wgpuSurfaceRelease(theNativeSurface);
		theNativeSurface = nullptr;
	}
	if (theNativeDevice != nullptr)
	{
		wgpuDeviceDestroy(theNativeDevice);
		wgpuDeviceRelease(theNativeDevice);
		theNativeDevice = nullptr;
	}
	if (theAdapter != nullptr)
	{
		wgpuAdapterRelease(theAdapter);
		theAdapter = nullptr;
	}
	if (theInstance != nullptr)
	{
		wgpuInstanceProcessEvents(theInstance);
		wgpuInstanceRelease(theInstance);
		theInstance = nullptr;
	}
	theStarted = false;
	theFailed = true;
	// A start that ended, though without the device: the next one may try again (a new driver).
	DeleteFileA(besideEngine(STARTING_FILE).c_str());
	startEnded();
	fflush(stdout);
	return false;
}

struct Scope
{
	bool done = false;
	bool ok = false;
	std::string message;
};

void onScope(WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView message, void* userdata1, void*)
{
	Scope* scope = static_cast<Scope*>(userdata1);
	scope->ok = status == WGPUPopErrorScopeStatus_Success && type == WGPUErrorType_NoError;
	scope->message = str(message);
	scope->done = true;
}

// The proof of the device, before the engine gives it the game's window: a shader compiled, a pipeline made, one
// triangle drawn into the texture of a surface and presented, and no error of the device in all that. A library that
// starts and then cannot do one of these would leave the game without a picture, where d3d8.dll draws. Its window is
// one of its own, never shown.
bool proves(std::string& why)
{
	WNDCLASSA windowClass = {};
	windowClass.lpfnWndProc = DefWindowProcA;
	windowClass.hInstance = GetModuleHandleA(nullptr);
	windowClass.lpszClassName = "CommandersDeviceProof";
	RegisterClassA(&windowClass);	// a second start finds it registered
	const HWND window = CreateWindowExA(0, windowClass.lpszClassName, "", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, windowClass.hInstance, nullptr);
	if (window == nullptr)
	{
		why = "no window for the proof";
		return false;
	}
	WGPUSurfaceSourceWindowsHWND source = WGPU_SURFACE_SOURCE_WINDOWS_HWND_INIT;
	source.hinstance = windowClass.hInstance;
	source.hwnd = window;
	WGPUSurfaceDescriptor surfaceDesc = WGPU_SURFACE_DESCRIPTOR_INIT;
	surfaceDesc.nextInChain = &source.chain;
	surfaceDesc.label = text("the proof's window");
	const WGPUSurface surface = wgpuInstanceCreateSurface(theInstance, &surfaceDesc);
	WGPUSurfaceCapabilities capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
	if (surface == nullptr || wgpuSurfaceGetCapabilities(surface, theAdapter, &capabilities) != WGPUStatus_Success || capabilities.formatCount == 0)
	{
		why = surface == nullptr ? "no surface for the proof's window" : "the proof's surface has no format for this adapter";
		if (surface != nullptr)
			wgpuSurfaceRelease(surface);
		DestroyWindow(window);
		return false;
	}
	const WGPUTextureFormat format = capabilities.formats[0];
	// A present that does not wait for a display: the window is never shown.
	WGPUPresentMode presentMode = WGPUPresentMode_Fifo;
	for (size_t i = 0; i < capabilities.presentModeCount; ++i)
	{
		if (capabilities.presentModes[i] == WGPUPresentMode_Immediate)
			presentMode = WGPUPresentMode_Immediate;
		else if (capabilities.presentModes[i] == WGPUPresentMode_Mailbox && presentMode != WGPUPresentMode_Immediate)
			presentMode = WGPUPresentMode_Mailbox;
	}
	wgpuSurfaceCapabilitiesFreeMembers(capabilities);
	WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
	config.device = theNativeDevice;
	config.format = format;
	config.usage = WGPUTextureUsage_RenderAttachment;
	config.width = 64;
	config.height = 64;
	config.alphaMode = WGPUCompositeAlphaMode_Opaque;
	config.presentMode = presentMode;

	// Every kind of error of the device, from the configuration of the surface to the present.
	wgpuDevicePushErrorScope(theNativeDevice, WGPUErrorFilter_Validation);
	wgpuDevicePushErrorScope(theNativeDevice, WGPUErrorFilter_Internal);
	wgpuDevicePushErrorScope(theNativeDevice, WGPUErrorFilter_OutOfMemory);
	wgpuSurfaceConfigure(surface, &config);
	WGPUShaderSourceWGSL code = WGPU_SHADER_SOURCE_WGSL_INIT;
	code.code = text(
		"@vertex fn vs(@builtin(vertex_index) index : u32) -> @builtin(position) vec4f {\n"
		"	var corners = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));\n"
		"	return vec4f(corners[index], 0.0, 1.0);\n"
		"}\n"
		"@fragment fn fs() -> @location(0) vec4f {\n"
		"	return vec4f(0.0, 0.0, 0.0, 1.0);\n"
		"}\n");
	WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
	moduleDesc.nextInChain = &code.chain;
	const WGPUShaderModule module = wgpuDeviceCreateShaderModule(theNativeDevice, &moduleDesc);
	WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
	target.format = format;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = module;
	fragment.entryPoint = text("fs");
	fragment.targetCount = 1;
	fragment.targets = &target;
	WGPURenderPipelineDescriptor pipelineDesc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	pipelineDesc.vertex.module = module;
	pipelineDesc.vertex.entryPoint = text("vs");
	pipelineDesc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	pipelineDesc.fragment = &fragment;
	const WGPURenderPipeline pipeline = module != nullptr ? wgpuDeviceCreateRenderPipeline(theNativeDevice, &pipelineDesc) : nullptr;

	WGPUSurfaceTexture picture = WGPU_SURFACE_TEXTURE_INIT;
	wgpuSurfaceGetCurrentTexture(surface, &picture);
	const bool got = picture.texture != nullptr && (picture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal
		|| picture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal);
	if (got && pipeline != nullptr)
	{
		const WGPUTextureView view = wgpuTextureCreateView(picture.texture, nullptr);
		const WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(theNativeDevice, nullptr);
		WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
		attachment.view = view;
		attachment.loadOp = WGPULoadOp_Clear;
		attachment.storeOp = WGPUStoreOp_Store;
		attachment.clearValue = { 0, 0, 0, 1 };
		WGPURenderPassDescriptor passDesc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
		passDesc.colorAttachmentCount = 1;
		passDesc.colorAttachments = &attachment;
		const WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &passDesc);
		wgpuRenderPassEncoderSetPipeline(pass, pipeline);
		wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
		wgpuRenderPassEncoderEnd(pass);
		wgpuRenderPassEncoderRelease(pass);
		const WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
		const WGPUQueue queue = wgpuDeviceGetQueue(theNativeDevice);
		wgpuQueueSubmit(queue, 1, &commands);
		wgpuQueueRelease(queue);
		wgpuCommandBufferRelease(commands);
		wgpuCommandEncoderRelease(encoder);
		wgpuTextureViewRelease(view);
		wgpuSurfacePresent(surface);
	}
	if (picture.texture != nullptr)
		wgpuTextureRelease(picture.texture);
	wgpuSurfaceUnconfigure(surface);

	Scope scopes[3];
	WGPUPopErrorScopeCallbackInfo popped = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
	popped.mode = WGPUCallbackMode_AllowProcessEvents;
	popped.callback = onScope;
	for (Scope& scope : scopes)
	{
		popped.userdata1 = &scope;
		wgpuDevicePopErrorScope(theNativeDevice, popped);
	}
	bool ok = got && pipeline != nullptr;
	if (!got)
		why = "the proof's surface gave no texture";
	else if (pipeline == nullptr)
		why = "no pipeline for the proof";
	for (Scope& scope : scopes)
	{
		if (!wait(scope.done))
		{
			ok = false;
			why = "the device did not say within 20 s how its proof went";
			break;
		}
		if (!scope.ok)
		{
			ok = false;
			why = "an error of the device in its proof: " + scope.message.substr(0, 300);
		}
	}
	if (pipeline != nullptr)
		wgpuRenderPipelineRelease(pipeline);
	if (module != nullptr)
		wgpuShaderModuleRelease(module);
	wgpuSurfaceRelease(surface);
	DestroyWindow(window);
	return ok;
}

// The instance, the adapter and the device, once, and the proof that the device draws.
bool start()
{
	if (theStarted || theFailed)
		return theStarted;
	theFailed = true;
	theStartedAt = emscripten_get_now();
	// A start that never ends (a crash or a hang in the library or the driver) leaves this file: Wanted then sends the
	// next start to d3d8.dll.
	if (FILE* file = fopen(besideEngine(STARTING_FILE).c_str(), "w"))
	{
		fprintf(file, "The engine's device of WebGPU was starting. A start that did not end leaves this file here,\n"
			"and while it is here the engine draws through d3d8.dll. Delete it to try the device again.\n");
		fclose(file);
	}
	if (const char* limit = getenv("COMMANDERS_DEVICE_START_SECONDS"))
		theStartLimitMs = (DWORD)(atof(limit) * 1000.0);
	theStartEnded = CreateEventA(nullptr, TRUE, FALSE, nullptr);
	if (theStartEnded != nullptr && theStartLimitMs > 0)
	{
		const HANDLE watch = CreateThread(nullptr, 0, startWatch, nullptr, 0, nullptr);
		if (watch != nullptr)
			CloseHandle(watch);
	}
	if (failsAt("crash"))
	{
		printf("NativeDevice: the test ends the engine in the middle of the start (COMMANDERS_DEVICE_FAIL=crash)\n");
		fflush(stdout);
		TerminateProcess(GetCurrentProcess(), 3);
	}
	if (failsAt("hang"))
	{
		printf("NativeDevice: the test stops the start here (COMMANDERS_DEVICE_FAIL=hang)\n");
		fflush(stdout);
		Sleep(INFINITE);
	}
	// The library is loaded at its first call (the engine links it so): without it the call would end the engine, where
	// d3d8.dll can draw. A library that this Windows cannot load (it is built for Windows 10) says so in a box of the
	// system unless the system is told to keep quiet.
	const UINT errorMode = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
	const HMODULE library = failsAt("library") ? nullptr : LoadLibraryA("libwebgpu_dawn.dll");
	const DWORD loadError = GetLastError();
	SetErrorMode(errorMode);
	if (library == nullptr)
		return giveUp("no libwebgpu_dawn.dll beside the engine, or it does not load (error " + std::to_string(loadError) + ")");
	WGPUInstanceDescriptor instanceDesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
	theInstance = failsAt("instance") ? nullptr : wgpuCreateInstance(&instanceDesc);
	if (theInstance == nullptr)
		return giveUp("no instance of WebGPU");

	WGPURequestAdapterOptions options = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
	options.powerPreference = WGPUPowerPreference_HighPerformance;
	const char* asked = getenv("COMMANDERS_GPU_BACKEND");
	if (asked != nullptr && !strcmp(asked, "vulkan"))
		options.backendType = WGPUBackendType_Vulkan;
	else if (asked != nullptr && !strcmp(asked, "d3d12"))
		options.backendType = WGPUBackendType_D3D12;
	else if (asked != nullptr && !strcmp(asked, "d3d11"))
		options.backendType = WGPUBackendType_D3D11;
	else if (underWine())
		options.backendType = WGPUBackendType_Vulkan;
	Request adapter;
	if (!failsAt("adapter"))
	{
		WGPURequestAdapterCallbackInfo adapterCallback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
		adapterCallback.mode = WGPUCallbackMode_AllowProcessEvents;
		adapterCallback.callback = onAdapter;
		adapterCallback.userdata1 = &adapter;
		wgpuInstanceRequestAdapter(theInstance, &options, adapterCallback);
		wait(adapter.done);
	}
	if (!adapter.done || !adapter.ok)
		return giveUp("no adapter of WebGPU: " + (failsAt("adapter") ? std::string("the test refused it") : adapter.done ? adapter.message : std::string("no answer in 20 s")));
	theAdapter = adapter.adapter;
	WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
	bool software = failsAt("software");
	if (wgpuAdapterGetInfo(theAdapter, &info) == WGPUStatus_Success)
	{
		printf("NativeDevice: %s on %s, %s (vendor %04x, device %04x)\n", str(info.device).c_str(), backendName(info.backendType),
			str(info.description).c_str(), (unsigned)info.vendorID, (unsigned)info.deviceID);
		software = software || info.adapterType == WGPUAdapterType_CPU;
		wgpuAdapterInfoFreeMembers(info);
	}
	// The adapter of a system without a driver for its GPU draws on the CPU: far slower than d3d8.dll there.
	if (software)
		return giveUp("the adapter of WebGPU draws on the CPU");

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
	if (!failsAt("device"))
	{
		WGPURequestDeviceCallbackInfo deviceCallback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
		deviceCallback.mode = WGPUCallbackMode_AllowProcessEvents;
		deviceCallback.callback = onDevice;
		deviceCallback.userdata1 = &device;
		wgpuAdapterRequestDevice(theAdapter, &deviceDesc, deviceCallback);
		wait(device.done);
	}
	if (!device.done || !device.ok)
		return giveUp("no device of WebGPU: " + (failsAt("device") ? std::string("the test refused it") : device.done ? device.message : std::string("no answer in 20 s")));
	theNativeDevice = device.device;

	std::string why = "the test refused it";
	if (failsAt("proof") || !proves(why))
		return giveUp("the device of WebGPU did not draw its proof: " + why);
	printf("NativeDevice: the device drew its proof\n");

	if (const char* lose = getenv("COMMANDERS_DEVICE_LOSE_AFTER"))
		theLoseAfter = atof(lose);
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

// ----------------------------------------------------------------------------------------------
// What the device asks of the page and of Emscripten
// ----------------------------------------------------------------------------------------------
extern "C" {

double emscripten_get_now(void)
{
	static LARGE_INTEGER frequency = {};
	if (frequency.QuadPart == 0)
		QueryPerformanceFrequency(&frequency);
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return (double)now.QuadPart * 1000.0 / (double)frequency.QuadPart;
}

WGPUDevice emscripten_webgpu_get_device(void)
{
	return start() ? theNativeDevice : nullptr;
}

int web_gpu_available()
{
	return start() ? 1 : 0;
}

// The surface of the game's window, configured for the device.
WGPUSurface web_gpu_surface(int width, int height, int* bgra)
{
	if (!start())
		return nullptr;
	if (theWindow == nullptr)
	{
		giveUp("the engine gave the device no window");
		return nullptr;
	}
	if (theNativeSurface == nullptr)
	{
		// The last step of the start, after the proof: nothing was presented to the game's window before it, so
		// d3d8.dll can still have the window when this step fails.
		WGPUSurfaceSourceWindowsHWND source = WGPU_SURFACE_SOURCE_WINDOWS_HWND_INIT;
		source.hinstance = GetModuleHandleA(nullptr);
		source.hwnd = theWindow;
		WGPUSurfaceDescriptor desc = WGPU_SURFACE_DESCRIPTOR_INIT;
		desc.nextInChain = &source.chain;
		desc.label = text("the game's window");
		theNativeSurface = failsAt("surface") ? nullptr : wgpuInstanceCreateSurface(theInstance, &desc);
		if (theNativeSurface == nullptr)
		{
			giveUp("no surface for the game's window");
			return nullptr;
		}
		WGPUSurfaceCapabilities capabilities = WGPU_SURFACE_CAPABILITIES_INIT;
		if (wgpuSurfaceGetCapabilities(theNativeSurface, theAdapter, &capabilities) != WGPUStatus_Success || capabilities.formatCount == 0)
		{
			giveUp("the surface of the game's window has no format for this adapter");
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
			const int first = (int)capabilities.formats[0];
			wgpuSurfaceCapabilitiesFreeMembers(capabilities);
			giveUp("the surface of the game's window has neither bgra8unorm nor rgba8unorm (its first format is " + std::to_string(first) + ")");
			return nullptr;
		}
		theSurfaceFormat = hasBgra ? WGPUTextureFormat_BGRA8Unorm : WGPUTextureFormat_RGBA8Unorm;
		const char* vsync = getenv("COMMANDERS_GPU_VSYNC");
		thePresentMode = WGPUPresentMode_Fifo;
		if (vsync == nullptr || vsync[0] != '1')
		{
			bool immediate = false, mailbox = false;
			for (size_t i = 0; i < capabilities.presentModeCount; ++i)
			{
				immediate = immediate || capabilities.presentModes[i] == WGPUPresentMode_Immediate;
				mailbox = mailbox || capabilities.presentModes[i] == WGPUPresentMode_Mailbox;
			}
			thePresentMode = immediate ? WGPUPresentMode_Immediate : mailbox ? WGPUPresentMode_Mailbox : WGPUPresentMode_Fifo;
		}
		printf("NativeDevice: the surface is %s, presents %s\n", hasBgra ? "bgra8unorm" : "rgba8unorm",
			thePresentMode == WGPUPresentMode_Immediate ? "at once" : thePresentMode == WGPUPresentMode_Mailbox ? "the newest frame" : "with the display");
		wgpuSurfaceCapabilitiesFreeMembers(capabilities);
		// The game's window gets its swap chain here for the first time, and a window that refuses one says so only
		// now (the errors of a configuration are the device's, not the call's): the surface has to give its texture
		// once before the engine trusts it. Nothing is drawn or presented, so d3d8.dll can still have the window.
		wgpuDevicePushErrorScope(theNativeDevice, WGPUErrorFilter_Validation);
		wgpuDevicePushErrorScope(theNativeDevice, WGPUErrorFilter_Internal);
		wgpuDevicePushErrorScope(theNativeDevice, WGPUErrorFilter_OutOfMemory);
		configure((uint32_t)width, (uint32_t)height);
		WGPUSurfaceTexture picture = WGPU_SURFACE_TEXTURE_INIT;
		wgpuSurfaceGetCurrentTexture(theNativeSurface, &picture);
		const bool got = !failsAt("texture") && picture.texture != nullptr && (picture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal
			|| picture.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal);
		const int status = (int)picture.status;
		if (picture.texture != nullptr)
			wgpuTextureRelease(picture.texture);
		wgpuSurfaceUnconfigure(theNativeSurface);
		Scope scopes[3];
		WGPUPopErrorScopeCallbackInfo popped = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
		popped.mode = WGPUCallbackMode_AllowProcessEvents;
		popped.callback = onScope;
		for (Scope& scope : scopes)
		{
			popped.userdata1 = &scope;
			wgpuDevicePopErrorScope(theNativeDevice, popped);
		}
		std::string why = got ? "" : "status " + std::to_string(status);
		for (Scope& scope : scopes)
		{
			if (!wait(scope.done))
				why = "the device did not say within 20 s how it went";
			else if (!scope.ok)
				why = scope.message.substr(0, 300);
		}
		if (!why.empty())
		{
			giveUp("the surface of the game's window gave no texture: " + why);
			return nullptr;
		}
		// The start is over: the device has the game's window.
		DeleteFileA(besideEngine(STARTING_FILE).c_str());
		startEnded();
	}
	configure((uint32_t)width, (uint32_t)height);
	*bgra = theSurfaceFormat == WGPUTextureFormat_BGRA8Unorm ? 1 : 0;
	fflush(stdout);
	return theNativeSurface;
}

// The page's canvas takes the size of the back buffer; so does the surface of the window.
void web_gl_resize(int width, int height)
{
	if (theNativeSurface != nullptr && ((uint32_t)width != theSurfaceWidth || (uint32_t)height != theSurfaceHeight))
		configure((uint32_t)width, (uint32_t)height);
}

int web_gl_create(int, int)
{
	return 0;	// no WebGL here
}

void web_cursor_set(const uint8_t*, int, int, int, int) {}
void web_cursor_show(int) {}
void web_gamma_ramp(const uint16_t*) {}

// The picture of a frame, rows of RGBA from the top: a BMP of 32 bits in the folder of the engine.
void web_snapshot_ready(const uint8_t* rgba, int width, int height)
{
	// Beside the engine, not in the folder of the game that it runs in.
	char leaf[64] = "";
	snprintf(leaf, sizeof(leaf), "snapshot-%g.bmp", theSnapshotOf);
	const std::string path = besideEngine(leaf);
	const char* name = path.c_str();
	FILE* file = fopen(name, "wb");
	if (file == nullptr)
		return;
	BITMAPFILEHEADER header = {};
	BITMAPINFOHEADER image = {};
	const DWORD bytes = (DWORD)width * (DWORD)height * 4;
	header.bfType = 0x4D42;
	header.bfOffBits = sizeof(header) + sizeof(image);
	header.bfSize = header.bfOffBits + bytes;
	image.biSize = sizeof(image);
	image.biWidth = width;
	image.biHeight = -height;	// from the top
	image.biPlanes = 1;
	image.biBitCount = 32;
	image.biCompression = BI_RGB;
	fwrite(&header, sizeof(header), 1, file);
	fwrite(&image, sizeof(image), 1, file);
	std::vector<uint8_t> row((size_t)width * 4);
	for (int y = 0; y < height; ++y)
	{
		const uint8_t* from = rgba + (size_t)y * width * 4;
		for (int x = 0; x < width; ++x)
		{
			row[x * 4 + 0] = from[x * 4 + 2];
			row[x * 4 + 1] = from[x * 4 + 1];
			row[x * 4 + 2] = from[x * 4 + 0];
			row[x * 4 + 3] = 255;
		}
		fwrite(row.data(), 1, row.size(), file);
	}
	fclose(file);
	printf("NativeDevice: %s, %dx%d\n", name, width, height);
	fflush(stdout);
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
		wgpuSurfacePresent(theNativeSurface);
	wgpuInstanceProcessEvents(theInstance);
	if (theLoseAfter > 0.0 && (emscripten_get_now() - theStartedAt) / 1000.0 >= theLoseAfter)
	{
		theLoseAfter = 0.0;
		printf("NativeDevice: the test loses the device now (COMMANDERS_DEVICE_LOSE_AFTER)\n");
		wgpuDeviceForceLoss(theNativeDevice, WGPUDeviceLostReason_Unknown, text("lost on purpose, by COMMANDERS_DEVICE_LOSE_AFTER"));
	}
	if (!theSnapshotSeconds.empty() && (emscripten_get_now() - theStartedAt) / 1000.0 >= theSnapshotSeconds.front())
	{
		theSnapshotOf = theSnapshotSeconds.front();
		theSnapshotSeconds.erase(theSnapshotSeconds.begin());
		web_snapshot();
	}
}

// The surface gave no texture for the frame (the window changed): configured again for the next one. Not for a device
// that is lost: nothing of it works again.
void WebGpuNativeSurfaceLost()
{
	if (!theLost)
		configure(theSurfaceWidth, theSurfaceHeight);
}

// ----------------------------------------------------------------------------------------------
// The engine's side (dx8wrapper.cpp)
// ----------------------------------------------------------------------------------------------
namespace NativeDevice
{

bool Wanted(const char** why)
{
	static std::string reason;
	*why = "";
	const char* device = getenv("COMMANDERS_DEVICE");
	if (device != nullptr && device[0] != 0)
	{
		*why = "COMMANDERS_DEVICE names another";
		return !strcmp(device, "webgpu");
	}
	if (!underWine())
	{
		*why = "it is off on Windows";
		if (!OWN_DEVICE_ON_WINDOWS)
			return false;
	}
	else if (wineHost() == "Darwin")
	{
		*why = "it is off under Wine on a Mac";
		return false;
	}
	else if (gamescopeLayer() && insideTheApp())
	{
		*why = "gamescope's layer for Vulkan gives the game's window inside the app's no swap chain; DISABLE_GAMESCOPE_WSI=1 turns the layer off";
		return false;
	}
	const std::string lost = besideEngine(LOST_FILE);
	if (GetFileAttributesA(lost.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		reason = "it was lost in a run before, " + lost + " says when";
		*why = reason.c_str();
		return false;
	}
	const std::string starting = besideEngine(STARTING_FILE);
	if (GetFileAttributesA(starting.c_str()) != INVALID_FILE_ATTRIBUTES)
	{
		reason = "a start of it before did not end, " + starting + " is left of it";
		*why = reason.c_str();
		return false;
	}
	*why = "";
	return true;
}

const char* Why_Not_Started()
{
	return theWhyNot.empty() ? "no reason given" : theWhyNot.c_str();
}

bool Lost()
{
	return theLost;
}

void Set_Window(HWND window)
{
	theWindow = window;
}

} // namespace NativeDevice
