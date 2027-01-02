// The Direct3D 8 of the browser port on WebGPU: what the device and its resources do there instead of
// GL (WebD3D8.h, docs/web-port/PLAN.md). The page asks the browser for the adapter and the device before
// the engine starts (engine-worker.js) and gives it as Module.preinitializedWebGPUDevice; the canvas is
// configured for it in web_library.js.
//
// Direct3D draws at once, WebGPU records passes and submits them. The device records one pass for each
// pair of targets, and submits at Present. Writes of the queue (writeBuffer, writeTexture) land before
// the commands submitted after them run, so:
// - what changes between the draws of a frame never goes into a buffer that an earlier draw of the
//   frame reads. The vertices and indices of dynamic buffers and of the UP draws go into the stream of the
//   frame, and the uniforms into the ring of the frame, each draw at offsets of its own; both are written
//   whole before the submit. That also keeps the frame in one pass, which the GPUs of tiles want;
// - a static buffer or texture written again after a draw of the commands not yet submitted used it makes
//   the device submit them first.
//
// The coordinates of WebGPU are those of Direct3D: clip space z from 0 to w, the first row of a
// framebuffer at the top. Nothing is turned over. The windings are those of Direct3D: its front faces
// are clockwise.
#include "WebD3D8.h"

#include <emscripten.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

using WebFormats::RGBA;

// WebD3D8.cpp: whether the page asked for the profile of a frame (commandersProfileFrame()), or for the
// picture of one (commanders.snapshot()).
bool WebTakeProfileRequest();
bool WebTakeSnapshotRequest();
#if defined(RTS_NATIVE_WEBGPU) || RTS_MACOS
// native/NativeDevice.cpp: the present of the window's surface, and the surface configured again when it gave no texture.
// The macOS app has its own of both (macos/platform/MacDevice.mm).
void WebGpuNativePresent(bool drawn);
void WebGpuNativeSurfaceLost();
#endif
#if RTS_MACOS
// TheSuperHackers @feature tedovichka 17/11/2026 The macOS app (macos/platform/MacDevice.mm): a headless run has no
// window, and so no surface. Its frames end in the back buffer, which a snapshot reads back.
bool MacDevice_headless();
#endif

extern "C" {
// web_library.js: the picture of a frame, rows of RGBA from the top.
void web_snapshot_ready(const uint8_t* rgba, int width, int height);
// web_library.js: the canvas configured for the device of the page, as a surface, and whether its
// format is BGRA.
WGPUSurface web_gpu_surface(int width, int height, int* bgra);
}

namespace
{

WGPUDevice theDevice = nullptr;
WGPUQueue theQueue = nullptr;
WGPUSurface theSurface = nullptr;
// The format of the canvas, which the back buffer and every render target have, so that they copy into
// one another and into the canvas.
WGPUTextureFormat theColorFormat = WGPUTextureFormat_BGRA8Unorm;
const WGPUTextureFormat DEPTH_FORMAT = WGPUTextureFormat_Depth24PlusStencil8;
bool theBC = false;
// The number of the submit that the commands being recorded go out with.
uint64_t theBatch = 1;

WGPUStringView text(const char* value)
{
	return { value, WGPU_STRLEN };
}

size_t align(size_t value, size_t to)
{
	return (value + to - 1) / to * to;
}

} // namespace

bool WebGpuStart(int width, int height, bool* bc)
{
	theDevice = emscripten_webgpu_get_device();
	if (theDevice == nullptr)
		return false;
	int bgra = 0;
	theSurface = web_gpu_surface(width, height, &bgra);
#if RTS_MACOS
	if (theSurface == nullptr && !MacDevice_headless())
		return false;
#else
	if (theSurface == nullptr)
		return false;
#endif
	theQueue = wgpuDeviceGetQueue(theDevice);
	theColorFormat = bgra ? WGPUTextureFormat_BGRA8Unorm : WGPUTextureFormat_RGBA8Unorm;
	theBC = wgpuDeviceHasFeature(theDevice, WGPUFeatureName_TextureCompressionBC);
	*bc = theBC;
	return true;
}

const char* WebGpuCanvasFormat()
{
	return theColorFormat == WGPUTextureFormat_BGRA8Unorm ? "bgra8unorm" : "rgba8unorm";
}

void WebGpuRelease(WGPUTexture texture, WGPUTextureView view, uint64_t batch)
{
	if (view != nullptr)
		wgpuTextureViewRelease(view);
	if (texture != nullptr)
	{
		// The memory goes at once when no commands waiting to be submitted hold it.
		if (batch < theBatch)
			wgpuTextureDestroy(texture);
		wgpuTextureRelease(texture);
	}
}

void WebGpuRelease(WGPUBuffer buffer, uint64_t batch)
{
	if (buffer == nullptr)
		return;
	if (theWebDevice != nullptr)
		theWebDevice->gpuForgetBuffer(buffer);
	if (batch < theBatch)
		wgpuBufferDestroy(buffer);
	wgpuBufferRelease(buffer);
}

// ----------------------------------------------------------------------------------------------
// Resources
// ----------------------------------------------------------------------------------------------
WGPUTexture WebSurface::gpuTexture()
{
	if (m_texture != nullptr)
	{
		m_texture->gpuView();
		return m_texture->gpuTexture();
	}
	if (m_gpuTexture == nullptr && (m_kind == COLOR_BUFFER || m_kind == DEPTH_BUFFER))
	{
		WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
		desc.label = text(m_kind == DEPTH_BUFFER ? "depth buffer" : "color buffer");
		desc.size = { m_width, m_height, 1 };
		desc.format = m_kind == DEPTH_BUFFER ? DEPTH_FORMAT : theColorFormat;
		desc.usage = WGPUTextureUsage_RenderAttachment;
		if (m_kind == COLOR_BUFFER)
			desc.usage |= WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst;
		m_gpuTexture = wgpuDeviceCreateTexture(theDevice, &desc);
		m_gpuView = wgpuTextureCreateView(m_gpuTexture, nullptr);
	}
	return m_gpuTexture;
}

WGPUTextureView WebSurface::gpuView()
{
	if (m_texture != nullptr)
		return m_texture->gpuView();
	gpuTexture();
	return m_gpuView;
}

void WebTexture::gpuCreate()
{
	WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
	desc.label = text(isRenderTarget() ? "render target texture" : "texture");
	desc.size = { m_width, m_height, 1 };
	desc.mipLevelCount = (uint32_t)m_levels.size();
	desc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
	if (isRenderTarget())
	{
		m_gpuFormat = theColorFormat;
		desc.usage |= WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
	}
	else if (WebFormats::isCompressed(m_format) && theBC && m_width % 4 == 0 && m_height % 4 == 0)
	{
		// DXT2 and DXT4 are DXT3 and DXT5 with premultiplied colors, which the engine never has.
		m_gpuFormat = m_format == D3DFMT_DXT1 ? WGPUTextureFormat_BC1RGBAUnorm
			: (m_format == D3DFMT_DXT2 || m_format == D3DFMT_DXT3) ? WGPUTextureFormat_BC2RGBAUnorm : WGPUTextureFormat_BC3RGBAUnorm;
	}
	else if (m_format == D3DFMT_A8R8G8B8 || m_format == D3DFMT_X8R8G8B8)
		m_gpuFormat = WGPUTextureFormat_BGRA8Unorm;
	else
		m_gpuFormat = WGPUTextureFormat_RGBA8Unorm;
	desc.format = m_gpuFormat;
	m_gpuTexture = wgpuDeviceCreateTexture(theDevice, &desc);
	m_gpuView = wgpuTextureCreateView(m_gpuTexture, nullptr);
}

WGPUTextureView WebTexture::gpuView()
{
	if (m_gpuTexture == nullptr)
		gpuCreate();
	if (m_dirty)
	{
		// A render target has bytes on the CPU only once the engine locked it.
		bool written = false;
		for (const Level& level : m_levels)
			written |= level.dirty && !level.data.empty();
		if (written && gpuBatch == theBatch)
			theWebDevice->gpuSubmit();
		for (UINT i = 0; i < m_levels.size(); ++i)
		{
			if (m_levels[i].dirty && !m_levels[i].data.empty())
				gpuUploadLevel(i);
			m_levels[i].dirty = false;
		}
		m_dirty = false;
	}
	return m_gpuView;
}

void WebTexture::gpuUploadLevel(UINT index)
{
	WebFrameTimer timer(theFrameCosts.textures);
	Level& level = m_levels[index];
	theDeviceStats.uploadBytes += level.data.size();
	++theDeviceStats.textureUpdates;
	const UINT width = level.width;
	const UINT height = level.height;
	const size_t pixels = (size_t)width * height;
	WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	destination.texture = m_gpuTexture;
	destination.mipLevel = index;
	WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
	WGPUExtent3D size = { width, height, 1 };

	switch (m_gpuFormat)
	{
	case WGPUTextureFormat_BC1RGBAUnorm:
	case WGPUTextureFormat_BC2RGBAUnorm:
	case WGPUTextureFormat_BC3RGBAUnorm:
		// Whole blocks, also for the levels smaller than a block.
		layout.bytesPerRow = level.pitch;
		layout.rowsPerImage = (height + 3) / 4;
		size = { (width + 3) & ~3u, (height + 3) & ~3u, 1 };
		wgpuQueueWriteTexture(theQueue, &destination, level.data.data(), level.data.size(), &layout, &size);
		return;
	case WGPUTextureFormat_BGRA8Unorm:
		if (!isRenderTarget())
		{
			layout.bytesPerRow = level.pitch;
			layout.rowsPerImage = height;
			if (m_format == D3DFMT_A8R8G8B8)
			{
				wgpuQueueWriteTexture(theQueue, &destination, level.data.data(), level.data.size(), &layout, &size);
				return;
			}
			// X8R8G8B8: its fourth byte is no alpha.
			std::vector<uint8_t> opaque(level.data);
			for (size_t i = 3; i < opaque.size(); i += 4)
				opaque[i] = 255;
			wgpuQueueWriteTexture(theQueue, &destination, opaque.data(), opaque.size(), &layout, &size);
			return;
		}
		break;
	default:
		break;
	}
	// The rest as RGBA of eight bits, decoded on the CPU; a render target in the order of the canvas.
	std::vector<RGBA> rgba(pixels);
	if (WebFormats::isConvertible(m_format) || WebFormats::isCompressed(m_format))
		WebFormats::decodeLevel(m_format, level.data.data(), level.pitch, width, height, rgba.data());
	if (m_gpuFormat == WGPUTextureFormat_BGRA8Unorm)
		for (RGBA& p : rgba)
			std::swap(p.r, p.b);
	layout.bytesPerRow = width * 4;
	layout.rowsPerImage = height;
	wgpuQueueWriteTexture(theQueue, &destination, rgba.data(), rgba.size() * 4, &layout, &size);
}

bool WebBuffer::gpuInPlace() const
{
	if (m_dirtyEnd <= m_dirtyStart || m_gpu == nullptr)
		return true;
	// Written since its upload where a draw of the commands not yet submitted reads: the bytes those draws
	// read must stay, so this draw takes its part into the stream. What lies apart from them goes to the
	// buffer of the GPU at once.
	return gpuBatch != theBatch || m_dirtyEnd <= m_gpuUsedStart || m_dirtyStart >= m_gpuUsedEnd;
}

void WebBuffer::gpuUse(size_t start, size_t end)
{
	if (gpuBatch != theBatch)
	{
		gpuBatch = theBatch;
		m_gpuUsedStart = start;
		m_gpuUsedEnd = end;
		return;
	}
	m_gpuUsedStart = std::min(m_gpuUsedStart, start);
	m_gpuUsedEnd = std::max(m_gpuUsedEnd, end);
}

bool WebBuffer::gpuSegmentValid() const
{
	return m_segmentBatch == theBatch && m_segmentSerial == m_lockSerial;
}

void WebBuffer::gpuSegmentSet(int32_t base)
{
	m_segmentBatch = theBatch;
	m_segmentSerial = m_lockSerial;
	m_segmentBase = base;
}

bool WebBuffer::gpuWantsSegment(size_t start, size_t end, UINT stride)
{
	// Only what the last lock wrote, and only a lock that starts at a vertex: the draws find their vertices by index.
	if (start < m_lockStart || end > m_lockEnd || stride == 0 || m_lockStart % stride != 0)
		return false;
	if (gpuSegmentValid())
		return true;
	m_streamed += end - start;
	return ++m_drawsSinceLock >= 5 || m_streamed >= m_lockEnd - m_lockStart;
}

WGPUBuffer WebBuffer::gpuUpload()
{
	const size_t padded = std::max<size_t>(4, align(m_length, 4));
	if (m_gpu == nullptr)
	{
		WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		desc.size = padded;
		desc.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst;
		m_gpu = wgpuDeviceCreateBuffer(theDevice, &desc);
		m_dirtyStart = 0;
		m_dirtyEnd = m_length;
	}
	if (m_dirtyEnd > m_dirtyStart)
	{
		// The queue writes before the commands not yet submitted run: those that read the bytes written go first.
		if (gpuBatch == theBatch && m_dirtyStart < m_gpuUsedEnd && m_dirtyEnd > m_gpuUsedStart)
			theWebDevice->gpuSubmit();
		// The queue writes whole words; the bytes of the buffer go up to them (WebBuffer::WebBuffer).
		const size_t start = m_dirtyStart & ~(size_t)3;
		const size_t end = std::min(padded, align(m_dirtyEnd, 4));
		wgpuQueueWriteBuffer(theQueue, m_gpu, start, m_data.data() + start, end - start);
		theDeviceStats.uploadBytes += (double)(end - start);
		++theDeviceStats.bufferUpdates;
	}
	m_dirtyStart = m_length;
	m_dirtyEnd = 0;
	return m_gpu;
}

// ----------------------------------------------------------------------------------------------
// The state of the device on WebGPU
// ----------------------------------------------------------------------------------------------
namespace
{

// The two blocks of uniforms of the shaders (WebGpuShaders.cpp), in the layout of WGSL.
struct GpuDraw
{
	float projection[16];
	float texMatrix[4][16];
	float viewport[4];
	float pixelOffset[4];
	float textureFactor[4];
	float fogColor[4];
	float alphaRef[4];
};
struct GpuLighting
{
	float lightDiffuse[16], lightSpecular[16], lightAmbient[16], lightPosition[16], lightDirection[16], lightAttenuation[16], lightSpot[16];
	float fogParams[4];
};
// What changes with each object: a record of the storage of the frame, at the index of the draw's first instance.
struct GpuPerDraw
{
	float worldView[16];
	float ambient[4];
	float matDiffuse[4], matAmbient[4], matSpecular[4], matEmissive[4], matPower[4];
};
static_assert(sizeof(GpuDraw) == 400, "the layout of the WGSL struct Draw");
static_assert(sizeof(GpuLighting) == 464, "the layout of the WGSL struct Lighting");
static_assert(sizeof(GpuPerDraw) == 160, "the layout of the WGSL struct PerDraw");
// The offsets of uniform blocks are multiples of 256.
const size_t UNIFORM_ALIGN = 256;
const size_t CLEAR_UNIFORMS = 32;

// Bytes of a frame that go to the GPU whole before its submit.
struct Ring
{
	WGPUBuffer buffer = nullptr;
	WGPUBufferUsage usage = WGPUBufferUsage_None;
	std::vector<uint8_t> data;
	size_t used = 0;
	double* stat = nullptr;	///< The ring's own count in theDeviceStats

