// The Direct3D 8 of the browser port on WebGL2 or WebGPU: the interfaces that WW3D2 calls, see
// docs/web-port/PLAN.md. Textures, surfaces and buffers keep their contents on the CPU, where the
// engine locks them, and go to the GPU when they are drawn. Every framebuffer, the back buffer too,
// keeps the rows of Direct3D, the top one first; on WebGL Present turns the back buffer over into the
// canvas. The fixed function pipeline is generated GLSL (WebFixedFunction.cpp) or WGSL
// (WebGpuShaders.cpp). The device draws on WebGPU when the page gave the engine a GPU device
// (theWebGpu): its backend is WebGpuDevice.cpp.
#pragma once

#include <d3d8.h>

#include <GLES3/gl3.h>
#include <webgpu/webgpu.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <vector>

#include "WebFixedFunction.h"
#include "WebFormats.h"
#include "dx8threaded.h"
#include "dx8modern.h"

class WebDevice;
class WebTexture;

// The one device of the page, which the resources draw on.
extern WebDevice* theWebDevice;

// The buffers bound to GL_ARRAY_BUFFER and GL_ELEMENT_ARRAY_BUFFER (of the one vertex array of the device): binding the
// buffer bound already is a call into JavaScript for nothing, and the draws of a big battle made tens of thousands a frame.
void WebBindBuffer(GLenum target, GLuint buffer);
// A buffer deleted is bound nowhere; a new vertex array has nothing bound.
void WebForgetBuffer(GLuint buffer);
void WebForgetBufferBindings();
// TheSuperHackers @performance tedovichka 05/11/2026 The active texture unit, and the texture and the sampler bound to
// each unit, as GL has them: the draws of a texture category bind what is bound already, three calls into JavaScript
// for each textured stage of every draw, 2.3% of the time of a big battle.
void WebActiveTexture(int unit);
void WebBindTexture(GLuint texture);
void WebBindSampler(int unit, GLuint sampler);
// A texture deleted is bound nowhere; a new context has nothing bound.
void WebForgetTexture(GLuint texture);
void WebForgetTextureBindings();
// Whether the device draws on WebGPU rather than WebGL2.
extern bool theWebGpu;

#include "WebDeviceStats.h"

// TheSuperHackers @bugfix tedovichka 15/11/2026 The structures of Direct3D have one layout in every file of the device and of
// the engine: natural alignment, as on Win64, on 64-bit targets (compat/d3d8types.h).
static_assert(offsetof(D3DLOCKED_RECT, pBits) == sizeof(void*), "D3DLOCKED_RECT is packed in this file and not in others");

// The reference count of COM.
// TheSuperHackers @performance tedovichka 10/11/2026 With the render thread (dx8threaded.cpp) both the game's thread and
// that one hold references, and an object whose last one goes on the game's thread goes on the render thread, in order
// with the calls that use it: its objects of WebGPU are that thread's.
template <class Interface>
class WebUnknown : public Interface
{
public:
	virtual ~WebUnknown() {}
	STDMETHOD(QueryInterface)(REFIID, void** object) override
	{
		if (object != nullptr)
			*object = nullptr;
		return E_NOINTERFACE;
	}
	STDMETHOD_(ULONG, AddRef)() override { return ++m_references; }
	STDMETHOD_(ULONG, Release)() override
	{
		const ULONG references = --m_references;
		if (references == 0)
			destroy(this);
		return references;
	}

protected:
	static void destroy(WebUnknown* object)
	{
		if (!DX8Threaded::DeferToThread(&destroyNow, object))
			delete object;
	}
	static void destroyNow(void* object) { delete static_cast<WebUnknown*>(object); }

	std::atomic<ULONG> m_references{ 1 };
};

// What every resource answers alike.
#define WEB_RESOURCE_METHODS(TYPE)																			\
	STDMETHOD(GetDevice)(IDirect3DDevice8** device) override;												\
	STDMETHOD(SetPrivateData)(REFGUID, CONST void*, DWORD, DWORD) override { return D3D_OK; }				\
	STDMETHOD(GetPrivateData)(REFGUID, void*, DWORD*) override { return D3DERR_NOTFOUND; }				\
	STDMETHOD(FreePrivateData)(REFGUID) override { return D3D_OK; }											\
	STDMETHOD_(DWORD, SetPriority)(DWORD priority) override { DWORD old = m_priority; m_priority = priority; return old; } \
	STDMETHOD_(DWORD, GetPriority)() override { return m_priority; }										\
	STDMETHOD_(void, PreLoad)() override {}																	\
	STDMETHOD_(D3DRESOURCETYPE, GetType)() override { return TYPE; }

// ----------------------------------------------------------------------------------------------
// Surfaces: a level of a texture, a surface in memory, the back buffer, a render target, a depth buffer.
// ----------------------------------------------------------------------------------------------
class WebSurface : public WebUnknown<IDirect3DSurface8>
{
public:
	enum Kind { TEXTURE_LEVEL, IMAGE, COLOR_BUFFER, DEPTH_BUFFER };

