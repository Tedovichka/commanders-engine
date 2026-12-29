/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// TheSuperHackers @performance tedovichka 10/11/2026 The render thread of Direct3D 8. The game draws from its one thread,
// and what Direct3D does in each call (DXVK checks and translates the state there before its own thread gets it) took a
// quarter of that thread in a large battle. This device stands in for the one of Direct3D: the game's thread only writes
// the calls into a ring, and a thread of their own makes them on the real device, one frame behind at most.
//
// - The calls that set state, draw and present are queued with copies of what they point to, and with a reference to
//   each object they name, which the thread releases after the call.
// - What the game reads back comes from copies of the state kept here (render states, transforms, the render target),
//   or waits until the thread has made every call before it (a sync), then asks the real device.
// - The vertex and index buffers stand in for those of Direct3D too. Their locks give memory of a staging ring, whose
//   bytes go into the real buffer on the thread, in order with the draws. A lock without DISCARD or NOOVERWRITE after
//   the first one keeps what the game does not write (the terrain writes a few vertices of a locked tile), so such a
//   buffer gets a copy of its own here, read from the real one once.
// - The textures and the surfaces are those of Direct3D: the game locks them directly. The real device is made with
//   D3DCREATE_MULTITHREADED for that, and a texture written while the frame before still draws shows the new pixels
//   in it at most.
//
// The browser (the engine with threads): the objects of WebGPU and the contexts of WebGL belong to the worker that made
// them, so the render thread is a pthread whose worker gets the canvas and asks for a device of WebGPU of its own or makes
// the context of WebGL2 there, before the device of WebD3D8 is made on it (StartThread). Every call that reaches the real device runs there: those that the game waits
// for too (Call). The textures and the surfaces of WebD3D8 keep their pixels on the CPU, which the game locks from its
// thread; what it wrote reaches the render thread at the unlock, in order with the draws, and the objects of WebD3D8 go
// on the render thread (DeferToThread). A frame shows when the worker of the render thread goes back to its event loop:
// the thread runs the calls in tasks of its own, each up to a Present, and goes back to the event loop when the game
// gives it nothing for a while, from where the game's next call wakes it with a message.

#include "dx8threaded.h"

// TheSuperHackers @performance tedovichka 15/11/2026 The Android app: the device of WebD3D8 and its context of EGL live on
// the render thread as in the browser (StartThread starts the thread, the context and the device are made on it, and
// every call that reaches the device runs there), with the thread and the waits of the native build. The device's calls
// and the GL driver were two thirds of the engine's thread in a big battle on a tablet.
#if defined(__EMSCRIPTEN__) || RTS_ANDROID
#define DX8T_DEVICE_ON_THREAD 1
#else
#define DX8T_DEVICE_ON_THREAD 0
#endif
// TheSuperHackers @feature tedovichka 17/11/2026 The engine's own device (web/device, on a native WebGPU) under the
// native render thread: the Windows engine has it beside d3d8.dll (RTS_NATIVE_WEBGPU), and the macOS app (macos/) has
// no other device.
#if defined(RTS_NATIVE_WEBGPU) || RTS_MACOS
#define DX8T_OWN_DEVICE 1
#else
#define DX8T_OWN_DEVICE 0
#endif

#if RTS_LINUX_SERVER || (defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__))

bool DX8Threaded::Requested()
{
	return false;
}

IDirect3DDevice8* DX8Threaded::Wrap(IDirect3DDevice8* device)
{
	return device;
}

#ifdef __EMSCRIPTEN__
bool DX8Threaded::StartThread(bool* gpu)
{
	*gpu = false;
	return false;
}

void DX8Threaded::RunOnThread(void (*work)(void*), void* context)
{
	work(context);
}

bool DX8Threaded::DeferToThread(void (*)(void*), void*)
{
	return false;
}

IDirect3DDevice8* DX8Threaded::Device()
{
	return nullptr;
}
#endif

#else

#include "WWLib/always.h"
#include <windows.h>
#include "d3d8.h"
#include "dx8modern.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <new>
#include <thread>
#include <type_traits>
#include <vector>

#if RTS_ANDROID || RTS_MACOS
#include <pthread.h>
#endif
#if RTS_MACOS
#include <pthread/qos.h>
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <climits>
#include <pthread.h>

extern "C" {
// web_library.js. The game's thread: whether the page asked for the render thread (with WebGPU and the canvas here); the
// canvas and a port to wake the thread go to the thread's worker (0 when that worker is not there); a message on the
// port wakes the thread in its event loop.
int web_render_thread_requested();
int web_render_thread_give(void* thread);
void web_render_wake();
// The render thread: its worker waits for the canvas and the port, asks for its device of WebGPU and calls ready(1 or 0),
// then pump() in each of its tasks, at once again when it returned 1.
void web_render_thread_listen(int (*pump)(), void (*ready)(int));
}
#endif

// The browser's headers of Windows have no E_POINTER.
#ifndef E_POINTER
#define E_POINTER ((HRESULT)0x80004003L)
#endif

// The methods of d3d8.h are declared nothrow; these throw nothing either, which clang wants said for each.
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wmicrosoft-exception-spec"
#endif

extern void (*DX8Wrapper_Log)(const char* line);

namespace
{

#if defined(__EMSCRIPTEN__) || RTS_ANDROID
// The memory of a page, or of a tablet, is dearer: half as much.
constexpr uint32_t RING_SIZE = uint32_t(8) << 20;
constexpr uint64_t STAGING_SIZE = uint64_t(16) << 20;
#else
constexpr uint32_t RING_SIZE = uint32_t(16) << 20;
constexpr uint64_t STAGING_SIZE = uint64_t(32) << 20;
#endif
constexpr uint32_t RING_MASK = RING_SIZE - 1;
constexpr uint64_t STAGING_MASK = STAGING_SIZE - 1;
// What a call may copy into the ring (the data of DrawPrimitiveUP); more goes to the real device after a sync.
constexpr uint32_t MAX_INLINE_BYTES = uint32_t(4) << 20;
// The pauses each side spins before it sleeps: some tens of microseconds.
constexpr int CONSUMER_SPINS = 4000;
constexpr int PRODUCER_SPINS = 4000;
// A line of the counters in the log every so many frames: some 30 seconds in the browser.
#ifdef __EMSCRIPTEN__
constexpr uint32_t STATS_FRAMES = 900;
#else
constexpr uint32_t STATS_FRAMES = 3600;
#endif

#ifdef __EMSCRIPTEN__
// How long the render thread waits for calls before it goes back to its event loop, and how often the game's thread,
// while it waits for the render thread, runs what that thread asked of it (its printf goes through the file system,
// which is the game's thread's).
constexpr double PARK_AFTER_MS = 4.0;
constexpr double PRODUCER_SLICE_MS = 1.0;
// The spin of the render thread before it sleeps, by the clock: a load of wasm is a nanosecond, not the tens of a pause.
constexpr double CONSUMER_SPIN_MS = 0.05;
#endif

void ThreadLog(const char* format, ...)
{
#if !defined(__EMSCRIPTEN__) && !RTS_ANDROID && !RTS_MACOS
	if (DX8Wrapper_Log == nullptr)
		return;
#endif
	char line[512];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof(line), format, args);
	va_end(args);
#if defined(__EMSCRIPTEN__) || RTS_ANDROID || RTS_MACOS
	printf("%s\n", line);
#else
	DX8Wrapper_Log(line);
#endif
}

// A pause in a loop that spins: wasm has no instruction for it.
inline void SpinPause()
{
#ifndef __EMSCRIPTEN__
	YieldProcessor();
#endif
}

inline uint32_t Align8(size_t bytes)
{
	return uint32_t((bytes + 7) & ~size_t(7));
}

// The offsets in the ring and the numbers of the calls are of 32 bits and wrap, so they compare by their difference:
// an atomic of 64 bits costs a locked cmpxchg8b on this 32-bit target, and one a call took 2% of the game's thread.
inline bool Reached(uint32_t count, uint32_t target)
{
	return int32_t(count - target) >= 0;
}

UINT VertexCount(D3DPRIMITIVETYPE type, UINT primitives)
{
	switch (type)
	{
	case D3DPT_POINTLIST: return primitives;
	case D3DPT_LINELIST: return primitives * 2;
	case D3DPT_LINESTRIP: return primitives + 1;
	case D3DPT_TRIANGLELIST: return primitives * 3;
	case D3DPT_TRIANGLESTRIP: return primitives + 2;
	case D3DPT_TRIANGLEFAN: return primitives + 2;
	default: return 0;
	}
}

// The bytes of a pixel of the formats a copy by locks takes; 0 for the others (the compressed ones among them).
UINT BytesPerPixel(D3DFORMAT format)
{
	switch (format)
	{
	case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
		return 4;
	case D3DFMT_R8G8B8:
		return 3;
	case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
	case D3DFMT_A8R3G3B2: case D3DFMT_A8L8: case D3DFMT_A8P8:
		return 2;
	case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_P8: case D3DFMT_R3G3B2: case D3DFMT_A4L4:
		return 1;
	default:
		return 0;
	}
}

// CopyRects between two surfaces the CPU may lock, as Direct3D makes it: without rectangles the whole source, without
// points each rectangle where it was. False, and nothing done, for what this does not take.
bool CopyOnCpu(IDirect3DSurface8* source, const D3DSURFACE_DESC& sourceDesc, CONST RECT* rects, UINT count,
	IDirect3DSurface8* dest, const D3DSURFACE_DESC& destDesc, CONST POINT* points)
{
	const UINT pixel = BytesPerPixel(sourceDesc.Format);
	if (pixel == 0 || sourceDesc.Format != destDesc.Format)
		return false;
	const RECT whole = { 0, 0, LONG(sourceDesc.Width), LONG(sourceDesc.Height) };
	const UINT copies = rects != nullptr ? count : 1;
	for (UINT i = 0; i < copies; ++i)
	{
		const RECT& from = rects != nullptr ? rects[i] : whole;
		const POINT to = points != nullptr ? points[i] : POINT{ from.left, from.top };
		if (from.left < 0 || from.top < 0 || from.right > LONG(sourceDesc.Width) || from.bottom > LONG(sourceDesc.Height)
			|| from.left >= from.right || from.top >= from.bottom || to.x < 0 || to.y < 0
			|| to.x + (from.right - from.left) > LONG(destDesc.Width) || to.y + (from.bottom - from.top) > LONG(destDesc.Height))
			return false;
	}
	D3DLOCKED_RECT read;
	if (FAILED(source->LockRect(&read, nullptr, D3DLOCK_READONLY)))
		return false;
	bool done = true;
	for (UINT i = 0; i < copies && done; ++i)
	{
		const RECT& from = rects != nullptr ? rects[i] : whole;
		const POINT to = points != nullptr ? points[i] : POINT{ from.left, from.top };
		const LONG width = from.right - from.left;
		const LONG height = from.bottom - from.top;
		RECT area = { to.x, to.y, to.x + width, to.y + height };
		D3DLOCKED_RECT write;
		if (FAILED(dest->LockRect(&write, &area, 0)))
		{
			done = i > 0;	// a part copied already: the rest is lost, as a failed copy of Direct3D leaves it
			break;
		}
		const uint8_t* row = static_cast<const uint8_t*>(read.pBits) + from.top * read.Pitch + from.left * LONG(pixel);
		uint8_t* out = static_cast<uint8_t*>(write.pBits);
		for (LONG y = 0; y < height; ++y)
			memcpy(out + y * write.Pitch, row + y * read.Pitch, size_t(width) * pixel);
		dest->UnlockRect();
	}
	source->UnlockRect();
	return done;
}

enum Op : uint16_t
{
	OP_WRAP,
	OP_RENDER_STATE,
	OP_TEXTURE_STAGE_STATE,
	OP_TRANSFORM,
	OP_MULTIPLY_TRANSFORM,
	OP_TEXTURE,
	OP_STREAM_SOURCE,
	OP_INDICES,
	OP_VERTEX_SHADER,
	OP_PIXEL_SHADER,
	OP_VERTEX_SHADER_CONSTANT,
	OP_PIXEL_SHADER_CONSTANT,
	OP_VIEWPORT,
	OP_MATERIAL,
	OP_LIGHT,
	OP_LIGHT_ENABLE,
	OP_CLIP_PLANE,
	OP_RENDER_TARGET,
	OP_CLEAR,
	OP_DRAW,
	OP_DRAW_INDEXED,
	OP_DRAW_UP,
	OP_DRAW_INDEXED_UP,
	OP_BEGIN_SCENE,
	OP_END_SCENE,
	OP_PRESENT,
	OP_DELETE_VERTEX_SHADER,
	OP_DELETE_PIXEL_SHADER,
	OP_GAMMA_RAMP,
	OP_PALETTE_ENTRIES,
	OP_CURRENT_TEXTURE_PALETTE,
	OP_CLIP_STATUS,
	OP_COPY_RECTS,
	OP_UPLOAD_VERTICES,
	OP_UPLOAD_INDICES,
	OP_CALL,
	// TheSuperHackers @feature tedovichka 16/11/2026 The draws of the modern renderer (dx8modern.h), for a real device
	// that has them.
	OP_MODERN_LIGHT_SETS,
	OP_MODERN_DRAW_INSTANCED,
	OP_MODERN_BONES,
	OP_MODERN_DRAW_SPRITES,
};

// A call in the ring: its header, then what it needs, then the bytes it points to. Every size is a multiple of 8.
struct Cmd
{
	uint16_t op;
	uint16_t pad;
	uint32_t size;
};

struct CmdRenderState : Cmd { DWORD state; DWORD value; };
struct CmdStageState : Cmd { DWORD stage; DWORD type; DWORD value; };
struct CmdTransform : Cmd { DWORD state; D3DMATRIX matrix; };
struct CmdTexture : Cmd { DWORD stage; IDirect3DBaseTexture8* texture; };
struct CmdStream : Cmd { UINT stream; UINT stride; IDirect3DVertexBuffer8* buffer; };
struct CmdIndices : Cmd { UINT base; IDirect3DIndexBuffer8* buffer; };
struct CmdHandle : Cmd { DWORD handle; };
struct CmdConstants : Cmd { DWORD reg; DWORD count; };	// then count * 4 floats
struct CmdViewport : Cmd { D3DVIEWPORT8 viewport; };
struct CmdMaterial : Cmd { D3DMATERIAL8 material; };
struct CmdLight : Cmd { DWORD index; D3DLIGHT8 light; };
struct CmdLightEnable : Cmd { DWORD index; BOOL enable; };
struct CmdClipPlane : Cmd { DWORD index; float plane[4]; };
struct CmdTargets : Cmd { IDirect3DSurface8* target; IDirect3DSurface8* depth; };
struct CmdClear : Cmd { DWORD count; DWORD flags; D3DCOLOR color; float z; DWORD stencil; };	// then the rectangles
struct CmdDraw : Cmd { DWORD type; UINT start; UINT count; };
struct CmdDrawIndexed : Cmd { DWORD type; UINT minIndex; UINT vertices; UINT startIndex; UINT count; };
struct CmdDrawUP : Cmd { DWORD type; UINT count; UINT stride; };	// then the vertices
struct CmdDrawIndexedUP : Cmd { DWORD type; UINT minIndex; UINT vertices; UINT count; DWORD format; UINT stride; UINT indexBytes; };	// then the indices, then the vertices at 8
struct CmdPresent : Cmd { HWND window; BOOL hasSource; BOOL hasDest; RECT source; RECT dest; };
struct CmdGamma : Cmd { DWORD flags; D3DGAMMARAMP ramp; };
struct CmdPalette : Cmd { UINT number; PALETTEENTRY entries[256]; };
struct CmdClipStatus : Cmd { D3DCLIPSTATUS8 status; };
struct CmdCopyRects : Cmd { IDirect3DSurface8* source; IDirect3DSurface8* dest; UINT count; BOOL hasRects; BOOL hasPoints; };	// then the rectangles, then the points
struct CmdUpload : Cmd { IUnknown* buffer; UINT offset; UINT lockSize; UINT length; DWORD flags; const uint8_t* data; BOOL owned; };	// owned: data was malloc'd for it
struct CmdCall : Cmd { void (*work)(void*); void* context; };
struct CmdModernLightSets : Cmd { UINT first; UINT count; };	// then the light sets
struct CmdModernBones : Cmd { UINT first; UINT count; };	// then the bones, 12 floats each
struct CmdModernDraw : Cmd { DWORD type; UINT minIndex; UINT vertices; UINT startIndex; UINT count; UINT instances; UINT kind; UINT pad; };	// then the instances
struct CmdModernSprites : Cmd { UINT minIndex; UINT vertices; UINT startIndex; UINT count; UINT textures; UINT pad;
	IDirect3DBaseTexture8* texture[DX8Modern::MAX_SPRITE_TEXTURES]; };