	void create(size_t capacity)
	{
		if (buffer != nullptr)
			wgpuBufferRelease(buffer);
		WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		desc.size = capacity;
		desc.usage = usage | WGPUBufferUsage_CopyDst;
		buffer = wgpuDeviceCreateBuffer(theDevice, &desc);
		data.resize(capacity);
	}
	size_t capacity() const { return data.size(); }
	bool fits(size_t bytes, size_t to) const { return align(used, to) + bytes <= capacity(); }
	size_t append(const void* bytes, size_t size, size_t to)
	{
		const size_t offset = align(used, to);
		memcpy(data.data() + offset, bytes, size);
		used = align(offset + size, 4);
		return offset;
	}
	void flush()
	{
		if (used > 0)
		{
			wgpuQueueWriteBuffer(theQueue, buffer, 0, data.data(), used);
			theDeviceStats.uploadBytes += (double)used;
			if (stat != nullptr)
				*stat += (double)used;
		}
		used = 0;
	}
};

// Everything that makes a pipeline: the shader, the vertices, and the states of Direct3D that WebGPU
// bakes into it. Zeroed before it is filled, so that it compares with memcmp.
struct PipelineKey
{
	WebFF::Key shader;
	uint32_t fvf;
	uint16_t stride;
	uint8_t topology, stripFormat;
	uint8_t blend, blendSrc, blendDst, blendOp, colorMask;
	uint8_t depth, depthTest, depthWrite, depthFunc;
	uint8_t stencil, stencilFunc, stencilFail, stencilZFail, stencilPass, stencilReadMask, stencilWriteMask;
	uint8_t cull, bias;

	void clear() { memset(this, 0, sizeof(*this)); }
	bool operator==(const PipelineKey& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};

template <class T>
struct BytesHash
{
	size_t operator()(const T& value) const
	{
		const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&value);
		uint64_t h = 1469598103934665603ull;
		for (size_t i = 0; i < sizeof(T); ++i)
			h = (h ^ bytes[i]) * 1099511628211ull;
		return (size_t)h;
	}
};

struct KeyHash
{
	size_t operator()(const WebFF::Key& key) const { return (size_t)key.hash(); }
};

// The textures and samplers of the four stages, for a bind group.
struct TextureSet
{
	uint32_t textures[WebFF::MAX_STAGES];
	uint32_t samplers[WebFF::MAX_STAGES];
	bool operator==(const TextureSet& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};

// The textures and samplers of the slots of a draw of sprites, for its bind group.
struct SpriteSet
{
	uint32_t textures[WebFF::SPRITE_TEXTURES];
	uint32_t samplers[WebFF::SPRITE_TEXTURES];
	bool operator==(const SpriteSet& other) const { return memcmp(this, &other, sizeof(*this)) == 0; }
};

WGPUBlendFactor blendFactor(DWORD blend)
{
	switch (blend)
	{
	case D3DBLEND_ZERO: return WGPUBlendFactor_Zero;
	case D3DBLEND_ONE: return WGPUBlendFactor_One;
	case D3DBLEND_SRCCOLOR: return WGPUBlendFactor_Src;
	case D3DBLEND_INVSRCCOLOR: return WGPUBlendFactor_OneMinusSrc;
	case D3DBLEND_SRCALPHA: return WGPUBlendFactor_SrcAlpha;
	case D3DBLEND_INVSRCALPHA: return WGPUBlendFactor_OneMinusSrcAlpha;
	case D3DBLEND_DESTALPHA: return WGPUBlendFactor_DstAlpha;
	case D3DBLEND_INVDESTALPHA: return WGPUBlendFactor_OneMinusDstAlpha;
	case D3DBLEND_DESTCOLOR: return WGPUBlendFactor_Dst;
	case D3DBLEND_INVDESTCOLOR: return WGPUBlendFactor_OneMinusDst;
	case D3DBLEND_SRCALPHASAT: return WGPUBlendFactor_SrcAlphaSaturated;
	default: return WGPUBlendFactor_One;
	}
}

WGPUCompareFunction compareFunc(DWORD func)
{
	switch (func)
	{
	case D3DCMP_NEVER: return WGPUCompareFunction_Never;
	case D3DCMP_LESS: return WGPUCompareFunction_Less;
	case D3DCMP_EQUAL: return WGPUCompareFunction_Equal;
	case D3DCMP_LESSEQUAL: return WGPUCompareFunction_LessEqual;
	case D3DCMP_GREATER: return WGPUCompareFunction_Greater;
	case D3DCMP_NOTEQUAL: return WGPUCompareFunction_NotEqual;
	case D3DCMP_GREATEREQUAL: return WGPUCompareFunction_GreaterEqual;
	default: return WGPUCompareFunction_Always;
	}
}

WGPUStencilOperation stencilOp(DWORD op)
{
	switch (op)
	{
	case D3DSTENCILOP_ZERO: return WGPUStencilOperation_Zero;
	case D3DSTENCILOP_REPLACE: return WGPUStencilOperation_Replace;
	case D3DSTENCILOP_INCRSAT: return WGPUStencilOperation_IncrementClamp;
	case D3DSTENCILOP_DECRSAT: return WGPUStencilOperation_DecrementClamp;
	case D3DSTENCILOP_INVERT: return WGPUStencilOperation_Invert;
	case D3DSTENCILOP_INCR: return WGPUStencilOperation_IncrementWrap;
	case D3DSTENCILOP_DECR: return WGPUStencilOperation_DecrementWrap;
	default: return WGPUStencilOperation_Keep;
	}
}

WGPUAddressMode addressMode(DWORD address)
{
	switch (address)
	{
	case D3DTADDRESS_MIRROR: return WGPUAddressMode_MirrorRepeat;
	case D3DTADDRESS_CLAMP:
	case D3DTADDRESS_BORDER:
	case D3DTADDRESS_MIRRORONCE: return WGPUAddressMode_ClampToEdge;
	default: return WGPUAddressMode_Repeat;
	}
}

// The topology of a primitive type of Direct3D and the vertices or indices that its primitives take.
// WebGPU has no fans: the device draws them as lists.
WGPUPrimitiveTopology topologyOf(D3DPRIMITIVETYPE type, UINT primitives, uint32_t& count)
{
	switch (type)
	{
	case D3DPT_POINTLIST: count = primitives; return WGPUPrimitiveTopology_PointList;
	case D3DPT_LINELIST: count = primitives * 2; return WGPUPrimitiveTopology_LineList;
	case D3DPT_LINESTRIP: count = primitives + 1; return WGPUPrimitiveTopology_LineStrip;
	case D3DPT_TRIANGLESTRIP: count = primitives + 2; return WGPUPrimitiveTopology_TriangleStrip;
	case D3DPT_TRIANGLEFAN: count = primitives * 3; return WGPUPrimitiveTopology_TriangleList;
	default: count = primitives * 3; return WGPUPrimitiveTopology_TriangleList;
	}
}

// The indices of a fan as a list: those of the fan, or 0, 1, 2... without any.
void fanToList(const uint8_t* indices, bool wide, UINT primitives, std::vector<uint8_t>& out)
{
	auto at = [&](UINT i) -> uint32_t {
		if (indices == nullptr)
			return i;
		if (wide)
		{
			uint32_t v;
			memcpy(&v, indices + i * 4, 4);
			return v;
		}
		uint16_t v;
		memcpy(&v, indices + i * 2, 2);
		return v;
	};
	const size_t size = wide ? 4 : 2;
	out.resize((size_t)primitives * 3 * size);
	uint8_t* write = out.data();
	for (UINT p = 0; p < primitives; ++p)
	{
		const uint32_t triangle[3] = { at(0), at(p + 1), at(p + 2) };
		for (uint32_t v : triangle)
		{
			if (wide)
				memcpy(write, &v, 4);
			else
			{
				const uint16_t narrow = (uint16_t)v;
				memcpy(write, &narrow, 2);
			}
			write += size;
		}
	}
}

void colorOf(D3DCOLOR color, float* out)
{
	out[0] = ((color >> 16) & 0xFF) / 255.0f;
	out[1] = ((color >> 8) & 0xFF) / 255.0f;
	out[2] = (color & 0xFF) / 255.0f;
	out[3] = ((color >> 24) & 0xFF) / 255.0f;
}

float asFloat(DWORD value)
{
	float f;
	memcpy(&f, &value, sizeof(f));
	return f;
}

const char* CLEAR_SHADER =
	"struct Clear { color: vec4f, depth: vec4f };\n"
	"@group(0) @binding(0) var<uniform> c: Clear;\n"
	"@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {\n"
	"\tvar corners = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));\n"
	"\treturn vec4f(corners[i], c.depth.x, 1.0);\n"
	"}\n"
	"@fragment fn fs() -> @location(0) vec4f { return c.color; }\n";

// The gamma of the options of the game: the back buffer drawn into the canvas through the ramp, which is
// a texture of 256 texels whose red, green and blue are those of the ramp.
const char* GAMMA_SHADER =
	"@group(0) @binding(0) var picture: texture_2d<f32>;\n"
	"@group(0) @binding(1) var ramp: texture_2d<f32>;\n"
	"@vertex fn vs(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {\n"
	"\tvar corners = array<vec2f, 3>(vec2f(-1.0, -1.0), vec2f(3.0, -1.0), vec2f(-1.0, 3.0));\n"
	"\treturn vec4f(corners[i], 0.0, 1.0);\n"
	"}\n"
	"@fragment fn fs(@builtin(position) at: vec4f) -> @location(0) vec4f {\n"
	"\tlet size = vec2i(textureDimensions(picture));\n"
	"\tlet color = textureLoad(picture, min(vec2i(at.xy), size - vec2i(1)), 0);\n"
	"\tlet i = vec3i(round(saturate(color.rgb) * 255.0));\n"
	"\treturn vec4f(textureLoad(ramp, vec2i(i.r, 0), 0).r, textureLoad(ramp, vec2i(i.g, 0), 0).g,\n"
	"\t\ttextureLoad(ramp, vec2i(i.b, 0), 0).b, 1.0);\n"
	"}\n";

bool isIdentity(const D3DGAMMARAMP& ramp)
{
	for (int i = 0; i < 256; ++i)
		if ((ramp.red[i] >> 8) != i || (ramp.green[i] >> 8) != i || (ramp.blue[i] >> 8) != i)
			return false;
	return true;
}

// The time the GPU takes for a frame: timestamps at the start and the end of each of its passes, summed,
// read back when the map of a later frame completes. A few frames are in flight; a frame goes unmeasured
// when none is free, and so do the passes of a frame after the first ones.
const int GPU_FRAMES = 4;
const int GPU_PASSES = 16;

struct GpuTimer
{
	WGPUQuerySet queries = nullptr;
	WGPUBuffer resolved = nullptr;
	WGPUBuffer readback[GPU_FRAMES] = {};
	bool busy[GPU_FRAMES] = {};
	uint32_t passes[GPU_FRAMES] = {};
	int frame = 0;      // the frame being recorded, -1 when none is free
	uint32_t pass = 0;  // its passes so far
};
GpuTimer theTimer;

void onGpuTimes(WGPUMapAsyncStatus status, WGPUStringView, void* frameIndex, void*)
{
	const int frame = (int)(intptr_t)frameIndex;
	GpuTimer& t = theTimer;
	t.busy[frame] = false;
	if (status != WGPUMapAsyncStatus_Success)
		return;
	const uint32_t passes = t.passes[frame];
	const uint64_t* times = static_cast<const uint64_t*>(wgpuBufferGetConstMappedRange(t.readback[frame], 0, passes * 16));
	if (times != nullptr)
	{
		uint64_t nanoseconds = 0;
		bool valid = true;
		for (uint32_t i = 0; i < passes; ++i)
		{
			valid = valid && times[i * 2 + 1] >= times[i * 2];
			nanoseconds += times[i * 2 + 1] - times[i * 2];
		}
		if (valid)
		{
			theDeviceStats.gpuMs += nanoseconds / 1.0e6;
			++theDeviceStats.gpuFrames;
		}
	}
	wgpuBufferUnmap(t.readback[frame]);
}

// The profile of one frame, which the page asks for: each draw in a pass of its own, timed, and the
// costliest in the log once the times are read back. Passes of their own cost the GPUs of tiles more
// than the frame does, so the times are what the draws take next to each other.
const uint32_t PROFILE_DRAWS = 1024;

struct GpuProfile
{
	WGPUQuerySet queries = nullptr;
	WGPUBuffer resolved = nullptr;
	WGPUBuffer readback = nullptr;
	bool next = false;       // the next frame is profiled
	bool recording = false;  // this one is
	bool reading = false;    // its times are being read back
	std::vector<std::string> draws;
};
GpuProfile theProfile;

// The picture of a frame for the page: the back buffer copied into a buffer at Present, its rows padded
// to 256 bytes as WebGPU copies them, read back when the map completes.
struct GpuSnapshot
{
	WGPUBuffer buffer = nullptr;
	uint32_t width = 0, height = 0, rowBytes = 0;
	bool bgra = false;
	bool reading = false;
};
GpuSnapshot theSnapshot;

void onSnapshot(WGPUMapAsyncStatus status, WGPUStringView, void*, void*)
{
	GpuSnapshot& s = theSnapshot;
	s.reading = false;
	if (status == WGPUMapAsyncStatus_Success)
	{
		const uint8_t* rows = static_cast<const uint8_t*>(wgpuBufferGetConstMappedRange(s.buffer, 0, (size_t)s.rowBytes * s.height));
		if (rows != nullptr)
		{
			std::vector<uint8_t> rgba((size_t)s.width * s.height * 4);
			for (uint32_t y = 0; y < s.height; ++y)
			{
				const uint8_t* from = rows + (size_t)y * s.rowBytes;
				uint8_t* to = rgba.data() + (size_t)y * s.width * 4;
				for (uint32_t x = 0; x < s.width; ++x)
				{
					to[x * 4 + 0] = from[x * 4 + (s.bgra ? 2 : 0)];
					to[x * 4 + 1] = from[x * 4 + 1];
					to[x * 4 + 2] = from[x * 4 + (s.bgra ? 0 : 2)];
					to[x * 4 + 3] = 255;
				}
			}
			web_snapshot_ready(rgba.data(), (int)s.width, (int)s.height);
		}
		wgpuBufferUnmap(s.buffer);
	}
	wgpuBufferRelease(s.buffer);
	s.buffer = nullptr;
}

void onProfileTimes(WGPUMapAsyncStatus status, WGPUStringView, void*, void*)
{
	GpuProfile& p = theProfile;
	p.reading = false;
	const uint32_t count = (uint32_t)p.draws.size();
	if (status == WGPUMapAsyncStatus_Success)
	{
		const uint64_t* times = static_cast<const uint64_t*>(wgpuBufferGetConstMappedRange(p.readback, 0, count * 16));
		std::vector<std::pair<double, uint32_t>> costs;
		double total = 0.0;
		for (uint32_t i = 0; times != nullptr && i < count; ++i)
		{
			const double ms = times[i * 2 + 1] >= times[i * 2] ? (times[i * 2 + 1] - times[i * 2]) / 1.0e6 : 0.0;
			costs.push_back(std::make_pair(ms, i));
			total += ms;
		}
		std::sort(costs.begin(), costs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
		printf("WebD3D8 profile: %u draws, %.1f ms of GPU in passes of their own, the costliest:\n", count, total);
		for (size_t i = 0; i < costs.size() && i < 20; ++i)
			printf("WebD3D8 profile: %5.2f ms  %s\n", costs[i].first, p.draws[costs[i].second].c_str());
		wgpuBufferUnmap(p.readback);
	}
	p.draws.clear();
}

} // namespace

struct WebDevice::GpuState
{
	WGPUCommandEncoder encoder = nullptr;
	WGPURenderPassEncoder pass = nullptr;
	UINT passWidth = 0, passHeight = 0;
	bool passDepth = false;

	// A clear of whole targets that the next pass does as its load.
	bool clearColor = false, clearDepth = false, clearStencil = false;
	WGPUColor clearColorValue = { 0, 0, 0, 0 };
	float clearDepthValue = 1.0f;
	uint32_t clearStencilValue = 0;

	// What the pass has bound.
	WGPURenderPipeline pipeline = nullptr;
	bool uniformsBound = false;
	uint32_t boundDraw = 0, boundLighting = 0;
	WGPUBindGroup textures = nullptr;
	WGPUBuffer vertexBuffer = nullptr;
	uint64_t vertexOffset = 0, vertexSize = 0;
	WGPUBuffer indexBuffer = nullptr;
	uint64_t indexOffset = 0, indexSize = 0;
	WGPUIndexFormat indexFormat = WGPUIndexFormat_Undefined;
	bool viewportSet = false;
	float viewport[6] = {};
	uint32_t stencilRef = ~0u;
	// The draws of a profiled frame so far, each in a pass of its own.
	uint32_t profiledDraw = 0;