	// A surface of memory (IMAGE), or a renderbuffer of GL (COLOR_BUFFER, DEPTH_BUFFER).
	WebSurface(Kind kind, UINT width, UINT height, D3DFORMAT format);
	// A level of a texture, which holds it.
	WebSurface(WebTexture* texture, UINT level);
	virtual ~WebSurface() override;

	// The surfaces of a texture live as long as the texture: their count is that of the texture.
	STDMETHOD_(ULONG, AddRef)() override;
	STDMETHOD_(ULONG, Release)() override;

	STDMETHOD(GetDevice)(IDirect3DDevice8** device) override;
	STDMETHOD(SetPrivateData)(REFGUID, CONST void*, DWORD, DWORD) override { return D3D_OK; }
	STDMETHOD(GetPrivateData)(REFGUID, void*, DWORD*) override { return D3DERR_NOTFOUND; }
	STDMETHOD(FreePrivateData)(REFGUID) override { return D3D_OK; }
	STDMETHOD(GetContainer)(REFIID riid, void** container) override;
	STDMETHOD(GetDesc)(D3DSURFACE_DESC* desc) override;
	STDMETHOD(LockRect)(D3DLOCKED_RECT* locked, CONST RECT* rect, DWORD flags) override;
	STDMETHOD(UnlockRect)() override;

	Kind kind() const { return m_kind; }
	UINT width() const { return m_width; }
	UINT height() const { return m_height; }
	D3DFORMAT format() const { return m_format; }
	WebTexture* texture() const { return m_texture; }
	UINT level() const { return m_level; }
	GLuint renderbuffer() const { return m_renderbuffer; }
	// The bytes of the surface on the CPU, null for a renderbuffer.
	uint8_t* data();
	int pitch() const;
	// Whether it is drawn into by GL: a renderbuffer, or the level of a render target texture.
	bool isRenderTarget() const;
	// Its pixels as RGBA, read from GL for a render target.
	void readPixels(const RECT& rect, std::vector<WebFormats::RGBA>& out);
	void markDirty();
	// WebGPU: the texture of a color or depth buffer, or of the level of a render target texture.
	WGPUTexture gpuTexture();
	WGPUTextureView gpuView();

private:
	Kind m_kind;
	UINT m_width, m_height;
	D3DFORMAT m_format;
	WebTexture* m_texture = nullptr;
	UINT m_level = 0;
	std::vector<uint8_t> m_data;
	GLuint m_renderbuffer = 0;
	WGPUTexture m_gpuTexture = nullptr;
	WGPUTextureView m_gpuView = nullptr;
	// A lock of a render target goes through these bytes.
	std::vector<uint8_t> m_lockData;
	RECT m_lockRect = {};
	DWORD m_lockFlags = 0;
	bool m_locked = false;
};

// ----------------------------------------------------------------------------------------------
// Textures
// ----------------------------------------------------------------------------------------------
class WebTexture : public WebUnknown<IDirect3DTexture8>
{
public:
	WebTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool);
	virtual ~WebTexture() override;

	WEB_RESOURCE_METHODS(D3DRTYPE_TEXTURE)
	STDMETHOD_(DWORD, SetLOD)(DWORD lod) override { DWORD old = m_lod; m_lod = lod; return old; }
	STDMETHOD_(DWORD, GetLOD)() override { return m_lod; }
	STDMETHOD_(DWORD, GetLevelCount)() override { return (DWORD)m_levels.size(); }
	STDMETHOD(GetLevelDesc)(UINT level, D3DSURFACE_DESC* desc) override;
	STDMETHOD(GetSurfaceLevel)(UINT level, IDirect3DSurface8** surface) override;
	STDMETHOD(LockRect)(UINT level, D3DLOCKED_RECT* locked, CONST RECT* rect, DWORD flags) override;
	STDMETHOD(UnlockRect)(UINT level) override;
	STDMETHOD(AddDirtyRect)(CONST RECT*) override { return D3D_OK; }

	struct Level
	{
		UINT width, height;
		int pitch;
		std::vector<uint8_t> data;
		bool dirty = true;
		// Locked for writing: the level is dirty from its unlock, which the render thread hears of in order with the draws.
		bool written = false;
		WebSurface* surface = nullptr;
#if RTS_ANDROID
		uint32_t glBytes = 0; ///< of its GL storage, for WebTextures_report
#endif
	};

	UINT width() const { return m_width; }
	UINT height() const { return m_height; }
	D3DFORMAT format() const { return m_format; }
	DWORD usage() const { return m_usage; }
	D3DPOOL pool() const { return m_pool; }
	bool isRenderTarget() const { return (m_usage & D3DUSAGE_RENDERTARGET) != 0; }
	Level& level(UINT index) { return m_levels[index]; }
	UINT levelCount() const { return (UINT)m_levels.size(); }
	void markDirty(UINT level) { m_levels[level].dirty = true; m_dirty = true; }
	// The GL texture, with its dirty levels uploaded.
	GLuint bind();
	GLuint glTexture() const { return m_gl; }
	// WebGPU: the view of the texture, with its dirty levels uploaded (WebGpuDevice.cpp).
	WGPUTextureView gpuView();
	WGPUTexture gpuTexture() const { return m_gpuTexture; }
	// A number of its own, for the bind groups that hold it.
	uint32_t gpuId() const { return m_gpuId; }
	// The submit of the device that last drew with it: written again before that submit, it must go first.
	uint64_t gpuBatch = 0;