template <class T>
inline const uint8_t* Payload(const T* cmd)
{
	return reinterpret_cast<const uint8_t*>(cmd) + sizeof(T);
}

template <class T>
inline uint8_t* Payload(T* cmd)
{
	return reinterpret_cast<uint8_t*>(cmd) + sizeof(T);
}

enum SyncReason
{
	SYNC_GET,
	SYNC_LOCK,
	SYNC_SHADOW,
	SYNC_COPY,
	SYNC_CREATE,
	SYNC_RESET,
	SYNC_RING,
	SYNC_STAGING,
	SYNC_OTHER,
	SYNC_COUNT
};

const char* const SyncNames[SYNC_COUNT] = { "get", "lock", "copy of a buffer", "copy", "create", "reset", "ring", "staging", "other" };

// The bytes of the staging ring that one lock took: free again once the upload numbered seq has run.
struct Span
{
	uint64_t end;
	uint32_t seq;
	bool open;
};

class ThreadedDevice;
#if DX8T_OWN_DEVICE
// TheSuperHackers @feature tedovichka 17/11/2026 The Windows engine's own device (web/device, on a native WebGPU) under
// the render thread: the device that queues for it, while it runs. The device of the browser port asks for what its
// objects need of the thread (DX8Threaded::RunOnThread, DeferToThread, Device), as it does in the browser: its textures
// and surfaces keep their pixels on the CPU, which the game locks from its thread, and what touches the GPU for them
// goes to the render thread in order with the draws. The device itself is made on the game's thread before the thread
// starts, and the calls that the game waits for run there once the thread has made every call before them (Call):
// the two threads never run the device at once.
ThreadedDevice* theOwnThreaded = nullptr;
#endif

enum LockKind : uint8_t
{
	LOCK_STAGED,		// staging memory, uploaded at the unlock
	LOCK_COPY,			// the buffer's copy here, uploaded at the unlock
	LOCK_COPY_READ,		// the buffer's copy here, read only
	LOCK_DIRECT,		// the real buffer, after a sync
	LOCK_HEAP			// memory of its own, uploaded at the unlock (the browser, where no lock reaches the real buffer)
};

struct LockRegion
{
	LockKind kind;
	DWORD flags;
	UINT offset;
	UINT lockSize;
	UINT length;
	uint8_t* data;
	Span* span;
};

template <class Interface, class Desc, Op UploadOp>
class ThreadedBuffer final : public Interface
{
public:
	ThreadedBuffer(ThreadedDevice* device, Interface* real);
	~ThreadedBuffer();

	Interface* Real() const { return m_real; }
	static Interface* Unwrap(Interface* buffer);

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
	ULONG STDMETHODCALLTYPE AddRef() override;
	ULONG STDMETHODCALLTYPE Release() override;

	HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice8** device) override;
	HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID guid, CONST void* data, DWORD size, DWORD flags) override { return m_real->SetPrivateData(guid, data, size, flags); }
	HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID guid, void* data, DWORD* size) override { return m_real->GetPrivateData(guid, data, size); }
	HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID guid) override { return m_real->FreePrivateData(guid); }
	DWORD STDMETHODCALLTYPE SetPriority(DWORD priority) override { return m_real->SetPriority(priority); }
	DWORD STDMETHODCALLTYPE GetPriority() override { return m_real->GetPriority(); }
	void STDMETHODCALLTYPE PreLoad() override { m_real->PreLoad(); }
	D3DRESOURCETYPE STDMETHODCALLTYPE GetType() override { return m_real->GetType(); }

	HRESULT STDMETHODCALLTYPE Lock(UINT offset, UINT size, BYTE** data, DWORD flags) override;
	HRESULT STDMETHODCALLTYPE Unlock() override;
	HRESULT STDMETHODCALLTYPE GetDesc(Desc* desc) override;

private:
	bool MakeCopy();
	HRESULT LockDirect(LockRegion& region, BYTE** data);

	static void* s_vtable;

	ThreadedDevice* m_device;
	Interface* m_real;
	std::atomic<ULONG> m_refs;
	Desc m_desc;
	uint8_t* m_copy;			// what the buffer holds, kept here once a lock must keep what it does not write
	bool m_everLocked;
	std::vector<LockRegion> m_locks;
};

template <class Interface, class Desc, Op UploadOp>
void* ThreadedBuffer<Interface, Desc, UploadOp>::s_vtable = nullptr;

typedef ThreadedBuffer<IDirect3DVertexBuffer8, D3DVERTEXBUFFER_DESC, OP_UPLOAD_VERTICES> ThreadedVertexBuffer;
typedef ThreadedBuffer<IDirect3DIndexBuffer8, D3DINDEXBUFFER_DESC, OP_UPLOAD_INDICES> ThreadedIndexBuffer;

template <class T>
inline void Hold(T*& slot, T* object)
{
	if (object != nullptr)
		object->AddRef();
	if (slot != nullptr)
		slot->Release();
	slot = object;
}

class ThreadedDevice final : public IDirect3DDevice8
{
public:
	explicit ThreadedDevice(IDirect3DDevice8* real);
	bool Start();

	// The game's thread.
	void Sync(SyncReason reason);
	// The work against the real device, with every call before it made: on the game's thread after a sync, where Direct3D
	// takes calls from any thread; on the render thread in the browser, where the device belongs to that thread alone.
	template <class F>
	auto Call(SyncReason reason, F&& work) -> decltype(work());
	void RunOnThread(void (*work)(void*), void* context, SyncReason reason);
	// The work on the render thread, in order with the calls, without waiting for it.
	void Defer(void (*work)(void*), void* context);
	void RecordUploadOwned(Op op, IUnknown* buffer, const LockRegion& region, uint8_t* data);
	uint8_t* StagingAlloc(UINT length, Span** span);
	void RecordUpload(Op op, IUnknown* buffer, const LockRegion& region, const uint8_t* data, Span* span);
	void AddCopyBytes(UINT bytes) { m_copyBytes += bytes; }
	uint32_t Submitted() const { return m_submitted; }
	void BufferMade() { ++m_buffers; }
	void BufferGone();

	// TheSuperHackers @feature tedovichka 16/11/2026 The draws of the modern renderer (dx8modern.h), when the real device
	// has them: queued as the calls of Direct3D are, with copies of the light sets and the instances.
	void ModernLightSets(unsigned first, unsigned count, const DX8Modern::LightSet* sets);
	void ModernBones(unsigned first, unsigned count, const float* bones);
	void ModernDrawSprites(unsigned minIndex, unsigned vertices, unsigned startIndex, unsigned count,
		IDirect3DBaseTexture8* const* textures, unsigned textureCount);
	void ModernDrawInstanced(unsigned type, unsigned minIndex, unsigned vertices, unsigned startIndex, unsigned count,
		const void* instances, unsigned instanceCount, unsigned kind);
	// Says that this device has them, once the real one is known.
	void RegisterModern();

	/*** IUnknown methods ***/
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
	ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }
	ULONG STDMETHODCALLTYPE Release() override;

	/*** IDirect3DDevice8 methods ***/
	HRESULT STDMETHODCALLTYPE TestCooperativeLevel() override { return m_real->TestCooperativeLevel(); }
	UINT STDMETHODCALLTYPE GetAvailableTextureMem() override { return m_real->GetAvailableTextureMem(); }
	HRESULT STDMETHODCALLTYPE ResourceManagerDiscardBytes(DWORD bytes) override { return Call(SYNC_OTHER, [&]() { return m_real->ResourceManagerDiscardBytes(bytes); }); }
	HRESULT STDMETHODCALLTYPE GetDirect3D(IDirect3D8** d3d) override { return m_real->GetDirect3D(d3d); }
	HRESULT STDMETHODCALLTYPE GetDeviceCaps(D3DCAPS8* caps) override { return m_real->GetDeviceCaps(caps); }
	HRESULT STDMETHODCALLTYPE GetDisplayMode(D3DDISPLAYMODE* mode) override { return m_real->GetDisplayMode(mode); }
	HRESULT STDMETHODCALLTYPE GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* parameters) override { return m_real->GetCreationParameters(parameters); }
	HRESULT STDMETHODCALLTYPE SetCursorProperties(UINT x, UINT y, IDirect3DSurface8* bitmap) override { return m_real->SetCursorProperties(x, y, bitmap); }
	void STDMETHODCALLTYPE SetCursorPosition(UINT x, UINT y, DWORD flags) override { m_real->SetCursorPosition(x, y, flags); }
	BOOL STDMETHODCALLTYPE ShowCursor(BOOL show) override { return m_real->ShowCursor(show); }
	HRESULT STDMETHODCALLTYPE CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS* parameters, IDirect3DSwapChain8** swapChain) override;
	HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS* parameters) override;
	HRESULT STDMETHODCALLTYPE Present(CONST RECT* source, CONST RECT* dest, HWND window, CONST RGNDATA* dirty) override;
	HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, IDirect3DSurface8** surface) override { return m_real->GetBackBuffer(index, type, surface); }
	HRESULT STDMETHODCALLTYPE GetRasterStatus(D3DRASTER_STATUS* status) override { return m_real->GetRasterStatus(status); }
	void STDMETHODCALLTYPE SetGammaRamp(DWORD flags, CONST D3DGAMMARAMP* ramp) override;
	void STDMETHODCALLTYPE GetGammaRamp(D3DGAMMARAMP* ramp) override { Call(SYNC_GET, [&]() { m_real->GetGammaRamp(ramp); return 0; }); }
	HRESULT STDMETHODCALLTYPE CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture8** texture) override
	{ return m_real->CreateTexture(width, height, levels, usage, format, pool, texture); }
	HRESULT STDMETHODCALLTYPE CreateVolumeTexture(UINT width, UINT height, UINT depth, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DVolumeTexture8** texture) override
	{ return m_real->CreateVolumeTexture(width, height, depth, levels, usage, format, pool, texture); }
	HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT edge, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DCubeTexture8** texture) override
	{ return m_real->CreateCubeTexture(edge, levels, usage, format, pool, texture); }
	HRESULT STDMETHODCALLTYPE CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8** buffer) override;
	HRESULT STDMETHODCALLTYPE CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer8** buffer) override;
	HRESULT STDMETHODCALLTYPE CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE multiSample, BOOL lockable, IDirect3DSurface8** surface) override
	{ return m_real->CreateRenderTarget(width, height, format, multiSample, lockable, surface); }
	HRESULT STDMETHODCALLTYPE CreateDepthStencilSurface(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE multiSample, IDirect3DSurface8** surface) override
	{ return m_real->CreateDepthStencilSurface(width, height, format, multiSample, surface); }
	HRESULT STDMETHODCALLTYPE CreateImageSurface(UINT width, UINT height, D3DFORMAT format, IDirect3DSurface8** surface) override
	{ return m_real->CreateImageSurface(width, height, format, surface); }
	HRESULT STDMETHODCALLTYPE CopyRects(IDirect3DSurface8* source, CONST RECT* rects, UINT count, IDirect3DSurface8* dest, CONST POINT* points) override;
	HRESULT STDMETHODCALLTYPE UpdateTexture(IDirect3DBaseTexture8* source, IDirect3DBaseTexture8* dest) override { return Call(SYNC_COPY, [&]() { return m_real->UpdateTexture(source, dest); }); }
	HRESULT STDMETHODCALLTYPE GetFrontBuffer(IDirect3DSurface8* dest) override { return Call(SYNC_COPY, [&]() { return m_real->GetFrontBuffer(dest); }); }
	HRESULT STDMETHODCALLTYPE SetRenderTarget(IDirect3DSurface8* target, IDirect3DSurface8* depth) override;
	HRESULT STDMETHODCALLTYPE GetRenderTarget(IDirect3DSurface8** target) override;
	HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(IDirect3DSurface8** depth) override;
	HRESULT STDMETHODCALLTYPE BeginScene() override;
	HRESULT STDMETHODCALLTYPE EndScene() override;
	HRESULT STDMETHODCALLTYPE Clear(DWORD count, CONST D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override;
	HRESULT STDMETHODCALLTYPE SetTransform(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix) override;
	HRESULT STDMETHODCALLTYPE GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX* matrix) override;
	HRESULT STDMETHODCALLTYPE MultiplyTransform(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix) override;
	HRESULT STDMETHODCALLTYPE SetViewport(CONST D3DVIEWPORT8* viewport) override;
	HRESULT STDMETHODCALLTYPE GetViewport(D3DVIEWPORT8* viewport) override;
	HRESULT STDMETHODCALLTYPE SetMaterial(CONST D3DMATERIAL8* material) override;
	HRESULT STDMETHODCALLTYPE GetMaterial(D3DMATERIAL8* material) override;
	HRESULT STDMETHODCALLTYPE SetLight(DWORD index, CONST D3DLIGHT8* light) override;
	HRESULT STDMETHODCALLTYPE GetLight(DWORD index, D3DLIGHT8* light) override { return Call(SYNC_GET, [&]() { return m_real->GetLight(index, light); }); }
	HRESULT STDMETHODCALLTYPE LightEnable(DWORD index, BOOL enable) override;
	HRESULT STDMETHODCALLTYPE GetLightEnable(DWORD index, BOOL* enable) override { return Call(SYNC_GET, [&]() { return m_real->GetLightEnable(index, enable); }); }
	HRESULT STDMETHODCALLTYPE SetClipPlane(DWORD index, CONST float* plane) override;
	HRESULT STDMETHODCALLTYPE GetClipPlane(DWORD index, float* plane) override { return Call(SYNC_GET, [&]() { return m_real->GetClipPlane(index, plane); }); }
	HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE state, DWORD value) override;
	HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE state, DWORD* value) override;
	HRESULT STDMETHODCALLTYPE BeginStateBlock() override { ForgetState(); return Call(SYNC_OTHER, [&]() { return m_real->BeginStateBlock(); }); }
	HRESULT STDMETHODCALLTYPE EndStateBlock(DWORD* token) override { ForgetState(); return Call(SYNC_OTHER, [&]() { return m_real->EndStateBlock(token); }); }
	HRESULT STDMETHODCALLTYPE ApplyStateBlock(DWORD token) override { ForgetState(); return Call(SYNC_OTHER, [&]() { return m_real->ApplyStateBlock(token); }); }
	HRESULT STDMETHODCALLTYPE CaptureStateBlock(DWORD token) override { return Call(SYNC_OTHER, [&]() { return m_real->CaptureStateBlock(token); }); }
	HRESULT STDMETHODCALLTYPE DeleteStateBlock(DWORD token) override { return Call(SYNC_OTHER, [&]() { return m_real->DeleteStateBlock(token); }); }
	HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE type, DWORD* token) override { return Call(SYNC_OTHER, [&]() { return m_real->CreateStateBlock(type, token); }); }
	HRESULT STDMETHODCALLTYPE SetClipStatus(CONST D3DCLIPSTATUS8* status) override;
	HRESULT STDMETHODCALLTYPE GetClipStatus(D3DCLIPSTATUS8* status) override { return Call(SYNC_GET, [&]() { return m_real->GetClipStatus(status); }); }
	HRESULT STDMETHODCALLTYPE GetTexture(DWORD stage, IDirect3DBaseTexture8** texture) override { return Call(SYNC_GET, [&]() { return m_real->GetTexture(stage, texture); }); }
	HRESULT STDMETHODCALLTYPE SetTexture(DWORD stage, IDirect3DBaseTexture8* texture) override;
	HRESULT STDMETHODCALLTYPE GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value) override;
	HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) override;
	HRESULT STDMETHODCALLTYPE ValidateDevice(DWORD* passes) override { return Call(SYNC_GET, [&]() { return m_real->ValidateDevice(passes); }); }
	HRESULT STDMETHODCALLTYPE GetInfo(DWORD id, void* info, DWORD size) override { return Call(SYNC_GET, [&]() { return m_real->GetInfo(id, info, size); }); }
	HRESULT STDMETHODCALLTYPE SetPaletteEntries(UINT number, CONST PALETTEENTRY* entries) override;
	HRESULT STDMETHODCALLTYPE GetPaletteEntries(UINT number, PALETTEENTRY* entries) override { return Call(SYNC_GET, [&]() { return m_real->GetPaletteEntries(number, entries); }); }
	HRESULT STDMETHODCALLTYPE SetCurrentTexturePalette(UINT number) override;
	HRESULT STDMETHODCALLTYPE GetCurrentTexturePalette(UINT* number) override { return Call(SYNC_GET, [&]() { return m_real->GetCurrentTexturePalette(number); }); }
	HRESULT STDMETHODCALLTYPE DrawPrimitive(D3DPRIMITIVETYPE type, UINT start, UINT count) override;
	HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertices, UINT startIndex, UINT count) override;
	HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT count, CONST void* data, UINT stride) override;
	HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertices, UINT count, CONST void* indices, D3DFORMAT format, CONST void* data, UINT stride) override;
	HRESULT STDMETHODCALLTYPE ProcessVertices(UINT sourceStart, UINT destIndex, UINT count, IDirect3DVertexBuffer8* dest, DWORD flags) override
	{ return Call(SYNC_OTHER, [&]() { return m_real->ProcessVertices(sourceStart, destIndex, count, ThreadedVertexBuffer::Unwrap(dest), flags); }); }
	HRESULT STDMETHODCALLTYPE CreateVertexShader(CONST DWORD* declaration, CONST DWORD* function, DWORD* handle, DWORD usage) override
	{ return Call(SYNC_CREATE, [&]() { return m_real->CreateVertexShader(declaration, function, handle, usage); }); }
	HRESULT STDMETHODCALLTYPE SetVertexShader(DWORD handle) override;
	HRESULT STDMETHODCALLTYPE GetVertexShader(DWORD* handle) override;
	HRESULT STDMETHODCALLTYPE DeleteVertexShader(DWORD handle) override;
	HRESULT STDMETHODCALLTYPE SetVertexShaderConstant(DWORD reg, CONST void* data, DWORD count) override;
	HRESULT STDMETHODCALLTYPE GetVertexShaderConstant(DWORD reg, void* data, DWORD count) override { return Call(SYNC_GET, [&]() { return m_real->GetVertexShaderConstant(reg, data, count); }); }
	HRESULT STDMETHODCALLTYPE GetVertexShaderDeclaration(DWORD handle, void* data, DWORD* size) override { return Call(SYNC_GET, [&]() { return m_real->GetVertexShaderDeclaration(handle, data, size); }); }
	HRESULT STDMETHODCALLTYPE GetVertexShaderFunction(DWORD handle, void* data, DWORD* size) override { return Call(SYNC_GET, [&]() { return m_real->GetVertexShaderFunction(handle, data, size); }); }
	HRESULT STDMETHODCALLTYPE SetStreamSource(UINT stream, IDirect3DVertexBuffer8* buffer, UINT stride) override;
	HRESULT STDMETHODCALLTYPE GetStreamSource(UINT stream, IDirect3DVertexBuffer8** buffer, UINT* stride) override;
	HRESULT STDMETHODCALLTYPE SetIndices(IDirect3DIndexBuffer8* buffer, UINT base) override;
	HRESULT STDMETHODCALLTYPE GetIndices(IDirect3DIndexBuffer8** buffer, UINT* base) override;
	HRESULT STDMETHODCALLTYPE CreatePixelShader(CONST DWORD* function, DWORD* handle) override { return Call(SYNC_CREATE, [&]() { return m_real->CreatePixelShader(function, handle); }); }
	HRESULT STDMETHODCALLTYPE SetPixelShader(DWORD handle) override;
	HRESULT STDMETHODCALLTYPE GetPixelShader(DWORD* handle) override;
	HRESULT STDMETHODCALLTYPE DeletePixelShader(DWORD handle) override;
	HRESULT STDMETHODCALLTYPE SetPixelShaderConstant(DWORD reg, CONST void* data, DWORD count) override;
	HRESULT STDMETHODCALLTYPE GetPixelShaderConstant(DWORD reg, void* data, DWORD count) override { return Call(SYNC_GET, [&]() { return m_real->GetPixelShaderConstant(reg, data, count); }); }
	HRESULT STDMETHODCALLTYPE GetPixelShaderFunction(DWORD handle, void* data, DWORD* size) override { return Call(SYNC_GET, [&]() { return m_real->GetPixelShaderFunction(handle, data, size); }); }
	HRESULT STDMETHODCALLTYPE DrawRectPatch(UINT handle, CONST float* segments, CONST D3DRECTPATCH_INFO* info) override { return Call(SYNC_OTHER, [&]() { return m_real->DrawRectPatch(handle, segments, info); }); }
	HRESULT STDMETHODCALLTYPE DrawTriPatch(UINT handle, CONST float* segments, CONST D3DTRIPATCH_INFO* info) override { return Call(SYNC_OTHER, [&]() { return m_real->DrawTriPatch(handle, segments, info); }); }
	HRESULT STDMETHODCALLTYPE DeletePatch(UINT handle) override { return Call(SYNC_OTHER, [&]() { return m_real->DeletePatch(handle); }); }

