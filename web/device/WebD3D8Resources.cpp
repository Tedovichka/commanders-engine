// The resources of the Direct3D 8 on WebGL2 or WebGPU: textures, surfaces, vertex and index buffers, see
// WebD3D8.h. Their objects of WebGPU are made and written in WebGpuDevice.cpp.
#include "WebD3D8.h"
#if RTS_ANDROID
#include "AndroidStreamRing.h"
#endif

#include <GLES2/gl2ext.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

using WebFormats::RGBA;

// WebGpuDevice.cpp: lets go of a texture or buffer of WebGPU, destroyed at once when no commands waiting
// to be submitted hold it.
void WebGpuRelease(WGPUTexture texture, WGPUTextureView view, uint64_t batch);
void WebGpuRelease(WGPUBuffer buffer, uint64_t batch);

// ----------------------------------------------------------------------------------------------
// Resources
// ----------------------------------------------------------------------------------------------
// The device that the game calls: with the render thread, the one that queues to it (dx8threaded.cpp).
#define WEB_RESOURCE_GET_DEVICE(CLASS)							\
	HRESULT CLASS::GetDevice(IDirect3DDevice8** device)		\
	{															\
		IDirect3DDevice8* game = DX8Threaded::Device();			\
		*device = game != nullptr ? game : theWebDevice;		\
		(*device)->AddRef();									\
		return D3D_OK;											\
	}
WEB_RESOURCE_GET_DEVICE(WebTexture)
WEB_RESOURCE_GET_DEVICE(WebVertexBuffer)
WEB_RESOURCE_GET_DEVICE(WebIndexBuffer)
WEB_RESOURCE_GET_DEVICE(WebSurface)

// ----------------------------------------------------------------------------------------------
// Surfaces
// ----------------------------------------------------------------------------------------------
WebSurface::WebSurface(Kind kind, UINT width, UINT height, D3DFORMAT format)
	: m_kind(kind), m_width(width), m_height(height), m_format(format)
{
	if (kind == IMAGE)
	{
		m_data.resize(WebFormats::levelSize(format, width, height));
	}
	else if (!theWebGpu)
	{
		glGenRenderbuffers(1, &m_renderbuffer);
		glBindRenderbuffer(GL_RENDERBUFFER, m_renderbuffer);
		glRenderbufferStorage(GL_RENDERBUFFER, kind == DEPTH_BUFFER ? GL_DEPTH24_STENCIL8 : GL_RGBA8, width, height);
	}
}

WebSurface::WebSurface(WebTexture* texture, UINT level)
	: m_kind(TEXTURE_LEVEL), m_width(texture->level(level).width), m_height(texture->level(level).height),
	m_format(texture->format()), m_texture(texture), m_level(level)
{
}

WebSurface::~WebSurface()
{
	if (m_renderbuffer != 0)
		glDeleteRenderbuffers(1, &m_renderbuffer);
	if (m_gpuTexture != nullptr)
		WebGpuRelease(m_gpuTexture, m_gpuView, ~0ull);
}

ULONG WebSurface::AddRef()
{
	if (m_texture != nullptr)
		return m_texture->AddRef();
	return ++m_references;
}

ULONG WebSurface::Release()
{
	if (m_texture != nullptr)
		return m_texture->Release();
	const ULONG references = --m_references;
	if (references == 0)
		destroy(this);
	return references;
}

HRESULT WebSurface::GetContainer(REFIID, void** container)
{
	if (m_texture == nullptr)
	{
		*container = nullptr;
		return D3DERR_INVALIDCALL;
	}
	m_texture->AddRef();
	*container = static_cast<IDirect3DTexture8*>(m_texture);
	return D3D_OK;
}