	// The uniforms, the records of the draws and the stream of the frame.
	Ring uniforms;
	Ring draws;
	Ring stream;
	WGPUBindGroup uniformGroup = nullptr;
	WGPUBindGroup clearGroup = nullptr;
	// The blocks of uniforms written since the last submit, and the generations of the states they hold.
	uint32_t drawBlock = ~0u, lightingBlock = ~0u;
	uint32_t drawGeneration[4] = {}, lightingGeneration[2] = {};
	// The record of the last draw and its index: the meshes of one object share it. The generations of the states it
	// holds (transform, material, ambient): a draw after which none changed takes it without making it again.
	uint32_t drawRecord = ~0u;
	GpuPerDraw lastRecord = {};
	uint32_t recordGeneration[3] = {};

	// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer (dx8modern.h). The instances of the instanced
	// draws of a submit are records of a storage of their own, as the draws of Direct3D have theirs: an instanced draw
	// finds its instances from its first instance on. Each names the record of its draw in draws, which has the view
	// matrix (as its world-view matrix) and the material: batchRecord, the last one made.
	Ring instances;
	uint32_t batchRecord = ~0u;
	GpuPerDraw lastBatch = {};
	// The light sets of the frame, which stay over its submits: a buffer and its copy here, the sets of the frame so
	// far, those not yet written, and how many there were when the last instanced draw of the commands not yet
	// submitted was recorded (sets given again below that wait for the submit).
	WGPUBuffer lightSetBuffer = nullptr;
	size_t lightSetCapacity = 0;
	std::vector<DX8Modern::LightSet> lightSets;
	uint32_t lightSetCount = 0;
	uint32_t lightSetDirtyFirst = 0, lightSetDirtyEnd = 0;
	uint32_t lightSetsDrawn = 0;

	// The bones of the frame for the skins, kept as the light sets are: 12 floats each.
	WGPUBuffer boneBuffer = nullptr;
	size_t boneCapacity = 0;
	std::vector<float> boneData;
	uint32_t boneCount = 0;
	uint32_t boneDirtyFirst = 0, boneDirtyEnd = 0;
	uint32_t bonesDrawn = 0;

	void makeBoneBuffer(size_t capacity)
	{
		if (boneBuffer != nullptr)
			wgpuBufferRelease(boneBuffer);
		WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		desc.size = capacity * 48;
		desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst;
		boneBuffer = wgpuDeviceCreateBuffer(theDevice, &desc);
		boneCapacity = capacity;
		boneData.resize(capacity * 12);
	}

	void makeLightSetBuffer(size_t capacity)
	{
		if (lightSetBuffer != nullptr)
			wgpuBufferRelease(lightSetBuffer);
		WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
		desc.size = capacity * sizeof(DX8Modern::LightSet);
		desc.usage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst;
		lightSetBuffer = wgpuDeviceCreateBuffer(theDevice, &desc);
		lightSetCapacity = capacity;
		lightSets.resize(capacity);
	}

	WGPUBindGroupLayout uniformLayout = nullptr, textureLayout = nullptr, clearLayout = nullptr;
	WGPUPipelineLayout pipelineLayout = nullptr, clearPipelineLayout = nullptr;
	WGPUShaderModule clearModule = nullptr;
	std::map<uint32_t, WGPURenderPipeline> clearPipelines;
	std::unordered_map<WebFF::Key, WGPUShaderModule, KeyHash> modules;
	std::unordered_map<PipelineKey, WGPURenderPipeline, BytesHash<PipelineKey>> pipelines;
	std::map<uint32_t, WGPUSampler> samplers;
	std::unordered_map<TextureSet, WGPUBindGroup, BytesHash<TextureSet>> textureGroups;
	// TheSuperHackers @performance tedovichka 10/11/2026 The pipeline and the group of textures of the draw before, with
	// their keys: the draws of one category of the meshes repeat them, and look up no map then (the hash of the key and
	// the lookups took 4% of the engine's thread in a large battle).
	PipelineKey lastPipelineKey = {};
	WGPURenderPipeline lastPipeline = nullptr;
	TextureSet lastTextureSet = {};
	WGPUBindGroup lastTextureGroup = nullptr;
	// The modern renderer, the draws of sprites: their group of textures has a texture and a sampler for each slot.
	WGPUBindGroupLayout spriteLayout = nullptr;
	WGPUPipelineLayout spritePipelineLayout = nullptr;
	std::unordered_map<SpriteSet, WGPUBindGroup, BytesHash<SpriteSet>> spriteGroups;
	WGPUTexture blank = nullptr;
	WGPUTextureView blankView = nullptr;
	// Depth buffers of the size of a render target that is drawn with a depth buffer of another size,
	// which Direct3D allows and WebGPU not.
	std::map<std::pair<UINT, UINT>, std::pair<WGPUTexture, WGPUTextureView>> depths;

	// The gamma at Present: the ramp as a texture, and the bind group of the back buffer it was made for.
	WGPURenderPipeline gammaPipeline = nullptr;
	WGPUBindGroupLayout gammaLayout = nullptr;
	WGPUTexture ramp = nullptr;
	WGPUTextureView rampView = nullptr;
	D3DGAMMARAMP rampWritten = {};
	WGPUBindGroup gammaGroup = nullptr;
	WGPUTextureView gammaPicture = nullptr;