private:
	~ThreadedDevice();

	// The game's thread.
	template <class T>
	T* Record(Op op, uint32_t extra = 0);
	void Commit();
	uint8_t* Reserve(uint32_t size);
	void WaitExecuted(uint32_t target);
	void Kick();
	void WakeConsumer();
	void ForgetState();
	void LogStats(const char* when);
	void Shutdown();

	// The render thread.
	void Run();
	bool IdleUntilWork(uint32_t read);
	void Execute(const Cmd* cmd);
	void NotifyProducer();

#ifdef __EMSCRIPTEN__
public:
	// The browser: the thread starts before the real device exists, which Attach gives it once made on the thread.
	bool StartWeb();
	void Attach(IDirect3DDevice8* real);
	bool GpuStarted() const { return m_gpu; }
	bool Attached() const { return m_real != nullptr; }
	bool OnThread() const { return pthread_equal(pthread_self(), m_pthread) != 0; }
	// The render thread's worker: the canvas came and the device of WebGPU is there (or not), and its tasks.
	void Ready(bool gpu);
	int Pump();

private:
	bool WaitForWork(uint32_t read);
	void WakeParked();
#elif RTS_MACOS
public:
	// The macOS app: the thread is a pthread, for the size of its stack (Start).
	bool OnThread() const { return m_threadStarted && pthread_equal(pthread_self(), m_pthread) != 0; }

private:
	static void* ThreadMain(void* self);
#elif !RTS_ANDROID
public:
	// Whether the caller is the render thread (the Android app has its own, below).
	bool OnThread() const { return std::this_thread::get_id() == m_thread.get_id(); }

private:
#endif
#if RTS_ANDROID
public:
	// The Android app: the thread starts before the real device exists, which Attach gives it once made on the thread.
	bool StartAndroid();
	void Attach(IDirect3DDevice8* real) { m_real = real; }
	bool GpuStarted() const { return false; }
	bool Attached() const { return m_real != nullptr; }
	bool OnThread() const { return m_threadStarted && pthread_equal(pthread_self(), m_pthread) != 0; }

private:
	static void* ThreadMain(void* self);
#endif

	IDirect3DDevice8* m_real;
	std::atomic<ULONG> m_refs;
	std::atomic<ULONG> m_buffers;
	bool m_shutdown;

	// The ring: m_write is the game's, the others are shared. Offsets and counts only grow.
	uint8_t* m_ring;
	uint32_t m_write;
	uint32_t m_consumedSeen;
	uint32_t m_submitted;
	std::atomic<uint32_t> m_published;
	std::atomic<uint32_t> m_consumed;
	std::atomic<uint32_t> m_executed;
	std::atomic<uint32_t> m_waitTarget;
	std::atomic<bool> m_waitArmed;
	std::atomic<bool> m_consumerSleeping;
	std::atomic<bool> m_quit;
#ifdef __EMSCRIPTEN__
	// The browser: where the thread got to between its tasks, whether it went back to its event loop (the game's next
	// call sends it a message then), the word the game's thread sleeps on, and the start.
	uint32_t m_read;
	uint32_t m_readExecuted;
	std::atomic<bool> m_parked;
	std::atomic<uint32_t> m_doneWord;
	std::atomic<uint32_t> m_startedWord;
	bool m_gpu;
	pthread_t m_pthread;
#else
	std::mutex m_wakeMutex;
	std::condition_variable m_wakeCv;
	std::mutex m_waitMutex;
	std::condition_variable m_waitCv;
	std::thread m_thread;
#endif
#if RTS_ANDROID || RTS_MACOS
	pthread_t m_pthread;
	bool m_threadStarted;
#endif
	std::atomic<long> m_presentResult;
	uint32_t m_previousPresent;

	// The staging ring of the locks, in the order they took it.
	uint8_t* m_staging;
	uint64_t m_stagingHead;
	uint64_t m_stagingFree;
	std::deque<Span> m_spans;

	// What the game set, as far as known here.
	DWORD m_renderState[256];
	bool m_renderStateKnown[256];
	DWORD m_stageState[8][32];
	bool m_stageStateKnown[8][32];
	D3DMATRIX m_transform[512];
	bool m_transformKnown[512];
	D3DVIEWPORT8 m_viewport;
	bool m_viewportKnown;
	D3DMATERIAL8 m_material;
	bool m_materialKnown;
	DWORD m_vertexShader;
	bool m_vertexShaderKnown;
	DWORD m_pixelShader;
	bool m_pixelShaderKnown;
	IDirect3DSurface8* m_renderTarget;
	bool m_renderTargetKnown;
	IDirect3DSurface8* m_depthStencil;
	bool m_depthStencilKnown;
	ThreadedVertexBuffer* m_streams[16];
	UINT m_strides[16];
	ThreadedIndexBuffer* m_indices;
	UINT m_baseVertex;

	// The counters of the log.
	uint32_t m_frames;
	uint32_t m_syncs[SYNC_COUNT];
	uint64_t m_stagedBytes;
	uint64_t m_copyBytes;
	uint64_t m_waitNanos;
	uint64_t m_frameCommands;
	uint32_t m_cpuCopies;
	std::chrono::steady_clock::time_point m_statsSince;
	bool m_warnedSwapChain;

	// The interface of the modern renderer that the game calls, and the real device's (null when it has none).
	struct Modern final : public DX8Modern::Device
	{
		ThreadedDevice* owner = nullptr;
		void Set_Light_Sets(unsigned first, unsigned count, const DX8Modern::LightSet* sets) override
		{ owner->ModernLightSets(first, count, sets); }
		void Set_Bones(unsigned first, unsigned count, const float* bones) override
		{ owner->ModernBones(first, count, bones); }
		void Draw_Indexed_Instanced(unsigned type, unsigned minIndex, unsigned vertices, unsigned startIndex, unsigned count,
			const void* instances, unsigned instanceCount, unsigned kind) override
		{ owner->ModernDrawInstanced(type, minIndex, vertices, startIndex, count, instances, instanceCount, kind); }
		void Draw_Indexed_Sprites(unsigned minIndex, unsigned vertices, unsigned startIndex, unsigned count,
			IDirect3DBaseTexture8* const* textures, unsigned textureCount) override
		{ owner->ModernDrawSprites(minIndex, vertices, startIndex, count, textures, textureCount); }
	};
	Modern m_modern;
	DX8Modern::Device* m_realModern = nullptr;
};

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// The device: the game's side.

ThreadedDevice::ThreadedDevice(IDirect3DDevice8* real) :
	m_real(real),
	m_refs(1),
	m_buffers(0),
	m_shutdown(false),
	m_ring(nullptr),
	m_write(0),
	m_consumedSeen(0),
	m_submitted(0),
	m_published(0),
	m_consumed(0),
	m_executed(0),
	m_waitTarget(0),
	m_waitArmed(false),
	m_consumerSleeping(false),
	m_quit(false),
#ifdef __EMSCRIPTEN__
	m_read(0),
	m_readExecuted(0),
	m_parked(true),
	m_doneWord(0),
	m_startedWord(0),
	m_gpu(false),
	m_pthread(0),
#endif
#if RTS_ANDROID || RTS_MACOS
	m_pthread(),
	m_threadStarted(false),
#endif
	m_presentResult(D3D_OK),
	m_previousPresent(0),
	m_staging(nullptr),
	m_stagingHead(0),
	m_stagingFree(0),
	m_viewportKnown(false),
	m_materialKnown(false),
	m_vertexShader(0),
	m_vertexShaderKnown(false),
	m_pixelShader(0),
	m_pixelShaderKnown(false),
	m_renderTarget(nullptr),
	m_renderTargetKnown(false),
	m_depthStencil(nullptr),
	m_depthStencilKnown(false),
	m_indices(nullptr),
	m_baseVertex(0),
	m_frames(0),
	m_stagedBytes(0),
	m_copyBytes(0),
	m_waitNanos(0),
	m_frameCommands(0),
	m_cpuCopies(0),
	m_statsSince(std::chrono::steady_clock::now()),
	m_warnedSwapChain(false)
{
	memset(m_renderStateKnown, 0, sizeof(m_renderStateKnown));
	memset(m_stageStateKnown, 0, sizeof(m_stageStateKnown));
	memset(m_transformKnown, 0, sizeof(m_transformKnown));
	memset(m_streams, 0, sizeof(m_streams));
	memset(m_strides, 0, sizeof(m_strides));
	memset(m_syncs, 0, sizeof(m_syncs));
}