HRESULT WebSurface::GetDesc(D3DSURFACE_DESC* desc)
{
	desc->Format = m_format;
	desc->Type = D3DRTYPE_SURFACE;
	desc->Usage = m_kind == COLOR_BUFFER ? D3DUSAGE_RENDERTARGET : m_kind == DEPTH_BUFFER ? D3DUSAGE_DEPTHSTENCIL
		: m_texture != nullptr ? m_texture->usage() : 0;
	desc->Pool = m_texture != nullptr ? m_texture->pool() : m_kind == IMAGE ? D3DPOOL_SYSTEMMEM : D3DPOOL_DEFAULT;
	desc->Size = WebFormats::levelSize(m_format, m_width, m_height);
	desc->MultiSampleType = D3DMULTISAMPLE_NONE;
	desc->Width = m_width;
	desc->Height = m_height;
	return D3D_OK;
}

uint8_t* WebSurface::data()
{
	if (m_texture != nullptr)
		return m_texture->level(m_level).data.data();
	return m_kind == IMAGE ? m_data.data() : nullptr;
}

int WebSurface::pitch() const
{
	return WebFormats::pitch(m_format, m_width);
}

bool WebSurface::isRenderTarget() const
{
	return m_kind == COLOR_BUFFER || (m_texture != nullptr && m_texture->isRenderTarget());
}

void WebSurface::markDirty()
{
	if (m_texture != nullptr)
		m_texture->markDirty(m_level);
}

void WebSurface::readPixels(const RECT& rect, std::vector<RGBA>& out)
{
	const int width = rect.right - rect.left;
	const int height = rect.bottom - rect.top;
	out.resize(width * height);
	if (!isRenderTarget())
	{
		WebFormats::RGBA* row = out.data();
		const uint8_t* bytes = data();
		if (bytes == nullptr)
			return;
		const int size = WebFormats::bytesPerPixel(m_format);
		if (WebFormats::isCompressed(m_format))
		{
			std::vector<RGBA> all(m_width * m_height);
			WebFormats::decodeLevel(m_format, bytes, pitch(), m_width, m_height, all.data());
			for (int y = 0; y < height; ++y)
				for (int x = 0; x < width; ++x)
					out[y * width + x] = all[(rect.top + y) * m_width + rect.left + x];
			return;
		}
		for (int y = 0; y < height; ++y, row += width)
			for (int x = 0; x < width; ++x)
				row[x] = WebFormats::decodePixel(m_format, bytes + (rect.top + y) * pitch() + (rect.left + x) * size);
		return;
	}
	if (theWebGpu)
	{
		// WebGPU reads the GPU back only later, which a lock cannot wait for.
		static bool told = false;
		if (!told)
			printf("WebD3D8: WebGPU does not read a render target back at once: it reads black\n");
		told = true;
		memset(out.data(), 0, out.size() * sizeof(RGBA));
		return;
	}
	// The rows of every framebuffer are those of Direct3D: GL reads them from the first one up. On the render thread when it
	// runs (dx8threaded.cpp), whose worker has the context of GL.
	struct Read { WebSurface* surface; const RECT* rect; RGBA* out; };
	Read read = { this, &rect, out.data() };
	DX8Threaded::RunOnThread([](void* context)
	{
		Read* r = static_cast<Read*>(context);
		glBindFramebuffer(GL_READ_FRAMEBUFFER, theWebDevice->framebufferOf(r->surface, nullptr));
		glReadPixels(r->rect->left, r->rect->top, r->rect->right - r->rect->left, r->rect->bottom - r->rect->top, GL_RGBA,
			GL_UNSIGNED_BYTE, r->out);
		++theDeviceStats.reads;
		theWebDevice->restoreFramebuffer();
	}, &read);
}