private:
	HRESULT lockLevel(UINT index, D3DLOCKED_RECT* locked, CONST RECT* rect, DWORD flags);
	HRESULT unlockLevel(UINT index);
	static void written(void* surface);
	void uploadLevel(UINT index);
	void gpuUploadLevel(UINT index);
	void gpuCreate();

	UINT m_width, m_height;
	DWORD m_usage;
	D3DFORMAT m_format;
	D3DPOOL m_pool;
	DWORD m_lod = 0;
	DWORD m_priority = 0;
	std::vector<Level> m_levels;
	GLuint m_gl = 0;
	bool m_dirty = true;
	WGPUTexture m_gpuTexture = nullptr;
	WGPUTextureView m_gpuView = nullptr;
	WGPUTextureFormat m_gpuFormat = WGPUTextureFormat_Undefined;
	uint32_t m_gpuId = 0;
#if RTS_ANDROID
	void account(UINT index, GLsizei width, GLsizei height);
#endif
};

#if RTS_ANDROID
/// The Android app: a line of the GL memory of the textures by their format of Direct3D, for the engine's report.
void WebTextures_report();
#endif

// ----------------------------------------------------------------------------------------------
// Vertex and index buffers
// ----------------------------------------------------------------------------------------------
class WebBuffer
{
public:
	WebBuffer(UINT length, DWORD usage, GLenum target);
	~WebBuffer();
	HRESULT lock(UINT offset, UINT size, BYTE** data, DWORD flags);
	// The GL buffer, with its dirty bytes uploaded. The target is bound.
	GLuint upload();
	UINT length() const { return m_length; }
	const uint8_t* data() const { return m_data.data(); }
	/// Written again between the draws of a frame: the draws take their part of it themselves (WebD3D8.cpp).
	bool isDynamic() const { return (m_usage & D3DUSAGE_DYNAMIC) != 0; }
	// TheSuperHackers @performance tedovichka 05/11/2026 WebGL, a dynamic buffer: whether a draw that reads its bytes
	// from start to end draws from its own GL buffer, which holds the bytes of a write lock from glStart(); a draw that
	// does not takes its part into a buffer of its own (streamVertices). The bytes of the last lock go up, as a buffer
	// of their own (a part given to a buffer that draws of the frame read would split the pass of a GPU of tiles), at
	// the fifth draw from them, or at the draw by which the draws that took their part would have sent as many: for a
	// lock drawn from again and again (the skins of a category, the runs of the sorting pool, the bridges). The whole
	// buffer went up at the fifth draw instead, whatever the lock wrote: 28 MB a frame in a big battle.
	bool glSegment(size_t start, size_t end);
#if RTS_ANDROID
	// The Android app: the bytes of the lock in the device's stream ring (AndroidStreamRing.h) at m_ringBase, for the
	// draws of the ring's epoch. glStart() is where the buffer's byte 0 would lie in the GL buffer, modulo 2^64: a draw's
	// offset in the GL buffer is its start minus it.
	GLuint glBuffer() const { return m_segmentBuffer != 0 ? m_segmentBuffer : m_gl; }
	size_t glStart() const { return m_segmentStart - m_ringBase; }
#else
	GLuint glBuffer() const { return m_gl; }
	size_t glStart() const { return m_segmentStart; }
#endif
	// WebGPU: the buffer, with its dirty bytes written (WebGpuDevice.cpp).
	WGPUBuffer gpuUpload();
	// WebGPU: a dynamic buffer that draws from its own buffer of the GPU, as a static one does: it was not
	// written since its upload, or what was written lies apart from what the draws of the commands not yet
	// submitted read, as the vertices a lock with D3DLOCK_NOOVERWRITE adds after those drawn. Dynamic buffers
	// that are written once and drawn every frame, as those of the bridges, are no stream then either.
	bool gpuInPlace() const;
	// WebGPU: a draw of the commands not yet submitted reads these bytes of it.
	void gpuUse(size_t start, size_t end);
	uint64_t gpuBatch = 0;
	// TheSuperHackers @performance tedovichka 16/11/2026 WebGPU, a dynamic buffer whose draws take their vertices into the
	// stream of the frame: the bytes of the last write lock go into the stream whole, once, and its draws read them
	// there, from the fifth draw from them on, or from the draw by which the draws that took their own part would have
	// taken as many (as glSegment gives them to a buffer of GL). The sorting renderer fills a lock with the vertices of
	// every node of a pool and draws them in thousands of runs of triangles, each of which took all the vertices between
	// its first and its last: 52 MB of stream a frame in a big battle, the frame of WebGPU at Very High.
	// Whether a draw that reads the bytes from start to end, of vertices of this stride, takes the lock from the stream.
	bool gpuWantsSegment(size_t start, size_t end, UINT stride);
	// Whether the stream of the commands not yet submitted has the bytes of the last lock, and the vertex of the stream
	// where the vertex 0 of the buffer would be.
	bool gpuSegmentValid() const;
	int32_t gpuSegmentBase() const { return m_segmentBase; }
	void gpuSegmentSet(int32_t base);
	size_t lockStart() const { return m_lockStart; }
	size_t lockEnd() const { return m_lockEnd; }

private:
	UINT m_length;
	DWORD m_usage;
	GLenum m_target;
	std::vector<uint8_t> m_data;
	GLuint m_gl = 0;
	bool m_created = false;
	UINT m_dirtyStart, m_dirtyEnd;
	size_t m_lockStart = 0, m_lockEnd = 0;		// the bytes of the last write lock
	size_t m_segmentStart = 0, m_segmentEnd = 0;	// the bytes the GL buffer of a dynamic buffer holds
	size_t m_streamed = 0;						// the bytes draws took into buffers of their own since the lock
	int m_drawsSinceLock = 0;
#if RTS_ANDROID
	GLuint m_segmentBuffer = 0;					// the stream ring that holds the segment, or 0
	size_t m_ringBase = 0;						// where the segment starts in it
	uint64_t m_segmentEpoch = 0;
#endif
	WGPUBuffer m_gpu = nullptr;
	// The bytes that the draws of the batch gpuBatch read: a write that touches them waits for its submit.
	size_t m_gpuUsedStart = 0;
	size_t m_gpuUsedEnd = 0;
	// The write locks so far, and the lock and the batch whose bytes the stream has (gpuWantsSegment).
	uint32_t m_lockSerial = 0;
	uint32_t m_segmentSerial = ~0u;
	uint64_t m_segmentBatch = 0;
	int32_t m_segmentBase = 0;
};