bool ThreadedDevice::Start()
{
#ifdef __EMSCRIPTEN__
	// The thread itself starts in StartWeb.
	m_ring = static_cast<uint8_t*>(aligned_alloc(64, size_t(RING_SIZE)));
	m_staging = static_cast<uint8_t*>(aligned_alloc(64, size_t(STAGING_SIZE)));
	return m_ring != nullptr && m_staging != nullptr;
#else
	m_ring = static_cast<uint8_t*>(VirtualAlloc(nullptr, SIZE_T(RING_SIZE), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	m_staging = static_cast<uint8_t*>(VirtualAlloc(nullptr, SIZE_T(STAGING_SIZE), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	if (m_ring == nullptr || m_staging == nullptr)
		return false;
#if RTS_MACOS
	// A thread of macOS has a stack of 512 KB unless told: the device builds its shaders on this thread, with the stack
	// that the Android app gives it, and at the priority of what the player looks at, which keeps it on the fast cores.
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	pthread_attr_setstacksize(&attributes, size_t(8) << 20);
	pthread_attr_set_qos_class_np(&attributes, QOS_CLASS_USER_INTERACTIVE, 0);
	const int created = pthread_create(&m_pthread, &attributes, &ThreadedDevice::ThreadMain, this);
	pthread_attr_destroy(&attributes);
	if (created != 0)
		return false;
	m_threadStarted = true;
#elif !RTS_ANDROID
	// The Android app starts its thread in StartAndroid, with a stack of its own size.
	m_thread = std::thread([this]() { Run(); });
#endif
	return true;
#endif
}

ThreadedDevice::~ThreadedDevice()
{
#ifdef __EMSCRIPTEN__
	free(m_ring);
	free(m_staging);
#else
	if (m_ring != nullptr)
		VirtualFree(m_ring, 0, MEM_RELEASE);
	if (m_staging != nullptr)
		VirtualFree(m_staging, 0, MEM_RELEASE);
#endif
}

HRESULT ThreadedDevice::QueryInterface(REFIID riid, void** object)
{
	if (object == nullptr)
		return E_POINTER;
	// What the real device is, this one is in its place.
	void* real = nullptr;
	const HRESULT hr = m_real->QueryInterface(riid, &real);
	if (FAILED(hr))
	{
		*object = nullptr;
		return hr;
	}
	static_cast<IUnknown*>(real)->Release();
	AddRef();
	*object = static_cast<IDirect3DDevice8*>(this);
	return hr;
}

ULONG ThreadedDevice::Release()
{
	const ULONG refs = --m_refs;
	if (refs == 0)
	{
		Shutdown();
#if !DX8T_DEVICE_ON_THREAD
		// The buffers still alive keep this object, not the thread nor the real device.
		if (m_buffers.load() == 0)
			delete this;
#else
		// The thread runs on in this object, and what the engine lets go of after its device goes to the thread.
#endif
	}
	return refs;
}

void ThreadedDevice::BufferGone()
{
#if DX8T_DEVICE_ON_THREAD
	--m_buffers;
#else
	if (--m_buffers == 0 && m_shutdown)
		delete this;
#endif
}

void ThreadedDevice::Shutdown()
{
	DX8Modern::Register(this, nullptr);
#if DX8T_DEVICE_ON_THREAD
	// The real device goes on its thread, which stays (in its event loop in the browser): the engine of a page, or of the
	// app's process, does not start again.
	ForgetState();
	LogStats("at the end");
	IDirect3DDevice8* real = m_real;
	Call(SYNC_OTHER, [real]() { if (real != nullptr) real->Release(); return 0; });
#else
	Sync(SYNC_OTHER);
	m_quit.store(true, std::memory_order_seq_cst);
	WakeConsumer();
#if RTS_MACOS
	if (m_threadStarted)
		pthread_join(m_pthread, nullptr);
	m_threadStarted = false;
#else
	if (m_thread.joinable())
		m_thread.join();
#endif
#if DX8T_OWN_DEVICE
	// What the engine's own device still asks of the thread runs where it is asked for.
	if (theOwnThreaded == this)
		theOwnThreaded = nullptr;
#endif
	ForgetState();
	LogStats("at the end");
	m_real->Release();
#endif
	m_real = nullptr;
	m_shutdown = true;
}

template <class T>
T* ThreadedDevice::Record(Op op, uint32_t extra)
{
	const uint32_t size = Align8(sizeof(T) + extra);
	T* cmd = new (Reserve(size)) T;
	cmd->op = op;
	cmd->pad = 0;
	cmd->size = size;
	return cmd;
}

uint8_t* ThreadedDevice::Reserve(uint32_t size)
{
	uint32_t at = m_write & RING_MASK;
	uint32_t need = size;
	if (at + size > RING_SIZE)
		need += RING_SIZE - at;
	if (uint32_t(m_write + need - m_consumedSeen) > RING_SIZE)
	{
		m_consumedSeen = m_consumed.load(std::memory_order_acquire);
		if (uint32_t(m_write + need - m_consumedSeen) > RING_SIZE)
		{
			// Rare: a frame of more calls than the ring holds. Everything before runs first.
			WaitExecuted(m_submitted);
			++m_syncs[SYNC_RING];
			m_consumedSeen = m_consumed.load(std::memory_order_acquire);
		}
	}
	if (at + size > RING_SIZE)
	{
		// The rest of the ring is skipped: the thread jumps to its start.
		Cmd* wrap = reinterpret_cast<Cmd*>(m_ring + at);
		wrap->op = OP_WRAP;
		wrap->pad = 0;
		wrap->size = RING_SIZE - at;
		m_write += RING_SIZE - at;
		at = 0;
	}
	uint8_t* cmd = m_ring + at;
	m_write += size;
	return cmd;
}

void ThreadedDevice::Commit()
{
	++m_submitted;
	m_published.store(m_write, std::memory_order_release);
	if (m_consumerSleeping.load(std::memory_order_relaxed))
		WakeConsumer();
#ifdef __EMSCRIPTEN__
	else if (m_parked.load(std::memory_order_relaxed))
		WakeParked();
#endif
	else if ((m_submitted & 63) == 0)
		Kick();
}

// Wakes the thread when it sleeps. The fence makes this see a sleep that began before the last call was published.
void ThreadedDevice::Kick()
{
	std::atomic_thread_fence(std::memory_order_seq_cst);
	if (m_consumerSleeping.load(std::memory_order_relaxed))
		WakeConsumer();
#ifdef __EMSCRIPTEN__
	if (m_parked.load(std::memory_order_relaxed))
		WakeParked();
#endif
}

void ThreadedDevice::WakeConsumer()
{
#ifdef __EMSCRIPTEN__
	emscripten_futex_wake(&m_published, 1);
#else
	{
		std::lock_guard<std::mutex> lock(m_wakeMutex);
	}
	m_wakeCv.notify_one();
#endif
}

void ThreadedDevice::WaitExecuted(uint32_t target)
{
	if (Reached(m_executed.load(std::memory_order_acquire), target))
		return;
	Kick();
	for (int i = 0; i < PRODUCER_SPINS; ++i)
	{
		if (Reached(m_executed.load(std::memory_order_acquire), target))
			return;
		SpinPause();
	}
#ifdef __EMSCRIPTEN__
	m_waitTarget.store(target, std::memory_order_relaxed);
	m_waitArmed.store(true, std::memory_order_seq_cst);
	const double since = emscripten_get_now();
	bool told = false;
	for (;;)
	{
		const uint32_t word = m_doneWord.load(std::memory_order_seq_cst);
		if (Reached(m_executed.load(std::memory_order_seq_cst), target))
			break;
		// What the render thread asked of this one (its printf) runs meanwhile, or each would wait for the other.
		emscripten_proxy_execute_queue(emscripten_proxy_get_system_queue());
		emscripten_futex_wait(&m_doneWord, word, PRODUCER_SLICE_MS);
		if (!told && emscripten_get_now() - since > 10000.0)
		{
			told = true;
			ThreadLog("Render thread: the game waited 10 s for it, which ran %u calls of %u", unsigned(m_executed.load()), unsigned(target));
		}
	}
	m_waitArmed.store(false, std::memory_order_relaxed);
#else
	std::unique_lock<std::mutex> lock(m_waitMutex);
	m_waitTarget.store(target, std::memory_order_relaxed);
	m_waitArmed.store(true, std::memory_order_seq_cst);
	while (!Reached(m_executed.load(std::memory_order_seq_cst), target))
		m_waitCv.wait(lock);
	m_waitArmed.store(false, std::memory_order_relaxed);
#endif
}

void ThreadedDevice::Sync(SyncReason reason)
{
	if (!Reached(m_executed.load(std::memory_order_acquire), m_submitted))
		++m_syncs[reason];
	WaitExecuted(m_submitted);
}

template <class F>
auto ThreadedDevice::Call(SyncReason reason, F&& work) -> decltype(work())
{
#if DX8T_DEVICE_ON_THREAD
	typedef decltype(work()) Result;
	if (OnThread())
		return work();
	struct Job
	{
		typename std::remove_reference<F>::type* work;
		Result result;
		static void Run(void* context)
		{
			Job* job = static_cast<Job*>(context);
			job->result = (*job->work)();
		}
	};
	Job job = { &work, Result() };
	RunOnThread(&Job::Run, &job, reason);
	return job.result;
#else
	Sync(reason);
	return work();
#endif
}

void ThreadedDevice::RunOnThread(void (*work)(void*), void* context, SyncReason reason)
{
	CmdCall* cmd = Record<CmdCall>(OP_CALL);
	cmd->work = work;
	cmd->context = context;
	Commit();
	++m_syncs[reason];
	WaitExecuted(m_submitted);
}

void ThreadedDevice::Defer(void (*work)(void*), void* context)
{
	CmdCall* cmd = Record<CmdCall>(OP_CALL);
	cmd->work = work;
	cmd->context = context;
	Commit();
}

uint8_t* ThreadedDevice::StagingAlloc(UINT length, Span** span)
{
	uint64_t size = (uint64_t(length) + 15) & ~uint64_t(15);
	if (size == 0)
		size = 16;
	if (size > STAGING_SIZE / 4)
		return nullptr;
	uint64_t at = m_stagingHead;
	const uint64_t physical = at & STAGING_MASK;
	if (physical + size > STAGING_SIZE)
		at += STAGING_SIZE - physical;
	const uint64_t end = at + size;
	while (end - m_stagingFree > STAGING_SIZE)
	{
		if (m_spans.empty())
		{
			m_stagingFree = m_stagingHead;
			continue;
		}
		const Span& oldest = m_spans.front();
		if (oldest.open)
			return nullptr;	// a buffer still locked holds it
		if (!Reached(m_executed.load(std::memory_order_acquire), oldest.seq))
		{
			WaitExecuted(oldest.seq);
			++m_syncs[SYNC_STAGING];
		}
		m_stagingFree = oldest.end;
		m_spans.pop_front();
	}
	m_spans.push_back(Span{ end, 0, true });
	*span = &m_spans.back();
	m_stagingHead = end;
	return m_staging + (at & STAGING_MASK);
}

void ThreadedDevice::RecordUpload(Op op, IUnknown* buffer, const LockRegion& region, const uint8_t* data, Span* span)
{
	CmdUpload* cmd = Record<CmdUpload>(op);
	buffer->AddRef();
	cmd->buffer = buffer;
	cmd->offset = region.offset;
	cmd->lockSize = region.lockSize;
	cmd->length = region.length;
	cmd->flags = region.flags;
	cmd->data = data;
	cmd->owned = FALSE;
	Commit();
	span->seq = m_submitted;
	span->open = false;
	m_stagedBytes += region.length;
}

// An upload from memory of its own, which the thread frees after it.
void ThreadedDevice::RecordUploadOwned(Op op, IUnknown* buffer, const LockRegion& region, uint8_t* data)
{
	CmdUpload* cmd = Record<CmdUpload>(op);
	buffer->AddRef();
	cmd->buffer = buffer;
	cmd->offset = region.offset;
	cmd->lockSize = region.lockSize;
	cmd->length = region.length;
	cmd->flags = region.flags;
	cmd->data = data;
	cmd->owned = TRUE;
	Commit();
	m_stagedBytes += region.length;
}

void ThreadedDevice::ForgetState()
{
	memset(m_renderStateKnown, 0, sizeof(m_renderStateKnown));
	memset(m_stageStateKnown, 0, sizeof(m_stageStateKnown));
	memset(m_transformKnown, 0, sizeof(m_transformKnown));
	m_viewportKnown = false;
	m_materialKnown = false;
	m_vertexShaderKnown = false;
	m_pixelShaderKnown = false;
	Hold(m_renderTarget, static_cast<IDirect3DSurface8*>(nullptr));
	m_renderTargetKnown = false;
	Hold(m_depthStencil, static_cast<IDirect3DSurface8*>(nullptr));
	m_depthStencilKnown = false;
	for (int i = 0; i < 16; ++i)
	{
		Hold(m_streams[i], static_cast<ThreadedVertexBuffer*>(nullptr));
		m_strides[i] = 0;
	}
	Hold(m_indices, static_cast<ThreadedIndexBuffer*>(nullptr));
	m_baseVertex = 0;
}

void ThreadedDevice::LogStats(const char* when)
{
	const auto now = std::chrono::steady_clock::now();
	const double seconds = std::chrono::duration<double>(now - m_statsSince).count();
	const double frames = m_frames > 0 ? double(m_frames) : 1.0;
	char syncs[256];
	int length = 0;
	syncs[0] = 0;
	for (int i = 0; i < SYNC_COUNT; ++i)
	{
		if (m_syncs[i] != 0 && length < int(sizeof(syncs)) - 40)
			length += snprintf(syncs + length, sizeof(syncs) - length, "%s%s %u", length ? ", " : "", SyncNames[i], m_syncs[i]);
	}
	ThreadLog("Render thread %s: %u frames in %.1f s, %.0f calls and %.2f MB of buffers each, %.2f ms each waiting for the frame before, waits for the thread: %s; copies by the CPU %u; copies of buffers %.1f MB",
		when, m_frames, seconds, double(m_frameCommands) / frames, double(m_stagedBytes) / frames / 1048576.0, double(m_waitNanos) / frames / 1e6,
		length ? syncs : "none", m_cpuCopies, double(m_copyBytes) / 1048576.0);
	m_frames = 0;
	m_frameCommands = 0;
	m_stagedBytes = 0;
	m_waitNanos = 0;
	m_cpuCopies = 0;
	memset(m_syncs, 0, sizeof(m_syncs));
	m_statsSince = now;
}

HRESULT ThreadedDevice::CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS* parameters, IDirect3DSwapChain8** swapChain)
{
	if (!m_warnedSwapChain)
	{
		m_warnedSwapChain = true;
		ThreadLog("Render thread: a swap chain of its own presents outside the thread");
	}
	return Call(SYNC_CREATE, [&]() { return m_real->CreateAdditionalSwapChain(parameters, swapChain); });
}

HRESULT ThreadedDevice::Reset(D3DPRESENT_PARAMETERS* parameters)
{
	// Nothing of the old surfaces and buffers may be held for the reset.
	ForgetState();
	return Call(SYNC_RESET, [&]() { return m_real->Reset(parameters); });
}

HRESULT ThreadedDevice::Present(CONST RECT* source, CONST RECT* dest, HWND window, CONST RGNDATA* dirty)
{
	if (dirty != nullptr)
	{
		return Call(SYNC_OTHER, [&]() { return m_real->Present(source, dest, window, dirty); });
	}
	CmdPresent* cmd = Record<CmdPresent>(OP_PRESENT);
	cmd->window = window;
	cmd->hasSource = source != nullptr;
	cmd->hasDest = dest != nullptr;
	if (source != nullptr)
		cmd->source = *source;
	if (dest != nullptr)
		cmd->dest = *dest;
	Commit();
	Kick();
	const uint32_t present = m_submitted;
	m_frameCommands += uint32_t(present - m_previousPresent);

	// One frame in flight: this one is queued while the thread finishes the one before.
	if (!Reached(m_executed.load(std::memory_order_acquire), m_previousPresent))
	{
		const auto start = std::chrono::steady_clock::now();
		WaitExecuted(m_previousPresent);
		m_waitNanos += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
	}
	m_previousPresent = present;

	// The staging the thread is done with goes back, while it is cheap.
	const uint32_t executed = m_executed.load(std::memory_order_acquire);
	while (!m_spans.empty() && !m_spans.front().open && Reached(executed, m_spans.front().seq))
	{
		m_stagingFree = m_spans.front().end;
		m_spans.pop_front();
	}

	if (++m_frames >= STATS_FRAMES)
		LogStats("so far");
	// What the present before returned: a lost device shows a frame later.
	return HRESULT(m_presentResult.load(std::memory_order_acquire));
}

void ThreadedDevice::SetGammaRamp(DWORD flags, CONST D3DGAMMARAMP* ramp)
{
	if (ramp == nullptr)
		return;
	CmdGamma* cmd = Record<CmdGamma>(OP_GAMMA_RAMP);
	cmd->flags = flags;
	cmd->ramp = *ramp;
	Commit();
}

HRESULT ThreadedDevice::CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8** buffer)
{
	if (buffer == nullptr)
		return D3DERR_INVALIDCALL;
	IDirect3DVertexBuffer8* real = nullptr;
	const HRESULT hr = m_real->CreateVertexBuffer(length, usage, fvf, pool, &real);
	if (FAILED(hr) || real == nullptr)
	{
		*buffer = nullptr;
		return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
	}
	*buffer = new ThreadedVertexBuffer(this, real);
	return hr;
}

HRESULT ThreadedDevice::CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer8** buffer)
{
	if (buffer == nullptr)
		return D3DERR_INVALIDCALL;
	IDirect3DIndexBuffer8* real = nullptr;
	const HRESULT hr = m_real->CreateIndexBuffer(length, usage, format, pool, &real);
	if (FAILED(hr) || real == nullptr)
	{
		*buffer = nullptr;
		return FAILED(hr) ? hr : D3DERR_INVALIDCALL;
	}
	*buffer = new ThreadedIndexBuffer(this, real);
	return hr;
}

HRESULT ThreadedDevice::CopyRects(IDirect3DSurface8* source, CONST RECT* rects, UINT count, IDirect3DSurface8* dest, CONST POINT* points)
{
	// A copy between surfaces of the GPU (the back buffer into the texture of the heat haze, each frame) keeps its place
	// among the draws; one that the CPU writes or reads runs at once, as the game expects.
	D3DSURFACE_DESC sourceDesc;
	D3DSURFACE_DESC destDesc;
	const UINT listed = rects != nullptr ? count : 0;
	if (source == nullptr || dest == nullptr || listed > 256 || FAILED(source->GetDesc(&sourceDesc)) || FAILED(dest->GetDesc(&destDesc)))
	{
		return Call(SYNC_COPY, [&]() { return m_real->CopyRects(source, rects, count, dest, points); });
	}
	// A copy between surfaces of the CPU (the text of the interface, drawn into a surface of system memory and copied into
	// a texture of its own whenever it changes) is made here by locks, without waiting for the thread: what the GPU drew
	// is in neither.
	if (sourceDesc.Pool != D3DPOOL_DEFAULT && destDesc.Pool != D3DPOOL_DEFAULT && CopyOnCpu(source, sourceDesc, rects, count, dest, destDesc, points))
	{
		++m_cpuCopies;
		return D3D_OK;
	}
	if (sourceDesc.Pool == D3DPOOL_DEFAULT && destDesc.Pool == D3DPOOL_DEFAULT)
	{
		const uint32_t rectBytes = uint32_t(listed * sizeof(RECT));
		const uint32_t pointBytes = points != nullptr ? uint32_t((rects != nullptr ? listed : 1) * sizeof(POINT)) : 0;
		CmdCopyRects* cmd = Record<CmdCopyRects>(OP_COPY_RECTS, rectBytes + pointBytes);
		source->AddRef();
		dest->AddRef();
		cmd->source = source;
		cmd->dest = dest;
		cmd->count = count;
		cmd->hasRects = rects != nullptr;
		cmd->hasPoints = points != nullptr;
		if (rectBytes != 0)
			memcpy(Payload(cmd), rects, rectBytes);
		if (pointBytes != 0)
			memcpy(Payload(cmd) + rectBytes, points, pointBytes);
		Commit();
		return D3D_OK;
	}
	return Call(SYNC_COPY, [&]() { return m_real->CopyRects(source, rects, count, dest, points); });
}

HRESULT ThreadedDevice::SetRenderTarget(IDirect3DSurface8* target, IDirect3DSurface8* depth)
{
	CmdTargets* cmd = Record<CmdTargets>(OP_RENDER_TARGET);
	if (target != nullptr)
		target->AddRef();
	if (depth != nullptr)
		depth->AddRef();
	cmd->target = target;
	cmd->depth = depth;
	Commit();
	if (target != nullptr)
	{
		Hold(m_renderTarget, target);
		m_renderTargetKnown = true;
	}
	// What a null depth does differs between the versions of the docs: the device is asked, if the game wants it.
	Hold(m_depthStencil, depth);
	m_depthStencilKnown = depth != nullptr;
	// A new render target sets the viewport to all of it.
	m_viewportKnown = false;
	return D3D_OK;
}

HRESULT ThreadedDevice::GetRenderTarget(IDirect3DSurface8** target)
{
	if (target == nullptr)
		return D3DERR_INVALIDCALL;
	if (m_renderTargetKnown && m_renderTarget != nullptr)
	{
		m_renderTarget->AddRef();
		*target = m_renderTarget;
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetRenderTarget(target); });
	if (SUCCEEDED(hr))
	{
		Hold(m_renderTarget, *target);
		m_renderTargetKnown = true;
	}
	return hr;
}