HRESULT WebSurface::LockRect(D3DLOCKED_RECT* locked, CONST RECT* rect, DWORD flags)
{
	if (m_texture != nullptr)
		return m_texture->LockRect(m_level, locked, rect, flags);
	if (m_kind == DEPTH_BUFFER)
		return D3DERR_INVALIDCALL;
	const RECT full = { 0, 0, (LONG)m_width, (LONG)m_height };
	m_lockRect = rect != nullptr ? *rect : full;
	m_lockFlags = flags;
	m_locked = true;
	if (m_kind == IMAGE)
	{
		const int blockRows = WebFormats::isCompressed(m_format) ? 4 : 1;
		const int blockColumns = WebFormats::isCompressed(m_format) ? 4 : 1;
		const int unit = WebFormats::isCompressed(m_format) ? WebFormats::bytesPerBlock(m_format) : WebFormats::bytesPerPixel(m_format);
		locked->Pitch = pitch();
		locked->pBits = m_data.data() + (m_lockRect.top / blockRows) * pitch() + (m_lockRect.left / blockColumns) * unit;
		return D3D_OK;
	}
	// The back buffer or a render target: its pixels come from GL.
	std::vector<RGBA> pixels;
	readPixels(m_lockRect, pixels);
	const int width = m_lockRect.right - m_lockRect.left;
	const int height = m_lockRect.bottom - m_lockRect.top;
	const int size = WebFormats::bytesPerPixel(m_format);
	m_lockData.resize(width * height * size);
	for (int i = 0; i < width * height; ++i)
		WebFormats::encodePixel(m_format, m_lockData.data() + i * size, pixels[i]);
	locked->Pitch = width * size;
	locked->pBits = m_lockData.data();
	return D3D_OK;
}

HRESULT WebSurface::UnlockRect()
{
	if (m_texture != nullptr)
		return m_texture->UnlockRect(m_level);
	// The writes into the back buffer or a render target are lost: the engine reads them only.
	m_locked = false;
	m_lockData.clear();
	return D3D_OK;
}

// ----------------------------------------------------------------------------------------------
// Textures
// ----------------------------------------------------------------------------------------------
WebTexture::WebTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool)
	: m_width(width), m_height(height), m_usage(usage), m_format(format), m_pool(pool)
{
	UINT full = 1;
	for (UINT size = std::max(width, height); size > 1; size >>= 1)
		++full;
	if (levels == 0 || levels > full)
		levels = full;
	if (isRenderTarget())
		levels = 1;
	m_levels.resize(levels);
	for (UINT i = 0; i < levels; ++i)
	{
		Level& level = m_levels[i];
		level.width = std::max(1u, width >> i);
		level.height = std::max(1u, height >> i);
		level.pitch = WebFormats::pitch(format, level.width);
		if (!isRenderTarget())
			level.data.resize(WebFormats::levelSize(format, level.width, level.height));
	}
	for (UINT i = 0; i < levels; ++i)
		m_levels[i].surface = new WebSurface(this, i);

	if (theWebGpu)
	{
		static std::atomic<uint32_t> lastId{ 0 };
		m_gpuId = ++lastId;
	}
	else if (isRenderTarget())
	{
		// A render target lives in GL from the start, as a texture that its framebuffer draws into.
		glGenTextures(1, &m_gl);
		WebBindTexture(m_gl);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		m_levels[0].dirty = false;
		m_dirty = false;
	}
}

#if RTS_ANDROID
namespace
{
// TheSuperHackers @performance tedovichka 15/11/2026 The Android app: the GL memory of the textures by their format of
// Direct3D, for the engine's report every 10 s (AndroidMain.cpp): what a smaller format on the GPU would save.
enum TextureKind { KIND_DXT1, KIND_DXT35, KIND_32, KIND_16, KIND_8, KIND_TARGET, TEXTURE_KINDS };
const char* const TEXTURE_KIND_NAMES[TEXTURE_KINDS] = { "DXT1", "DXT3/5", "32-bit", "16-bit", "8-bit", "targets" };
int64_t theTextureBytes[TEXTURE_KINDS];

TextureKind kindOf(D3DFORMAT format, bool target)
{
	if (target)
		return KIND_TARGET;
	switch (format)
	{
	case D3DFMT_DXT1: return KIND_DXT1;
	case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: return KIND_DXT35;
	case D3DFMT_R5G6B5: case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4:
	case D3DFMT_A8L8: return KIND_16;
	case D3DFMT_A8: case D3DFMT_L8: return KIND_8;
	default: return KIND_32;
	}
}
} // namespace