class WebVertexBuffer : public WebUnknown<IDirect3DVertexBuffer8>
{
public:
	WebVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool)
		: m_buffer(length, usage, GL_ARRAY_BUFFER), m_usage(usage), m_fvf(fvf), m_pool(pool) {}

	WEB_RESOURCE_METHODS(D3DRTYPE_VERTEXBUFFER)
	STDMETHOD(Lock)(UINT offset, UINT size, BYTE** data, DWORD flags) override { return m_buffer.lock(offset, size, data, flags); }
	STDMETHOD(Unlock)() override { return D3D_OK; }
	STDMETHOD(GetDesc)(D3DVERTEXBUFFER_DESC* desc) override;

	WebBuffer& buffer() { return m_buffer; }

private:
	WebBuffer m_buffer;
	DWORD m_usage, m_fvf;
	D3DPOOL m_pool;
	DWORD m_priority = 0;
};

class WebIndexBuffer : public WebUnknown<IDirect3DIndexBuffer8>
{
public:
	WebIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool)
		: m_buffer(length, usage, GL_ELEMENT_ARRAY_BUFFER), m_usage(usage), m_format(format), m_pool(pool) {}

	WEB_RESOURCE_METHODS(D3DRTYPE_INDEXBUFFER)
	STDMETHOD(Lock)(UINT offset, UINT size, BYTE** data, DWORD flags) override { return m_buffer.lock(offset, size, data, flags); }
	STDMETHOD(Unlock)() override { return D3D_OK; }
	STDMETHOD(GetDesc)(D3DINDEXBUFFER_DESC* desc) override;

	WebBuffer& buffer() { return m_buffer; }
	D3DFORMAT format() const { return m_format; }

private:
	WebBuffer m_buffer;
	DWORD m_usage;
	D3DFORMAT m_format;
	D3DPOOL m_pool;
	DWORD m_priority = 0;
};

// ----------------------------------------------------------------------------------------------
// The device
// ----------------------------------------------------------------------------------------------

// Where the attributes of a vertex of an FVF are.
struct WebVertexLayout
{
	bool rhw = false;
	int positionSize = 0;
	int normalOffset = -1, diffuseOffset = -1, specularOffset = -1;
	int blendOffset = -1;	///< the four blend bytes of D3DFVF_LASTBETA_UBYTE4, after the blend weights
	int texcoordCount = 0;
	int texcoordSize[8] = {};
	int texcoordOffset[8] = {};
	int size = 0;

	static WebVertexLayout of(DWORD fvf);
};