HRESULT ThreadedDevice::GetDepthStencilSurface(IDirect3DSurface8** depth)
{
	if (depth == nullptr)
		return D3DERR_INVALIDCALL;
	if (m_depthStencilKnown && m_depthStencil != nullptr)
	{
		m_depthStencil->AddRef();
		*depth = m_depthStencil;
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetDepthStencilSurface(depth); });
	if (SUCCEEDED(hr))
	{
		Hold(m_depthStencil, *depth);
		m_depthStencilKnown = true;
	}
	return hr;
}

HRESULT ThreadedDevice::BeginScene()
{
	Record<Cmd>(OP_BEGIN_SCENE);
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::EndScene()
{
	Record<Cmd>(OP_END_SCENE);
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::Clear(DWORD count, CONST D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	const DWORD listed = rects != nullptr ? count : 0;
	if (listed > 4096)
	{
		return Call(SYNC_OTHER, [&]() { return m_real->Clear(count, rects, flags, color, z, stencil); });
	}
	CmdClear* cmd = Record<CmdClear>(OP_CLEAR, uint32_t(listed * sizeof(D3DRECT)));
	cmd->count = listed;
	cmd->flags = flags;
	cmd->color = color;
	cmd->z = z;
	cmd->stencil = stencil;
	if (listed != 0)
		memcpy(Payload(cmd), rects, listed * sizeof(D3DRECT));
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::SetTransform(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix)
{
	if (matrix == nullptr)
		return D3DERR_INVALIDCALL;
	CmdTransform* cmd = Record<CmdTransform>(OP_TRANSFORM);
	cmd->state = DWORD(state);
	cmd->matrix = *matrix;
	Commit();
	if (DWORD(state) < 512)
	{
		m_transform[state] = *matrix;
		m_transformKnown[state] = true;
	}
	return D3D_OK;
}

HRESULT ThreadedDevice::GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX* matrix)
{
	if (matrix == nullptr)
		return D3DERR_INVALIDCALL;
	if (DWORD(state) < 512 && m_transformKnown[state])
	{
		*matrix = m_transform[state];
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetTransform(state, matrix); });
	if (SUCCEEDED(hr) && DWORD(state) < 512)
	{
		m_transform[state] = *matrix;
		m_transformKnown[state] = true;
	}
	return hr;
}

HRESULT ThreadedDevice::MultiplyTransform(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix)
{
	if (matrix == nullptr)
		return D3DERR_INVALIDCALL;
	CmdTransform* cmd = Record<CmdTransform>(OP_MULTIPLY_TRANSFORM);
	cmd->state = DWORD(state);
	cmd->matrix = *matrix;
	Commit();
	if (DWORD(state) < 512)
		m_transformKnown[state] = false;
	return D3D_OK;
}

HRESULT ThreadedDevice::SetViewport(CONST D3DVIEWPORT8* viewport)
{
	if (viewport == nullptr)
		return D3DERR_INVALIDCALL;
	CmdViewport* cmd = Record<CmdViewport>(OP_VIEWPORT);
	cmd->viewport = *viewport;
	Commit();
	m_viewport = *viewport;
	m_viewportKnown = true;
	return D3D_OK;
}

HRESULT ThreadedDevice::GetViewport(D3DVIEWPORT8* viewport)
{
	if (viewport == nullptr)
		return D3DERR_INVALIDCALL;
	if (m_viewportKnown)
	{
		*viewport = m_viewport;
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetViewport(viewport); });
	if (SUCCEEDED(hr))
	{
		m_viewport = *viewport;
		m_viewportKnown = true;
	}
	return hr;
}

HRESULT ThreadedDevice::SetMaterial(CONST D3DMATERIAL8* material)
{
	if (material == nullptr)
		return D3DERR_INVALIDCALL;
	CmdMaterial* cmd = Record<CmdMaterial>(OP_MATERIAL);
	cmd->material = *material;
	Commit();
	m_material = *material;
	m_materialKnown = true;
	return D3D_OK;
}

HRESULT ThreadedDevice::GetMaterial(D3DMATERIAL8* material)
{
	if (material == nullptr)
		return D3DERR_INVALIDCALL;
	if (m_materialKnown)
	{
		*material = m_material;
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetMaterial(material); });
	if (SUCCEEDED(hr))
	{
		m_material = *material;
		m_materialKnown = true;
	}
	return hr;
}

HRESULT ThreadedDevice::SetLight(DWORD index, CONST D3DLIGHT8* light)
{
	if (light == nullptr)
		return D3DERR_INVALIDCALL;
	CmdLight* cmd = Record<CmdLight>(OP_LIGHT);
	cmd->index = index;
	cmd->light = *light;
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::LightEnable(DWORD index, BOOL enable)
{
	CmdLightEnable* cmd = Record<CmdLightEnable>(OP_LIGHT_ENABLE);
	cmd->index = index;
	cmd->enable = enable;
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::SetClipPlane(DWORD index, CONST float* plane)
{
	if (plane == nullptr)
		return D3DERR_INVALIDCALL;
	CmdClipPlane* cmd = Record<CmdClipPlane>(OP_CLIP_PLANE);
	cmd->index = index;
	memcpy(cmd->plane, plane, sizeof(cmd->plane));
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
	CmdRenderState* cmd = Record<CmdRenderState>(OP_RENDER_STATE);
	cmd->state = DWORD(state);
	cmd->value = value;
	Commit();
	if (DWORD(state) < 256)
	{
		m_renderState[state] = value;
		m_renderStateKnown[state] = true;
	}
	return D3D_OK;
}

HRESULT ThreadedDevice::GetRenderState(D3DRENDERSTATETYPE state, DWORD* value)
{
	if (value == nullptr)
		return D3DERR_INVALIDCALL;
	if (DWORD(state) < 256 && m_renderStateKnown[state])
	{
		*value = m_renderState[state];
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetRenderState(state, value); });
	if (SUCCEEDED(hr) && DWORD(state) < 256)
	{
		m_renderState[state] = *value;
		m_renderStateKnown[state] = true;
	}
	return hr;
}

HRESULT ThreadedDevice::SetClipStatus(CONST D3DCLIPSTATUS8* status)
{
	if (status == nullptr)
		return D3DERR_INVALIDCALL;
	CmdClipStatus* cmd = Record<CmdClipStatus>(OP_CLIP_STATUS);
	cmd->status = *status;
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::SetTexture(DWORD stage, IDirect3DBaseTexture8* texture)
{
	CmdTexture* cmd = Record<CmdTexture>(OP_TEXTURE);
	if (texture != nullptr)
		texture->AddRef();
	cmd->stage = stage;
	cmd->texture = texture;
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value)
{
	if (value == nullptr)
		return D3DERR_INVALIDCALL;
	if (stage < 8 && DWORD(type) < 32 && m_stageStateKnown[stage][type])
	{
		*value = m_stageState[stage][type];
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetTextureStageState(stage, type, value); });
	if (SUCCEEDED(hr) && stage < 8 && DWORD(type) < 32)
	{
		m_stageState[stage][type] = *value;
		m_stageStateKnown[stage][type] = true;
	}
	return hr;
}

HRESULT ThreadedDevice::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
	CmdStageState* cmd = Record<CmdStageState>(OP_TEXTURE_STAGE_STATE);
	cmd->stage = stage;
	cmd->type = DWORD(type);
	cmd->value = value;
	Commit();
	if (stage < 8 && DWORD(type) < 32)
	{
		m_stageState[stage][type] = value;
		m_stageStateKnown[stage][type] = true;
	}
	return D3D_OK;
}