/// The GL bytes of a level that uploadLevel gives GL: those of its format there, DXT as RGBA where the GPU has no S3TC.
void WebTexture::account(UINT index, GLsizei width, GLsizei height)
{
	const TextureKind kind = kindOf(m_format, isRenderTarget());
	const uint32_t pixels = (uint32_t)width * (uint32_t)height;
	uint32_t bytes = pixels * 4;
	if (kind == KIND_16)
		bytes = pixels * 2;
	else if (kind == KIND_8)
		bytes = pixels;
	else if ((kind == KIND_DXT1 || kind == KIND_DXT35) && theWebDevice->hasS3TC())
		bytes = (uint32_t)m_levels[index].data.size();
	theTextureBytes[kind] += (int64_t)bytes - m_levels[index].glBytes;
	m_levels[index].glBytes = bytes;
}

void WebTextures_report()
{
	int64_t all = 0;
	for (int64_t bytes : theTextureBytes)
		all += bytes;
	char line[256];
	int at = snprintf(line, sizeof(line), "Textures: %.0f MB in GL:", all / 1048576.0);
	for (int i = 0; i < TEXTURE_KINDS && at > 0 && at < (int)sizeof(line); ++i)
		at += snprintf(line + at, sizeof(line) - at, " %s %.0f MB%s", TEXTURE_KIND_NAMES[i], theTextureBytes[i] / 1048576.0,
			i + 1 < TEXTURE_KINDS ? "," : "");
	printf("%s\n", line);
}
#endif

WebTexture::~WebTexture()
{
#if RTS_ANDROID
	for (Level& level : m_levels)
		theTextureBytes[kindOf(m_format, isRenderTarget())] -= level.glBytes;
#endif
	for (Level& level : m_levels)
		delete level.surface;
	if (m_gl != 0)
	{
		WebForgetTexture(m_gl);
		glDeleteTextures(1, &m_gl);
	}
	if (m_gpuTexture != nullptr)
		WebGpuRelease(m_gpuTexture, m_gpuView, gpuBatch);
}

HRESULT WebTexture::GetLevelDesc(UINT index, D3DSURFACE_DESC* desc)
{
	if (index >= m_levels.size())
		return D3DERR_INVALIDCALL;
	return m_levels[index].surface->GetDesc(desc);
}

HRESULT WebTexture::GetSurfaceLevel(UINT index, IDirect3DSurface8** surface)
{
	if (index >= m_levels.size())
	{
		*surface = nullptr;
		return D3DERR_INVALIDCALL;
	}
	AddRef();
	*surface = m_levels[index].surface;
	return D3D_OK;
}

// TheSuperHackers @performance tedovichka 10/11/2026 With the render thread (dx8threaded.cpp): a level of a texture is
// locked on the game's thread, which writes its bytes here; the render thread, which uploads the dirty levels with the
// draws, hears of the write at the unlock, in order with them (a draw of the frame before may take some of the new
// bytes). A render target's pixels are on the GPU: its locks run on the render thread.
HRESULT WebTexture::LockRect(UINT index, D3DLOCKED_RECT* locked, CONST RECT* rect, DWORD flags)
{
	if (index >= m_levels.size())
		return D3DERR_INVALIDCALL;
	if (!isRenderTarget())
		return lockLevel(index, locked, rect, flags);
	struct Lock { WebTexture* texture; UINT index; D3DLOCKED_RECT* locked; CONST RECT* rect; DWORD flags; HRESULT result; };
	Lock lock = { this, index, locked, rect, flags, D3D_OK };
	DX8Threaded::RunOnThread([](void* context)
	{
		Lock* l = static_cast<Lock*>(context);
		l->result = l->texture->lockLevel(l->index, l->locked, l->rect, l->flags);
	}, &lock);
	return lock.result;
}

