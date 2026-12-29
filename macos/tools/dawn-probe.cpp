// A probe of Dawn's Metal backend on this Mac, headless: an adapter, a device, a WGSL shader, a triangle into a texture,
// the pixels read back and checked. The macOS form of the probe that chose Dawn for the Windows engine
// (docs/modern-render/PLAN.md, "The native backend"); macos/tools/build-dawn.sh builds and runs it after the library.
// The last line is PROBE OK <backend> <adapter>, or PROBE FAIL <stage>: <why>.
#include <webgpu/webgpu.h>

#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {


const uint32_t kSize = 256;
const uint32_t kBytesPerRow = kSize * 4; // 1024: a multiple of 256, as a copy to a buffer wants

struct State {
	bool adapterDone = false;
	WGPURequestAdapterStatus adapterStatus = WGPURequestAdapterStatus_Error;
	WGPUAdapter adapter = nullptr;
	bool deviceDone = false;
	WGPURequestDeviceStatus deviceStatus = WGPURequestDeviceStatus_Error;
	WGPUDevice device = nullptr;
	bool mapDone = false;
	WGPUMapAsyncStatus mapStatus = WGPUMapAsyncStatus_Error;
	std::string message;
	int errors = 0;
	bool quiet = false; // set before the objects are released: a device lost by its release is no news
};
State g;

std::string str(WGPUStringView v) {
	if (!v.data) return "";
	return v.length == WGPU_STRLEN ? std::string(v.data) : std::string(v.data, v.length);
}

WGPUStringView sv(const char* s) {
	WGPUStringView v = WGPU_STRING_VIEW_INIT;
	v.data = s;
	v.length = WGPU_STRLEN;
	return v;
}

const char* backendName(WGPUBackendType t) {
	switch (t) {
	case WGPUBackendType_Null: return "Null";
	case WGPUBackendType_WebGPU: return "WebGPU";
	case WGPUBackendType_D3D11: return "D3D11";
	case WGPUBackendType_D3D12: return "D3D12";
	case WGPUBackendType_Metal: return "Metal";
	case WGPUBackendType_Vulkan: return "Vulkan";
	case WGPUBackendType_OpenGL: return "OpenGL";
	case WGPUBackendType_OpenGLES: return "OpenGLES";
	default: return "Undefined";
	}
}

const char* adapterTypeName(WGPUAdapterType t) {
	switch (t) {
	case WGPUAdapterType_DiscreteGPU: return "DiscreteGPU";
	case WGPUAdapterType_IntegratedGPU: return "IntegratedGPU";
	case WGPUAdapterType_CPU: return "CPU";
	case WGPUAdapterType_Unknown: return "Unknown";
	default: return "?";
	}
}

void onAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void* userdata1, void*) {
	State* s = static_cast<State*>(userdata1);
	s->adapterStatus = status;
	s->adapter = adapter;
	s->message = str(message);
	s->adapterDone = true;
}

void onDevice(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void* userdata1, void*) {
	State* s = static_cast<State*>(userdata1);
	s->deviceStatus = status;
	s->device = device;
	s->message = str(message);
	s->deviceDone = true;
}

void onMap(WGPUMapAsyncStatus status, WGPUStringView message, void* userdata1, void*) {
	State* s = static_cast<State*>(userdata1);
	s->mapStatus = status;
	s->message = str(message);
	s->mapDone = true;
}

void onError(WGPUDevice const*, WGPUErrorType type, WGPUStringView message, void* userdata1, void*) {
	State* s = static_cast<State*>(userdata1);
	s->errors++;
	printf("device error, type %d: %s\n", (int)type, str(message).c_str());
}

void onLost(WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView message, void* userdata1, void*) {
	State* s = static_cast<State*>(userdata1);
	if (s->quiet) return;
	s->errors++;
	printf("device lost, reason %d: %s\n", (int)reason, str(message).c_str());
}


void pump(WGPUInstance instance, WGPUDevice) {
	wgpuInstanceProcessEvents(instance);
}

bool waitFor(const bool& done, WGPUInstance instance, WGPUDevice device, int milliseconds) {
	for (int waited = 0; !done && waited < milliseconds; ++waited) {
		pump(instance, device);
		if (!done) usleep(1000);
	}
	return done;
}