	void makeUniformGroups()
	{
		if (uniformGroup != nullptr)
			wgpuBindGroupRelease(uniformGroup);
		if (clearGroup != nullptr)
			wgpuBindGroupRelease(clearGroup);
		WGPUBindGroupEntry entries[6] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT,
			WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
		entries[5].binding = 5;
		entries[5].buffer = boneBuffer;
		entries[5].size = boneCapacity * 48;
		entries[3].binding = 3;
		entries[3].buffer = instances.buffer;
		entries[3].size = instances.capacity();
		entries[4].binding = 4;
		entries[4].buffer = lightSetBuffer;
		entries[4].size = lightSetCapacity * sizeof(DX8Modern::LightSet);
		entries[0].binding = 0;
		entries[0].buffer = uniforms.buffer;
		entries[0].size = sizeof(GpuDraw);
		entries[1].binding = 1;
		entries[1].buffer = uniforms.buffer;
		entries[1].size = sizeof(GpuLighting);
		entries[2].binding = 2;
		entries[2].buffer = draws.buffer;
		entries[2].size = draws.capacity();
		WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		desc.layout = uniformLayout;
		desc.entryCount = 6;
		desc.entries = entries;
		uniformGroup = wgpuDeviceCreateBindGroup(theDevice, &desc);
		entries[0].size = CLEAR_UNIFORMS;
		desc.layout = clearLayout;
		desc.entryCount = 1;
		clearGroup = wgpuDeviceCreateBindGroup(theDevice, &desc);
	}
};

uint64_t WebDevice::gpuBatch() const
{
	return theBatch;
}

void WebDevice::gpuCreate()
{
	m_gpu = new GpuState;
	GpuState& g = *m_gpu;

	// Group 0: the two blocks of uniforms, at the offsets of each draw, and the records of the draws of the frame.
	WGPUBindGroupLayoutEntry uniformEntries[6] = { WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT,
		WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT,
		WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT };
	for (int i = 0; i < 2; ++i)
	{
		uniformEntries[i].binding = i;
		uniformEntries[i].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
		uniformEntries[i].buffer.type = WGPUBufferBindingType_Uniform;
		uniformEntries[i].buffer.hasDynamicOffset = true;
	}
	uniformEntries[0].buffer.minBindingSize = sizeof(GpuDraw);
	uniformEntries[1].buffer.minBindingSize = sizeof(GpuLighting);
	uniformEntries[2].binding = 2;
	uniformEntries[2].visibility = WGPUShaderStage_Vertex;
	uniformEntries[2].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
	uniformEntries[2].buffer.hasDynamicOffset = false;
	uniformEntries[2].buffer.minBindingSize = sizeof(GpuPerDraw);
	// The modern renderer: the instances of the instanced draws, the light sets of the frame, and its bones.
	for (int i = 3; i < 6; ++i)
	{
		uniformEntries[i].binding = i;
		uniformEntries[i].visibility = WGPUShaderStage_Vertex;
		uniformEntries[i].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
		uniformEntries[i].buffer.hasDynamicOffset = false;
	}
	uniformEntries[3].buffer.minBindingSize = sizeof(DX8Modern::Instance);
	uniformEntries[4].buffer.minBindingSize = sizeof(DX8Modern::LightSet);
	uniformEntries[5].buffer.minBindingSize = 48;
	WGPUBindGroupLayoutDescriptor layoutDesc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
	layoutDesc.entryCount = 6;
	layoutDesc.entries = uniformEntries;
	g.uniformLayout = wgpuDeviceCreateBindGroupLayout(theDevice, &layoutDesc);

	// Group 1: the texture and the sampler of each stage.
	WGPUBindGroupLayoutEntry textureEntries[WebFF::MAX_STAGES * 2];
	for (int i = 0; i < WebFF::MAX_STAGES * 2; ++i)
	{
		textureEntries[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
		textureEntries[i].binding = i;
		textureEntries[i].visibility = WGPUShaderStage_Fragment;
		if (i % 2 == 0)
		{
			textureEntries[i].texture.sampleType = WGPUTextureSampleType_Float;
			textureEntries[i].texture.viewDimension = WGPUTextureViewDimension_2D;
		}
		else
			textureEntries[i].sampler.type = WGPUSamplerBindingType_Filtering;
	}
	layoutDesc.entryCount = WebFF::MAX_STAGES * 2;
	layoutDesc.entries = textureEntries;
	g.textureLayout = wgpuDeviceCreateBindGroupLayout(theDevice, &layoutDesc);

	WGPUBindGroupLayout groups[2] = { g.uniformLayout, g.textureLayout };
	WGPUPipelineLayoutDescriptor pipelineDesc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
	pipelineDesc.bindGroupLayoutCount = 2;
	pipelineDesc.bindGroupLayouts = groups;
	g.pipelineLayout = wgpuDeviceCreatePipelineLayout(theDevice, &pipelineDesc);

	// Group 1 of a draw of sprites: the texture and the sampler of each slot.
	WGPUBindGroupLayoutEntry spriteEntries[WebFF::SPRITE_TEXTURES * 2];
	for (int i = 0; i < WebFF::SPRITE_TEXTURES * 2; ++i)
	{
		spriteEntries[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
		spriteEntries[i].binding = i;
		spriteEntries[i].visibility = WGPUShaderStage_Fragment;
		if (i % 2 == 0)
		{
			spriteEntries[i].texture.sampleType = WGPUTextureSampleType_Float;
			spriteEntries[i].texture.viewDimension = WGPUTextureViewDimension_2D;
		}
		else
			spriteEntries[i].sampler.type = WGPUSamplerBindingType_Filtering;
	}
	layoutDesc.entryCount = WebFF::SPRITE_TEXTURES * 2;
	layoutDesc.entries = spriteEntries;
	g.spriteLayout = wgpuDeviceCreateBindGroupLayout(theDevice, &layoutDesc);
	WGPUBindGroupLayout spriteGroups[2] = { g.uniformLayout, g.spriteLayout };
	pipelineDesc.bindGroupLayouts = spriteGroups;
	g.spritePipelineLayout = wgpuDeviceCreatePipelineLayout(theDevice, &pipelineDesc);

	// The clears of parts of a target: a triangle over the viewport with the color and depth of a block.
	WGPUBindGroupLayoutEntry clearEntry = uniformEntries[0];
	clearEntry.buffer.minBindingSize = CLEAR_UNIFORMS;
	layoutDesc.entryCount = 1;
	layoutDesc.entries = &clearEntry;
	g.clearLayout = wgpuDeviceCreateBindGroupLayout(theDevice, &layoutDesc);
	pipelineDesc.bindGroupLayoutCount = 1;
	pipelineDesc.bindGroupLayouts = &g.clearLayout;
	g.clearPipelineLayout = wgpuDeviceCreatePipelineLayout(theDevice, &pipelineDesc);
	WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
	source.code = text(CLEAR_SHADER);
	WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
	moduleDesc.nextInChain = &source.chain;
	g.clearModule = wgpuDeviceCreateShaderModule(theDevice, &moduleDesc);

	g.uniforms.usage = WGPUBufferUsage_Uniform;
	g.uniforms.stat = &theDeviceStats.ringUniformBytes;
	g.uniforms.create(4u << 20);
	g.draws.usage = WGPUBufferUsage_Storage;
	g.draws.stat = &theDeviceStats.ringRecordBytes;
	g.draws.create(2u << 20);
	g.stream.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_Index;
	g.stream.stat = &theDeviceStats.ringStreamBytes;
	g.stream.create(8u << 20);
	g.instances.usage = WGPUBufferUsage_Storage;
	g.instances.create(1u << 20);
	g.makeLightSetBuffer(1024);
	g.makeBoneBuffer(16384);
	g.makeUniformGroups();

	// The texture of the stages that have none: the shader does not sample it, but the bind group needs one.
	WGPUTextureDescriptor blankDesc = WGPU_TEXTURE_DESCRIPTOR_INIT;
	blankDesc.size = { 1, 1, 1 };
	blankDesc.format = WGPUTextureFormat_RGBA8Unorm;
	blankDesc.usage = WGPUTextureUsage_TextureBinding;
	g.blank = wgpuDeviceCreateTexture(theDevice, &blankDesc);
	g.blankView = wgpuTextureCreateView(g.blank, nullptr);

	if (wgpuDeviceHasFeature(theDevice, WGPUFeatureName_TimestampQuery))
	{
		WGPUQuerySetDescriptor queriesDesc = WGPU_QUERY_SET_DESCRIPTOR_INIT;
		queriesDesc.type = WGPUQueryType_Timestamp;
		queriesDesc.count = GPU_FRAMES * GPU_PASSES * 2;
		theTimer.queries = wgpuDeviceCreateQuerySet(theDevice, &queriesDesc);
		WGPUBufferDescriptor bufferDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
		bufferDesc.size = GPU_FRAMES * GPU_PASSES * 16;
		bufferDesc.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
		theTimer.resolved = wgpuDeviceCreateBuffer(theDevice, &bufferDesc);
		bufferDesc.size = GPU_PASSES * 16;
		bufferDesc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
		for (WGPUBuffer& buffer : theTimer.readback)
			buffer = wgpuDeviceCreateBuffer(theDevice, &bufferDesc);
		theGpuTimer = true;
	}
}

void WebDevice::gpuDestroy()
{
	if (m_gpu == nullptr)
		return;
	gpuSubmit();
	GpuState& g = *m_gpu;
	for (auto& entry : g.textureGroups)
		wgpuBindGroupRelease(entry.second);
	for (auto& entry : g.spriteGroups)
		if (entry.second != nullptr)
			wgpuBindGroupRelease(entry.second);
	for (auto& entry : g.pipelines)
		wgpuRenderPipelineRelease(entry.second);
	for (auto& entry : g.clearPipelines)
		wgpuRenderPipelineRelease(entry.second);
	for (auto& entry : g.modules)
		wgpuShaderModuleRelease(entry.second);
	for (auto& entry : g.samplers)
		wgpuSamplerRelease(entry.second);
	for (auto& entry : g.depths)
		WebGpuRelease(entry.second.first, entry.second.second, 0);
	delete m_gpu;
	m_gpu = nullptr;
}

// ----------------------------------------------------------------------------------------------
// Passes and submits
// ----------------------------------------------------------------------------------------------
void WebDevice::gpuSubmit()
{
	GpuState& g = *m_gpu;
	gpuEndPass();
	if (g.encoder != nullptr)
	{
		g.uniforms.flush();
		g.draws.flush();
		g.stream.flush();
		g.instances.flush();
		gpuFlushLightSets();
		gpuFlushBones();
		WGPUCommandBuffer commands = wgpuCommandEncoderFinish(g.encoder, nullptr);
		wgpuQueueSubmit(theQueue, 1, &commands);
		wgpuCommandBufferRelease(commands);
		wgpuCommandEncoderRelease(g.encoder);
		g.encoder = nullptr;
	}
	g.uniforms.used = 0;
	g.draws.used = 0;
	g.stream.used = 0;
	g.instances.used = 0;
	g.drawBlock = g.lightingBlock = g.drawRecord = g.batchRecord = ~0u;
	g.lightSetsDrawn = 0;
	g.bonesDrawn = 0;
	++theBatch;
}

void WebDevice::gpuBeginPass()
{
	GpuState& g = *m_gpu;
	if (g.pass != nullptr)
		return;
	WebSurface* color = m_renderTarget;
	WebSurface* depth = m_depthTarget;
	// The views first: a target written on the CPU goes to the queue, which may submit the commands so far.
	WGPUTextureView colorView = color->gpuView();
	WGPUTextureView depthView = depth != nullptr && depth->width() == color->width() && depth->height() == color->height() ? depth->gpuView() : nullptr;
	if (g.encoder == nullptr)
		g.encoder = wgpuDeviceCreateCommandEncoder(theDevice, nullptr);

	WGPURenderPassColorAttachment colorAttachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	colorAttachment.view = colorView;
	colorAttachment.loadOp = g.clearColor ? WGPULoadOp_Clear : WGPULoadOp_Load;
	colorAttachment.storeOp = WGPUStoreOp_Store;
	colorAttachment.clearValue = g.clearColorValue;
	if (color->texture() != nullptr)
		color->texture()->gpuBatch = theBatch;

	WGPURenderPassDepthStencilAttachment depthAttachment = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
	if (depth != nullptr)
	{
		if (depthView != nullptr)
			depthAttachment.view = depthView;
		else
		{
			auto& substitute = g.depths[std::make_pair(color->width(), color->height())];
			if (substitute.first == nullptr)
			{
				WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
				desc.size = { color->width(), color->height(), 1 };
				desc.format = DEPTH_FORMAT;
				desc.usage = WGPUTextureUsage_RenderAttachment;
				substitute.first = wgpuDeviceCreateTexture(theDevice, &desc);
				substitute.second = wgpuTextureCreateView(substitute.first, nullptr);
			}
			depthAttachment.view = substitute.second;
		}
		depthAttachment.depthLoadOp = g.clearDepth ? WGPULoadOp_Clear : WGPULoadOp_Load;
		depthAttachment.depthStoreOp = WGPUStoreOp_Store;
		depthAttachment.depthClearValue = g.clearDepthValue;
		depthAttachment.stencilLoadOp = g.clearStencil ? WGPULoadOp_Clear : WGPULoadOp_Load;
		depthAttachment.stencilStoreOp = WGPUStoreOp_Store;
		depthAttachment.stencilClearValue = g.clearStencilValue;
	}

	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &colorAttachment;
	desc.depthStencilAttachment = depth != nullptr ? &depthAttachment : nullptr;
	WGPUPassTimestampWrites times = WGPU_PASS_TIMESTAMP_WRITES_INIT;
	if (theProfile.recording)
	{
		// The pass of the next draw of a profiled frame.
		if (g.profiledDraw < PROFILE_DRAWS)
		{
			times.querySet = theProfile.queries;
			times.beginningOfPassWriteIndex = g.profiledDraw * 2;
			times.endOfPassWriteIndex = g.profiledDraw * 2 + 1;
			desc.timestampWrites = &times;
		}
	}
	else if (theTimer.queries != nullptr && theTimer.frame >= 0 && theTimer.pass < GPU_PASSES)
	{
		const uint32_t index = (uint32_t)(theTimer.frame * GPU_PASSES + theTimer.pass) * 2;
		times.querySet = theTimer.queries;
		times.beginningOfPassWriteIndex = index;
		times.endOfPassWriteIndex = index + 1;
		desc.timestampWrites = &times;
		++theTimer.pass;
	}
	g.pass = wgpuCommandEncoderBeginRenderPass(g.encoder, &desc);
	++theDeviceStats.targets;

	g.clearColor = g.clearDepth = g.clearStencil = false;
	g.passWidth = color->width();
	g.passHeight = color->height();
	g.passDepth = depth != nullptr;
	g.pipeline = nullptr;
	g.uniformsBound = false;
	g.textures = nullptr;
	g.vertexBuffer = nullptr;
	g.indexBuffer = nullptr;
	g.viewportSet = false;
	g.stencilRef = 0;
}

// A buffer that goes may come back as the next one made, under the same handle (emdawnwebgpu's handles are the
// addresses of their objects): the pass, which holds the old one where it is bound, binds the next one again.
// W3D does this in a frame when a dynamic index buffer is too small for a draw: it makes a bigger one in place
// of it, and the draw read the indices of the old one, past its end.
void WebDevice::gpuForgetBuffer(WGPUBuffer buffer)
{
	if (m_gpu == nullptr)
		return;
	GpuState& g = *m_gpu;
	if (g.vertexBuffer == buffer)
		g.vertexBuffer = nullptr;
	if (g.indexBuffer == buffer)
		g.indexBuffer = nullptr;
}

void WebDevice::gpuEndPass()
{
	GpuState& g = *m_gpu;
	if (g.pass == nullptr)
		return;
	wgpuRenderPassEncoderEnd(g.pass);
	wgpuRenderPassEncoderRelease(g.pass);
	g.pass = nullptr;
}

void WebDevice::gpuTargetsChanged()
{
	GpuState& g = *m_gpu;
	// A clear still waiting for its pass is done before the targets go.
	if ((g.clearColor || g.clearDepth || g.clearStencil) && m_renderTarget != nullptr)
		gpuBeginPass();
	gpuEndPass();
	g.clearColor = g.clearDepth = g.clearStencil = false;
	m_targetsDirty = true;
}

// ----------------------------------------------------------------------------------------------
// Clears
// ----------------------------------------------------------------------------------------------
HRESULT WebDevice::gpuClear(DWORD count, CONST D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	GpuState& g = *m_gpu;
	if (m_depthTarget == nullptr)
		flags &= ~(D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
	if ((flags & (D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) == 0)
		return D3D_OK;
	// Direct3D clears the viewport, or the rectangles within it.
	const LONG vx0 = m_viewport.X, vy0 = m_viewport.Y;
	const LONG vx1 = vx0 + m_viewport.Width, vy1 = vy0 + m_viewport.Height;
	const LONG width = (LONG)m_renderTarget->width(), height = (LONG)m_renderTarget->height();
	bool whole = vx0 <= 0 && vy0 <= 0 && vx1 >= width && vy1 >= height;
	if (count > 0 && rects != nullptr)
		whole = whole && count == 1 && rects[0].x1 <= 0 && rects[0].y1 <= 0 && rects[0].x2 >= width && rects[0].y2 >= height;
	if (whole)
	{
		// A new pass that loads nothing: the cheapest clear, above all for the GPUs of tiles.
		gpuEndPass();
		if (flags & D3DCLEAR_TARGET)
		{
			float c[4];
			colorOf(color, c);
			g.clearColor = true;
			g.clearColorValue = { c[0], c[1], c[2], c[3] };
		}
		if (flags & D3DCLEAR_ZBUFFER)
		{
			g.clearDepth = true;
			g.clearDepthValue = z;
		}
		if (flags & D3DCLEAR_STENCIL)
		{
			g.clearStencil = true;
			g.clearStencilValue = stencil & 0xFF;
		}
		return D3D_OK;
	}
	if (count == 0 || rects == nullptr)
	{
		const D3DRECT rect = { vx0, vy0, vx1, vy1 };
		gpuClearRect(rect, flags, color, z, stencil);
		return D3D_OK;
	}
	for (DWORD i = 0; i < count; ++i)
	{
		const D3DRECT rect = { std::max(rects[i].x1, vx0), std::max(rects[i].y1, vy0), std::min(rects[i].x2, vx1), std::min(rects[i].y2, vy1) };
		gpuClearRect(rect, flags, color, z, stencil);
	}
	return D3D_OK;
}

void WebDevice::gpuClearRect(const D3DRECT& rect, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	GpuState& g = *m_gpu;
	const LONG width = (LONG)m_renderTarget->width(), height = (LONG)m_renderTarget->height();
	const LONG x0 = std::max<LONG>(rect.x1, 0), y0 = std::max<LONG>(rect.y1, 0);
	const LONG x1 = std::min<LONG>(rect.x2, width), y1 = std::min<LONG>(rect.y2, height);
	if (x1 <= x0 || y1 <= y0)
		return;
	if (!g.uniforms.fits(CLEAR_UNIFORMS, UNIFORM_ALIGN))
		gpuSubmit();
	float block[8] = {};
	colorOf(color, block);
	block[4] = z;
	const uint32_t offset = (uint32_t)g.uniforms.append(block, sizeof(block), UNIFORM_ALIGN);
	gpuBeginPass();

	const bool colorWrite = (flags & D3DCLEAR_TARGET) != 0;
	const bool depthWrite = (flags & D3DCLEAR_ZBUFFER) != 0 && g.passDepth;
	const bool stencilWrite = (flags & D3DCLEAR_STENCIL) != 0 && g.passDepth;
	const uint32_t key = (colorWrite ? 1 : 0) | (depthWrite ? 2 : 0) | (stencilWrite ? 4 : 0) | (g.passDepth ? 8 : 0);
	WGPURenderPipeline& pipeline = g.clearPipelines[key];
	if (pipeline == nullptr)
	{
		WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
		target.format = theColorFormat;
		target.writeMask = colorWrite ? WGPUColorWriteMask_All : WGPUColorWriteMask_None;
		WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
		fragment.module = g.clearModule;
		fragment.entryPoint = text("fs");
		fragment.targetCount = 1;
		fragment.targets = &target;
		WGPUDepthStencilState depthStencil = WGPU_DEPTH_STENCIL_STATE_INIT;
		depthStencil.format = DEPTH_FORMAT;
		depthStencil.depthWriteEnabled = depthWrite ? WGPUOptionalBool_True : WGPUOptionalBool_False;
		depthStencil.depthCompare = WGPUCompareFunction_Always;
		const WGPUStencilFaceState face = { WGPUCompareFunction_Always, WGPUStencilOperation_Keep, WGPUStencilOperation_Keep,
			stencilWrite ? WGPUStencilOperation_Replace : WGPUStencilOperation_Keep };
		depthStencil.stencilFront = depthStencil.stencilBack = face;
		depthStencil.stencilReadMask = 0xFF;
		depthStencil.stencilWriteMask = stencilWrite ? 0xFF : 0;
		WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
		desc.layout = g.clearPipelineLayout;
		desc.vertex.module = g.clearModule;
		desc.vertex.entryPoint = text("vs");
		desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
		desc.depthStencil = g.passDepth ? &depthStencil : nullptr;
		desc.fragment = &fragment;
		pipeline = wgpuDeviceCreateRenderPipeline(theDevice, &desc);
	}
	wgpuRenderPassEncoderSetPipeline(g.pass, pipeline);
	wgpuRenderPassEncoderSetBindGroup(g.pass, 0, g.clearGroup, 1, &offset);
	wgpuRenderPassEncoderSetViewport(g.pass, 0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f);
	wgpuRenderPassEncoderSetScissorRect(g.pass, x0, y0, x1 - x0, y1 - y0);
	if (stencilWrite)
		wgpuRenderPassEncoderSetStencilReference(g.pass, stencil & 0xFF);
	wgpuRenderPassEncoderDraw(g.pass, 3, 1, 0, 0);
	wgpuRenderPassEncoderSetScissorRect(g.pass, 0, 0, width, height);
	// The draws after it set what they need again.
	g.pipeline = nullptr;
	g.uniformsBound = false;
	g.viewportSet = false;
	g.stencilRef = stencilWrite ? (stencil & 0xFF) : g.stencilRef;
}

// ----------------------------------------------------------------------------------------------
// Present, copies
// ----------------------------------------------------------------------------------------------
void WebDevice::gpuPresentThroughRamp(WGPUTexture canvas)
{
	GpuState& g = *m_gpu;
	if (g.gammaPipeline == nullptr)
	{
		WGPUBindGroupLayoutEntry entries[2] = { WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT };
		for (int i = 0; i < 2; ++i)
		{
			entries[i].binding = i;
			entries[i].visibility = WGPUShaderStage_Fragment;
			entries[i].texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
			entries[i].texture.viewDimension = WGPUTextureViewDimension_2D;
		}
		WGPUBindGroupLayoutDescriptor layoutDesc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
		layoutDesc.entryCount = 2;
		layoutDesc.entries = entries;
		g.gammaLayout = wgpuDeviceCreateBindGroupLayout(theDevice, &layoutDesc);
		WGPUPipelineLayoutDescriptor pipelineLayoutDesc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		pipelineLayoutDesc.bindGroupLayoutCount = 1;
		pipelineLayoutDesc.bindGroupLayouts = &g.gammaLayout;
		WGPUPipelineLayout pipelineLayout = wgpuDeviceCreatePipelineLayout(theDevice, &pipelineLayoutDesc);
		WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
		source.code = text(GAMMA_SHADER);
		WGPUShaderModuleDescriptor moduleDesc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
		moduleDesc.nextInChain = &source.chain;
		WGPUShaderModule module = wgpuDeviceCreateShaderModule(theDevice, &moduleDesc);
		WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
		target.format = theColorFormat;
		WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
		fragment.module = module;
		fragment.entryPoint = text("fs");
		fragment.targetCount = 1;
		fragment.targets = &target;
		WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
		desc.layout = pipelineLayout;
		desc.vertex.module = module;
		desc.vertex.entryPoint = text("vs");
		desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
		desc.fragment = &fragment;
		g.gammaPipeline = wgpuDeviceCreateRenderPipeline(theDevice, &desc);
		wgpuShaderModuleRelease(module);
		wgpuPipelineLayoutRelease(pipelineLayout);

		WGPUTextureDescriptor rampDesc = WGPU_TEXTURE_DESCRIPTOR_INIT;
		rampDesc.label = text("gamma ramp");
		rampDesc.size = { 256, 1, 1 };
		rampDesc.format = WGPUTextureFormat_RGBA8Unorm;
		rampDesc.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
		g.ramp = wgpuDeviceCreateTexture(theDevice, &rampDesc);
		g.rampView = wgpuTextureCreateView(g.ramp, nullptr);
	}
	if (memcmp(&g.rampWritten, &m_gammaRamp, sizeof(m_gammaRamp)) != 0)
	{
		uint8_t texels[256 * 4];
		for (int i = 0; i < 256; ++i)
		{
			texels[i * 4 + 0] = (uint8_t)(m_gammaRamp.red[i] >> 8);
			texels[i * 4 + 1] = (uint8_t)(m_gammaRamp.green[i] >> 8);
			texels[i * 4 + 2] = (uint8_t)(m_gammaRamp.blue[i] >> 8);
			texels[i * 4 + 3] = 255;
		}
		WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
		destination.texture = g.ramp;
		WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
		layout.bytesPerRow = sizeof(texels);
		layout.rowsPerImage = 1;
		const WGPUExtent3D size = { 256, 1, 1 };
		wgpuQueueWriteTexture(theQueue, &destination, texels, sizeof(texels), &layout, &size);
		g.rampWritten = m_gammaRamp;
	}
	WGPUTextureView picture = m_backBuffer->gpuView();
	if (g.gammaGroup == nullptr || g.gammaPicture != picture)
	{
		if (g.gammaGroup != nullptr)
			wgpuBindGroupRelease(g.gammaGroup);
		WGPUBindGroupEntry entries[2] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
		entries[0].binding = 0;
		entries[0].textureView = picture;
		entries[1].binding = 1;
		entries[1].textureView = g.rampView;
		WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		desc.layout = g.gammaLayout;
		desc.entryCount = 2;
		desc.entries = entries;
		g.gammaGroup = wgpuDeviceCreateBindGroup(theDevice, &desc);
		g.gammaPicture = picture;
	}

	if (g.encoder == nullptr)
		g.encoder = wgpuDeviceCreateCommandEncoder(theDevice, nullptr);
	WGPUTextureView view = wgpuTextureCreateView(canvas, nullptr);
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = view;
	attachment.loadOp = WGPULoadOp_Clear;
	attachment.storeOp = WGPUStoreOp_Store;
	attachment.clearValue = { 0, 0, 0, 1 };
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(g.encoder, &desc);
	wgpuRenderPassEncoderSetPipeline(pass, g.gammaPipeline);
	wgpuRenderPassEncoderSetBindGroup(pass, 0, g.gammaGroup, 0, nullptr);
	wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
	wgpuTextureViewRelease(view);
}

HRESULT WebDevice::gpuPresent()
{
	const double started = emscripten_get_now();
	GpuState& g = *m_gpu;
	// The clear of a frame that draws nothing.
	if ((g.clearColor || g.clearDepth || g.clearStencil) && m_renderTarget != nullptr)
		gpuBeginPass();
	gpuEndPass();
	WGPUSurfaceTexture canvas = WGPU_SURFACE_TEXTURE_INIT;
	// No surface in a headless run of the macOS app: the frame stays in the back buffer.
	if (theSurface != nullptr)
		wgpuSurfaceGetCurrentTexture(theSurface, &canvas);
	if (canvas.texture != nullptr && (canvas.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal
		|| canvas.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal))
	{
		if (isIdentity(m_gammaRamp))
		{
			if (g.encoder == nullptr)
				g.encoder = wgpuDeviceCreateCommandEncoder(theDevice, nullptr);
			WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
			source.texture = m_backBuffer->gpuTexture();
			WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
			destination.texture = canvas.texture;
			const WGPUExtent3D size = { std::min(m_backBuffer->width(), wgpuTextureGetWidth(canvas.texture)),
				std::min(m_backBuffer->height(), wgpuTextureGetHeight(canvas.texture)), 1 };
			wgpuCommandEncoderCopyTextureToTexture(g.encoder, &source, &destination, &size);
		}
		else
			gpuPresentThroughRamp(canvas.texture);
	}
	// The picture for the page, when it asked for one and none is being read.
	GpuSnapshot& shot = theSnapshot;
	const bool snapshot = !shot.reading && WebTakeSnapshotRequest();
	if (snapshot)
	{
		if (g.encoder == nullptr)
			g.encoder = wgpuDeviceCreateCommandEncoder(theDevice, nullptr);
		shot.width = m_backBuffer->width();
		shot.height = m_backBuffer->height();
		shot.rowBytes = (uint32_t)align((size_t)shot.width * 4, 256);
		shot.bgra = theColorFormat == WGPUTextureFormat_BGRA8Unorm;
		WGPUBufferDescriptor bufferDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
		bufferDesc.size = (uint64_t)shot.rowBytes * shot.height;
		bufferDesc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
		shot.buffer = wgpuDeviceCreateBuffer(theDevice, &bufferDesc);
		WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
		from.texture = m_backBuffer->gpuTexture();
		WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
		to.buffer = shot.buffer;
		to.layout.bytesPerRow = shot.rowBytes;
		to.layout.rowsPerImage = shot.height;
		const WGPUExtent3D size = { shot.width, shot.height, 1 };
		wgpuCommandEncoderCopyTextureToBuffer(g.encoder, &from, &to, &size);
	}
	GpuProfile& p = theProfile;
	const bool profiled = p.recording && g.profiledDraw > 0 && g.encoder != nullptr;
	if (profiled)
	{
		wgpuCommandEncoderResolveQuerySet(g.encoder, p.queries, 0, g.profiledDraw * 2, p.resolved, 0);
		wgpuCommandEncoderCopyBufferToBuffer(g.encoder, p.resolved, 0, p.readback, 0, (uint64_t)g.profiledDraw * 16);
	}
	GpuTimer& t = theTimer;
	const int timed = !p.recording && t.queries != nullptr && t.frame >= 0 && t.pass > 0 && g.encoder != nullptr ? t.frame : -1;
	if (timed >= 0)
	{
		const uint32_t first = (uint32_t)timed * GPU_PASSES * 2;
		wgpuCommandEncoderResolveQuerySet(g.encoder, t.queries, first, t.pass * 2, t.resolved, (uint64_t)first * 8);
		wgpuCommandEncoderCopyBufferToBuffer(g.encoder, t.resolved, (uint64_t)first * 8, t.readback[timed], 0, t.pass * 16);
		t.passes[timed] = t.pass;
	}
	gpuSubmit();
#if defined(RTS_NATIVE_WEBGPU) || RTS_MACOS
	// The Windows engine (native/NativeDevice.cpp): the browser presents the canvas by itself, a window is presented.
	// Only that build and the macOS app's (macos/platform/MacDevice.mm): another one of this device without Emscripten
	// (the Android app) has no such layer.
	{
		const bool drawn = canvas.texture != nullptr && (canvas.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal
			|| canvas.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal);
		WebGpuNativePresent(drawn);
		if (!drawn)
			WebGpuNativeSurfaceLost();
	}
#endif
	if (canvas.texture != nullptr)
		wgpuTextureRelease(canvas.texture);
	if (timed >= 0)
	{
		t.busy[timed] = true;
		WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
		callback.mode = WGPUCallbackMode_AllowSpontaneous;
		callback.callback = onGpuTimes;
		callback.userdata1 = (void*)(intptr_t)timed;
		wgpuBufferMapAsync(t.readback[timed], WGPUMapMode_Read, 0, t.pass * 16, callback);
	}
	if (snapshot)
	{
		shot.reading = true;
		WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
		callback.mode = WGPUCallbackMode_AllowSpontaneous;
		callback.callback = onSnapshot;
		wgpuBufferMapAsync(shot.buffer, WGPUMapMode_Read, 0, (uint64_t)shot.rowBytes * shot.height, callback);
	}
	if (profiled)
	{
		p.reading = true;
		WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
		callback.mode = WGPUCallbackMode_AllowSpontaneous;
		callback.callback = onProfileTimes;
		wgpuBufferMapAsync(p.readback, WGPUMapMode_Read, 0, (uint64_t)g.profiledDraw * 16, callback);
	}
	else if (p.recording)
		p.draws.clear();
	p.recording = false;
	g.profiledDraw = 0;
	// The frame after a request is profiled, when the GPU has timestamps and no profile is being read.
	if (WebTakeProfileRequest())
	{
		if (t.queries == nullptr)
			printf("WebD3D8 profile: this GPU has no timestamps\n");
		else if (!p.reading)
		{
			if (p.queries == nullptr)
			{
				WGPUQuerySetDescriptor queriesDesc = WGPU_QUERY_SET_DESCRIPTOR_INIT;
				queriesDesc.type = WGPUQueryType_Timestamp;
				queriesDesc.count = PROFILE_DRAWS * 2;
				p.queries = wgpuDeviceCreateQuerySet(theDevice, &queriesDesc);
				WGPUBufferDescriptor bufferDesc = WGPU_BUFFER_DESCRIPTOR_INIT;
				bufferDesc.size = PROFILE_DRAWS * 16;
				bufferDesc.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
				p.resolved = wgpuDeviceCreateBuffer(theDevice, &bufferDesc);
				bufferDesc.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
				p.readback = wgpuDeviceCreateBuffer(theDevice, &bufferDesc);
			}
			p.recording = true;
		}
	}
	// The next frame on a set of queries that is free.
	if (t.queries != nullptr)
	{
		t.frame = -1;
		t.pass = 0;
		for (int i = 0; i < GPU_FRAMES; ++i)
		{
			if (!t.busy[i])
			{
				t.frame = i;
				break;
			}
		}
	}
	theDeviceStats.presentMs += emscripten_get_now() - started;
	return D3D_OK;
}

bool WebDevice::gpuCopyRect(WebSurface* source, const RECT& rect, WebSurface* dest, const POINT& at)
{
	GpuState& g = *m_gpu;
	WGPUTexture from = source->gpuTexture();
	WGPUTexture to = dest->gpuTexture();
	if (from == nullptr || to == nullptr)
		return false;
	const LONG width = std::min<LONG>(rect.right - rect.left, (LONG)dest->width() - at.x);
	const LONG height = std::min<LONG>(rect.bottom - rect.top, (LONG)dest->height() - at.y);
	if (width <= 0 || height <= 0 || rect.left < 0 || rect.top < 0 || at.x < 0 || at.y < 0
		|| rect.left + width > (LONG)source->width() || rect.top + height > (LONG)source->height())
		return true;
	// Copies are commands outside of passes; a clear waiting for its pass comes first.
	if (g.clearColor || g.clearDepth || g.clearStencil)
		gpuBeginPass();
	gpuEndPass();
	if (g.encoder == nullptr)
		g.encoder = wgpuDeviceCreateCommandEncoder(theDevice, nullptr);
	WGPUTexelCopyTextureInfo from_ = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	from_.texture = from;
	from_.mipLevel = source->level();
	from_.origin = { (uint32_t)rect.left, (uint32_t)rect.top, 0 };
	WGPUTexelCopyTextureInfo to_ = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	to_.texture = to;
	to_.mipLevel = dest->level();
	to_.origin = { (uint32_t)at.x, (uint32_t)at.y, 0 };
	const WGPUExtent3D size = { (uint32_t)width, (uint32_t)height, 1 };
	wgpuCommandEncoderCopyTextureToTexture(g.encoder, &from_, &to_, &size);
	if (dest->texture() != nullptr)
		dest->texture()->gpuBatch = theBatch;
	return true;
}

// ----------------------------------------------------------------------------------------------
// Draws
// ----------------------------------------------------------------------------------------------
struct WebDevice::GpuGeometry
{
	WGPUPrimitiveTopology topology = WGPUPrimitiveTopology_TriangleList;
	// The vertices: a buffer of the engine, or bytes that go into the stream of the frame.
	WebBuffer* vertexBuffer = nullptr;
	const uint8_t* vertexData = nullptr;
	size_t vertexBytes = 0;
	// The indices the same way, when it draws with indices.
	bool indexed = false;
	bool wide = false;
	WebBuffer* indexBuffer = nullptr;
	const uint8_t* indexData = nullptr;
	size_t indexBytes = 0;
	// The vertices or indices drawn, from where, and the primitives of Direct3D they make.
	uint32_t count = 0;
	UINT primitives = 0;
	uint32_t firstVertex = 0;
	uint32_t firstIndex = 0;
	int32_t baseVertex = 0;
	// The bytes of the buffers of the engine that the draw reads, all of them unless the draw says.
	size_t vertexUsedStart = 0, vertexUsedEnd = SIZE_MAX;
	size_t indexUsedStart = 0, indexUsedEnd = SIZE_MAX;
	// The vertices are the bytes of the last lock of this dynamic buffer, which the stream gets once for all the draws
	// that read them (WebBuffer::gpuWantsSegment): vertexData and vertexBytes are the lock's, and baseVertex counts
	// from the vertex 0 of the buffer.
	WebBuffer* segment = nullptr;
	// The modern renderer: the instances of an instanced draw, and their DX8Modern::Kind.
	const void* instances = nullptr;
	uint32_t instanceCount = 0;
	unsigned instanceKind = 0;
};

bool WebDevice::gpuDraw(const WebVertexLayout& layout, UINT stride, const GpuGeometry& geometry)
{
	using namespace WebFF;
	GpuState& g = *m_gpu;
	if (layout.positionSize == 0 || geometry.count == 0)
		return false;
	if (stride == 0 || stride % 4 != 0 || stride > 2048)
	{
		static bool told = false;
		if (!told)
			printf("WebGPU: a draw with vertices of %u bytes, which WebGPU cannot read, is left out\n", stride);
		told = true;
		return false;
	}
	const DWORD* rs = m_renderStates;
	const Key key = shaderKey(layout);

	// What goes to the queue at once comes first: it may have to submit the commands so far.
	WGPUTextureView views[MAX_STAGES] = {};
	WebTexture* textures[MAX_STAGES] = {};
	WebTexture* colorTexture = m_renderTarget->texture();
	for (int i = 0; i < key.stageCount && !key.sprites; ++i)
	{
		if (!key.stages[i].textured)
			continue;
		WebTexture* texture = static_cast<WebTexture*>(m_textures[i]);
		if (texture == colorTexture)
			continue; // what is drawn into cannot be read in the same pass
		views[i] = texture->gpuView();
		textures[i] = texture;
	}
	// TheSuperHackers @feature tedovichka 16/11/2026 A draw of sprites (DX8Modern::Device::Draw_Indexed_Sprites): the
	// textures of its slots, in place of the texture of stage 0.
	WGPUTextureView spriteViews[SPRITE_TEXTURES] = {};
	WebTexture* spriteTextures[SPRITE_TEXTURES] = {};
	for (int i = 0; key.sprites && i < m_spriteDraw; ++i)
	{
		WebTexture* texture = static_cast<WebTexture*>(m_spriteTextures[i]);
		if (texture == nullptr || texture == colorTexture)
			continue;
		spriteViews[i] = texture->gpuView();
		spriteTextures[i] = texture;
	}
	WGPUBuffer vertexBuffer = geometry.vertexBuffer != nullptr ? geometry.vertexBuffer->gpuUpload() : nullptr;
	WGPUBuffer indexBuffer = geometry.indexBuffer != nullptr ? geometry.indexBuffer->gpuUpload() : nullptr;

	// Room in the stream and the ring for this draw, after a submit if they are full; bigger from then on.
	// The lock of a segment that the stream has already adds nothing; after a submit it goes in again (below).
	const bool segmentReady = geometry.segment != nullptr && geometry.segment->gpuSegmentValid();
	const size_t streamBytes = align(segmentReady ? 0 : geometry.vertexBytes, 4) + align(geometry.indexBytes, 4) + 8 + stride;
	const size_t uniformBytes = sizeof(GpuDraw) + sizeof(GpuLighting) + 2 * UNIFORM_ALIGN;
	const bool streamFull = !g.stream.fits(streamBytes, 4);
	const bool uniformsFull = !g.uniforms.fits(uniformBytes, UNIFORM_ALIGN);
	const bool drawsFull = !g.draws.fits(sizeof(GpuPerDraw), 16);
	const size_t instanceBytes = (size_t)geometry.instanceCount * sizeof(DX8Modern::Instance);
	const bool instancesFull = instanceBytes > 0 && !g.instances.fits(instanceBytes, sizeof(DX8Modern::Instance));
	if (streamFull || uniformsFull || drawsFull || instancesFull)
	{
		// A frame that fills them goes in more submits, each with a pass more: they grow for the next ones.
		gpuSubmit();
		if (streamFull && g.stream.capacity() < (256u << 20))
			g.stream.create(align(std::max(g.stream.capacity() * 2, streamBytes * 2), 4));
		if (uniformsFull && g.uniforms.capacity() < (256u << 20))
			g.uniforms.create(g.uniforms.capacity() * 2);
		if (drawsFull && g.draws.capacity() < (64u << 20))
			g.draws.create(g.draws.capacity() * 2);
		if (instancesFull && g.instances.capacity() < (64u << 20))
			g.instances.create(align(std::max(g.instances.capacity() * 2, instanceBytes * 2), 64));
		if (uniformsFull || drawsFull || instancesFull)
			g.makeUniformGroups();
		// The submit took the segment with it: its lock goes into the new stream, which may be too small for it.
		if (segmentReady)
		{
			const size_t again = align(geometry.vertexBytes, 4) + align(geometry.indexBytes, 4) + 8 + stride;
			if (!g.stream.fits(again, 4) && g.stream.capacity() < (256u << 20))
				g.stream.create(align(std::max(g.stream.capacity() * 2, again * 2), 4));
		}
	}

	// The data of a draw go into the stream, which stays bound from its start: the draw finds its vertices by its base
	// vertex (or first vertex) and its indices by its first index, so that the draws of a frame set no buffers of their
	// own, two calls into JavaScript a draw with numbers of 64 bits to convert.
	uint32_t firstIndex = geometry.firstIndex, firstVertex = geometry.firstVertex;
	int32_t baseVertex = geometry.baseVertex;
	if (vertexBuffer == nullptr && geometry.segment != nullptr)
	{
		// The lock of a dynamic buffer, in the stream once: the draw counts its vertices from where the buffer's
		// vertex 0 would be there.
		vertexBuffer = g.stream.buffer;
		if (!geometry.segment->gpuSegmentValid())
		{
			const size_t at = g.stream.append(geometry.vertexData, geometry.vertexBytes, stride);
			geometry.segment->gpuSegmentSet((int32_t)(at / stride) - (int32_t)(geometry.segment->lockStart() / stride));
			theDeviceStats.streamLockBytes += (double)geometry.vertexBytes;
		}
		++theDeviceStats.streamLockDraws;
		baseVertex += geometry.segment->gpuSegmentBase();
	}
	else if (vertexBuffer == nullptr)
	{
		vertexBuffer = g.stream.buffer;
		const uint32_t at = (uint32_t)(g.stream.append(geometry.vertexData, geometry.vertexBytes, stride) / stride);
		baseVertex += (int32_t)at;
		firstVertex += at;
	}
	if (geometry.indexed && indexBuffer == nullptr)
	{
		indexBuffer = g.stream.buffer;
		firstIndex += (uint32_t)(g.stream.append(geometry.indexData, geometry.indexBytes, 4) / (geometry.wide ? 4 : 2));
	}
	const uint64_t vertexOffset = 0, indexOffset = 0;

	// The uniforms of the draw, written again when a state they hold changed.
	const uint32_t drawGeneration[4] = { m_generation[GROUP_TRANSFORM], m_generation[GROUP_PROJECTION], m_generation[GROUP_VIEWPORT],
		m_generation[GROUP_PIXEL] };
	if (g.drawBlock == ~0u || memcmp(drawGeneration, g.drawGeneration, sizeof(drawGeneration)) != 0)
	{
		GpuDraw block;
		memcpy(block.projection, &m_projection._11, 64);
		for (int i = 0; i < 4; ++i)
			memcpy(block.texMatrix[i], &m_textureMatrices[i]._11, 64);
		const float width = (float)std::max<DWORD>(1, m_viewport.Width);
		const float height = (float)std::max<DWORD>(1, m_viewport.Height);
		const float viewport[4] = { (float)m_viewport.X, (float)m_viewport.Y, width, height };
		memcpy(block.viewport, viewport, 16);
		// Half a pixel right and down, where Direct3D has the centers of the pixels.
		const float pixelOffset[4] = { 1.0f / width, -1.0f / height, 0.0f, 0.0f };
		memcpy(block.pixelOffset, pixelOffset, 16);
		colorOf(rs[D3DRS_TEXTUREFACTOR], block.textureFactor);
		colorOf(rs[D3DRS_FOGCOLOR], block.fogColor);
		const float alphaRef[4] = { (float)(rs[D3DRS_ALPHAREF] & 0xFF), 0.0f, 0.0f, 0.0f };
		memcpy(block.alphaRef, alphaRef, 16);
		// A state set again with the same values, as the transform of the meshes of one object, keeps its block.
		if (g.drawBlock == ~0u || memcmp(g.uniforms.data.data() + g.drawBlock, &block, sizeof(block)) != 0)
			g.drawBlock = (uint32_t)g.uniforms.append(&block, sizeof(block), UNIFORM_ALIGN);
		memcpy(g.drawGeneration, drawGeneration, sizeof(drawGeneration));
	}
	const uint32_t lightingGeneration[2] = { m_generation[GROUP_LIGHTS], m_generation[GROUP_FOG] };
	if (g.lightingBlock == ~0u || memcmp(lightingGeneration, g.lightingGeneration, sizeof(lightingGeneration)) != 0)
	{
		GpuLighting block;
		memset(&block, 0, sizeof(block));
		const D3DMATRIX& v = m_view;
		for (int i = 0; i < MAX_LIGHTS; ++i)
		{
			const D3DLIGHT8& light = m_lights[i];
			memcpy(&block.lightDiffuse[i * 4], &light.Diffuse.r, 16);
			memcpy(&block.lightSpecular[i * 4], &light.Specular.r, 16);
			memcpy(&block.lightAmbient[i * 4], &light.Ambient.r, 16);
			// Into the space of the camera, as Direct3D lights the vertices there.
			const D3DVECTOR& p = light.Position;
			block.lightPosition[i * 4 + 0] = p.x * v._11 + p.y * v._21 + p.z * v._31 + v._41;
			block.lightPosition[i * 4 + 1] = p.x * v._12 + p.y * v._22 + p.z * v._32 + v._42;
			block.lightPosition[i * 4 + 2] = p.x * v._13 + p.y * v._23 + p.z * v._33 + v._43;
			block.lightPosition[i * 4 + 3] = 1.0f;
			const D3DVECTOR& d = light.Direction;
			float dx = d.x * v._11 + d.y * v._21 + d.z * v._31;
			float dy = d.x * v._12 + d.y * v._22 + d.z * v._32;
			float dz = d.x * v._13 + d.y * v._23 + d.z * v._33;
			const float length = std::sqrt(dx * dx + dy * dy + dz * dz);
			if (length > 0.0f)
			{
				dx /= length;
				dy /= length;
				dz /= length;
			}
			block.lightDirection[i * 4 + 0] = dx;
			block.lightDirection[i * 4 + 1] = dy;
			block.lightDirection[i * 4 + 2] = dz;
			block.lightAttenuation[i * 4 + 0] = light.Range > 0.0f ? light.Range : 1e30f;
			block.lightAttenuation[i * 4 + 1] = light.Attenuation0;
			block.lightAttenuation[i * 4 + 2] = light.Attenuation1;
			block.lightAttenuation[i * 4 + 3] = light.Attenuation2;
			block.lightSpot[i * 4 + 0] = std::cos(light.Theta * 0.5f);
			block.lightSpot[i * 4 + 1] = std::cos(light.Phi * 0.5f);
			block.lightSpot[i * 4 + 2] = light.Falloff;
		}
		const float start = asFloat(rs[D3DRS_FOGSTART]);
		const float end = asFloat(rs[D3DRS_FOGEND]);
		const float range = end - start;
		const float fog[4] = { start, end, asFloat(rs[D3DRS_FOGDENSITY]), range != 0.0f ? 1.0f / range : 0.0f };
		memcpy(block.fogParams, fog, 16);
		// The lights are set for each object, mostly the same ones: those keep the block.
		if (g.lightingBlock == ~0u || memcmp(g.uniforms.data.data() + g.lightingBlock, &block, sizeof(block)) != 0)
			g.lightingBlock = (uint32_t)g.uniforms.append(&block, sizeof(block), UNIFORM_ALIGN);
		memcpy(g.lightingGeneration, lightingGeneration, sizeof(lightingGeneration));
	}

	// An instanced draw: the record of the draw has the view matrix and the material, and each instance a record of the
	// instances' storage, which names it. The draw finds its instances from its first instance on.
	uint32_t firstInstance = 0;
	if (geometry.instanceCount > 0)
	{
		GpuPerDraw record;
		memset(&record, 0, sizeof(record));
		memcpy(record.worldView, &m_view._11, 64);
		memcpy(record.matDiffuse, &m_material.Diffuse.r, 16);
		memcpy(record.matAmbient, &m_material.Ambient.r, 16);
		memcpy(record.matSpecular, &m_material.Specular.r, 16);
		memcpy(record.matEmissive, &m_material.Emissive.r, 16);
		record.matPower[0] = m_material.Power;
		if (g.batchRecord == ~0u || memcmp(&record, &g.lastBatch, sizeof(record)) != 0)
		{
			g.batchRecord = (uint32_t)(g.draws.append(&record, sizeof(record), 16) / sizeof(GpuPerDraw));
			g.lastBatch = record;
		}
		const float* records = instanceRecords(geometry.instances, geometry.instanceCount, geometry.instanceKind, false, g.batchRecord);
		firstInstance = (uint32_t)(g.instances.append(records, instanceBytes, sizeof(DX8Modern::Instance)) / sizeof(DX8Modern::Instance));
		if (geometry.instanceKind == DX8Modern::KIND_RIGID || geometry.instanceKind == DX8Modern::KIND_SKINNED)
			g.lightSetsDrawn = g.lightSetCount;
		if (geometry.instanceKind == DX8Modern::KIND_SKINNED)
			g.bonesDrawn = g.boneCount;
	}

	// The record of the draw: what each object changes, in the storage of the frame at the index of its first instance.
	const uint32_t recordGeneration[3] = { m_generation[GROUP_TRANSFORM], m_generation[GROUP_MATERIAL], m_generation[GROUP_AMBIENT] };
	if (geometry.instanceCount == 0 && (g.drawRecord == ~0u || memcmp(recordGeneration, g.recordGeneration, sizeof(recordGeneration)) != 0))
	{
		memcpy(g.recordGeneration, recordGeneration, sizeof(recordGeneration));
		updateWorldView();
		GpuPerDraw record;
		memset(&record, 0, sizeof(record));
		memcpy(record.worldView, &m_worldView._11, 64);
		colorOf(rs[D3DRS_AMBIENT], record.ambient);
		memcpy(record.matDiffuse, &m_material.Diffuse.r, 16);
		memcpy(record.matAmbient, &m_material.Ambient.r, 16);
		memcpy(record.matSpecular, &m_material.Specular.r, 16);
		memcpy(record.matEmissive, &m_material.Emissive.r, 16);
		record.matPower[0] = m_material.Power;
		if (g.drawRecord == ~0u || memcmp(&record, &g.lastRecord, sizeof(record)) != 0)
		{
			// Records only in this ring, each 160 bytes from its start: an offset of a multiple of 160 is the index.
			g.drawRecord = (uint32_t)(g.draws.append(&record, sizeof(record), 16) / sizeof(GpuPerDraw));
			g.lastRecord = record;
		}
	}

	const bool profiled = theProfile.recording && g.profiledDraw < PROFILE_DRAWS;
	if (profiled)
		gpuEndPass();
	gpuBeginPass();

	// The pipeline of the shader and of the states that WebGPU bakes.
	PipelineKey pk;
	pk.clear();
	pk.shader = key;
	pk.fvf = m_fvf;
	pk.stride = (uint16_t)stride;
	pk.topology = (uint8_t)geometry.topology;
	const bool strip = geometry.topology == WGPUPrimitiveTopology_TriangleStrip || geometry.topology == WGPUPrimitiveTopology_LineStrip;
	pk.stripFormat = (uint8_t)(strip && geometry.indexed ? (geometry.wide ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16) : WGPUIndexFormat_Undefined);
	pk.blend = rs[D3DRS_ALPHABLENDENABLE] ? 1 : 0;
	if (pk.blend)
	{
		pk.blendSrc = (uint8_t)rs[D3DRS_SRCBLEND];
		pk.blendDst = (uint8_t)rs[D3DRS_DESTBLEND];
		pk.blendOp = (uint8_t)rs[D3DRS_BLENDOP];
	}
	if (key.sprites)
	{
		// A draw of sprites blends its own way, whatever the states say: the color, which its shader gives with the
		// alpha multiplied in or without alpha, plus what is there times one minus the alpha.
		pk.blend = 1;
		pk.blendSrc = (uint8_t)D3DBLEND_ONE;
		pk.blendDst = (uint8_t)D3DBLEND_INVSRCALPHA;
		pk.blendOp = (uint8_t)D3DBLENDOP_ADD;
	}
	pk.colorMask = (uint8_t)(rs[D3DRS_COLORWRITEENABLE] & 0xF);
	pk.depth = g.passDepth ? 1 : 0;
	if (pk.depth)
	{
		pk.depthTest = rs[D3DRS_ZENABLE] != D3DZB_FALSE ? 1 : 0;
		if (pk.depthTest)
		{
			pk.depthWrite = rs[D3DRS_ZWRITEENABLE] ? 1 : 0;
			pk.depthFunc = (uint8_t)rs[D3DRS_ZFUNC];
		}
		pk.stencil = rs[D3DRS_STENCILENABLE] ? 1 : 0;
		if (pk.stencil)
		{
			pk.stencilFunc = (uint8_t)rs[D3DRS_STENCILFUNC];
			pk.stencilFail = (uint8_t)rs[D3DRS_STENCILFAIL];
			pk.stencilZFail = (uint8_t)rs[D3DRS_STENCILZFAIL];
			pk.stencilPass = (uint8_t)rs[D3DRS_STENCILPASS];
			pk.stencilReadMask = (uint8_t)rs[D3DRS_STENCILMASK];
			pk.stencilWriteMask = (uint8_t)rs[D3DRS_STENCILWRITEMASK];
		}
	}
	pk.cull = (uint8_t)rs[D3DRS_CULLMODE];
	const bool triangles = geometry.topology == WGPUPrimitiveTopology_TriangleList || geometry.topology == WGPUPrimitiveTopology_TriangleStrip;
	pk.bias = triangles ? (uint8_t)std::min<DWORD>(rs[D3DRS_ZBIAS], 16) : 0;

	const bool samePipeline = g.lastPipeline != nullptr && pk == g.lastPipelineKey;
	WGPURenderPipeline& pipeline = samePipeline ? g.lastPipeline : g.pipelines[pk];
	if (pipeline == nullptr)
	{
		WebFrameTimer timer(theFrameCosts.programs);
		WGPUShaderModule& module = g.modules[key];
		if (module == nullptr)
		{
			// What does not compile, the browser reports as an error of the device, which the page logs.
			noteBlackStage(key);
			const std::string code = wgslShader(key);
			WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
			source.code = { code.data(), code.size() };
			WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
			desc.nextInChain = &source.chain;
			module = wgpuDeviceCreateShaderModule(theDevice, &desc);
			if (g.modules.size() % 50 == 0)
				printf("WebGPU: %d shaders of the fixed function\n", (int)g.modules.size());
		}

		WGPUVertexAttribute attributes[4 + 8 + 1];
		size_t attributeCount = 0;
		auto attribute = [&](WGPUVertexFormat format, int offset, int location) {
			WGPUVertexAttribute a = WGPU_VERTEX_ATTRIBUTE_INIT;
			a.format = format;
			a.offset = (uint64_t)offset;
			a.shaderLocation = (uint32_t)location;
			attributes[attributeCount++] = a;
		};
		attribute(layout.rhw ? WGPUVertexFormat_Float32x4 : WGPUVertexFormat_Float32x3, 0, ATTR_POSITION);
		if (layout.normalOffset >= 0)
			attribute(WGPUVertexFormat_Float32x3, layout.normalOffset, ATTR_NORMAL);
		if (layout.diffuseOffset >= 0)
			attribute(WGPUVertexFormat_Unorm8x4, layout.diffuseOffset, ATTR_DIFFUSE);
		if (layout.specularOffset >= 0)
			attribute(WGPUVertexFormat_Unorm8x4, layout.specularOffset, ATTR_SPECULAR);
		// The blend bytes of a skin's vertex, the index of its bone, where an eighth set of texture coordinates would be.
		if (layout.blendOffset >= 0 && layout.texcoordCount < 8)
			attribute(WGPUVertexFormat_Uint8x4, layout.blendOffset, ATTR_BLEND);
		static const WGPUVertexFormat TEXCOORDS[5] = { WGPUVertexFormat_Float32, WGPUVertexFormat_Float32,
			WGPUVertexFormat_Float32x2, WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x4 };
		for (int i = 0; i < layout.texcoordCount; ++i)
			attribute(TEXCOORDS[std::min(layout.texcoordSize[i], 4)], layout.texcoordOffset[i], ATTR_TEXCOORD0 + i);
		WGPUVertexBufferLayout buffer = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
		buffer.stepMode = WGPUVertexStepMode_Vertex;
		buffer.arrayStride = stride;
		buffer.attributeCount = attributeCount;
		buffer.attributes = attributes;

		WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
		if (pk.blend)
		{
			WGPUBlendFactor src = blendFactor(pk.blendSrc);
			WGPUBlendFactor dst = blendFactor(pk.blendDst);
			if (pk.blendSrc == D3DBLEND_BOTHSRCALPHA)
			{
				src = WGPUBlendFactor_SrcAlpha;
				dst = WGPUBlendFactor_OneMinusSrcAlpha;
			}
			else if (pk.blendSrc == D3DBLEND_BOTHINVSRCALPHA)
			{
				src = WGPUBlendFactor_OneMinusSrcAlpha;
				dst = WGPUBlendFactor_SrcAlpha;
			}
			WGPUBlendOperation op = WGPUBlendOperation_Add;
			switch (pk.blendOp)
			{
			case D3DBLENDOP_SUBTRACT: op = WGPUBlendOperation_Subtract; break;
			case D3DBLENDOP_REVSUBTRACT: op = WGPUBlendOperation_ReverseSubtract; break;
			case D3DBLENDOP_MIN: op = WGPUBlendOperation_Min; break;
			case D3DBLENDOP_MAX: op = WGPUBlendOperation_Max; break;
			default: break;
			}
			// WebGPU takes no factors for the minimum and the maximum, as Direct3D ignores them.
			if (op == WGPUBlendOperation_Min || op == WGPUBlendOperation_Max)
				src = dst = WGPUBlendFactor_One;
			blend.color = { op, src, dst };
			blend.alpha = { op, src, dst };
		}
		WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
		target.format = theColorFormat;
		target.blend = pk.blend ? &blend : nullptr;
		target.writeMask = pk.colorMask;
		WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
		fragment.module = module;
		fragment.entryPoint = text("fs");
		fragment.targetCount = 1;
		fragment.targets = &target;

		WGPUDepthStencilState depthStencil = WGPU_DEPTH_STENCIL_STATE_INIT;
		depthStencil.format = DEPTH_FORMAT;
		depthStencil.depthWriteEnabled = pk.depthWrite ? WGPUOptionalBool_True : WGPUOptionalBool_False;
		depthStencil.depthCompare = pk.depthTest ? compareFunc(pk.depthFunc) : WGPUCompareFunction_Always;
		WGPUStencilFaceState face = { WGPUCompareFunction_Always, WGPUStencilOperation_Keep, WGPUStencilOperation_Keep, WGPUStencilOperation_Keep };
		if (pk.stencil)
			face = { compareFunc(pk.stencilFunc), stencilOp(pk.stencilFail), stencilOp(pk.stencilZFail), stencilOp(pk.stencilPass) };
		depthStencil.stencilFront = depthStencil.stencilBack = face;
		depthStencil.stencilReadMask = pk.stencil ? pk.stencilReadMask : 0xFF;
		depthStencil.stencilWriteMask = pk.stencil ? pk.stencilWriteMask : 0;
		// ZBIAS of Direct3D 8: 0..16, the higher the nearer.
		depthStencil.depthBias = -4 * (int32_t)pk.bias;
		depthStencil.depthBiasSlopeScale = -0.5f * pk.bias;

		WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
		desc.layout = key.sprites ? g.spritePipelineLayout : g.pipelineLayout;
		desc.vertex.module = module;
		desc.vertex.entryPoint = text("vs");
		desc.vertex.bufferCount = 1;
		desc.vertex.buffers = &buffer;
		desc.primitive.topology = geometry.topology;
		desc.primitive.stripIndexFormat = (WGPUIndexFormat)pk.stripFormat;
		desc.primitive.frontFace = WGPUFrontFace_CW;
		desc.primitive.cullMode = pk.cull == D3DCULL_CW ? WGPUCullMode_Front : pk.cull == D3DCULL_CCW ? WGPUCullMode_Back : WGPUCullMode_None;
		desc.depthStencil = pk.depth ? &depthStencil : nullptr;
		desc.fragment = &fragment;
		pipeline = wgpuDeviceCreateRenderPipeline(theDevice, &desc);
		if (g.pipelines.size() % 100 == 0)
			printf("WebGPU: %d pipelines\n", (int)g.pipelines.size());
	}
	if (!samePipeline)
	{
		g.lastPipelineKey = pk;
		g.lastPipeline = pipeline;
	}
	if (pipeline != g.pipeline)
	{
		wgpuRenderPassEncoderSetPipeline(g.pass, pipeline);
		g.pipeline = pipeline;
	}

	if (!g.uniformsBound || g.boundDraw != g.drawBlock || g.boundLighting != g.lightingBlock)
	{
		const uint32_t offsets[2] = { g.drawBlock, g.lightingBlock };
		wgpuRenderPassEncoderSetBindGroup(g.pass, 0, g.uniformGroup, 2, offsets);
		g.uniformsBound = true;
		g.boundDraw = g.drawBlock;
		g.boundLighting = g.lightingBlock;
	}

	// The textures of the stages, with the keys of the samplers of their states.
	TextureSet set;
	memset(&set, 0, sizeof(set));
	for (int i = 0; i < MAX_STAGES; ++i)
	{
		if (textures[i] == nullptr)
			continue;
		const DWORD* tss = m_stageStates[i];
		const bool mips = textures[i]->levelCount() > 1 && tss[D3DTSS_MIPFILTER] != D3DTEXF_NONE;
		const bool anisotropic = tss[D3DTSS_MINFILTER] == D3DTEXF_ANISOTROPIC || tss[D3DTSS_MAGFILTER] == D3DTEXF_ANISOTROPIC;
		if (i == 0)
		{
			++theDeviceStats.stageFilters[tss[D3DTSS_MINFILTER] & 3];
			if (anisotropic)
				theDeviceStats.anisotropy = std::max<int>(theDeviceStats.anisotropy, (int)std::max<DWORD>(1, std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16)));
		}
		set.textures[i] = textures[i]->gpuId();
		set.samplers[i] = 1 | ((tss[D3DTSS_ADDRESSU] & 7) << 1) | ((tss[D3DTSS_ADDRESSV] & 7) << 4) | ((tss[D3DTSS_MAGFILTER] & 3) << 7)
			| ((tss[D3DTSS_MINFILTER] & 3) << 9) | ((mips ? (tss[D3DTSS_MIPFILTER] & 3) : 0) << 11)
			| ((anisotropic ? std::max<DWORD>(1, std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16)) : 0) << 13);
	}
	// A group of these textures and samplers, made when a draw needs it first; the samplers too.
	auto makeTextureGroup = [&]() {
		for (int i = 0; i < MAX_STAGES; ++i)
		{
			if (set.samplers[i] == 0)
				continue;
			WGPUSampler& sampler = g.samplers[set.samplers[i]];
			if (sampler != nullptr)
				continue;
			const DWORD* tss = m_stageStates[i];
			const bool mips = textures[i]->levelCount() > 1 && tss[D3DTSS_MIPFILTER] != D3DTEXF_NONE;
			const bool anisotropic = tss[D3DTSS_MINFILTER] == D3DTEXF_ANISOTROPIC || tss[D3DTSS_MAGFILTER] == D3DTEXF_ANISOTROPIC;
			WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
			desc.addressModeU = addressMode(tss[D3DTSS_ADDRESSU]);
			desc.addressModeV = addressMode(tss[D3DTSS_ADDRESSV]);
			desc.magFilter = tss[D3DTSS_MAGFILTER] != D3DTEXF_POINT ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
			desc.minFilter = tss[D3DTSS_MINFILTER] != D3DTEXF_POINT ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
			desc.mipmapFilter = mips && tss[D3DTSS_MIPFILTER] == D3DTEXF_LINEAR ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
			desc.lodMaxClamp = mips ? 32.0f : 0.0f;
			if (anisotropic)
			{
				// WebGPU filters anisotropically only when it filters linearly in all three.
				desc.magFilter = desc.minFilter = WGPUFilterMode_Linear;
				desc.mipmapFilter = WGPUMipmapFilterMode_Linear;
				desc.maxAnisotropy = (uint16_t)std::max<DWORD>(1, std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16));
			}
			sampler = wgpuDeviceCreateSampler(theDevice, &desc);
		}
		if (g.textureGroups.size() > 8192)
		{
			// Of textures long gone, mostly: the cache starts again.
			for (auto& entry : g.textureGroups)
				if (entry.second != nullptr)
					wgpuBindGroupRelease(entry.second);
			g.textureGroups.clear();
			g.textures = nullptr;
		}
		WGPUSampler fallback = g.samplers[0];
		if (fallback == nullptr)
		{
			WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
			fallback = g.samplers[0] = wgpuDeviceCreateSampler(theDevice, &desc);
		}
		WGPUBindGroupEntry entries[MAX_STAGES * 2];
		for (int i = 0; i < MAX_STAGES; ++i)
		{
			entries[i * 2] = WGPU_BIND_GROUP_ENTRY_INIT;
			entries[i * 2].binding = i * 2;
			entries[i * 2].textureView = views[i] != nullptr ? views[i] : g.blankView;
			entries[i * 2 + 1] = WGPU_BIND_GROUP_ENTRY_INIT;
			entries[i * 2 + 1].binding = i * 2 + 1;
			entries[i * 2 + 1].sampler = set.samplers[i] != 0 ? g.samplers[set.samplers[i]] : fallback;
		}
		WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		desc.layout = g.textureLayout;
		desc.entryCount = MAX_STAGES * 2;
		desc.entries = entries;
		g.textureGroups[set] = wgpuDeviceCreateBindGroup(theDevice, &desc);
	};
	const bool sameTextures = g.lastTextureGroup != nullptr && memcmp(&set, &g.lastTextureSet, sizeof(set)) == 0;
	WGPUBindGroup textureGroup = sameTextures ? g.lastTextureGroup : nullptr;
	if (key.sprites)
	{
		// The group of the slots of a draw of sprites: each texture with the sampler of the states of stage 0.
		const DWORD* tss = m_stageStates[0];
		const bool anisotropic = tss[D3DTSS_MINFILTER] == D3DTEXF_ANISOTROPIC || tss[D3DTSS_MAGFILTER] == D3DTEXF_ANISOTROPIC;
		SpriteSet sprites;
		memset(&sprites, 0, sizeof(sprites));
		bool slotMips[SPRITE_TEXTURES] = {};
		for (int i = 0; i < SPRITE_TEXTURES; ++i)
		{
			if (spriteTextures[i] == nullptr)
				continue;
			slotMips[i] = spriteTextures[i]->levelCount() > 1 && tss[D3DTSS_MIPFILTER] != D3DTEXF_NONE;
			sprites.textures[i] = spriteTextures[i]->gpuId();
			sprites.samplers[i] = 1 | ((tss[D3DTSS_ADDRESSU] & 7) << 1) | ((tss[D3DTSS_ADDRESSV] & 7) << 4) | ((tss[D3DTSS_MAGFILTER] & 3) << 7)
				| ((tss[D3DTSS_MINFILTER] & 3) << 9) | ((slotMips[i] ? (tss[D3DTSS_MIPFILTER] & 3) : 0) << 11)
				| ((anisotropic ? std::max<DWORD>(1, std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16)) : 0) << 13);
		}
		WGPUBindGroup& group = g.spriteGroups[sprites];
		if (group == nullptr)
		{
			if (g.spriteGroups.size() > 2048)
			{
				// Of textures long gone, mostly: the cache starts again.
				for (auto& entry : g.spriteGroups)
					if (entry.second != nullptr)
						wgpuBindGroupRelease(entry.second);
				g.spriteGroups.clear();
				g.textures = nullptr;
			}
			WGPUSampler fallback = g.samplers[0];
			if (fallback == nullptr)
			{
				WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
				fallback = g.samplers[0] = wgpuDeviceCreateSampler(theDevice, &desc);
			}
			WGPUBindGroupEntry entries[SPRITE_TEXTURES * 2];
			for (int i = 0; i < SPRITE_TEXTURES; ++i)
			{
				WGPUSampler sampler = fallback;
				if (sprites.samplers[i] != 0)
				{
					WGPUSampler& made = g.samplers[sprites.samplers[i]];
					if (made == nullptr)
					{
						WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
						desc.addressModeU = addressMode(tss[D3DTSS_ADDRESSU]);
						desc.addressModeV = addressMode(tss[D3DTSS_ADDRESSV]);
						desc.magFilter = tss[D3DTSS_MAGFILTER] != D3DTEXF_POINT ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
						desc.minFilter = tss[D3DTSS_MINFILTER] != D3DTEXF_POINT ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
						desc.mipmapFilter = slotMips[i] && tss[D3DTSS_MIPFILTER] == D3DTEXF_LINEAR ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
						desc.lodMaxClamp = slotMips[i] ? 32.0f : 0.0f;
						if (anisotropic)
						{
							// WebGPU filters anisotropically only when it filters linearly in all three.
							desc.magFilter = desc.minFilter = WGPUFilterMode_Linear;
							desc.mipmapFilter = WGPUMipmapFilterMode_Linear;
							desc.maxAnisotropy = (uint16_t)std::max<DWORD>(1, std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16));
						}
						made = wgpuDeviceCreateSampler(theDevice, &desc);
					}
					sampler = made;
				}
				entries[i * 2] = WGPU_BIND_GROUP_ENTRY_INIT;
				entries[i * 2].binding = i * 2;
				entries[i * 2].textureView = spriteViews[i] != nullptr ? spriteViews[i] : g.blankView;
				entries[i * 2 + 1] = WGPU_BIND_GROUP_ENTRY_INIT;
				entries[i * 2 + 1].binding = i * 2 + 1;
				entries[i * 2 + 1].sampler = sampler;
			}
			WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
			desc.layout = g.spriteLayout;
			desc.entryCount = SPRITE_TEXTURES * 2;
			desc.entries = entries;
			g.spriteGroups[sprites] = wgpuDeviceCreateBindGroup(theDevice, &desc);
		}
		textureGroup = g.spriteGroups[sprites];
		// The next draw of Direct3D looks its group up again.
		g.lastTextureGroup = nullptr;
	}
	else if (!sameTextures)
	{
		const auto found = g.textureGroups.find(set);
		if (found == g.textureGroups.end() || found->second == nullptr)
			makeTextureGroup();
		textureGroup = g.textureGroups[set];
		g.lastTextureSet = set;
		g.lastTextureGroup = textureGroup;
	}
	if (textureGroup != g.textures)
	{
		wgpuRenderPassEncoderSetBindGroup(g.pass, 1, textureGroup, 0, nullptr);
		g.textures = textureGroup;
	}