// TheSuperHackers @feature tedovichka 16/11/2026 The device has the draws of the modern renderer (dx8modern.h): the
// instanced draws, on WebGPU and on WebGL2.
class WebDevice : public WebUnknown<IDirect3DDevice8>, public DX8Modern::Device
{
public:
	WebDevice(IDirect3D8* d3d, const D3DPRESENT_PARAMETERS& parameters);
	virtual ~WebDevice() override;

	STDMETHOD(TestCooperativeLevel)() override { return D3D_OK; }
	STDMETHOD_(UINT, GetAvailableTextureMem)() override { return 512u << 20; }
	STDMETHOD(ResourceManagerDiscardBytes)(DWORD) override { return D3D_OK; }
	STDMETHOD(GetDirect3D)(IDirect3D8** d3d) override;
	STDMETHOD(GetDeviceCaps)(D3DCAPS8* caps) override;
	STDMETHOD(GetDisplayMode)(D3DDISPLAYMODE* mode) override;
	STDMETHOD(GetCreationParameters)(D3DDEVICE_CREATION_PARAMETERS* parameters) override;
	STDMETHOD(SetCursorProperties)(UINT x, UINT y, IDirect3DSurface8* bitmap) override;
	STDMETHOD_(void, SetCursorPosition)(UINT, UINT, DWORD) override {}
	STDMETHOD_(BOOL, ShowCursor)(BOOL show) override;
	STDMETHOD(CreateAdditionalSwapChain)(D3DPRESENT_PARAMETERS*, IDirect3DSwapChain8** chain) override { *chain = nullptr; return D3DERR_NOTAVAILABLE; }
	STDMETHOD(Reset)(D3DPRESENT_PARAMETERS* parameters) override;
	STDMETHOD(Present)(CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*) override;
	STDMETHOD(GetBackBuffer)(UINT index, D3DBACKBUFFER_TYPE, IDirect3DSurface8** surface) override;
	STDMETHOD(GetRasterStatus)(D3DRASTER_STATUS* status) override;
	STDMETHOD_(void, SetGammaRamp)(DWORD flags, CONST D3DGAMMARAMP* ramp) override;
	STDMETHOD_(void, GetGammaRamp)(D3DGAMMARAMP* ramp) override;
	STDMETHOD(CreateTexture)(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture8** texture) override;
	STDMETHOD(CreateVolumeTexture)(UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DVolumeTexture8** texture) override { *texture = nullptr; return D3DERR_NOTAVAILABLE; }
	STDMETHOD(CreateCubeTexture)(UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DCubeTexture8** texture) override { *texture = nullptr; return D3DERR_NOTAVAILABLE; }
	STDMETHOD(CreateVertexBuffer)(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8** buffer) override;
	STDMETHOD(CreateIndexBuffer)(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer8** buffer) override;
	STDMETHOD(CreateRenderTarget)(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, BOOL, IDirect3DSurface8** surface) override;
	STDMETHOD(CreateDepthStencilSurface)(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, IDirect3DSurface8** surface) override;
	STDMETHOD(CreateImageSurface)(UINT width, UINT height, D3DFORMAT format, IDirect3DSurface8** surface) override;
	STDMETHOD(CopyRects)(IDirect3DSurface8* source, CONST RECT* rects, UINT count, IDirect3DSurface8* dest, CONST POINT* points) override;
	STDMETHOD(UpdateTexture)(IDirect3DBaseTexture8* source, IDirect3DBaseTexture8* dest) override;
	STDMETHOD(GetFrontBuffer)(IDirect3DSurface8* dest) override;
	STDMETHOD(SetRenderTarget)(IDirect3DSurface8* target, IDirect3DSurface8* depth) override;
	STDMETHOD(GetRenderTarget)(IDirect3DSurface8** target) override;
	STDMETHOD(GetDepthStencilSurface)(IDirect3DSurface8** depth) override;
	STDMETHOD(BeginScene)() override { return D3D_OK; }
	STDMETHOD(EndScene)() override { return D3D_OK; }
	STDMETHOD(Clear)(DWORD count, CONST D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override;
	STDMETHOD(SetTransform)(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix) override;
	STDMETHOD(GetTransform)(D3DTRANSFORMSTATETYPE state, D3DMATRIX* matrix) override;
	STDMETHOD(MultiplyTransform)(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix) override;
	STDMETHOD(SetViewport)(CONST D3DVIEWPORT8* viewport) override;
	STDMETHOD(GetViewport)(D3DVIEWPORT8* viewport) override { *viewport = m_viewport; return D3D_OK; }
	STDMETHOD(SetMaterial)(CONST D3DMATERIAL8* material) override;
	STDMETHOD(GetMaterial)(D3DMATERIAL8* material) override { *material = m_material; return D3D_OK; }
	STDMETHOD(SetLight)(DWORD index, CONST D3DLIGHT8* light) override;
	STDMETHOD(GetLight)(DWORD index, D3DLIGHT8* light) override;
	STDMETHOD(LightEnable)(DWORD index, BOOL enable) override;
	STDMETHOD(GetLightEnable)(DWORD index, BOOL* enable) override;
	STDMETHOD(SetClipPlane)(DWORD, CONST float*) override { return D3D_OK; }
	STDMETHOD(GetClipPlane)(DWORD, float* plane) override { plane[0] = plane[1] = plane[2] = plane[3] = 0.0f; return D3D_OK; }
	STDMETHOD(SetRenderState)(D3DRENDERSTATETYPE state, DWORD value) override;
	STDMETHOD(GetRenderState)(D3DRENDERSTATETYPE state, DWORD* value) override;
	STDMETHOD(BeginStateBlock)() override { return D3DERR_INVALIDCALL; }
	STDMETHOD(EndStateBlock)(DWORD*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(ApplyStateBlock)(DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(CaptureStateBlock)(DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(DeleteStateBlock)(DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(CreateStateBlock)(D3DSTATEBLOCKTYPE, DWORD*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(SetClipStatus)(CONST D3DCLIPSTATUS8*) override { return D3D_OK; }
	STDMETHOD(GetClipStatus)(D3DCLIPSTATUS8* status) override { memset(status, 0, sizeof(*status)); return D3D_OK; }
	STDMETHOD(GetTexture)(DWORD stage, IDirect3DBaseTexture8** texture) override;
	STDMETHOD(SetTexture)(DWORD stage, IDirect3DBaseTexture8* texture) override;
	STDMETHOD(GetTextureStageState)(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value) override;
	STDMETHOD(SetTextureStageState)(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) override;
	STDMETHOD(ValidateDevice)(DWORD* passes) override { *passes = 1; return D3D_OK; }
	STDMETHOD(GetInfo)(DWORD, void*, DWORD) override { return S_FALSE; }
	STDMETHOD(SetPaletteEntries)(UINT, CONST PALETTEENTRY*) override { return D3D_OK; }
	STDMETHOD(GetPaletteEntries)(UINT, PALETTEENTRY*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(SetCurrentTexturePalette)(UINT) override { return D3D_OK; }
	STDMETHOD(GetCurrentTexturePalette)(UINT* palette) override { *palette = 0; return D3D_OK; }
	STDMETHOD(DrawPrimitive)(D3DPRIMITIVETYPE type, UINT startVertex, UINT primitiveCount) override;
	STDMETHOD(DrawIndexedPrimitive)(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertexCount, UINT startIndex, UINT primitiveCount) override;
	STDMETHOD(DrawPrimitiveUP)(D3DPRIMITIVETYPE type, UINT primitiveCount, CONST void* data, UINT stride) override;
	STDMETHOD(DrawIndexedPrimitiveUP)(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertexCount, UINT primitiveCount,
		CONST void* indices, D3DFORMAT indexFormat, CONST void* data, UINT stride) override;
	STDMETHOD(ProcessVertices)(UINT, UINT, UINT, IDirect3DVertexBuffer8*, DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(CreateVertexShader)(CONST DWORD*, CONST DWORD*, DWORD* handle, DWORD) override { *handle = 0; return D3DERR_INVALIDCALL; }
	STDMETHOD(SetVertexShader)(DWORD handle) override;
	STDMETHOD(GetVertexShader)(DWORD* handle) override { *handle = m_fvf; return D3D_OK; }
	STDMETHOD(DeleteVertexShader)(DWORD) override { return D3D_OK; }
	STDMETHOD(SetVertexShaderConstant)(DWORD, CONST void*, DWORD) override { return D3D_OK; }
	STDMETHOD(GetVertexShaderConstant)(DWORD, void*, DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(GetVertexShaderDeclaration)(DWORD, void*, DWORD*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(GetVertexShaderFunction)(DWORD, void*, DWORD*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(SetStreamSource)(UINT stream, IDirect3DVertexBuffer8* buffer, UINT stride) override;
	STDMETHOD(GetStreamSource)(UINT stream, IDirect3DVertexBuffer8** buffer, UINT* stride) override;
	STDMETHOD(SetIndices)(IDirect3DIndexBuffer8* indices, UINT baseVertex) override;
	STDMETHOD(GetIndices)(IDirect3DIndexBuffer8** indices, UINT* baseVertex) override;
	STDMETHOD(CreatePixelShader)(CONST DWORD*, DWORD* handle) override { *handle = 0; return D3DERR_INVALIDCALL; }
	STDMETHOD(SetPixelShader)(DWORD) override { return D3D_OK; }
	STDMETHOD(GetPixelShader)(DWORD* handle) override { *handle = 0; return D3D_OK; }
	STDMETHOD(DeletePixelShader)(DWORD) override { return D3D_OK; }
	STDMETHOD(SetPixelShaderConstant)(DWORD, CONST void*, DWORD) override { return D3D_OK; }
	STDMETHOD(GetPixelShaderConstant)(DWORD, void*, DWORD) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(GetPixelShaderFunction)(DWORD, void*, DWORD*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(DrawRectPatch)(UINT, CONST float*, CONST D3DRECTPATCH_INFO*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(DrawTriPatch)(UINT, CONST float*, CONST D3DTRIPATCH_INFO*) override { return D3DERR_INVALIDCALL; }
	STDMETHOD(DeletePatch)(UINT) override { return D3D_OK; }

	// The modern renderer (dx8modern.h).
	void Set_Light_Sets(unsigned first, unsigned count, const DX8Modern::LightSet* sets) override;
	void Set_Bones(unsigned first, unsigned count, const float* bones) override;
	void Draw_Indexed_Instanced(unsigned type, unsigned minIndex, unsigned vertexCount, unsigned startIndex, unsigned primitiveCount,
		const void* instances, unsigned instanceCount, unsigned kind) override;
	void Draw_Indexed_Sprites(unsigned minIndex, unsigned vertexCount, unsigned startIndex, unsigned primitiveCount,
		IDirect3DBaseTexture8* const* textures, unsigned textureCount) override;

	// The framebuffer that draws into a color surface and a depth surface (either may be null).
	GLuint framebufferOf(WebSurface* color, WebSurface* depth);
	bool hasS3TC() const { return m_s3tc; }
	// Makes the draw framebuffer that of the current targets again, after a read of pixels.
	void restoreFramebuffer();

	/// What a draw call draws, for the profile of a frame: primitives, textures, blending, tests.
	std::string describeDraw(UINT primitiveCount) const;
	/// Whether the next draw is of the 3D world: its vertices are not those of the screen (D3DFVF_XYZRHW), as
	/// the interface draws them.
	bool drawsWorld() const { return (m_fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW; }
	/// The vertices of one draw, given whole to a buffer of their own, which the GL buffer of a dynamic
	/// vertex buffer would be given in parts between draws.
	GLuint streamVertices(const uint8_t* data, size_t bytes);

	// WebGPU (WebGpuDevice.cpp). The number of the submit that the commands being recorded go out with,
	// and the submit of them: a resource that a draw of them used must not be written before it.
	uint64_t gpuBatch() const;
	void gpuSubmit();
	/// A GPU buffer goes: the pass no longer takes it for bound.
	void gpuForgetBuffer(WGPUBuffer buffer);

private:
	struct GpuState;
	struct GpuGeometry;
	void gpuCreate();
	void gpuDestroy();
	void gpuTargetsChanged();
	void gpuBeginPass();
	void gpuEndPass();
	void gpuClearRect(const D3DRECT& rect, DWORD flags, D3DCOLOR color, float z, DWORD stencil);
	bool gpuDraw(const WebVertexLayout& layout, UINT stride, const GpuGeometry& geometry);
	HRESULT gpuDrawPrimitive(D3DPRIMITIVETYPE type, UINT startVertex, UINT primitiveCount);
	HRESULT gpuDrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT startIndex, UINT primitiveCount);
	void gpuDrawIndexedInstanced(D3DPRIMITIVETYPE type, UINT startIndex, UINT primitiveCount, const void* instances, UINT instanceCount, unsigned kind);
	void gpuSetLightSets(unsigned first, unsigned count, const DX8Modern::LightSet* sets);
	void gpuFlushLightSets();
	void gpuSetBones(unsigned first, unsigned count, const float* bones);
	void gpuFlushBones();
	HRESULT gpuDrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitiveCount, const void* data, UINT stride);
	HRESULT gpuDrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertexCount, UINT primitiveCount,
		const void* indices, D3DFORMAT indexFormat, const void* data, UINT stride);
	HRESULT gpuClear(DWORD count, const D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil);
	HRESULT gpuPresent();
	void gpuPresentThroughRamp(WGPUTexture canvas);
	// A copy between surfaces of the GPU; false when either is not one.
	bool gpuCopyRect(WebSurface* source, const RECT& rect, WebSurface* dest, const POINT& at);
	WebFF::Key shaderKey(const WebVertexLayout& layout) const;

	void createBackBuffer(UINT width, UINT height);
	void releaseBackBuffer();
	void resetStates();
	void bindTargets();
	void applyFixedState();
	bool prepareDraw(const WebVertexLayout& layout, GLuint buffer, uintptr_t offset, UINT stride);
	void uploadUniforms(WebFF::Program* program);
	void updateWorldView();
	// The instances of an instanced draw as the shaders read them, 16 floats each: the world-view matrix of each (the
	// product that updateWorldView makes for a draw of Direct3D), then what misc gives.
	const float* instanceRecords(const void* instances, unsigned count, unsigned kind, bool asFloats, uint32_t second);
	void bindLightSets();
	void bindBones();

	IDirect3D8* m_d3d;
	D3DPRESENT_PARAMETERS m_parameters;
	D3DGAMMARAMP m_gammaRamp;
	bool m_s3tc = false;
	bool m_anisotropy = false;

	WebSurface* m_backBuffer = nullptr;
	WebSurface* m_autoDepth = nullptr;
	WebSurface* m_renderTarget = nullptr;
	WebSurface* m_depthTarget = nullptr;
	std::map<std::pair<WebSurface*, WebSurface*>, GLuint> m_framebuffers;
	bool m_targetsDirty = true;
	GLuint m_boundFramebuffer = 0;

	DWORD m_renderStates[256];
	DWORD m_stageStates[8][32];
	IDirect3DBaseTexture8* m_textures[8] = {};
	D3DMATRIX m_world, m_view, m_projection, m_textureMatrices[8];
	D3DMATRIX m_worldView;
	bool m_worldViewDirty = true;
	D3DVIEWPORT8 m_viewport;
	bool m_viewportDirty = true;
	D3DMATERIAL8 m_material;
	D3DLIGHT8 m_lights[8];
	BOOL m_lightEnabled[8] = {};
#if RTS_ANDROID
	// TheSuperHackers @performance tedovichka 15/11/2026 The Android app: a generation for each light, so that a program
	// gets only the lights that changed since it had them (uploadUniforms).
	uint32_t m_lightGeneration[8] = {};
#endif
	WebVertexBuffer* m_stream = nullptr;
	UINT m_streamStride = 0;
	WebIndexBuffer* m_indices = nullptr;
	UINT m_baseVertex = 0;
	DWORD m_fvf = 0;
	uint32_t m_generation[WebFF::GROUP_COUNT] = {};
	// TheSuperHackers @performance tedovichka 05/11/2026 The material and the lights as the programs get them, each built
	// once for a generation of its group (uploadUniforms).
	float m_materialBlock[WebFF::MATERIAL_VECTORS * 4] = {};
	uint32_t m_materialBlockGeneration = 0xFFFFFFFF;
	float m_lightingBlock[WebFF::LIGHTING_VECTORS * 4] = {};
	uint32_t m_lightingBlockGeneration = 0xFFFFFFFF;

	GpuState* m_gpu = nullptr;

	// The draw that is prepared is an instanced one (shaderKey): 0, or its DX8Modern::Kind plus one.
	uint8_t m_instancedDraw = 0;
	// The draw that is prepared is one of sprites: the count of its textures (0: a draw of Direct3D), and the textures
	// of its slots. WebGL: the sampler of a stage's states, and a black texture for a slot without one.
	uint8_t m_spriteDraw = 0;
	IDirect3DBaseTexture8* m_spriteTextures[WebFF::SPRITE_TEXTURES] = {};
	GLuint stageSampler(const DWORD* tss, bool mips, bool count);
	GLuint m_blankTexture = 0;
	std::vector<float> m_instanceRecords;
	// WebGL: the buffer of the instances of a draw, and the light sets of the frame as a texture of floats, whose rows
	// from m_lightSetDirtyFirst to m_lightSetDirtyLast GL has not yet.
	GLuint m_instanceBuffer = 0;
	bool m_instanceArrays = false;
	GLuint m_lightSetTexture = 0;
	int m_lightSetRows = 0, m_lightSetRowsGiven = 0;
	std::vector<float> m_lightSetData;
	int m_lightSetDirtyFirst = 0, m_lightSetDirtyLast = -1;
	// WebGL: the bones of the frame as a texture of floats, whose bones from m_boneDirtyFirst to m_boneDirtyLast GL has
	// not yet.
	GLuint m_boneTexture = 0;
	int m_boneRows = 0, m_boneRowsGiven = 0;
	std::vector<float> m_boneData;
	int m_boneDirtyFirst = 0, m_boneDirtyLast = -1;

	GLuint m_vao = 0;
	GLuint m_userVertices = 0, m_userIndices = 0;
	GLuint m_currentProgram = 0;
	WebFF::Key m_lastKey = {};
	WebFF::Program* m_lastProgram = nullptr;
	std::map<uint32_t, GLuint> m_samplers;

	// What GL has, so that each draw sets only what changed.
	struct GLState
	{
		int blend = -1;
		GLenum blendSrc = 0, blendDst = 0, blendEquation = 0;
		int depthTest = -1, depthWrite = -1;
		GLenum depthFunc = 0;
		int cull = -1;
		GLenum cullFace = 0;
		int stencil = -1;
		GLenum stencilFunc = 0, stencilFail = 0, stencilZFail = 0, stencilPass = 0;
		GLint stencilRef = -1;
		GLuint stencilMask = 0, stencilWriteMask = 0;
		int colorMask = -1;
		int polygonOffset = -1;
		float offsetUnits = 0.0f;
		GLuint attributeBuffer = 0;
		uintptr_t attributeOffset = ~(uintptr_t)0;
		UINT attributeStride = 0;
		DWORD attributeFvf = 0xFFFFFFFF;
		uint32_t enabledAttributes = 0;
	} m_gl;
};