int fail(const char* stage, const std::string& why) {
	printf("PROBE FAIL %s: %s\n", stage, why.c_str());
	return 1;
}

void addressSpace(const char*) {}
void hostAddressSpace(const char*) {}
void modules() {}

} // namespace

int main() {
	setvbuf(stdout, nullptr, _IOLBF, 0);
	WGPUInstanceDescriptor instanceDesc = WGPU_INSTANCE_DESCRIPTOR_INIT;
	WGPUInstance instance = wgpuCreateInstance(&instanceDesc);
	if (!instance) return fail("instance", "wgpuCreateInstance returned null");
	WGPURequestAdapterOptions adapterOptions = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
	adapterOptions.powerPreference = WGPUPowerPreference_HighPerformance;
	adapterOptions.backendType = WGPUBackendType_Metal;
	WGPURequestAdapterCallbackInfo adapterCallback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
	adapterCallback.mode = WGPUCallbackMode_AllowProcessEvents;
	adapterCallback.callback = onAdapter;
	adapterCallback.userdata1 = &g;
	// The futures come back by value, an 8-byte struct: with a DLL of another compiler (wgpu-native's is MSVC's) the two
	// sides must agree on how such a struct is returned. Their ids are printed at the end.
	const WGPUFuture adapterFuture = wgpuInstanceRequestAdapter(instance, &adapterOptions, adapterCallback);
	if (!waitFor(g.adapterDone, instance, nullptr, 60000)) return fail("adapter", "no answer to the request in 60 s");
	if (g.adapterStatus != WGPURequestAdapterStatus_Success || !g.adapter)
		return fail("adapter", "status " + std::to_string((int)g.adapterStatus) + ": " + g.message);
	WGPUAdapter adapter = g.adapter;

	WGPUAdapterInfo info = WGPU_ADAPTER_INFO_INIT;
	if (wgpuAdapterGetInfo(adapter, &info) != WGPUStatus_Success) return fail("adapter", "wgpuAdapterGetInfo failed");
	const std::string adapterName = str(info.device);
	const WGPUBackendType adapterBackend = info.backendType;
	printf("adapter: name \"%s\", backend type %s, device type %s\n", adapterName.c_str(), backendName(info.backendType),
		adapterTypeName(info.adapterType));
	printf("adapter: vendor \"%s\", architecture \"%s\", description \"%s\", vendorID 0x%04x, deviceID 0x%04x\n", str(info.vendor).c_str(),
		str(info.architecture).c_str(), str(info.description).c_str(), (unsigned)info.vendorID, (unsigned)info.deviceID);
	wgpuAdapterInfoFreeMembers(info);
	WGPULimits limits = WGPU_LIMITS_INIT;
	if (wgpuAdapterGetLimits(adapter, &limits) == WGPUStatus_Success)
		printf("adapter limits: maxTextureDimension2D %u, maxBufferSize %llu, maxUniformBufferBindingSize %llu\n",
			(unsigned)limits.maxTextureDimension2D, (unsigned long long)limits.maxBufferSize,
			(unsigned long long)limits.maxUniformBufferBindingSize);

	// --- the device
	WGPUDeviceDescriptor deviceDesc = WGPU_DEVICE_DESCRIPTOR_INIT;
	deviceDesc.label = sv("probe device");
	deviceDesc.uncapturedErrorCallbackInfo.callback = onError;
	deviceDesc.uncapturedErrorCallbackInfo.userdata1 = &g;
	deviceDesc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowProcessEvents;
	deviceDesc.deviceLostCallbackInfo.callback = onLost;
	deviceDesc.deviceLostCallbackInfo.userdata1 = &g;
	WGPURequestDeviceCallbackInfo deviceCallback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
	deviceCallback.mode = WGPUCallbackMode_AllowProcessEvents;
	deviceCallback.callback = onDevice;
	deviceCallback.userdata1 = &g;
	const WGPUFuture deviceFuture = wgpuAdapterRequestDevice(adapter, &deviceDesc, deviceCallback);
	if (!waitFor(g.deviceDone, instance, nullptr, 60000)) return fail("device", "no answer to the request in 60 s");
	if (g.deviceStatus != WGPURequestDeviceStatus_Success || !g.device)
		return fail("device", "status " + std::to_string((int)g.deviceStatus) + ": " + g.message);
	WGPUDevice device = g.device;
	WGPUQueue queue = wgpuDeviceGetQueue(device);
	printf("device: created\n");
	addressSpace("after the device");
	hostAddressSpace("after the device");

	// --- the shader (WGSL) and the pipeline
	static const char kShader[] =
		"@vertex fn vs(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {\n"
		"  var p = array<vec2f, 3>(vec2f(0.0, 0.8), vec2f(-0.8, -0.8), vec2f(0.8, -0.8));\n"
		"  return vec4f(p[i], 0.0, 1.0);\n"
		"}\n"
		"@fragment fn fs() -> @location(0) vec4f {\n"
		"  return vec4f(1.0, 0.5, 0.25, 1.0);\n"
		"}\n";
	WGPUShaderSourceWGSL wgsl = WGPU_SHADER_SOURCE_WGSL_INIT;
	wgsl.code = sv(kShader);
	WGPUShaderModuleDescriptor shaderDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
	shaderDesc.nextInChain = &wgsl.chain;
	shaderDesc.label = sv("probe shader");
	WGPUShaderModule shader = wgpuDeviceCreateShaderModule(device, &shaderDesc);
	if (!shader) return fail("shader", "wgpuDeviceCreateShaderModule returned null");

	WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
	target.format = WGPUTextureFormat_RGBA8Unorm;
	target.writeMask = WGPUColorWriteMask_All;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = shader;
	fragment.entryPoint = sv("fs");
	fragment.targetCount = 1;
	fragment.targets = &target;
	WGPURenderPipelineDescriptor pipelineDesc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	pipelineDesc.label = sv("probe pipeline");
	pipelineDesc.vertex.module = shader;
	pipelineDesc.vertex.entryPoint = sv("vs");
	pipelineDesc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	pipelineDesc.multisample.count = 1;
	pipelineDesc.multisample.mask = 0xFFFFFFFF;
	pipelineDesc.fragment = &fragment;
	WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(device, &pipelineDesc);
	if (!pipeline) return fail("pipeline", "wgpuDeviceCreateRenderPipeline returned null");
	pump(instance, device);
	if (g.errors) return fail("shader", "the device reported an error for the shader or the pipeline");
	printf("shader and pipeline: created\n");

	// --- the texture to draw into and the buffer to read it back
	WGPUTextureDescriptor textureDesc = WGPU_TEXTURE_DESCRIPTOR_INIT;
	textureDesc.label = sv("probe target");
	textureDesc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
	textureDesc.dimension = WGPUTextureDimension_2D;
	textureDesc.size.width = kSize;
	textureDesc.size.height = kSize;
	textureDesc.size.depthOrArrayLayers = 1;
	textureDesc.format = WGPUTextureFormat_RGBA8Unorm;
	textureDesc.mipLevelCount = 1;
	textureDesc.sampleCount = 1;
	WGPUTexture texture = wgpuDeviceCreateTexture(device, &textureDesc);
	if (!texture) return fail("texture", "wgpuDeviceCreateTexture returned null");
	WGPUTextureView view = wgpuTextureCreateView(texture, nullptr);
	if (!view) return fail("texture", "wgpuTextureCreateView returned null");

	WGPUBufferDescriptor bufferDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
	bufferDesc.label = sv("probe readback");
	bufferDesc.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
	bufferDesc.size = (uint64_t)kBytesPerRow * kSize;
	WGPUBuffer buffer = wgpuDeviceCreateBuffer(device, &bufferDesc);
	if (!buffer) return fail("buffer", "wgpuDeviceCreateBuffer returned null");

	// --- one render pass (clear to blue, the triangle in orange), then the copy to the buffer
	WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
	WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	color.view = view;
	color.loadOp = WGPULoadOp_Clear;
	color.storeOp = WGPUStoreOp_Store;
	color.clearValue.r = 0.0;
	color.clearValue.g = 0.0;
	color.clearValue.b = 1.0;
	color.clearValue.a = 1.0;
	WGPURenderPassDescriptor passDesc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	passDesc.colorAttachmentCount = 1;
	passDesc.colorAttachments = &color;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &passDesc);
	wgpuRenderPassEncoderSetPipeline(pass, pipeline);
	wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);

	WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	source.texture = texture;
	WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
	destination.buffer = buffer;
	destination.layout.offset = 0;
	destination.layout.bytesPerRow = kBytesPerRow;
	destination.layout.rowsPerImage = kSize;
	WGPUExtent3D extent = WGPU_EXTENT_3D_INIT;
	extent.width = kSize;
	extent.height = kSize;
	extent.depthOrArrayLayers = 1;
	wgpuCommandEncoderCopyTextureToBuffer(encoder, &source, &destination, &extent);
	WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
	if (!commands) return fail("commands", "wgpuCommandEncoderFinish returned null");
	wgpuQueueSubmit(queue, 1, &commands);
	wgpuCommandBufferRelease(commands);
	wgpuCommandEncoderRelease(encoder);
	printf("commands: submitted\n");

	// --- the map and the check
	WGPUBufferMapCallbackInfo mapCallback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
	mapCallback.mode = WGPUCallbackMode_AllowProcessEvents;
	mapCallback.callback = onMap;
	mapCallback.userdata1 = &g;
	const WGPUFuture mapFuture = wgpuBufferMapAsync(buffer, WGPUMapMode_Read, 0, (size_t)bufferDesc.size, mapCallback);
	if (!waitFor(g.mapDone, instance, device, 60000)) return fail("map", "the buffer was not mapped in 60 s");
	if (g.mapStatus != WGPUMapAsyncStatus_Success) return fail("map", "status " + std::to_string((int)g.mapStatus) + ": " + g.message);
	const uint8_t* pixels = static_cast<const uint8_t*>(wgpuBufferGetConstMappedRange(buffer, 0, (size_t)bufferDesc.size));
	if (!pixels) return fail("map", "wgpuBufferGetConstMappedRange returned null");
	const uint8_t* centre = pixels + (kSize / 2) * kBytesPerRow + (kSize / 2) * 4;
	const uint8_t* corner = pixels + 2 * kBytesPerRow + 2 * 4;
	const uint8_t centreSeen[4] = {centre[0], centre[1], centre[2], centre[3]};
	const uint8_t cornerSeen[4] = {corner[0], corner[1], corner[2], corner[3]};
	wgpuBufferUnmap(buffer);
	printf("centre pixel (128,128): %u %u %u %u, expected 255 128 64 255 (the triangle)\n", centreSeen[0], centreSeen[1], centreSeen[2],
		centreSeen[3]);
	printf("corner pixel (2,2): %u %u %u %u, expected 0 0 255 255 (the clear colour)\n", cornerSeen[0], cornerSeen[1], cornerSeen[2],
		cornerSeen[3]);
	auto within1 = [](int a, int b) { return abs(a - b) <= 1; };
	const bool centreOk = within1(centreSeen[0], 255) && within1(centreSeen[1], 128) && within1(centreSeen[2], 64) && within1(centreSeen[3], 255);
	const bool cornerOk = within1(cornerSeen[0], 0) && within1(cornerSeen[1], 0) && within1(cornerSeen[2], 255) && within1(cornerSeen[3], 255);
	printf("future ids: adapter %llu, device %llu, map %llu\n", (unsigned long long)adapterFuture.id, (unsigned long long)deviceFuture.id,
		(unsigned long long)mapFuture.id);
	addressSpace("at the end");
	hostAddressSpace("at the end");
	modules();

	const int errors = g.errors;
	g.quiet = true;
	wgpuBufferRelease(buffer);
	wgpuTextureViewRelease(view);
	wgpuTextureRelease(texture);
	wgpuRenderPipelineRelease(pipeline);
	wgpuShaderModuleRelease(shader);
	wgpuQueueRelease(queue);
	wgpuDeviceRelease(device);
	wgpuAdapterRelease(adapter);
	wgpuInstanceRelease(instance);

	if (errors) return fail("errors", std::to_string(errors) + " device error(s) during the run");
	if (!centreOk) return fail("pixels", "the centre pixel is not the triangle's colour");
	if (!cornerOk) return fail("pixels", "the corner pixel is not the clear colour");
	printf("PROBE OK %s %s\n", backendName(adapterBackend), adapterName.c_str());
	return 0;
}