	const uint64_t vertexSize = WGPU_WHOLE_SIZE;
	if (vertexBuffer != g.vertexBuffer || vertexOffset != g.vertexOffset || vertexSize != g.vertexSize)
	{
		wgpuRenderPassEncoderSetVertexBuffer(g.pass, 0, vertexBuffer, vertexOffset, vertexSize);
		g.vertexBuffer = vertexBuffer;
		g.vertexOffset = vertexOffset;
		g.vertexSize = vertexSize;
	}
	const WGPUIndexFormat indexFormat = geometry.wide ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16;
	if (geometry.indexed)
	{
		const uint64_t indexSize = WGPU_WHOLE_SIZE;
		if (indexBuffer != g.indexBuffer || indexOffset != g.indexOffset || indexSize != g.indexSize || indexFormat != g.indexFormat)
		{
			wgpuRenderPassEncoderSetIndexBuffer(g.pass, indexBuffer, indexFormat, indexOffset, indexSize);
			g.indexBuffer = indexBuffer;
			g.indexOffset = indexOffset;
			g.indexSize = indexSize;
			g.indexFormat = indexFormat;
		}
	}

	// The viewport, which WebGPU wants within the target.
	const float vx = (float)std::min<DWORD>(m_viewport.X, g.passWidth - 1);
	const float vy = (float)std::min<DWORD>(m_viewport.Y, g.passHeight - 1);
	const float viewport[6] = { vx, vy, std::max(1.0f, std::min((float)m_viewport.Width, g.passWidth - vx)),
		std::max(1.0f, std::min((float)m_viewport.Height, g.passHeight - vy)),
		std::min(std::max(m_viewport.MinZ, 0.0f), 1.0f), std::min(std::max(m_viewport.MaxZ, 0.0f), 1.0f) };
	if (!g.viewportSet || memcmp(viewport, g.viewport, sizeof(viewport)) != 0)
	{
		wgpuRenderPassEncoderSetViewport(g.pass, viewport[0], viewport[1], viewport[2], viewport[3], viewport[4], std::max(viewport[4], viewport[5]));
		memcpy(g.viewport, viewport, sizeof(viewport));
		g.viewportSet = true;
	}
	if (pk.stencil && (rs[D3DRS_STENCILREF] & 0xFF) != g.stencilRef)
	{
		g.stencilRef = rs[D3DRS_STENCILREF] & 0xFF;
		wgpuRenderPassEncoderSetStencilReference(g.pass, g.stencilRef);
	}