HRESULT WebTexture::lockLevel(UINT index, D3DLOCKED_RECT* locked, CONST RECT* rect, DWORD flags)
{
	Level& level = m_levels[index];
	if (isRenderTarget())
	{
		// A render target is read back for the lock; its contents are in GL only.
		level.data.resize(WebFormats::levelSize(m_format, level.width, level.height));
		std::vector<RGBA> pixels;
		const RECT full = { 0, 0, (LONG)level.width, (LONG)level.height };
		level.surface->readPixels(full, pixels);
		const int size = WebFormats::bytesPerPixel(m_format);
		for (UINT i = 0; i < level.width * level.height; ++i)
			WebFormats::encodePixel(m_format, level.data.data() + i * size, pixels[i]);
	}
	int offset = 0;
	if (rect != nullptr)
	{
		if (WebFormats::isCompressed(m_format))
			offset = (rect->top / 4) * level.pitch + (rect->left / 4) * WebFormats::bytesPerBlock(m_format);
		else
			offset = rect->top * level.pitch + rect->left * WebFormats::bytesPerPixel(m_format);
	}
	locked->Pitch = level.pitch;
	locked->pBits = level.data.data() + offset;
	if ((flags & D3DLOCK_READONLY) == 0)
	{
		if (isRenderTarget())
			markDirty(index);
		else
			level.written = true;
	}
	return D3D_OK;
}

HRESULT WebTexture::UnlockRect(UINT index)
{
	if (index >= m_levels.size())
		return D3DERR_INVALIDCALL;
	if (isRenderTarget())
	{
		struct Unlock { WebTexture* texture; UINT index; HRESULT result; };
		Unlock unlock = { this, index, D3D_OK };
		DX8Threaded::RunOnThread([](void* context)
		{
			Unlock* u = static_cast<Unlock*>(context);
			u->result = u->texture->unlockLevel(u->index);
		}, &unlock);
		return unlock.result;
	}
	Level& level = m_levels[index];
	if (level.written)
	{
		level.written = false;
		if (!DX8Threaded::DeferToThread(&WebTexture::written, level.surface))
			written(level.surface);
	}
	return D3D_OK;
}

// The level of the surface was written: it goes up with the next draw that uses the texture.
void WebTexture::written(void* surface)
{
	WebSurface* level = static_cast<WebSurface*>(surface);
	level->texture()->markDirty(level->level());
}

HRESULT WebTexture::unlockLevel(UINT index)
{
	if (m_levels[index].dirty)
	{
		// What the engine wrote into a render target goes back to the GPU.
		if (theWebGpu)
			gpuView();
		else
			bind();
		m_levels[index].data.clear();
	}
	return D3D_OK;
}

GLuint WebTexture::bind()
{
	if (m_gl == 0)
	{
		glGenTextures(1, &m_gl);
		WebBindTexture(m_gl);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)m_levels.size() - 1);
	}
	else
	{
		WebBindTexture(m_gl);
	}
	if (m_dirty)
	{
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		for (UINT i = 0; i < m_levels.size(); ++i)
		{
			if (m_levels[i].dirty)
			{
				uploadLevel(i);
				m_levels[i].dirty = false;
			}
		}
		m_dirty = false;
	}
	return m_gl;
}

namespace
{
// The 16-bit formats of Direct3D have their alpha in the high bits, those of GL in the low ones.
void rotate16(const uint8_t* source, std::vector<uint16_t>& out, size_t count, int shift, uint16_t orMask)
{
	out.resize(count);
	const uint16_t* in = reinterpret_cast<const uint16_t*>(source);
	for (size_t i = 0; i < count; ++i)
	{
		const uint16_t v = in[i] | orMask;
		out[i] = (uint16_t)((v << shift) | (v >> (16 - shift)));
	}
}
} // namespace