HRESULT ThreadedDevice::SetPaletteEntries(UINT number, CONST PALETTEENTRY* entries)
{
	if (entries == nullptr)
		return D3DERR_INVALIDCALL;
	CmdPalette* cmd = Record<CmdPalette>(OP_PALETTE_ENTRIES);
	cmd->number = number;
	memcpy(cmd->entries, entries, sizeof(cmd->entries));
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::SetCurrentTexturePalette(UINT number)
{
	CmdHandle* cmd = Record<CmdHandle>(OP_CURRENT_TEXTURE_PALETTE);
	cmd->handle = number;
	Commit();
	return D3D_OK;
}

void ThreadedDevice::RegisterModern()
{
	m_modern.owner = this;
	m_realModern = DX8Modern::Find(m_real);
	DX8Modern::Register(this, m_realModern != nullptr ? &m_modern : nullptr);
}

void ThreadedDevice::ModernLightSets(unsigned first, unsigned count, const DX8Modern::LightSet* sets)
{
	// A call of the ring holds so many at most; a frame has far fewer.
	const unsigned most = MAX_INLINE_BYTES / sizeof(DX8Modern::LightSet);
	while (count > 0)
	{
		const unsigned part = count < most ? count : most;
		CmdModernLightSets* cmd = Record<CmdModernLightSets>(OP_MODERN_LIGHT_SETS, uint32_t(part * sizeof(DX8Modern::LightSet)));
		cmd->first = first;
		cmd->count = part;
		memcpy(Payload(cmd), sets, part * sizeof(DX8Modern::LightSet));
		Commit();
		first += part;
		sets += part;
		count -= part;
	}
}

void ThreadedDevice::ModernBones(unsigned first, unsigned count, const float* bones)
{
	// A call of the ring holds so many at most: the bones of a frame of thousands of skins go in a few.
	const unsigned boneBytes = 12 * sizeof(float);
	const unsigned most = MAX_INLINE_BYTES / boneBytes;
	while (count > 0)
	{
		const unsigned part = count < most ? count : most;
		CmdModernBones* cmd = Record<CmdModernBones>(OP_MODERN_BONES, uint32_t(part * boneBytes));
		cmd->first = first;
		cmd->count = part;
		memcpy(Payload(cmd), bones, size_t(part) * boneBytes);
		Commit();
		first += part;
		bones += size_t(part) * 12;
		count -= part;
	}
}

// The textures are held until the render thread has drawn with them, as SetTexture holds its texture.
void ThreadedDevice::ModernDrawSprites(unsigned minIndex, unsigned vertices, unsigned startIndex, unsigned count,
	IDirect3DBaseTexture8* const* textures, unsigned textureCount)
{
	DX8Modern::Count_Draw();
	if (textureCount > DX8Modern::MAX_SPRITE_TEXTURES)
		textureCount = DX8Modern::MAX_SPRITE_TEXTURES;
	CmdModernSprites* cmd = Record<CmdModernSprites>(OP_MODERN_DRAW_SPRITES);
	cmd->minIndex = minIndex;
	cmd->vertices = vertices;
	cmd->startIndex = startIndex;
	cmd->count = count;
	cmd->textures = textureCount;
	cmd->pad = 0;
	for (unsigned i = 0; i < DX8Modern::MAX_SPRITE_TEXTURES; ++i)
	{
		cmd->texture[i] = i < textureCount ? textures[i] : nullptr;
		if (cmd->texture[i] != nullptr)
			cmd->texture[i]->AddRef();
	}
	Commit();
}

void ThreadedDevice::ModernDrawInstanced(unsigned type, unsigned minIndex, unsigned vertices, unsigned startIndex, unsigned count,
	const void* instanceData, unsigned instanceCount, unsigned kind)
{
	// Each kind of instance is 64 bytes, as DX8Modern::Instance.
	const DX8Modern::Instance* instances = static_cast<const DX8Modern::Instance*>(instanceData);
	const unsigned most = MAX_INLINE_BYTES / sizeof(DX8Modern::Instance);
	DX8Modern::Count_Draw();
	while (instanceCount > 0)
	{
		const unsigned part = instanceCount < most ? instanceCount : most;
		CmdModernDraw* cmd = Record<CmdModernDraw>(OP_MODERN_DRAW_INSTANCED, uint32_t(part * sizeof(DX8Modern::Instance)));
		cmd->type = type;
		cmd->minIndex = minIndex;
		cmd->vertices = vertices;
		cmd->startIndex = startIndex;
		cmd->count = count;
		cmd->instances = part;
		cmd->kind = kind;
		cmd->pad = 0;
		memcpy(Payload(cmd), instances, part * sizeof(DX8Modern::Instance));
		Commit();
		instances += part;
		instanceCount -= part;
	}
}

HRESULT ThreadedDevice::DrawPrimitive(D3DPRIMITIVETYPE type, UINT start, UINT count)
{
	DX8Modern::Count_Draw();
	CmdDraw* cmd = Record<CmdDraw>(OP_DRAW);
	cmd->type = DWORD(type);
	cmd->start = start;
	cmd->count = count;
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertices, UINT startIndex, UINT count)
{
	DX8Modern::Count_Draw();
	CmdDrawIndexed* cmd = Record<CmdDrawIndexed>(OP_DRAW_INDEXED);
	cmd->type = DWORD(type);
	cmd->minIndex = minIndex;
	cmd->vertices = vertices;
	cmd->startIndex = startIndex;
	cmd->count = count;
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT count, CONST void* data, UINT stride)
{
	DX8Modern::Count_Draw();
	const uint64_t bytes = uint64_t(VertexCount(type, count)) * stride;
	if (data == nullptr || bytes > MAX_INLINE_BYTES)
	{
		const HRESULT hr = Call(SYNC_OTHER, [&]() { return m_real->DrawPrimitiveUP(type, count, data, stride); });
		Hold(m_streams[0], static_cast<ThreadedVertexBuffer*>(nullptr));
		m_strides[0] = 0;
		return hr;
	}
	CmdDrawUP* cmd = Record<CmdDrawUP>(OP_DRAW_UP, uint32_t(bytes));
	cmd->type = DWORD(type);
	cmd->count = count;
	cmd->stride = stride;
	memcpy(Payload(cmd), data, size_t(bytes));
	Commit();
	// The vertices of the call are not a stream after it.
	Hold(m_streams[0], static_cast<ThreadedVertexBuffer*>(nullptr));
	m_strides[0] = 0;
	return D3D_OK;
}

HRESULT ThreadedDevice::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertices, UINT count, CONST void* indices, D3DFORMAT format, CONST void* data, UINT stride)
{
	DX8Modern::Count_Draw();
	const uint64_t indexBytes = uint64_t(VertexCount(type, count)) * (format == D3DFMT_INDEX32 ? 4 : 2);
	const uint64_t vertexBytes = uint64_t(minIndex + vertices) * stride;
	if (indices == nullptr || data == nullptr || indexBytes + vertexBytes + 8 > MAX_INLINE_BYTES)
	{
		const HRESULT hr = Call(SYNC_OTHER, [&]() { return m_real->DrawIndexedPrimitiveUP(type, minIndex, vertices, count, indices, format, data, stride); });
		Hold(m_streams[0], static_cast<ThreadedVertexBuffer*>(nullptr));
		m_strides[0] = 0;
		Hold(m_indices, static_cast<ThreadedIndexBuffer*>(nullptr));
		return hr;
	}
	const uint32_t indexSpace = Align8(size_t(indexBytes));
	CmdDrawIndexedUP* cmd = Record<CmdDrawIndexedUP>(OP_DRAW_INDEXED_UP, indexSpace + uint32_t(vertexBytes));
	cmd->type = DWORD(type);
	cmd->minIndex = minIndex;
	cmd->vertices = vertices;
	cmd->count = count;
	cmd->format = DWORD(format);
	cmd->stride = stride;
	cmd->indexBytes = uint32_t(indexBytes);
	memcpy(Payload(cmd), indices, size_t(indexBytes));
	memcpy(Payload(cmd) + indexSpace, data, size_t(vertexBytes));
	Commit();
	Hold(m_streams[0], static_cast<ThreadedVertexBuffer*>(nullptr));
	m_strides[0] = 0;
	Hold(m_indices, static_cast<ThreadedIndexBuffer*>(nullptr));
	return D3D_OK;
}

HRESULT ThreadedDevice::SetVertexShader(DWORD handle)
{
	CmdHandle* cmd = Record<CmdHandle>(OP_VERTEX_SHADER);
	cmd->handle = handle;
	Commit();
	m_vertexShader = handle;
	m_vertexShaderKnown = true;
	return D3D_OK;
}

HRESULT ThreadedDevice::GetVertexShader(DWORD* handle)
{
	if (handle == nullptr)
		return D3DERR_INVALIDCALL;
	if (m_vertexShaderKnown)
	{
		*handle = m_vertexShader;
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetVertexShader(handle); });
	if (SUCCEEDED(hr))
	{
		m_vertexShader = *handle;
		m_vertexShaderKnown = true;
	}
	return hr;
}

HRESULT ThreadedDevice::DeleteVertexShader(DWORD handle)
{
	CmdHandle* cmd = Record<CmdHandle>(OP_DELETE_VERTEX_SHADER);
	cmd->handle = handle;
	Commit();
	if (m_vertexShaderKnown && m_vertexShader == handle)
		m_vertexShaderKnown = false;
	return D3D_OK;
}

HRESULT ThreadedDevice::SetVertexShaderConstant(DWORD reg, CONST void* data, DWORD count)
{
	if (data == nullptr || count > 4096)
		return D3DERR_INVALIDCALL;
	CmdConstants* cmd = Record<CmdConstants>(OP_VERTEX_SHADER_CONSTANT, count * 16);
	cmd->reg = reg;
	cmd->count = count;
	memcpy(Payload(cmd), data, count * 16);
	Commit();
	return D3D_OK;
}

HRESULT ThreadedDevice::SetStreamSource(UINT stream, IDirect3DVertexBuffer8* buffer, UINT stride)
{
	IDirect3DVertexBuffer8* real = ThreadedVertexBuffer::Unwrap(buffer);
	CmdStream* cmd = Record<CmdStream>(OP_STREAM_SOURCE);
	if (real != nullptr)
		real->AddRef();
	cmd->stream = stream;
	cmd->stride = stride;
	cmd->buffer = real;
	Commit();
	if (stream < 16)
	{
		Hold(m_streams[stream], real != buffer ? static_cast<ThreadedVertexBuffer*>(buffer) : nullptr);
		m_strides[stream] = stride;
	}
	return D3D_OK;
}

HRESULT ThreadedDevice::GetStreamSource(UINT stream, IDirect3DVertexBuffer8** buffer, UINT* stride)
{
	if (buffer == nullptr || stride == nullptr || stream >= 16)
		return D3DERR_INVALIDCALL;
	*buffer = m_streams[stream];
	if (*buffer != nullptr)
		(*buffer)->AddRef();
	*stride = m_strides[stream];
	return D3D_OK;
}

HRESULT ThreadedDevice::SetIndices(IDirect3DIndexBuffer8* buffer, UINT base)
{
	IDirect3DIndexBuffer8* real = ThreadedIndexBuffer::Unwrap(buffer);
	CmdIndices* cmd = Record<CmdIndices>(OP_INDICES);
	if (real != nullptr)
		real->AddRef();
	cmd->base = base;
	cmd->buffer = real;
	Commit();
	Hold(m_indices, real != buffer ? static_cast<ThreadedIndexBuffer*>(buffer) : nullptr);
	m_baseVertex = base;
	return D3D_OK;
}

HRESULT ThreadedDevice::GetIndices(IDirect3DIndexBuffer8** buffer, UINT* base)
{
	if (buffer == nullptr || base == nullptr)
		return D3DERR_INVALIDCALL;
	*buffer = m_indices;
	if (*buffer != nullptr)
		(*buffer)->AddRef();
	*base = m_baseVertex;
	return D3D_OK;
}

HRESULT ThreadedDevice::SetPixelShader(DWORD handle)
{
	CmdHandle* cmd = Record<CmdHandle>(OP_PIXEL_SHADER);
	cmd->handle = handle;
	Commit();
	m_pixelShader = handle;
	m_pixelShaderKnown = true;
	return D3D_OK;
}

HRESULT ThreadedDevice::GetPixelShader(DWORD* handle)
{
	if (handle == nullptr)
		return D3DERR_INVALIDCALL;
	if (m_pixelShaderKnown)
	{
		*handle = m_pixelShader;
		return D3D_OK;
	}
	const HRESULT hr = Call(SYNC_GET, [&]() { return m_real->GetPixelShader(handle); });
	if (SUCCEEDED(hr))
	{
		m_pixelShader = *handle;
		m_pixelShaderKnown = true;
	}
	return hr;
}

HRESULT ThreadedDevice::DeletePixelShader(DWORD handle)
{
	CmdHandle* cmd = Record<CmdHandle>(OP_DELETE_PIXEL_SHADER);
	cmd->handle = handle;
	Commit();
	if (m_pixelShaderKnown && m_pixelShader == handle)
		m_pixelShaderKnown = false;
	return D3D_OK;
}