	if (geometry.instanceCount > 0)
		wgpuRenderPassEncoderDrawIndexed(g.pass, geometry.count, geometry.instanceCount, firstIndex, baseVertex, firstInstance);
	else if (geometry.indexed)
		wgpuRenderPassEncoderDrawIndexed(g.pass, geometry.count, 1, firstIndex, baseVertex, g.drawRecord);
	else
		wgpuRenderPassEncoderDraw(g.pass, geometry.count, 1, firstVertex, g.drawRecord);
	if (profiled)
	{
		theProfile.draws.push_back(describeDraw(geometry.primitives));
		++g.profiledDraw;
		gpuEndPass();
	}

	for (WebTexture* texture : textures)
		if (texture != nullptr)
			texture->gpuBatch = theBatch;
	for (WebTexture* texture : spriteTextures)
		if (texture != nullptr)
			texture->gpuBatch = theBatch;
	if (geometry.vertexBuffer != nullptr)
		geometry.vertexBuffer->gpuUse(geometry.vertexUsedStart, geometry.vertexUsedEnd);
	if (geometry.indexBuffer != nullptr)
		geometry.indexBuffer->gpuUse(geometry.indexUsedStart, geometry.indexUsedEnd);
	return true;
}

HRESULT WebDevice::gpuDrawPrimitive(D3DPRIMITIVETYPE type, UINT startVertex, UINT primitiveCount)
{
	if (m_stream == nullptr || primitiveCount == 0)
		return D3D_OK;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GpuGeometry geometry;
	geometry.topology = topologyOf(type, primitiveCount, geometry.count);
	geometry.primitives = primitiveCount;
	WebBuffer& vertices = m_stream->buffer();
	const UINT vertexCount = type == D3DPT_TRIANGLEFAN ? primitiveCount + 2 : geometry.count;
	if (vertices.isDynamic() && !vertices.gpuInPlace())
	{
		const size_t start = (size_t)startVertex * m_streamStride;
		geometry.vertexBytes = (size_t)vertexCount * m_streamStride;
		if (start + geometry.vertexBytes > vertices.length())
			return D3D_OK;
		geometry.vertexData = vertices.data() + start;
	}
	else
	{
		geometry.vertexBuffer = &vertices;
		geometry.firstVertex = startVertex;
		geometry.baseVertex = (int32_t)startVertex;
		geometry.vertexUsedStart = (size_t)startVertex * m_streamStride;
		geometry.vertexUsedEnd = geometry.vertexUsedStart + (size_t)vertexCount * m_streamStride;
	}
	std::vector<uint8_t> fan;
	if (type == D3DPT_TRIANGLEFAN)
	{
		fanToList(nullptr, false, primitiveCount, fan);
		geometry.indexed = true;
		geometry.indexData = fan.data();
		geometry.indexBytes = fan.size();
	}
	gpuDraw(layout, m_streamStride, geometry);
	return D3D_OK;
}

HRESULT WebDevice::gpuDrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT startIndex, UINT primitiveCount)
{
	if (m_stream == nullptr || m_indices == nullptr || primitiveCount == 0)
		return D3D_OK;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GpuGeometry geometry;
	geometry.topology = topologyOf(type, primitiveCount, geometry.count);
	geometry.primitives = primitiveCount;
	geometry.indexed = true;
	geometry.wide = m_indices->format() == D3DFMT_INDEX32;
	const size_t indexSize = geometry.wide ? 4 : 2;
	const UINT named = type == D3DPT_TRIANGLEFAN ? primitiveCount + 2 : geometry.count;
	const size_t indexStart = (size_t)startIndex * indexSize;
	const size_t indexBytes = (size_t)named * indexSize;
	WebBuffer& indices = m_indices->buffer();
	WebBuffer& vertices = m_stream->buffer();
	if (indexStart + indexBytes > indices.length())
		return D3D_OK;

	// The vertices of a dynamic buffer that the draw reads: from the first to the last that its indices name.
	// W3D draws far into big buffers that it fills draw after draw, so a copy from the base vertex on took all
	// that the frame wrote before, for each draw: hundreds of megabytes a frame in a big battle.
	uint32_t first = 0, last = 0;
	if (vertices.isDynamic())
	{
		const uint8_t* at = indices.data() + indexStart;
		first = UINT32_MAX;
		for (UINT i = 0; i < named; ++i)
		{
			uint32_t index;
			if (geometry.wide)
				memcpy(&index, at + i * 4, 4);
			else
			{
				uint16_t narrow;
				memcpy(&narrow, at + i * 2, 2);
				index = narrow;
			}
			first = std::min(first, index);
			last = std::max(last, index);
		}
		if (first > last)
			first = last = 0;
	}
	const size_t usedStart = ((size_t)m_baseVertex + first) * m_streamStride;
	const size_t usedBytes = ((size_t)last - first + 1) * m_streamStride;
	if (vertices.isDynamic() && !vertices.gpuInPlace() && usedStart + usedBytes <= vertices.length()
		&& vertices.gpuWantsSegment(usedStart, usedStart + usedBytes, m_streamStride))
	{
		// The whole lock, in the stream once for its draws; the indices count from the buffer's vertex 0 there.
		geometry.segment = &vertices;
		geometry.vertexData = vertices.data() + vertices.lockStart();
		geometry.vertexBytes = vertices.lockEnd() - vertices.lockStart();
		geometry.baseVertex = (int32_t)m_baseVertex;
	}
	else if (vertices.isDynamic() && !vertices.gpuInPlace())
	{
		// Those vertices only, into the stream; the indices count from the first of them.
		if (usedStart + usedBytes > vertices.length())
			return D3D_OK;
		geometry.vertexData = vertices.data() + usedStart;
		geometry.vertexBytes = usedBytes;
		geometry.baseVertex = -(int32_t)first;
		// What the stream of a frame is made of, for the frame log.
		if (indices.isDynamic())
		{
			theDeviceStats.streamSortedBytes += (double)usedBytes;
			++theDeviceStats.streamSortedDraws;
		}
		else
		{
			theDeviceStats.streamSkinBytes += (double)usedBytes;
			++theDeviceStats.streamSkinDraws;
		}
	}
	else
	{
		geometry.vertexBuffer = &vertices;
		geometry.baseVertex = (int32_t)m_baseVertex;
		if (vertices.isDynamic())
		{
			geometry.vertexUsedStart = usedStart;
			geometry.vertexUsedEnd = usedStart + usedBytes;
		}
	}

	std::vector<uint8_t> fan;
	if (type == D3DPT_TRIANGLEFAN)
	{
		fanToList(indices.data() + indexStart, geometry.wide, primitiveCount, fan);
		geometry.indexData = fan.data();
		geometry.indexBytes = fan.size();
	}
	else if (indices.isDynamic() && !indices.gpuInPlace())
	{
		geometry.indexData = indices.data() + indexStart;
		geometry.indexBytes = indexBytes;
	}
	else
	{
		geometry.indexBuffer = &indices;
		geometry.firstIndex = startIndex;
		geometry.indexUsedStart = indexStart;
		geometry.indexUsedEnd = indexStart + indexBytes;
	}
	gpuDraw(layout, m_streamStride, geometry);
	return D3D_OK;
}