void WebTexture::uploadLevel(UINT index)
{
	WebFrameTimer timer(theFrameCosts.textures);
	Level& level = m_levels[index];
	theDeviceStats.uploadBytes += level.data.size();
	++theDeviceStats.textureUpdates;
	const GLsizei width = level.width;
	const GLsizei height = level.height;
	const uint8_t* data = level.data.data();
	const size_t pixels = (size_t)width * height;
#if RTS_ANDROID
	account(index, width, height);
#endif

	if (isRenderTarget())
	{
		std::vector<RGBA> rgba(pixels);
		WebFormats::decodeLevel(m_format, data, level.pitch, width, height, rgba.data());
		glTexImage2D(GL_TEXTURE_2D, index, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
		return;
	}

	switch (m_format)
	{
	case D3DFMT_DXT1:
	case D3DFMT_DXT2:
	case D3DFMT_DXT3:
	case D3DFMT_DXT4:
	case D3DFMT_DXT5:
		if (theWebDevice->hasS3TC())
		{
			// DXT2 and DXT4 are DXT3 and DXT5 with premultiplied colors, which the engine never has.
			const GLenum format = m_format == D3DFMT_DXT1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
				: (m_format == D3DFMT_DXT2 || m_format == D3DFMT_DXT3) ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
			glCompressedTexImage2D(GL_TEXTURE_2D, index, format, width, height, 0, (GLsizei)level.data.size(), data);
			return;
		}
		break;
	case D3DFMT_R5G6B5:
		glTexImage2D(GL_TEXTURE_2D, index, GL_RGB565, width, height, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, data);
		return;
	case D3DFMT_A1R5G5B5:
	case D3DFMT_X1R5G5B5:
	{
		std::vector<uint16_t> converted;
		rotate16(data, converted, pixels, 1, m_format == D3DFMT_X1R5G5B5 ? 0x8000 : 0);
		glTexImage2D(GL_TEXTURE_2D, index, GL_RGB5_A1, width, height, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, converted.data());
		return;
	}
	case D3DFMT_A4R4G4B4:
	case D3DFMT_X4R4G4B4:
	{
		std::vector<uint16_t> converted;
		rotate16(data, converted, pixels, 4, m_format == D3DFMT_X4R4G4B4 ? 0xF000 : 0);
		glTexImage2D(GL_TEXTURE_2D, index, GL_RGBA4, width, height, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, converted.data());
		return;
	}
	case D3DFMT_A8:
		glTexImage2D(GL_TEXTURE_2D, index, GL_ALPHA, width, height, 0, GL_ALPHA, GL_UNSIGNED_BYTE, data);
		return;
	case D3DFMT_L8:
		glTexImage2D(GL_TEXTURE_2D, index, GL_LUMINANCE, width, height, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
		return;
	case D3DFMT_A8L8:
		glTexImage2D(GL_TEXTURE_2D, index, GL_LUMINANCE_ALPHA, width, height, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, data);
		return;
	case D3DFMT_A8R8G8B8:
	case D3DFMT_X8R8G8B8:
	{
		std::vector<uint8_t> converted(pixels * 4);
		const bool opaque = m_format == D3DFMT_X8R8G8B8;
		for (size_t i = 0; i < pixels; ++i)
		{
			converted[i * 4 + 0] = data[i * 4 + 2];
			converted[i * 4 + 1] = data[i * 4 + 1];
			converted[i * 4 + 2] = data[i * 4 + 0];
			converted[i * 4 + 3] = opaque ? 255 : data[i * 4 + 3];
		}
		glTexImage2D(GL_TEXTURE_2D, index, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, converted.data());
		return;
	}
	default:
		break;
	}
	// The rest as RGBA of eight bits, decoded on the CPU.
	std::vector<RGBA> rgba(pixels);
	if (WebFormats::isConvertible(m_format) || WebFormats::isCompressed(m_format))
		WebFormats::decodeLevel(m_format, data, level.pitch, width, height, rgba.data());
	glTexImage2D(GL_TEXTURE_2D, index, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
}

// ----------------------------------------------------------------------------------------------
// Buffers
// ----------------------------------------------------------------------------------------------
namespace
{
GLuint theBoundBuffers[2] = {};
GLuint& boundBuffer(GLenum target) { return theBoundBuffers[target == GL_ELEMENT_ARRAY_BUFFER ? 1 : 0]; }
}

void WebBindBuffer(GLenum target, GLuint buffer)
{
	GLuint& bound = boundBuffer(target);
	if (bound == buffer)
		return;
	glBindBuffer(target, buffer);
	bound = buffer;
}

void WebForgetBuffer(GLuint buffer)
{
	for (GLuint& bound : theBoundBuffers)
		if (bound == buffer)
			bound = 0;
}

void WebForgetBufferBindings()
{
	theBoundBuffers[0] = theBoundBuffers[1] = 0;
}

namespace
{
// GL's own state: its first unit is active, and nothing is bound. Units beyond these are not used by the device,
// which has 8 texture stages at most.
const int TEXTURE_UNITS = 16;
int theActiveUnit = 0;
GLuint theUnitTextures[TEXTURE_UNITS] = {};
GLuint theUnitSamplers[TEXTURE_UNITS] = {};
}

void WebActiveTexture(int unit)
{
	if (unit == theActiveUnit)
		return;
	glActiveTexture(GL_TEXTURE0 + unit);
	theActiveUnit = unit;
}

void WebBindTexture(GLuint texture)
{
	GLuint& bound = theUnitTextures[theActiveUnit];
	if (bound == texture)
		return;
	glBindTexture(GL_TEXTURE_2D, texture);
	bound = texture;
}

void WebBindSampler(int unit, GLuint sampler)
{
	GLuint& bound = theUnitSamplers[unit];
	if (bound == sampler)
		return;
	glBindSampler(unit, sampler);
	bound = sampler;
}

void WebForgetTexture(GLuint texture)
{
	for (GLuint& bound : theUnitTextures)
		if (bound == texture)
			bound = 0;
}

void WebForgetTextureBindings()
{
	theActiveUnit = 0;
	for (int i = 0; i < TEXTURE_UNITS; ++i)
		theUnitTextures[i] = theUnitSamplers[i] = 0;
}

WebBuffer::WebBuffer(UINT length, DWORD usage, GLenum target)
	: m_length(length), m_usage(usage), m_target(target), m_data(length), m_dirtyStart(0), m_dirtyEnd(length)
{
}

WebBuffer::~WebBuffer()
{
	if (m_gl != 0)
	{
		WebForgetBuffer(m_gl);
		glDeleteBuffers(1, &m_gl);
	}
	if (m_gpu != nullptr)
		WebGpuRelease(m_gpu, gpuBatch);
}

HRESULT WebBuffer::lock(UINT offset, UINT size, BYTE** data, DWORD flags)
{
	if (offset > m_length)
		return D3DERR_INVALIDCALL;
	if (size == 0 || offset + size > m_length)
		size = m_length - offset;
	*data = m_data.data() + offset;
	if ((flags & D3DLOCK_READONLY) == 0)
	{
		m_dirtyStart = std::min(m_dirtyStart, offset);
		m_dirtyEnd = std::max(m_dirtyEnd, offset + size);
		m_lockStart = offset;
		m_lockEnd = (size_t)offset + size;
		m_streamed = 0;
		m_drawsSinceLock = 0;
		++m_lockSerial;
		// The GL buffer of a dynamic buffer holds these bytes as they were no more.
		if (m_lockStart < m_segmentEnd && m_lockEnd > m_segmentStart)
			m_segmentStart = m_segmentEnd = 0;
	}
	return D3D_OK;
}

bool WebBuffer::glSegment(size_t start, size_t end)
{
#if RTS_ANDROID
	AndroidStreamRing& ring = m_target == GL_ELEMENT_ARRAY_BUFFER ? AndroidIndexRing() : AndroidVertexRing();
	const bool current = m_segmentBuffer == 0 || m_segmentEpoch == ring.epoch();
#else
	const bool current = true;
#endif
	if (current && m_segmentEnd > m_segmentStart && start >= m_segmentStart && end <= m_segmentEnd)
		return true;
	if (start < m_lockStart || end > m_lockEnd)
		return false;
	m_streamed += end - start;
	if (++m_drawsSinceLock < 5 && m_streamed < m_lockEnd - m_lockStart)
		return false;
#if RTS_ANDROID
	// TheSuperHackers @performance tedovichka 15/11/2026 The Android app: the bytes of the lock into the stream ring, for
	// the draws of its epoch: memory of its own for each upload took the Mali an allocation and a memset each time.
	{
		size_t at = 0;
		if (uint8_t* to = ring.allocate(m_lockEnd - m_lockStart, 16, at))
		{
			memcpy(to, m_data.data() + m_lockStart, m_lockEnd - m_lockStart);
			ring.written(at, m_lockEnd - m_lockStart);
			theDeviceStats.uploadBytes += (double)(m_lockEnd - m_lockStart);
			m_segmentBuffer = ring.buffer();
			m_ringBase = at;
			m_segmentEpoch = ring.epoch();
			m_segmentStart = m_lockStart;
			m_segmentEnd = m_lockEnd;
			return true;
		}
		m_segmentBuffer = 0;
		m_ringBase = 0;
	}
#endif
	if (m_gl == 0)
		glGenBuffers(1, &m_gl);
	WebBindBuffer(m_target, m_gl);
	glBufferData(m_target, (GLsizeiptr)(m_lockEnd - m_lockStart), m_data.data() + m_lockStart, GL_STATIC_DRAW);
	theDeviceStats.uploadBytes += (double)(m_lockEnd - m_lockStart);
	m_segmentStart = m_lockStart;
	m_segmentEnd = m_lockEnd;
	return true;
}

GLuint WebBuffer::upload()
{
	if (m_gl == 0)
		glGenBuffers(1, &m_gl);
	WebBindBuffer(m_target, m_gl);
	if (!m_created)
	{
		glBufferData(m_target, m_length, m_data.data(), (m_usage & D3DUSAGE_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
		theDeviceStats.uploadBytes += m_length;
		m_created = true;
	}
	else if (m_dirtyEnd > m_dirtyStart)
	{
		glBufferSubData(m_target, m_dirtyStart, m_dirtyEnd - m_dirtyStart, m_data.data() + m_dirtyStart);
		theDeviceStats.uploadBytes += m_dirtyEnd - m_dirtyStart;
		++theDeviceStats.bufferUpdates;
	}
	m_dirtyStart = m_length;
	m_dirtyEnd = 0;
	return m_gl;
}

HRESULT WebVertexBuffer::GetDesc(D3DVERTEXBUFFER_DESC* desc)
{
	desc->Format = D3DFMT_VERTEXDATA;
	desc->Type = D3DRTYPE_VERTEXBUFFER;
	desc->Usage = m_usage;
	desc->Pool = m_pool;
	desc->Size = m_buffer.length();
	desc->FVF = m_fvf;
	return D3D_OK;
}

HRESULT WebIndexBuffer::GetDesc(D3DINDEXBUFFER_DESC* desc)
{
	desc->Format = m_format;
	desc->Type = D3DRTYPE_INDEXBUFFER;
	desc->Usage = m_usage;
	desc->Pool = m_pool;
	desc->Size = m_buffer.length();
	return D3D_OK;
}