HRESULT ThreadedDevice::SetPixelShaderConstant(DWORD reg, CONST void* data, DWORD count)
{
	if (data == nullptr || count > 4096)
		return D3DERR_INVALIDCALL;
	CmdConstants* cmd = Record<CmdConstants>(OP_PIXEL_SHADER_CONSTANT, count * 16);
	cmd->reg = reg;
	cmd->count = count;
	memcpy(Payload(cmd), data, count * 16);
	Commit();
	return D3D_OK;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// The device: the render thread's side.

#ifndef __EMSCRIPTEN__
void ThreadedDevice::Run()
{
	// The thread's name shows in the profiles (Wine passes it to Linux).
#if RTS_ANDROID
	pthread_setname_np(pthread_self(), "D3D8 render");
#elif RTS_MACOS
	pthread_setname_np("D3D8 render");
#else
	typedef HRESULT (WINAPI *SetThreadDescriptionType)(HANDLE, PCWSTR);
	if (HMODULE kernel = GetModuleHandleA("kernel32.dll"))
	{
		if (SetThreadDescriptionType setName = reinterpret_cast<SetThreadDescriptionType>(reinterpret_cast<void*>(GetProcAddress(kernel, "SetThreadDescription"))))
			setName(GetCurrentThread(), L"D3D8 render");
	}
#endif

	uint32_t read = 0;
	uint32_t executed = 0;
	for (;;)
	{
		const uint32_t published = m_published.load(std::memory_order_acquire);
		if (read == published)
		{
			// Everything ran: the game may wait for that. The fence pairs with the one of WaitExecuted.
			std::atomic_thread_fence(std::memory_order_seq_cst);
			if (m_waitArmed.load(std::memory_order_acquire) && Reached(executed, m_waitTarget.load(std::memory_order_relaxed)))
				NotifyProducer();
			if (!IdleUntilWork(read))
				break;
			continue;
		}
		while (read != published)
		{
			const Cmd* cmd = reinterpret_cast<const Cmd*>(m_ring + (read & RING_MASK));
			const uint32_t size = cmd->size;
			if (cmd->op != OP_WRAP)
			{
				Execute(cmd);
				++executed;
			}
			read += size;
			m_consumed.store(read, std::memory_order_release);
			m_executed.store(executed, std::memory_order_release);
			if (m_waitArmed.load(std::memory_order_acquire) && Reached(executed, m_waitTarget.load(std::memory_order_relaxed)))
				NotifyProducer();
		}
	}
}

bool ThreadedDevice::IdleUntilWork(uint32_t read)
{
	for (int i = 0; i < CONSUMER_SPINS; ++i)
	{
		if (m_published.load(std::memory_order_acquire) != read)
			return true;
		SpinPause();
	}
	m_consumerSleeping.store(true, std::memory_order_seq_cst);
	if (m_published.load(std::memory_order_seq_cst) != read)
	{
		m_consumerSleeping.store(false, std::memory_order_relaxed);
		return true;
	}
	{
		std::unique_lock<std::mutex> lock(m_wakeMutex);
		while (m_published.load(std::memory_order_acquire) == read && !m_quit.load(std::memory_order_acquire))
			m_wakeCv.wait(lock);
	}
	m_consumerSleeping.store(false, std::memory_order_relaxed);
	return m_published.load(std::memory_order_acquire) != read || !m_quit.load(std::memory_order_acquire);
}
#endif

#if RTS_MACOS
void* ThreadedDevice::ThreadMain(void* self)
{
	static_cast<ThreadedDevice*>(self)->Run();
	return nullptr;
}
#endif

#if RTS_ANDROID
void* ThreadedDevice::ThreadMain(void* self)
{
	static_cast<ThreadedDevice*>(self)->Run();
	return nullptr;
}

bool ThreadedDevice::StartAndroid()
{
	if (!Start())
		return false;
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	// The device builds its shaders on this thread, and the GL driver takes stack too: as the game's thread has.
	pthread_attr_setstacksize(&attributes, size_t(8) << 20);
	const int created = pthread_create(&m_pthread, &attributes, &ThreadedDevice::ThreadMain, this);
	pthread_attr_destroy(&attributes);
	if (created != 0)
	{
		ThreadLog("Render thread: no thread (%d), the device stays on the game's thread", created);
		return false;
	}
	m_threadStarted = true;
	return true;
}

namespace
{
ThreadedDevice* theThreaded = nullptr;
} // namespace
#endif

void ThreadedDevice::NotifyProducer()
{
#ifdef __EMSCRIPTEN__
	m_doneWord.fetch_add(1, std::memory_order_seq_cst);
	emscripten_futex_wake(&m_doneWord, INT_MAX);
#else
	{
		std::lock_guard<std::mutex> lock(m_waitMutex);
	}
	m_waitCv.notify_all();
#endif
}

#ifdef __EMSCRIPTEN__
/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// The browser's render thread: the tasks of its worker.

// A task: the calls up to a Present, whose frame shows when the task ends (1: JavaScript calls this again at once, in a
// task of its own), or until the game gave nothing for a while (0: back to the event loop, where the callbacks of the
// GPU run; the game's next call wakes the thread with a message).
int ThreadedDevice::Pump()
{
	uint32_t read = m_read;
	uint32_t executed = m_readExecuted;
	bool presented = false;
	while (!presented)
	{
		const uint32_t published = m_published.load(std::memory_order_acquire);
		if (read == published)
		{
			// Everything ran: the game may wait for that. The fence pairs with the one of WaitExecuted.
			std::atomic_thread_fence(std::memory_order_seq_cst);
			if (m_waitArmed.load(std::memory_order_acquire) && Reached(executed, m_waitTarget.load(std::memory_order_relaxed)))
				NotifyProducer();
			if (!WaitForWork(read))
				break;
			continue;
		}
		while (read != published && !presented)
		{
			const Cmd* cmd = reinterpret_cast<const Cmd*>(m_ring + (read & RING_MASK));
			const uint32_t size = cmd->size;
			if (cmd->op != OP_WRAP)
			{
				presented = cmd->op == OP_PRESENT;
				Execute(cmd);
				++executed;
			}
			read += size;
			m_consumed.store(read, std::memory_order_release);
			m_executed.store(executed, std::memory_order_release);
			if (m_waitArmed.load(std::memory_order_acquire) && Reached(executed, m_waitTarget.load(std::memory_order_relaxed)))
				NotifyProducer();
		}
	}
	m_read = read;
	m_readExecuted = executed;
	return presented ? 1 : 0;
}

// Asleep on the word of the ring a while, which the game's next call wakes, then back to the event loop (false).
bool ThreadedDevice::WaitForWork(uint32_t read)
{
	const double spinUntil = emscripten_get_now() + CONSUMER_SPIN_MS;
	do
	{
		for (int i = 0; i < 256; ++i)
		{
			if (m_published.load(std::memory_order_acquire) != read)
				return true;
		}
	}
	while (emscripten_get_now() < spinUntil);
	m_consumerSleeping.store(true, std::memory_order_seq_cst);
	const double until = emscripten_get_now() + PARK_AFTER_MS;
	for (;;)
	{
		if (m_published.load(std::memory_order_seq_cst) != read)
			break;
		const double left = until - emscripten_get_now();
		if (left <= 0.0)
			break;
		emscripten_futex_wait(&m_published, read, left);
	}
	m_consumerSleeping.store(false, std::memory_order_relaxed);
	if (m_published.load(std::memory_order_acquire) != read)
		return true;
	m_parked.store(true, std::memory_order_seq_cst);
	// A call published meanwhile, for which the game sent no message (it did not see the thread go): on at once.
	if (m_published.load(std::memory_order_seq_cst) != read && m_parked.exchange(false, std::memory_order_acq_rel))
		return true;
	return false;
}

// The thread went back to its event loop: one message wakes it there, by whoever takes the flag.
void ThreadedDevice::WakeParked()
{
	if (m_parked.exchange(false, std::memory_order_acq_rel))
		web_render_wake();
}

void ThreadedDevice::Ready(bool gpu)
{
	m_gpu = gpu;
	m_startedWord.store(1, std::memory_order_seq_cst);
	emscripten_futex_wake(&m_startedWord, INT_MAX);
}

void ThreadedDevice::Attach(IDirect3DDevice8* real)
{
	m_real = real;
}

namespace
{
ThreadedDevice* theThreaded = nullptr;

int WebRenderPump()
{
	return theThreaded->Pump();
}

void WebRenderReady(int gpu)
{
	theThreaded->Ready(gpu != 0);
}

void* WebRenderThreadMain(void*)
{
	// The canvas and the port come as a message: the worker waits in its event loop, and the thread stays.
	web_render_thread_listen(&WebRenderPump, &WebRenderReady);
	emscripten_exit_with_live_runtime();
	return nullptr;
}
} // namespace

bool ThreadedDevice::StartWeb()
{
	if (!Start())
		return false;
	pthread_attr_t attributes;
	pthread_attr_init(&attributes);
	// The device builds its shaders and pipelines on this thread: a stack as the game's has, not the 64 KB of a pthread.
	pthread_attr_setstacksize(&attributes, size_t(4) << 20);
	const int created = pthread_create(&m_pthread, &attributes, &WebRenderThreadMain, nullptr);
	pthread_attr_destroy(&attributes);
	if (created != 0)
	{
		ThreadLog("Render thread: no thread (%d), the device stays on the game's thread", created);
		return false;
	}
	if (!web_render_thread_give(reinterpret_cast<void*>(m_pthread)))
	{
		// Its worker is not there: the canvas stays here, and the thread waits in its event loop for nothing.
		ThreadLog("Render thread: the canvas could not go to its worker, the device stays on the game's thread");
		return false;
	}
	// The canvas is the thread's now: what is left is its device of WebGPU, which it asks the browser for.
	const double since = emscripten_get_now();
	while (m_startedWord.load(std::memory_order_seq_cst) == 0)
	{
		emscripten_proxy_execute_queue(emscripten_proxy_get_system_queue());
		emscripten_futex_wait(&m_startedWord, 0, PRODUCER_SLICE_MS);
		if (emscripten_get_now() - since > 30000.0)
		{
			ThreadLog("Render thread: its worker did not start its device in 30 s");
			break;
		}
	}
	return true;
}
#endif

void ThreadedDevice::Execute(const Cmd* cmd)
{
	IDirect3DDevice8* device = m_real;
	switch (cmd->op)
	{
	case OP_RENDER_STATE:
	{
		const CmdRenderState* c = static_cast<const CmdRenderState*>(cmd);
		device->SetRenderState(D3DRENDERSTATETYPE(c->state), c->value);
		break;
	}
	case OP_TEXTURE_STAGE_STATE:
	{
		const CmdStageState* c = static_cast<const CmdStageState*>(cmd);
		device->SetTextureStageState(c->stage, D3DTEXTURESTAGESTATETYPE(c->type), c->value);
		break;
	}
	case OP_TRANSFORM:
	{
		const CmdTransform* c = static_cast<const CmdTransform*>(cmd);
		device->SetTransform(D3DTRANSFORMSTATETYPE(c->state), &c->matrix);
		break;
	}
	case OP_MULTIPLY_TRANSFORM:
	{
		const CmdTransform* c = static_cast<const CmdTransform*>(cmd);
		device->MultiplyTransform(D3DTRANSFORMSTATETYPE(c->state), &c->matrix);
		break;
	}
	case OP_TEXTURE:
	{
		const CmdTexture* c = static_cast<const CmdTexture*>(cmd);
		device->SetTexture(c->stage, c->texture);
		if (c->texture != nullptr)
			c->texture->Release();
		break;
	}
	case OP_STREAM_SOURCE:
	{
		const CmdStream* c = static_cast<const CmdStream*>(cmd);
		device->SetStreamSource(c->stream, c->buffer, c->stride);
		if (c->buffer != nullptr)
			c->buffer->Release();
		break;
	}
	case OP_INDICES:
	{
		const CmdIndices* c = static_cast<const CmdIndices*>(cmd);
		device->SetIndices(c->buffer, c->base);
		if (c->buffer != nullptr)
			c->buffer->Release();
		break;
	}
	case OP_VERTEX_SHADER:
		device->SetVertexShader(static_cast<const CmdHandle*>(cmd)->handle);
		break;
	case OP_PIXEL_SHADER:
		device->SetPixelShader(static_cast<const CmdHandle*>(cmd)->handle);
		break;
	case OP_VERTEX_SHADER_CONSTANT:
	{
		const CmdConstants* c = static_cast<const CmdConstants*>(cmd);
		device->SetVertexShaderConstant(c->reg, Payload(c), c->count);
		break;
	}
	case OP_PIXEL_SHADER_CONSTANT:
	{
		const CmdConstants* c = static_cast<const CmdConstants*>(cmd);
		device->SetPixelShaderConstant(c->reg, Payload(c), c->count);
		break;
	}
	case OP_VIEWPORT:
		device->SetViewport(&static_cast<const CmdViewport*>(cmd)->viewport);
		break;
	case OP_MATERIAL:
		device->SetMaterial(&static_cast<const CmdMaterial*>(cmd)->material);
		break;
	case OP_LIGHT:
	{
		const CmdLight* c = static_cast<const CmdLight*>(cmd);
		device->SetLight(c->index, &c->light);
		break;
	}
	case OP_LIGHT_ENABLE:
	{
		const CmdLightEnable* c = static_cast<const CmdLightEnable*>(cmd);
		device->LightEnable(c->index, c->enable);
		break;
	}
	case OP_CLIP_PLANE:
	{
		const CmdClipPlane* c = static_cast<const CmdClipPlane*>(cmd);
		device->SetClipPlane(c->index, c->plane);
		break;
	}
	case OP_RENDER_TARGET:
	{
		const CmdTargets* c = static_cast<const CmdTargets*>(cmd);
		device->SetRenderTarget(c->target, c->depth);
		if (c->target != nullptr)
			c->target->Release();
		if (c->depth != nullptr)
			c->depth->Release();
		break;
	}
	case OP_CLEAR:
	{
		const CmdClear* c = static_cast<const CmdClear*>(cmd);
		device->Clear(c->count, c->count != 0 ? reinterpret_cast<const D3DRECT*>(Payload(c)) : nullptr, c->flags, c->color, c->z, c->stencil);
		break;
	}
	case OP_DRAW:
	{
		const CmdDraw* c = static_cast<const CmdDraw*>(cmd);
		device->DrawPrimitive(D3DPRIMITIVETYPE(c->type), c->start, c->count);
		break;
	}
	case OP_DRAW_INDEXED:
	{
		const CmdDrawIndexed* c = static_cast<const CmdDrawIndexed*>(cmd);
		device->DrawIndexedPrimitive(D3DPRIMITIVETYPE(c->type), c->minIndex, c->vertices, c->startIndex, c->count);
		break;
	}
	case OP_DRAW_UP:
	{
		const CmdDrawUP* c = static_cast<const CmdDrawUP*>(cmd);
		device->DrawPrimitiveUP(D3DPRIMITIVETYPE(c->type), c->count, Payload(c), c->stride);
		break;
	}
	case OP_MODERN_LIGHT_SETS:
	{
		const CmdModernLightSets* c = static_cast<const CmdModernLightSets*>(cmd);
		if (m_realModern != nullptr)
			m_realModern->Set_Light_Sets(c->first, c->count, reinterpret_cast<const DX8Modern::LightSet*>(Payload(c)));
		break;
	}
	case OP_MODERN_BONES:
	{
		const CmdModernBones* c = static_cast<const CmdModernBones*>(cmd);
		if (m_realModern != nullptr)
			m_realModern->Set_Bones(c->first, c->count, reinterpret_cast<const float*>(Payload(c)));
		break;
	}
	case OP_MODERN_DRAW_INSTANCED:
	{
		const CmdModernDraw* c = static_cast<const CmdModernDraw*>(cmd);
		if (m_realModern != nullptr)
			m_realModern->Draw_Indexed_Instanced(c->type, c->minIndex, c->vertices, c->startIndex, c->count, Payload(c), c->instances, c->kind);
		break;
	}
	case OP_MODERN_DRAW_SPRITES:
	{
		const CmdModernSprites* c = static_cast<const CmdModernSprites*>(cmd);
		if (m_realModern != nullptr)
			m_realModern->Draw_Indexed_Sprites(c->minIndex, c->vertices, c->startIndex, c->count, c->texture, c->textures);
		for (unsigned i = 0; i < c->textures; ++i)
			if (c->texture[i] != nullptr)
				c->texture[i]->Release();
		break;
	}
	case OP_DRAW_INDEXED_UP:
	{
		const CmdDrawIndexedUP* c = static_cast<const CmdDrawIndexedUP*>(cmd);
		device->DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE(c->type), c->minIndex, c->vertices, c->count, Payload(c), D3DFORMAT(c->format),
			Payload(c) + Align8(c->indexBytes), c->stride);
		break;
	}
	case OP_BEGIN_SCENE:
		device->BeginScene();
		break;
	case OP_END_SCENE:
		device->EndScene();
		break;
	case OP_PRESENT:
	{
		const CmdPresent* c = static_cast<const CmdPresent*>(cmd);
		const HRESULT hr = device->Present(c->hasSource ? &c->source : nullptr, c->hasDest ? &c->dest : nullptr, c->window, nullptr);
		m_presentResult.store(long(hr), std::memory_order_release);
		break;
	}
	case OP_DELETE_VERTEX_SHADER:
		device->DeleteVertexShader(static_cast<const CmdHandle*>(cmd)->handle);
		break;
	case OP_DELETE_PIXEL_SHADER:
		device->DeletePixelShader(static_cast<const CmdHandle*>(cmd)->handle);
		break;
	case OP_GAMMA_RAMP:
	{
		const CmdGamma* c = static_cast<const CmdGamma*>(cmd);
		device->SetGammaRamp(c->flags, &c->ramp);
		break;
	}
	case OP_PALETTE_ENTRIES:
	{
		const CmdPalette* c = static_cast<const CmdPalette*>(cmd);
		device->SetPaletteEntries(c->number, c->entries);
		break;
	}
	case OP_CURRENT_TEXTURE_PALETTE:
		device->SetCurrentTexturePalette(static_cast<const CmdHandle*>(cmd)->handle);
		break;
	case OP_CLIP_STATUS:
		device->SetClipStatus(&static_cast<const CmdClipStatus*>(cmd)->status);
		break;
	case OP_COPY_RECTS:
	{
		const CmdCopyRects* c = static_cast<const CmdCopyRects*>(cmd);
		const uint8_t* payload = Payload(c);
		const UINT listed = c->hasRects ? c->count : 0;
		device->CopyRects(c->source, c->hasRects ? reinterpret_cast<const RECT*>(payload) : nullptr, c->count, c->dest,
			c->hasPoints ? reinterpret_cast<const POINT*>(payload + listed * sizeof(RECT)) : nullptr);
		c->source->Release();
		c->dest->Release();
		break;
	}
	case OP_UPLOAD_VERTICES:
	{
		const CmdUpload* c = static_cast<const CmdUpload*>(cmd);
		IDirect3DVertexBuffer8* buffer = static_cast<IDirect3DVertexBuffer8*>(c->buffer);
		BYTE* data = nullptr;
		if (SUCCEEDED(buffer->Lock(c->offset, c->lockSize, &data, c->flags)))
		{
			if (data != nullptr)
				memcpy(data, c->data, c->length);
			buffer->Unlock();
		}
		buffer->Release();
		if (c->owned)
			free(const_cast<uint8_t*>(c->data));
		break;
	}
	case OP_UPLOAD_INDICES:
	{
		const CmdUpload* c = static_cast<const CmdUpload*>(cmd);
		IDirect3DIndexBuffer8* buffer = static_cast<IDirect3DIndexBuffer8*>(c->buffer);
		BYTE* data = nullptr;
		if (SUCCEEDED(buffer->Lock(c->offset, c->lockSize, &data, c->flags)))
		{
			if (data != nullptr)
				memcpy(data, c->data, c->length);
			buffer->Unlock();
		}
		buffer->Release();
		if (c->owned)
			free(const_cast<uint8_t*>(c->data));
		break;
	}
	case OP_CALL:
	{
		const CmdCall* c = static_cast<const CmdCall*>(cmd);
		c->work(c->context);
		break;
	}
	default:
		break;
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// The buffers.

template <class Interface, class Desc, Op UploadOp>
ThreadedBuffer<Interface, Desc, UploadOp>::ThreadedBuffer(ThreadedDevice* device, Interface* real) :
	m_device(device),
	m_real(real),
	m_refs(1),
	m_copy(nullptr),
	m_everLocked(false)
{
	memset(&m_desc, 0, sizeof(m_desc));
	m_real->GetDesc(&m_desc);
	if (s_vtable == nullptr)
		s_vtable = *reinterpret_cast<void* const*>(this);
	m_device->BufferMade();
}

template <class Interface, class Desc, Op UploadOp>
ThreadedBuffer<Interface, Desc, UploadOp>::~ThreadedBuffer()
{
	// A lock never unlocked keeps no staging, nor memory of its own.
	for (size_t i = 0; i < m_locks.size(); ++i)
	{
		if (m_locks[i].span != nullptr && m_locks[i].span->open)
		{
			m_locks[i].span->seq = m_device->Submitted();
			m_locks[i].span->open = false;
		}
		if (m_locks[i].kind == LOCK_HEAP)
			free(m_locks[i].data);
	}
	m_real->Release();
	free(m_copy);
	m_device->BufferGone();
}

template <class Interface, class Desc, Op UploadOp>
Interface* ThreadedBuffer<Interface, Desc, UploadOp>::Unwrap(Interface* buffer)
{
	if (buffer != nullptr && s_vtable != nullptr && *reinterpret_cast<void* const*>(buffer) == s_vtable)
		return static_cast<ThreadedBuffer*>(buffer)->m_real;
	return buffer;
}

template <class Interface, class Desc, Op UploadOp>
HRESULT ThreadedBuffer<Interface, Desc, UploadOp>::QueryInterface(REFIID riid, void** object)
{
	if (object == nullptr)
		return E_POINTER;
	void* real = nullptr;
	const HRESULT hr = m_real->QueryInterface(riid, &real);
	if (FAILED(hr))
	{
		*object = nullptr;
		return hr;
	}
	static_cast<IUnknown*>(real)->Release();
	AddRef();
	*object = static_cast<Interface*>(this);
	return hr;
}

template <class Interface, class Desc, Op UploadOp>
ULONG ThreadedBuffer<Interface, Desc, UploadOp>::AddRef()
{
	return ++m_refs;
}

template <class Interface, class Desc, Op UploadOp>
ULONG ThreadedBuffer<Interface, Desc, UploadOp>::Release()
{
	const ULONG refs = --m_refs;
	if (refs == 0)
		delete this;
	return refs;
}

template <class Interface, class Desc, Op UploadOp>
HRESULT ThreadedBuffer<Interface, Desc, UploadOp>::GetDevice(IDirect3DDevice8** device)
{
	if (device == nullptr)
		return D3DERR_INVALIDCALL;
	m_device->AddRef();
	*device = m_device;
	return D3D_OK;
}

template <class Interface, class Desc, Op UploadOp>
HRESULT ThreadedBuffer<Interface, Desc, UploadOp>::GetDesc(Desc* desc)
{
	if (desc == nullptr)
		return D3DERR_INVALIDCALL;
	*desc = m_desc;
	return D3D_OK;
}

// The copy of what the buffer holds, read from the real one once, after every upload before ran.
template <class Interface, class Desc, Op UploadOp>
bool ThreadedBuffer<Interface, Desc, UploadOp>::MakeCopy()
{
	uint8_t* copy = static_cast<uint8_t*>(malloc(m_desc.Size));
	if (copy == nullptr)
		return false;
	Interface* real = m_real;
	const UINT size = m_desc.Size;
	m_device->Call(SYNC_SHADOW, [real, copy, size]()
	{
		BYTE* data = nullptr;
		if (SUCCEEDED(real->Lock(0, 0, &data, D3DLOCK_READONLY)))
		{
			if (data != nullptr)
				memcpy(copy, data, size);
			else
				memset(copy, 0, size);
			real->Unlock();
		}
		else
		{
			memset(copy, 0, size);
		}
		return 0;
	});
	m_copy = copy;
	m_device->AddCopyBytes(m_desc.Size);
	return true;
}

template <class Interface, class Desc, Op UploadOp>
HRESULT ThreadedBuffer<Interface, Desc, UploadOp>::LockDirect(LockRegion& region, BYTE** data)
{
#if DX8T_DEVICE_ON_THREAD
	// The browser and the Android app: the real buffer is the render thread's alone. A read takes the copy here; a write that the staging
	// cannot take gets memory of its own, which goes to the thread at the unlock (it writes all the lock holds: a lock
	// that keeps what it does not write has the copy here).
	if (region.flags & D3DLOCK_READONLY)
	{
		if (m_copy == nullptr && !MakeCopy())
			return D3DERR_OUTOFVIDEOMEMORY;
		region.kind = LOCK_COPY_READ;
		region.data = m_copy + region.offset;
	}
	else
	{
		// A first lock keeps zeros where the game does not write, as the staged one does (Lock).
		const bool first = !m_everLocked && !(region.flags & D3DLOCK_DISCARD);
		region.data = static_cast<uint8_t*>(first ? calloc(1, region.length) : malloc(region.length));
		if (region.data == nullptr)
			return D3DERR_OUTOFVIDEOMEMORY;
		region.kind = LOCK_HEAP;
		m_everLocked = true;
	}
	region.span = nullptr;
	m_locks.push_back(region);
	*data = region.data;
	return D3D_OK;
#else
	m_device->Sync(SYNC_LOCK);
	const HRESULT hr = m_real->Lock(region.offset, region.lockSize, data, region.flags);
	if (FAILED(hr))
		return hr;
	region.kind = LOCK_DIRECT;
	region.data = *data;
	region.span = nullptr;
	m_locks.push_back(region);
	if (!(region.flags & D3DLOCK_READONLY))
		m_everLocked = true;
	return hr;
#endif
}

template <class Interface, class Desc, Op UploadOp>
HRESULT ThreadedBuffer<Interface, Desc, UploadOp>::Lock(UINT offset, UINT size, BYTE** data, DWORD flags)
{
	if (data == nullptr)
		return D3DERR_INVALIDCALL;
	*data = nullptr;
	const UINT total = m_desc.Size;
	if (offset > total || (size != 0 && size > total - offset))
		return D3DERR_INVALIDCALL;

	LockRegion region;
	region.kind = LOCK_STAGED;
	region.flags = flags;
	region.offset = offset;
	region.lockSize = size;
	region.length = size != 0 ? size : total - offset;
	region.data = nullptr;
	region.span = nullptr;

	if (flags & D3DLOCK_READONLY)
	{
		if (m_copy == nullptr)
			return LockDirect(region, data);
		region.kind = LOCK_COPY_READ;
		region.data = m_copy + offset;
	}
	else if ((flags & (D3DLOCK_DISCARD | D3DLOCK_NOOVERWRITE)) || !m_everLocked)
	{
		// What the game writes is all the lock holds: it was nothing before (the first lock), or it may be anything
		// (DISCARD), or the game promises to write only what no draw uses (NOOVERWRITE).
		region.data = m_device->StagingAlloc(region.length, &region.span);
		if (region.data == nullptr)
			return LockDirect(region, data);
		region.kind = LOCK_STAGED;
		// TheSuperHackers @bugfix tedovichka 14/11/2026 A first lock keeps what the game does not write as the new buffer
		// has it: zeros. The terrain locks a whole tile and writes only the vertices of the map in it, and the vertices left
		// out make triangles of nothing at the origin. The staging ring held the bytes of earlier uploads there: in a match
		// after a match in the same engine those vertices lay all over the screen, which showed no world (14 Nov 2026).
		if (!m_everLocked && !(flags & D3DLOCK_DISCARD))
			memset(region.data, 0, region.length);
	}
	else
	{
		// What the game does not write stays: the copy here has it.
		if (m_copy == nullptr && !MakeCopy())
			return LockDirect(region, data);
		region.kind = LOCK_COPY;
		region.data = m_copy + offset;
	}
	m_everLocked = true;
	m_locks.push_back(region);
	*data = region.data;
	return D3D_OK;
}

template <class Interface, class Desc, Op UploadOp>
HRESULT ThreadedBuffer<Interface, Desc, UploadOp>::Unlock()
{
	if (m_locks.empty())
		return D3DERR_INVALIDCALL;
	const LockRegion region = m_locks.back();
	m_locks.pop_back();
	switch (region.kind)
	{
	case LOCK_DIRECT:
		if (m_copy != nullptr && !(region.flags & D3DLOCK_READONLY))
			memcpy(m_copy + region.offset, region.data, region.length);
		return m_real->Unlock();
	case LOCK_COPY_READ:
		return D3D_OK;
	case LOCK_STAGED:
		if (m_copy != nullptr)
			memcpy(m_copy + region.offset, region.data, region.length);
		m_device->RecordUpload(UploadOp, m_real, region, region.data, region.span);
		return D3D_OK;
	case LOCK_HEAP:
		if (m_copy != nullptr)
			memcpy(m_copy + region.offset, region.data, region.length);
		m_device->RecordUploadOwned(UploadOp, m_real, region, region.data);
		return D3D_OK;
	case LOCK_COPY:
	{
		Span* span = nullptr;
		uint8_t* staged = m_device->StagingAlloc(region.length, &span);
		if (staged != nullptr)
		{
			memcpy(staged, m_copy + region.offset, region.length);
			m_device->RecordUpload(UploadOp, m_real, region, staged, span);
			return D3D_OK;
		}
#if DX8T_DEVICE_ON_THREAD
		uint8_t* heap = static_cast<uint8_t*>(malloc(region.length));
		if (heap == nullptr)
			return D3DERR_OUTOFVIDEOMEMORY;
		memcpy(heap, m_copy + region.offset, region.length);
		m_device->RecordUploadOwned(UploadOp, m_real, region, heap);
		return D3D_OK;
#else
		m_device->Sync(SYNC_STAGING);
		BYTE* data = nullptr;
		HRESULT hr = m_real->Lock(region.offset, region.lockSize, &data, region.flags);
		if (SUCCEEDED(hr))
		{
			if (data != nullptr)
				memcpy(data, m_copy + region.offset, region.length);
			hr = m_real->Unlock();
		}
		return hr;
#endif
	}
	}
	return D3D_OK;
}

} // namespace

#if DX8T_DEVICE_ON_THREAD
bool DX8Threaded::Requested()
{
	return theThreaded != nullptr;
}

IDirect3DDevice8* DX8Threaded::Wrap(IDirect3DDevice8* device)
{
	if (theThreaded == nullptr || device == nullptr)
		return device;
	theThreaded->Attach(device);
	theThreaded->RegisterModern();
	ThreadLog("Render thread: the device and the GPU are on a thread of their own (ring %u MB, staging %u MB, one frame in flight)",
		unsigned(RING_SIZE >> 20), unsigned(STAGING_SIZE >> 20));
	return theThreaded;
}

bool DX8Threaded::StartThread(bool* gpu)
{
	*gpu = false;
	if (theThreaded != nullptr)
	{
		*gpu = theThreaded->GpuStarted();
		return true;
	}
#if RTS_ANDROID
	// The Android app: the thread unless COMMANDERS_RENDER_THREAD=0 in the environment of the engine (--env).
	const char* wanted = getenv("COMMANDERS_RENDER_THREAD");
	if (wanted != nullptr && wanted[0] == '0')
		return false;
	ThreadedDevice* started = new ThreadedDevice(nullptr);
	theThreaded = started;
	if (!started->StartAndroid())
	{
		theThreaded = nullptr;
		return false;
	}
	ThreadLog("Render thread: started, the context of GL and the device are made on it");
	return true;
#else
	if (!web_render_thread_requested())
		return false;
	ThreadedDevice* threaded = new ThreadedDevice(nullptr);
	// The tasks of its worker find it here from the start.
	theThreaded = threaded;
	if (!threaded->StartWeb())
	{
		theThreaded = nullptr;
		return false;
	}
	*gpu = threaded->GpuStarted();
	ThreadLog("Render thread: its worker has the canvas, %s", *gpu ? "and its device of WebGPU" : "for WebGL2");
	return true;
#endif
}

void DX8Threaded::RunOnThread(void (*work)(void*), void* context)
{
	ThreadedDevice* threaded = theThreaded;
	if (threaded == nullptr || threaded->OnThread())
		work(context);
	else
		threaded->RunOnThread(work, context, SYNC_OTHER);
}

bool DX8Threaded::DeferToThread(void (*work)(void*), void* context)
{
	ThreadedDevice* threaded = theThreaded;
	if (threaded == nullptr || threaded->OnThread())
		return false;
	threaded->Defer(work, context);
	return true;
}

IDirect3DDevice8* DX8Threaded::Device()
{
	return theThreaded != nullptr && theThreaded->Attached() ? theThreaded : nullptr;
}

#else

bool DX8Threaded::Requested()
{
	const char* value = getenv("COMMANDERS_RENDER_THREAD");
	return value != nullptr && value[0] == '1';
}

IDirect3DDevice8* DX8Threaded::Wrap(IDirect3DDevice8* device)
{
	if (device == nullptr)
		return device;
	ThreadedDevice* threaded = new ThreadedDevice(device);
	if (!threaded->Start())
	{
		ThreadLog("Render thread: no memory for its rings, the calls stay on the game's thread");
		// The device is not the proxy's yet: it was never released by it.
		device->AddRef();
		threaded->Release();
		return device;
	}
	ThreadLog("Render thread: the calls of Direct3D go to a thread of their own (ring %u MB, staging %u MB, one frame in flight)",
		unsigned(RING_SIZE >> 20), unsigned(STAGING_SIZE >> 20));
	threaded->RegisterModern();
#if DX8T_OWN_DEVICE
	// The engine's own device has the draws of the modern renderer, which no d3d8.dll has: it is the one to ask the
	// thread for the work of its objects.
	if (DX8Modern::Find(device) != nullptr)
		theOwnThreaded = threaded;
#endif
	return threaded;
}

#if DX8T_OWN_DEVICE
bool DX8Threaded::StartThread(bool* gpu)
{
	// The thread starts with Wrap, after the device is made.
	*gpu = false;
	return false;
}

void DX8Threaded::RunOnThread(void (*work)(void*), void* context)
{
	ThreadedDevice* threaded = theOwnThreaded;
	if (threaded == nullptr || threaded->OnThread())
		work(context);
	else
		threaded->RunOnThread(work, context, SYNC_OTHER);
}

bool DX8Threaded::DeferToThread(void (*work)(void*), void* context)
{
	ThreadedDevice* threaded = theOwnThreaded;
	if (threaded == nullptr || threaded->OnThread())
		return false;
	threaded->Defer(work, context);
	return true;
}

IDirect3DDevice8* DX8Threaded::Device()
{
	return theOwnThreaded;
}
#endif

#endif

#endif