// ----------------------------------------------------------------------------------------------
// The modern renderer (dx8modern.h)
// ----------------------------------------------------------------------------------------------
void WebDevice::gpuDrawIndexedInstanced(D3DPRIMITIVETYPE type, UINT startIndex, UINT primitiveCount, const void* instances,
	UINT instanceCount, unsigned kind)
{
	if (m_stream == nullptr || m_indices == nullptr || primitiveCount == 0 || instanceCount == 0 || type == D3DPT_TRIANGLEFAN)
		return;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GpuGeometry geometry;
	geometry.topology = topologyOf(type, primitiveCount, geometry.count);
	geometry.primitives = primitiveCount;
	geometry.indexed = true;
	geometry.wide = m_indices->format() == D3DFMT_INDEX32;
	const size_t indexSize = geometry.wide ? 4 : 2;
	const size_t indexStart = (size_t)startIndex * indexSize;
	const size_t indexBytes = (size_t)geometry.count * indexSize;
	WebBuffer& indices = m_indices->buffer();
	WebBuffer& vertices = m_stream->buffer();
	if (indexStart + indexBytes > indices.length())
		return;
	if (vertices.isDynamic() || indices.isDynamic())
	{
		// The engine draws instanced only the meshes of its static buffers.
		static bool told = false;
		if (!told)
			printf("WebGPU: an instanced draw from a dynamic buffer is left out\n");
		told = true;
		return;
	}
	geometry.vertexBuffer = &vertices;
	geometry.baseVertex = (int32_t)m_baseVertex;
	geometry.indexBuffer = &indices;
	geometry.firstIndex = startIndex;
	geometry.indexUsedStart = indexStart;
	geometry.indexUsedEnd = indexStart + indexBytes;
	geometry.instances = instances;
	geometry.instanceCount = instanceCount;
	geometry.instanceKind = kind;
	m_instancedDraw = (uint8_t)(kind + 1);
	gpuDraw(layout, m_streamStride, geometry);
	m_instancedDraw = 0;
}

void WebDevice::gpuSetLightSets(unsigned first, unsigned count, const DX8Modern::LightSet* sets)
{
	GpuState& g = *m_gpu;
	// Draws of the commands not yet submitted read the sets that these replace: they go first.
	if (first < g.lightSetsDrawn)
		gpuSubmit();
	const size_t end = (size_t)first + count;
	if (end > g.lightSetCapacity)
	{
		// The buffer of the commands not yet submitted is the old one.
		gpuSubmit();
		size_t capacity = g.lightSetCapacity;
		while (capacity < end)
			capacity *= 2;
		const std::vector<DX8Modern::LightSet> kept = g.lightSets;
		g.makeLightSetBuffer(capacity);
		memcpy(g.lightSets.data(), kept.data(), kept.size() * sizeof(DX8Modern::LightSet));
		g.makeUniformGroups();
		// What the frame has so far goes into the new one.
		g.lightSetDirtyFirst = 0;
		g.lightSetDirtyEnd = std::max(g.lightSetDirtyEnd, g.lightSetCount);
	}
	memcpy(&g.lightSets[first], sets, count * sizeof(DX8Modern::LightSet));
	if (g.lightSetDirtyEnd <= g.lightSetDirtyFirst)
	{
		g.lightSetDirtyFirst = first;
		g.lightSetDirtyEnd = (uint32_t)end;
	}
	else
	{
		g.lightSetDirtyFirst = std::min(g.lightSetDirtyFirst, (uint32_t)first);
		g.lightSetDirtyEnd = std::max(g.lightSetDirtyEnd, (uint32_t)end);
	}
	g.lightSetCount = (uint32_t)end;
}

void WebDevice::gpuSetBones(unsigned first, unsigned count, const float* bones)
{
	GpuState& g = *m_gpu;
	// Draws of the commands not yet submitted read the bones that these replace: they go first.
	if (first < g.bonesDrawn)
		gpuSubmit();
	const size_t end = (size_t)first + count;
	if (end > g.boneCapacity)
	{
		// The buffer of the commands not yet submitted is the old one.
		gpuSubmit();
		size_t capacity = g.boneCapacity;
		while (capacity < end)
			capacity *= 2;
		const std::vector<float> kept = g.boneData;
		g.makeBoneBuffer(capacity);
		memcpy(g.boneData.data(), kept.data(), kept.size() * sizeof(float));
		g.makeUniformGroups();
		// What the frame has so far goes into the new one.
		g.boneDirtyFirst = 0;
		g.boneDirtyEnd = std::max(g.boneDirtyEnd, g.boneCount);
	}
	memcpy(&g.boneData[(size_t)first * 12], bones, (size_t)count * 48);
	if (g.boneDirtyEnd <= g.boneDirtyFirst)
	{
		g.boneDirtyFirst = first;
		g.boneDirtyEnd = (uint32_t)end;
	}
	else
	{
		g.boneDirtyFirst = std::min(g.boneDirtyFirst, (uint32_t)first);
		g.boneDirtyEnd = std::max(g.boneDirtyEnd, (uint32_t)end);
	}
	g.boneCount = (uint32_t)end;
}

// The bones given since the last submit, before the commands that read them.
void WebDevice::gpuFlushBones()
{
	GpuState& g = *m_gpu;
	if (g.boneDirtyEnd <= g.boneDirtyFirst)
		return;
	const size_t bytes = (size_t)(g.boneDirtyEnd - g.boneDirtyFirst) * 48;
	wgpuQueueWriteBuffer(theQueue, g.boneBuffer, (uint64_t)g.boneDirtyFirst * 48, &g.boneData[(size_t)g.boneDirtyFirst * 12], bytes);
	theDeviceStats.uploadBytes += (double)bytes;
	g.boneDirtyFirst = g.boneDirtyEnd = 0;
}

// The sets given since the last submit, before the commands that read them.
void WebDevice::gpuFlushLightSets()
{
	GpuState& g = *m_gpu;
	if (g.lightSetDirtyEnd <= g.lightSetDirtyFirst)
		return;
	const size_t bytes = (size_t)(g.lightSetDirtyEnd - g.lightSetDirtyFirst) * sizeof(DX8Modern::LightSet);
	wgpuQueueWriteBuffer(theQueue, g.lightSetBuffer, (uint64_t)g.lightSetDirtyFirst * sizeof(DX8Modern::LightSet),
		&g.lightSets[g.lightSetDirtyFirst], bytes);
	theDeviceStats.uploadBytes += (double)bytes;
	++theDeviceStats.lightSetUpdates;
	g.lightSetDirtyFirst = g.lightSetDirtyEnd = 0;
}

HRESULT WebDevice::gpuDrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitiveCount, const void* data, UINT stride)
{
	if (primitiveCount == 0)
		return D3D_OK;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GpuGeometry geometry;
	geometry.topology = topologyOf(type, primitiveCount, geometry.count);
	geometry.primitives = primitiveCount;
	const UINT vertexCount = type == D3DPT_TRIANGLEFAN ? primitiveCount + 2 : geometry.count;
	geometry.vertexData = static_cast<const uint8_t*>(data);
	geometry.vertexBytes = (size_t)vertexCount * stride;
	std::vector<uint8_t> fan;
	if (type == D3DPT_TRIANGLEFAN)
	{
		fanToList(nullptr, false, primitiveCount, fan);
		geometry.indexed = true;
		geometry.indexData = fan.data();
		geometry.indexBytes = fan.size();
	}
	gpuDraw(layout, stride, geometry);
	return D3D_OK;
}

HRESULT WebDevice::gpuDrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertexCount, UINT primitiveCount,
	const void* indices, D3DFORMAT indexFormat, const void* data, UINT stride)
{
	if (primitiveCount == 0)
		return D3D_OK;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GpuGeometry geometry;
	geometry.topology = topologyOf(type, primitiveCount, geometry.count);
	geometry.primitives = primitiveCount;
	geometry.indexed = true;
	geometry.wide = indexFormat == D3DFMT_INDEX32;
	geometry.vertexData = static_cast<const uint8_t*>(data);
	geometry.vertexBytes = (size_t)(minIndex + vertexCount) * stride;
	std::vector<uint8_t> fan;
	if (type == D3DPT_TRIANGLEFAN)
	{
		fanToList(static_cast<const uint8_t*>(indices), geometry.wide, primitiveCount, fan);
		geometry.indexData = fan.data();
		geometry.indexBytes = fan.size();
	}
	else
	{
		geometry.indexData = static_cast<const uint8_t*>(indices);
		geometry.indexBytes = (size_t)geometry.count * (geometry.wide ? 4 : 2);
	}
	gpuDraw(layout, stride, geometry);
	return D3D_OK;
}
