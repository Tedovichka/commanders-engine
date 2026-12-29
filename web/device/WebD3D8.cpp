// The Direct3D 8 of the browser port on WebGL2 or WebGPU: IDirect3D8 and its device, see WebD3D8.h. What
// draws on WebGPU is in WebGpuDevice.cpp.
#include "WebD3D8.h"

#include <emscripten.h>
#include <emscripten/html5.h>
#include <GLES2/gl2ext.h>
#if RTS_ANDROID
#include "AndroidStreamRing.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using WebFormats::RGBA;

extern "C" {
// web_library.js: the WebGL2 context of the canvas of the worker, made current, and its size.
int web_gl_create(int width, int height);
void web_gl_resize(int width, int height);
// The cursor of the page, as an image of RGBA, or none.
void web_cursor_set(const uint8_t* rgba, int width, int height, int hotX, int hotY);
void web_cursor_show(int show);
// The gamma ramp of the screen: 256 values of red, green and blue each, which the page applies to the canvas.
void web_gamma_ramp(const uint16_t* ramp);
// Whether the page gave the engine a device of WebGPU (engine-worker.js).
int web_gpu_available();
// The picture of a frame, rows of RGBA from the top, for commanders.snapshot() of the page.
void web_snapshot_ready(const uint8_t* rgba, int width, int height);
#if RTS_ANDROID
// TheSuperHackers @build tedovichka 15/11/2026 The Android app (android/device/AndroidEgl.cpp): the frame goes to the screen
// with eglSwapBuffers; the canvas of a page shows its frame by itself.
void web_gl_present();
#endif
}

// WebGpuDevice.cpp: the device of WebGPU that the page gave, and the canvas configured for it; whether
// it has the textures of DXT.
bool WebGpuStart(int width, int height, bool* bc);
const char* WebGpuCanvasFormat();
// Whether the page asked for the picture of the next frame (commanders.snapshot()).
bool WebTakeSnapshotRequest();

WebDevice* theWebDevice = nullptr;
WebDeviceStats theDeviceStats;
WebFrameCosts theFrameCosts;
std::atomic<unsigned> theWorldDraws{ 0 };
std::atomic<unsigned> theShaderFailures{ 0 };
bool theGpuTimer = false;
bool theWebGpu = false;

namespace
{

int theContext = 0;
bool theS3TC = false;
bool theAnisotropy = false;

const D3DFORMAT TEXTURE_FORMATS[] = {
	D3DFMT_A8R8G8B8, D3DFMT_X8R8G8B8, D3DFMT_R5G6B5, D3DFMT_A1R5G5B5, D3DFMT_X1R5G5B5, D3DFMT_A4R4G4B4,
	D3DFMT_A8, D3DFMT_L8, D3DFMT_A8L8, D3DFMT_R8G8B8,
};

bool isTextureFormat(D3DFORMAT format)
{
	for (D3DFORMAT f : TEXTURE_FORMATS)
		if (f == format)
			return true;
	return WebFormats::isCompressed(format) && theS3TC;
}

struct Mode
{
	UINT width, height;
};
const Mode MODES[] = { { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 1024 }, { 1366, 768 }, { 1600, 900 }, { 1920, 1080 } };
const D3DFORMAT MODE_FORMATS[] = { D3DFMT_X8R8G8B8, D3DFMT_R5G6B5 };

void multiply(D3DMATRIX& out, const D3DMATRIX& a, const D3DMATRIX& b)
{
	D3DMATRIX r;
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
			r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
	out = r;
}

D3DMATRIX identity()
{
	D3DMATRIX m;
	memset(&m, 0, sizeof(m));
	m._11 = m._22 = m._33 = m._44 = 1.0f;
	return m;
}

float asFloat(DWORD value)
{
	float f;
	memcpy(&f, &value, sizeof(f));
	return f;
}

DWORD fromFloat(float value)
{
	DWORD d;
	memcpy(&d, &value, sizeof(d));
	return d;
}

void colorOf(D3DCOLOR color, float* out)
{
	out[0] = ((color >> 16) & 0xFF) / 255.0f;
	out[1] = ((color >> 8) & 0xFF) / 255.0f;
	out[2] = (color & 0xFF) / 255.0f;
	out[3] = ((color >> 24) & 0xFF) / 255.0f;
}

GLenum blendFactor(DWORD blend)
{
	switch (blend)
	{
	case D3DBLEND_ZERO: return GL_ZERO;
	case D3DBLEND_ONE: return GL_ONE;
	case D3DBLEND_SRCCOLOR: return GL_SRC_COLOR;
	case D3DBLEND_INVSRCCOLOR: return GL_ONE_MINUS_SRC_COLOR;
	case D3DBLEND_SRCALPHA: return GL_SRC_ALPHA;
	case D3DBLEND_INVSRCALPHA: return GL_ONE_MINUS_SRC_ALPHA;
	case D3DBLEND_DESTALPHA: return GL_DST_ALPHA;
	case D3DBLEND_INVDESTALPHA: return GL_ONE_MINUS_DST_ALPHA;
	case D3DBLEND_DESTCOLOR: return GL_DST_COLOR;
	case D3DBLEND_INVDESTCOLOR: return GL_ONE_MINUS_DST_COLOR;
	case D3DBLEND_SRCALPHASAT: return GL_SRC_ALPHA_SATURATE;
	default: return GL_ONE;
	}
}

GLenum compareFunc(DWORD func)
{
	switch (func)
	{
	case D3DCMP_NEVER: return GL_NEVER;
	case D3DCMP_LESS: return GL_LESS;
	case D3DCMP_EQUAL: return GL_EQUAL;
	case D3DCMP_LESSEQUAL: return GL_LEQUAL;
	case D3DCMP_GREATER: return GL_GREATER;
	case D3DCMP_NOTEQUAL: return GL_NOTEQUAL;
	case D3DCMP_GREATEREQUAL: return GL_GEQUAL;
	default: return GL_ALWAYS;
	}
}

GLenum stencilOp(DWORD op)
{
	switch (op)
	{
	case D3DSTENCILOP_ZERO: return GL_ZERO;
	case D3DSTENCILOP_REPLACE: return GL_REPLACE;
	case D3DSTENCILOP_INCRSAT: return GL_INCR;
	case D3DSTENCILOP_DECRSAT: return GL_DECR;
	case D3DSTENCILOP_INVERT: return GL_INVERT;
	case D3DSTENCILOP_INCR: return GL_INCR_WRAP;
	case D3DSTENCILOP_DECR: return GL_DECR_WRAP;
	default: return GL_KEEP;
	}
}

GLenum primitiveMode(D3DPRIMITIVETYPE type, UINT primitives, GLsizei& count)
{
	switch (type)
	{
	case D3DPT_POINTLIST: count = primitives; return GL_POINTS;
	case D3DPT_LINELIST: count = primitives * 2; return GL_LINES;
	case D3DPT_LINESTRIP: count = primitives + 1; return GL_LINE_STRIP;
	case D3DPT_TRIANGLESTRIP: count = primitives + 2; return GL_TRIANGLE_STRIP;
	case D3DPT_TRIANGLEFAN: count = primitives + 2; return GL_TRIANGLE_FAN;
	default: count = primitives * 3; return GL_TRIANGLES;
	}
}

GLenum addressMode(DWORD address)
{
	switch (address)
	{
	case D3DTADDRESS_MIRROR: return GL_MIRRORED_REPEAT;
	case D3DTADDRESS_CLAMP:
	case D3DTADDRESS_BORDER:
	case D3DTADDRESS_MIRRORONCE: return GL_CLAMP_TO_EDGE;
	default: return GL_REPEAT;
	}
}

} // namespace

// ----------------------------------------------------------------------------------------------
// The layout of a vertex
// ----------------------------------------------------------------------------------------------
WebVertexLayout WebVertexLayout::of(DWORD fvf)
{
	WebVertexLayout layout;
	int offset = 0;
	switch (fvf & D3DFVF_POSITION_MASK)
	{
	case D3DFVF_XYZ: layout.positionSize = 3; offset = 12; break;
	case D3DFVF_XYZRHW: layout.positionSize = 4; layout.rhw = true; offset = 16; break;
	case D3DFVF_XYZB1: layout.positionSize = 3; offset = 16; break;
	case D3DFVF_XYZB2: layout.positionSize = 3; offset = 20; break;
	case D3DFVF_XYZB3: layout.positionSize = 3; offset = 24; break;
	case D3DFVF_XYZB4: layout.positionSize = 3; offset = 28; break;
	case D3DFVF_XYZB5: layout.positionSize = 3; offset = 32; break;
	default: return layout;
	}
	// The last of the blend values as four bytes, the indices of a matrix palette: a skin's bone (DX8Modern::SKIN_FVF).
	if ((fvf & D3DFVF_LASTBETA_UBYTE4) && !layout.rhw && offset >= 16)
		layout.blendOffset = offset - 4;
	if (fvf & D3DFVF_NORMAL)
	{
		layout.normalOffset = offset;
		offset += 12;
	}
	if (fvf & D3DFVF_PSIZE)
		offset += 4;
	if (fvf & D3DFVF_DIFFUSE)
	{
		layout.diffuseOffset = offset;
		offset += 4;
	}
	if (fvf & D3DFVF_SPECULAR)
	{
		layout.specularOffset = offset;
		offset += 4;
	}
	layout.texcoordCount = std::min(8, (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT));
	static const int SIZES[4] = { 2, 3, 4, 1 };
	for (int i = 0; i < layout.texcoordCount; ++i)
	{
		layout.texcoordSize[i] = SIZES[(fvf >> (16 + i * 2)) & 3];
		layout.texcoordOffset[i] = offset;
		offset += layout.texcoordSize[i] * 4;
	}
	layout.size = offset;
	return layout;
}

// ----------------------------------------------------------------------------------------------
// The device
// ----------------------------------------------------------------------------------------------
WebDevice::WebDevice(IDirect3D8* d3d, const D3DPRESENT_PARAMETERS& parameters)
	: m_d3d(d3d), m_parameters(parameters)
{
	m_d3d->AddRef();
	theWebDevice = this;
	m_s3tc = theS3TC;
	m_anisotropy = theAnisotropy;
	for (int i = 0; i < 256; ++i)
		m_gammaRamp.red[i] = m_gammaRamp.green[i] = m_gammaRamp.blue[i] = static_cast<WORD>(i * 257);
	if (theWebGpu)
	{
		gpuCreate();
	}
	else
	{
		glGenVertexArrays(1, &m_vao);
		glBindVertexArray(m_vao);
		WebForgetBufferBindings();
		WebForgetTextureBindings();
		glGenBuffers(1, &m_userVertices);
		glGenBuffers(1, &m_userIndices);
		glGenBuffers(1, &m_instanceBuffer);
#if RTS_ANDROID
		AndroidStreamRings_create();
#endif
	}
	createBackBuffer(parameters.BackBufferWidth, parameters.BackBufferHeight);
	resetStates();
	// The draws of the modern renderer are this device's (dx8modern.h).
	DX8Modern::Register(this, this);
}

WebDevice::~WebDevice()
{
	DX8Modern::Register(this, nullptr);
	if (theWebGpu)
		gpuTargetsChanged();
	releaseBackBuffer();
	for (int i = 0; i < 8; ++i)
		if (m_textures[i] != nullptr)
			m_textures[i]->Release();
	if (m_stream != nullptr)
		m_stream->Release();
	if (m_indices != nullptr)
		m_indices->Release();
	if (theWebGpu)
		gpuDestroy();
	m_d3d->Release();
	if (theWebDevice == this)
		theWebDevice = nullptr;
}

void WebDevice::createBackBuffer(UINT width, UINT height)
{
	if (width == 0)
		width = 800;
	if (height == 0)
		height = 600;
	m_parameters.BackBufferWidth = width;
	m_parameters.BackBufferHeight = height;
	web_gl_resize(width, height);
	m_backBuffer = new WebSurface(WebSurface::COLOR_BUFFER, width, height,
		m_parameters.BackBufferFormat != D3DFMT_UNKNOWN ? m_parameters.BackBufferFormat : D3DFMT_X8R8G8B8);
	if (m_parameters.EnableAutoDepthStencil)
		m_autoDepth = new WebSurface(WebSurface::DEPTH_BUFFER, width, height, m_parameters.AutoDepthStencilFormat);
	m_renderTarget = m_backBuffer;
	m_renderTarget->AddRef();
	m_depthTarget = m_autoDepth;
	if (m_depthTarget != nullptr)
		m_depthTarget->AddRef();
	m_targetsDirty = true;
	printf("WebD3D8: the back buffer is %ux%u\n", width, height);
}

void WebDevice::releaseBackBuffer()
{
	for (auto& framebuffer : m_framebuffers)
		glDeleteFramebuffers(1, &framebuffer.second);
	m_framebuffers.clear();
	if (m_renderTarget != nullptr)
		m_renderTarget->Release();
	if (m_depthTarget != nullptr)
		m_depthTarget->Release();
	m_renderTarget = nullptr;
	m_depthTarget = nullptr;
	if (m_backBuffer != nullptr)
		m_backBuffer->Release();
	if (m_autoDepth != nullptr)
		m_autoDepth->Release();
	m_backBuffer = nullptr;
	m_autoDepth = nullptr;
}

void WebDevice::resetStates()
{
	memset(m_renderStates, 0, sizeof(m_renderStates));
	DWORD* rs = m_renderStates;
	rs[D3DRS_ZENABLE] = m_parameters.EnableAutoDepthStencil ? D3DZB_TRUE : D3DZB_FALSE;
	rs[D3DRS_FILLMODE] = D3DFILL_SOLID;
	rs[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
	rs[D3DRS_ZWRITEENABLE] = TRUE;
	rs[D3DRS_LASTPIXEL] = TRUE;
	rs[D3DRS_SRCBLEND] = D3DBLEND_ONE;
	rs[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
	rs[D3DRS_CULLMODE] = D3DCULL_CCW;
	rs[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
	rs[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_FOGEND] = fromFloat(1.0f);
	rs[D3DRS_FOGDENSITY] = fromFloat(1.0f);
	rs[D3DRS_STENCILFAIL] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILZFAIL] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
	rs[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
	rs[D3DRS_STENCILMASK] = 0xFFFFFFFF;
	rs[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFF;
	rs[D3DRS_TEXTUREFACTOR] = 0xFFFFFFFF;
	rs[D3DRS_CLIPPING] = TRUE;
	rs[D3DRS_LIGHTING] = TRUE;
	rs[D3DRS_COLORVERTEX] = TRUE;
	rs[D3DRS_LOCALVIEWER] = TRUE;
	rs[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
	rs[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
	rs[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
	rs[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
	rs[D3DRS_POINTSIZE] = fromFloat(1.0f);
	rs[D3DRS_COLORWRITEENABLE] = 0xF;
	rs[D3DRS_BLENDOP] = D3DBLENDOP_ADD;

	memset(m_stageStates, 0, sizeof(m_stageStates));
	for (int i = 0; i < 8; ++i)
	{
		DWORD* tss = m_stageStates[i];
		tss[D3DTSS_COLOROP] = i == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
		tss[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
		tss[D3DTSS_COLORARG2] = D3DTA_CURRENT;
		tss[D3DTSS_ALPHAOP] = i == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
		tss[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
		tss[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
		tss[D3DTSS_TEXCOORDINDEX] = i;
		tss[D3DTSS_ADDRESSU] = D3DTADDRESS_WRAP;
		tss[D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
		tss[D3DTSS_ADDRESSW] = D3DTADDRESS_WRAP;
		tss[D3DTSS_MAGFILTER] = D3DTEXF_POINT;
		tss[D3DTSS_MINFILTER] = D3DTEXF_POINT;
		tss[D3DTSS_MIPFILTER] = D3DTEXF_NONE;
		tss[D3DTSS_MAXANISOTROPY] = 1;
		tss[D3DTSS_TEXTURETRANSFORMFLAGS] = D3DTTFF_DISABLE;
		tss[D3DTSS_COLORARG0] = D3DTA_CURRENT;
		tss[D3DTSS_ALPHAARG0] = D3DTA_CURRENT;
		tss[D3DTSS_RESULTARG] = D3DTA_CURRENT;
		m_textureMatrices[i] = identity();
	}
	m_world = m_view = m_projection = m_worldView = identity();
	m_worldViewDirty = false;
	memset(&m_material, 0, sizeof(m_material));
	memset(m_lights, 0, sizeof(m_lights));
	memset(m_lightEnabled, 0, sizeof(m_lightEnabled));
	m_viewport = { 0, 0, m_parameters.BackBufferWidth, m_parameters.BackBufferHeight, 0.0f, 1.0f };
	m_viewportDirty = true;
	m_fvf = 0;
	for (uint32_t& generation : m_generation)
		++generation;
	m_gl = GLState();
	m_currentProgram = 0;
}

HRESULT WebDevice::GetDirect3D(IDirect3D8** d3d)
{
	m_d3d->AddRef();
	*d3d = m_d3d;
	return D3D_OK;
}

HRESULT WebDevice::GetDeviceCaps(D3DCAPS8* caps)
{
	return m_d3d->GetDeviceCaps(0, D3DDEVTYPE_HAL, caps);
}

HRESULT WebDevice::GetDisplayMode(D3DDISPLAYMODE* mode)
{
	mode->Width = m_parameters.BackBufferWidth;
	mode->Height = m_parameters.BackBufferHeight;
	mode->RefreshRate = 60;
	mode->Format = D3DFMT_X8R8G8B8;
	return D3D_OK;
}

HRESULT WebDevice::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* parameters)
{
	parameters->AdapterOrdinal = 0;
	parameters->DeviceType = D3DDEVTYPE_HAL;
	parameters->hFocusWindow = m_parameters.hDeviceWindow;
	parameters->BehaviorFlags = D3DCREATE_HARDWARE_VERTEXPROCESSING;
	return D3D_OK;
}

HRESULT WebDevice::SetCursorProperties(UINT x, UINT y, IDirect3DSurface8* bitmap)
{
	// The cursor of the game in its own surface: the page shows it as the cursor of the canvas.
	WebSurface* surface = static_cast<WebSurface*>(bitmap);
	if (surface == nullptr)
		return D3DERR_INVALIDCALL;
	std::vector<RGBA> pixels;
	const RECT full = { 0, 0, (LONG)surface->width(), (LONG)surface->height() };
	surface->readPixels(full, pixels);
	web_cursor_set(reinterpret_cast<const uint8_t*>(pixels.data()), surface->width(), surface->height(), x, y);
	return D3D_OK;
}

BOOL WebDevice::ShowCursor(BOOL show)
{
	// The mouse shows its cursor in each frame that it draws: the page hears of the changes only.
	static BOOL shown = FALSE;
	const BOOL old = shown;
	shown = show;
	if (show != old)
		web_cursor_show(show);
	return old;
}

HRESULT WebDevice::Reset(D3DPRESENT_PARAMETERS* parameters)
{
	if (theWebGpu)
		gpuTargetsChanged();
	releaseBackBuffer();
	m_parameters = *parameters;
	createBackBuffer(parameters->BackBufferWidth, parameters->BackBufferHeight);
	parameters->BackBufferWidth = m_parameters.BackBufferWidth;
	parameters->BackBufferHeight = m_parameters.BackBufferHeight;
	resetStates();
	return D3D_OK;
}

namespace
{
// One frame drawn with a timer query around each draw call, when the page asks for it: where the GPU
// spends a frame, by draw call, in the log once the results are there.
struct ProfiledDraw
{
	GLuint query;
	std::string what;
};
std::atomic<bool> theProfileNext{ false };
bool theProfiling = false;
std::vector<ProfiledDraw> theProfiled;

// The profiled frame, once all of its queries have their results: the costliest draws.
void reportProfile()
{
	if (theProfiling || theProfiled.empty())
		return;
	for (const ProfiledDraw& draw : theProfiled)
	{
		GLuint available = 0;
		glGetQueryObjectuiv(draw.query, GL_QUERY_RESULT_AVAILABLE, &available);
		if (!available)
			return;
	}
	std::vector<std::pair<double, const ProfiledDraw*>> costs;
	double total = 0.0;
	for (const ProfiledDraw& draw : theProfiled)
	{
		GLuint nanoseconds = 0;
		glGetQueryObjectuiv(draw.query, GL_QUERY_RESULT, &nanoseconds);
		costs.push_back(std::make_pair(nanoseconds / 1.0e6, &draw));
		total += nanoseconds / 1.0e6;
	}
	std::sort(costs.begin(), costs.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
	printf("WebD3D8 profile: %d draws, %.1f ms of GPU, the costliest:\n", (int)costs.size(), total);
	for (size_t i = 0; i < costs.size() && i < 20; ++i)
		printf("WebD3D8 profile: %5.2f ms  %s\n", costs[i].first, costs[i].second->what.c_str());
	for (const ProfiledDraw& draw : theProfiled)
		glDeleteQueries(1, &draw.query);
	theProfiled.clear();
}
} // namespace

namespace
{
// One draw in DRAW_TIMED_EVERY is timed, for the time of the draws in the log of the frames: a clock read
// is a call into JavaScript, two for each timed draw.
// TheSuperHackers @performance tedovichka 05/11/2026 One draw in 64 of every frame, not every draw of one frame
// in 8: a frame of a big battle has 18,300 draws, and the timed one read the clock 36,600 times, 9 ms more than
// the frames around it, 1.7% of the time in all.
const unsigned DRAW_TIMED_EVERY = 64;
unsigned theDrawsUntilTimed = 0;

// The time the GPU takes for a frame, from one present to the next, as timer queries measure it: a few
// in flight, read when their results are there, so that nothing waits for the GPU.
const GLenum TIME_ELAPSED = 0x88BF;   // GL_TIME_ELAPSED_EXT
const GLenum GPU_DISJOINT = 0x8FBB;   // GL_GPU_DISJOINT_EXT
const int GPU_QUERIES = 4;
GLuint theGpuQueries[GPU_QUERIES];
bool theGpuQueryPending[GPU_QUERIES];
int theGpuQueryOpen = -1;

void measureGpu()
{
	if (!theGpuTimer)
		return;
	if (theGpuQueries[0] == 0)
		glGenQueries(GPU_QUERIES, theGpuQueries);
	if (theGpuQueryOpen >= 0)
	{
		glEndQuery(TIME_ELAPSED);
		theGpuQueryPending[theGpuQueryOpen] = true;
		theGpuQueryOpen = -1;
	}
	// A profiled frame measures each of its draws, which a query of the whole frame would overlap.
	theProfiling = theProfileNext.exchange(false);
	reportProfile();
	if (theProfiling)
		return;
	GLint disjoint = 0;
	glGetIntegerv(GPU_DISJOINT, &disjoint);
	for (int i = 0; i < GPU_QUERIES; ++i)
	{
		if (!theGpuQueryPending[i])
			continue;
		GLuint available = 0;
		glGetQueryObjectuiv(theGpuQueries[i], GL_QUERY_RESULT_AVAILABLE, &available);
		if (!available)
			continue;
		GLuint nanoseconds = 0;
		glGetQueryObjectuiv(theGpuQueries[i], GL_QUERY_RESULT, &nanoseconds);
		theGpuQueryPending[i] = false;
		if (!disjoint)
		{
			theDeviceStats.gpuMs += nanoseconds / 1.0e6;
			++theDeviceStats.gpuFrames;
		}
	}
	// The next frame, on a query that is free; a frame goes unmeasured when none is.
	for (int i = 0; i < GPU_QUERIES; ++i)
	{
		if (!theGpuQueryPending[i])
		{
			theGpuQueryOpen = i;
			glBeginQuery(TIME_ELAPSED, theGpuQueries[i]);
			break;
		}
	}
}
} // namespace

HRESULT WebDevice::Present(CONST RECT*, CONST RECT*, HWND, CONST RGNDATA*)
{
	if (theWebGpu)
		return gpuPresent();
	const double started = emscripten_get_now();
	// The back buffer, its top row first, into the canvas, whose bottom row comes first in GL.
	const GLint width = m_parameters.BackBufferWidth;
	const GLint height = m_parameters.BackBufferHeight;
	glBindFramebuffer(GL_READ_FRAMEBUFFER, framebufferOf(m_backBuffer, nullptr));
	if (WebTakeSnapshotRequest())
	{
		// Its rows are those of Direct3D: GL reads the top one first.
		std::vector<uint8_t> rgba((size_t)width * height * 4);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
		web_snapshot_ready(rgba.data(), width, height);
	}
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
	glDisable(GL_SCISSOR_TEST);
#if RTS_ANDROID
	// TheSuperHackers @performance tedovichka 15/11/2026 A GPU of tiles (the Mali of Android) loads a tile of a target from
	// memory before it draws into it, and stores it after, unless told the contents do not matter: the window's picture,
	// which the blit covers whole, before it; the back buffer's color, depth and stencil, which Direct3D's swap discards,
	// after it.
	{
		const GLenum color = GL_COLOR;
		glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &color);
	}
#endif
	glBlitFramebuffer(0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
#if RTS_ANDROID
	{
		const GLenum attachments[] = { GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
		glInvalidateFramebuffer(GL_READ_FRAMEBUFFER, 3, attachments);
	}
#endif
	m_targetsDirty = true;
	measureGpu();
#if RTS_ANDROID
	AndroidStreamRings_endFrame();
	web_gl_present();
#endif
	theDeviceStats.presentMs += emscripten_get_now() - started;
	return D3D_OK;
}

HRESULT WebDevice::GetBackBuffer(UINT, D3DBACKBUFFER_TYPE, IDirect3DSurface8** surface)
{
	m_backBuffer->AddRef();
	*surface = m_backBuffer;
	return D3D_OK;
}

HRESULT WebDevice::GetRasterStatus(D3DRASTER_STATUS* status)
{
	status->InVBlank = FALSE;
	status->ScanLine = 0;
	return D3D_OK;
}

void WebDevice::SetGammaRamp(DWORD, CONST D3DGAMMARAMP* ramp)
{
	// The gamma of the options of the game: the page draws the canvas through the ramp on WebGL.
	if (ramp == nullptr || std::memcmp(ramp, &m_gammaRamp, sizeof(m_gammaRamp)) == 0)
		return;
	m_gammaRamp = *ramp;
	// On WebGPU Present draws the picture through the ramp itself.
	if (!theWebGpu)
		web_gamma_ramp(m_gammaRamp.red);
}

void WebDevice::GetGammaRamp(D3DGAMMARAMP* ramp)
{
	*ramp = m_gammaRamp;
}

namespace
{
// TheSuperHackers @performance tedovichka 10/11/2026 What makes objects of GL at once (a render target, a depth buffer) runs
// where the context of GL is: on the render thread when it runs (dx8threaded.cpp), as the device's calls of the game do.
template <class T, class F>
T* madeWithGl(F make)
{
	if (theWebGpu)
		return make();
	struct Job { F* make; T* made; };
	Job job = { &make, nullptr };
	DX8Threaded::RunOnThread([](void* context)
	{
		Job* j = static_cast<Job*>(context);
		j->made = (*j->make)();
	}, &job);
	return job.made;
}
} // namespace

HRESULT WebDevice::CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture8** texture)
{
	*texture = nullptr;
	if (width == 0 || height == 0 || width > 4096 || height > 4096)
		return D3DERR_INVALIDCALL;
	if (!isTextureFormat(format) && !WebFormats::isConvertible(format))
		return D3DERR_INVALIDCALL;
	if (usage & D3DUSAGE_RENDERTARGET)
		*texture = madeWithGl<WebTexture>([=]() { return new WebTexture(width, height, levels, usage, format, pool); });
	else
		*texture = new WebTexture(width, height, levels, usage, format, pool);
	return D3D_OK;
}

HRESULT WebDevice::CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer8** buffer)
{
	*buffer = new WebVertexBuffer(length, usage, fvf, pool);
	return D3D_OK;
}

HRESULT WebDevice::CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer8** buffer)
{
	*buffer = new WebIndexBuffer(length, usage, format, pool);
	return D3D_OK;
}

HRESULT WebDevice::CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, BOOL, IDirect3DSurface8** surface)
{
	*surface = madeWithGl<WebSurface>([=]() { return new WebSurface(WebSurface::COLOR_BUFFER, width, height, format); });
	return D3D_OK;
}

HRESULT WebDevice::CreateDepthStencilSurface(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, IDirect3DSurface8** surface)
{
	*surface = madeWithGl<WebSurface>([=]() { return new WebSurface(WebSurface::DEPTH_BUFFER, width, height, format); });
	return D3D_OK;
}

HRESULT WebDevice::CreateImageSurface(UINT width, UINT height, D3DFORMAT format, IDirect3DSurface8** surface)
{
	*surface = new WebSurface(WebSurface::IMAGE, width, height, format);
	return D3D_OK;
}

HRESULT WebDevice::CopyRects(IDirect3DSurface8* sourceInterface, CONST RECT* rects, UINT count, IDirect3DSurface8* destInterface, CONST POINT* points)
{
	WebSurface* source = static_cast<WebSurface*>(sourceInterface);
	WebSurface* dest = static_cast<WebSurface*>(destInterface);
	const RECT full = { 0, 0, (LONG)(source != nullptr ? source->width() : 0), (LONG)(source != nullptr ? source->height() : 0) };
	const UINT n = count == 0 ? 1 : count;
	// A copy from one surface of the GPU into another stays on the GPU: the heat haze copies the picture
	// into a render target texture that it draws with.
	if (source != nullptr && dest != nullptr && source->isRenderTarget() && dest->isRenderTarget())
	{
		for (UINT i = 0; i < n; ++i)
		{
			const RECT& r = count == 0 ? full : rects[i];
			const POINT at = points != nullptr ? points[i] : POINT{ r.left, r.top };
			if (theWebGpu)
			{
				if (!gpuCopyRect(source, r, dest, at))
					return D3DERR_INVALIDCALL;
				continue;
			}
			const int width = std::min<int>(r.right - r.left, (int)dest->width() - at.x);
			const int height = std::min<int>(r.bottom - r.top, (int)dest->height() - at.y);
			if (width <= 0 || height <= 0)
				continue;
			// Both framebuffers keep the rows of Direct3D: nothing turns over.
			const GLuint from = framebufferOf(source, nullptr);
			const GLuint to = framebufferOf(dest, nullptr);
			glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
			glDisable(GL_SCISSOR_TEST);
			glBlitFramebuffer(r.left, r.top, r.left + width, r.top + height, at.x, at.y, at.x + width, at.y + height,
				GL_COLOR_BUFFER_BIT, GL_NEAREST);
			m_targetsDirty = true;
		}
		return D3D_OK;
	}
	if (source == nullptr || dest == nullptr || dest->isRenderTarget() || dest->data() == nullptr)
		return D3DERR_INVALIDCALL;
	for (UINT i = 0; i < n; ++i)
	{
		const RECT& r = count == 0 ? full : rects[i];
		const POINT at = points != nullptr ? points[i] : POINT{ r.left, r.top };
		const int width = std::min<int>(r.right - r.left, (int)dest->width() - at.x);
		const int height = std::min<int>(r.bottom - r.top, (int)dest->height() - at.y);
		if (width <= 0 || height <= 0)
			continue;
		if (!source->isRenderTarget() && source->format() == dest->format() && !WebFormats::isCompressed(source->format()))
		{
			const int size = WebFormats::bytesPerPixel(source->format());
			for (int y = 0; y < height; ++y)
				memcpy(dest->data() + (at.y + y) * dest->pitch() + at.x * size,
					source->data() + (r.top + y) * source->pitch() + r.left * size, width * size);
		}
		else if (!source->isRenderTarget() && source->format() == dest->format())
		{
			// Blocks of DXT, which are copied whole: the engine copies whole levels of them.
			const int blocksWide = (width + 3) / 4;
			const int blockBytes = WebFormats::bytesPerBlock(source->format());
			for (int y = 0; y < (height + 3) / 4; ++y)
				memcpy(dest->data() + (at.y / 4 + y) * dest->pitch() + (at.x / 4) * blockBytes,
					source->data() + (r.top / 4 + y) * source->pitch() + (r.left / 4) * blockBytes, blocksWide * blockBytes);
		}
		else
		{
			if (!WebFormats::isConvertible(dest->format()))
				return D3DERR_INVALIDCALL;
			std::vector<RGBA> pixels;
			const RECT part = { r.left, r.top, r.left + width, r.top + height };
			source->readPixels(part, pixels);
			const int size = WebFormats::bytesPerPixel(dest->format());
			for (int y = 0; y < height; ++y)
				for (int x = 0; x < width; ++x)
					WebFormats::encodePixel(dest->format(), dest->data() + (at.y + y) * dest->pitch() + (at.x + x) * size, pixels[y * width + x]);
		}
	}
	dest->markDirty();
	return D3D_OK;
}

HRESULT WebDevice::UpdateTexture(IDirect3DBaseTexture8* sourceInterface, IDirect3DBaseTexture8* destInterface)
{
	if (sourceInterface == nullptr || destInterface == nullptr || sourceInterface->GetType() != D3DRTYPE_TEXTURE || destInterface->GetType() != D3DRTYPE_TEXTURE)
		return D3DERR_INVALIDCALL;
	WebTexture* source = static_cast<WebTexture*>(sourceInterface);
	WebTexture* dest = static_cast<WebTexture*>(destInterface);
	const UINT levels = std::min(source->levelCount(), dest->levelCount());
	for (UINT i = 0; i < levels; ++i)
	{
		if (source->level(i).data.size() == dest->level(i).data.size())
		{
			dest->level(i).data = source->level(i).data;
			dest->markDirty(i);
		}
	}
	return D3D_OK;
}

HRESULT WebDevice::GetFrontBuffer(IDirect3DSurface8* dest)
{
	const RECT full = { 0, 0, (LONG)m_parameters.BackBufferWidth, (LONG)m_parameters.BackBufferHeight };
	const POINT origin = { 0, 0 };
	return CopyRects(m_backBuffer, &full, 1, dest, &origin);
}

HRESULT WebDevice::SetRenderTarget(IDirect3DSurface8* targetInterface, IDirect3DSurface8* depthInterface)
{
	WebSurface* target = static_cast<WebSurface*>(targetInterface);
	WebSurface* depth = static_cast<WebSurface*>(depthInterface);
	if (theWebGpu && ((target != nullptr && target != m_renderTarget) || depth != m_depthTarget))
		gpuTargetsChanged();
	if (target != nullptr)
	{
		target->AddRef();
		if (m_renderTarget != nullptr)
			m_renderTarget->Release();
		m_renderTarget = target;
	}
	if (depth != nullptr)
		depth->AddRef();
	if (m_depthTarget != nullptr)
		m_depthTarget->Release();
	m_depthTarget = depth;
	m_targetsDirty = true;
	// As Direct3D: the viewport becomes the whole of the target.
	m_viewport = { 0, 0, m_renderTarget->width(), m_renderTarget->height(), 0.0f, 1.0f };
	m_viewportDirty = true;
	++m_generation[WebFF::GROUP_VIEWPORT];
	return D3D_OK;
}

HRESULT WebDevice::GetRenderTarget(IDirect3DSurface8** target)
{
	m_renderTarget->AddRef();
	*target = m_renderTarget;
	return D3D_OK;
}

HRESULT WebDevice::GetDepthStencilSurface(IDirect3DSurface8** depth)
{
	*depth = m_depthTarget;
	if (m_depthTarget == nullptr)
		return D3DERR_NOTFOUND;
	m_depthTarget->AddRef();
	return D3D_OK;
}

GLuint WebDevice::framebufferOf(WebSurface* color, WebSurface* depth)
{
	const auto key = std::make_pair(color, depth);
	auto found = m_framebuffers.find(key);
	if (found != m_framebuffers.end())
		return found->second;
	GLuint framebuffer = 0;
	glGenFramebuffers(1, &framebuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	if (color != nullptr)
	{
		if (color->renderbuffer() != 0)
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color->renderbuffer());
		else if (color->texture() != nullptr)
			glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color->texture()->bind(), color->level());
	}
	if (depth != nullptr && depth->renderbuffer() != 0)
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth->renderbuffer());
	const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if (status != GL_FRAMEBUFFER_COMPLETE)
		printf("WebD3D8: a framebuffer is not complete (0x%x)\n", status);
	m_framebuffers[key] = framebuffer;
	m_boundFramebuffer = framebuffer;
	m_targetsDirty = true;
	return framebuffer;
}

void WebDevice::restoreFramebuffer()
{
	m_targetsDirty = true;
}

void WebDevice::bindTargets()
{
	if (m_targetsDirty)
	{
		const GLuint framebuffer = framebufferOf(m_renderTarget, m_depthTarget);
		glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
		m_boundFramebuffer = framebuffer;
		m_targetsDirty = false;
		++theDeviceStats.targets;
	}
	if (m_viewportDirty)
	{
		glViewport(m_viewport.X, m_viewport.Y, m_viewport.Width, m_viewport.Height);
		glDepthRangef(m_viewport.MinZ, m_viewport.MaxZ);
		m_viewportDirty = false;
	}
}

HRESULT WebDevice::Clear(DWORD count, CONST D3DRECT* rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	++theDeviceStats.clears;
	if (theWebGpu)
		return gpuClear(count, rects, flags, color, z, stencil);
	bindTargets();
	GLbitfield mask = 0;
	if (flags & D3DCLEAR_TARGET)
	{
		float c[4];
		colorOf(color, c);
		glClearColor(c[0], c[1], c[2], c[3]);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		m_gl.colorMask = -1;
		mask |= GL_COLOR_BUFFER_BIT;
	}
	if ((flags & D3DCLEAR_ZBUFFER) && m_depthTarget != nullptr)
	{
		glClearDepthf(z);
		glDepthMask(GL_TRUE);
		m_gl.depthWrite = -1;
		mask |= GL_DEPTH_BUFFER_BIT;
	}
	if ((flags & D3DCLEAR_STENCIL) && m_depthTarget != nullptr)
	{
		glClearStencil(stencil);
		glStencilMask(0xFF);
		m_gl.stencilWriteMask = 0xFFFFFFFF;
		m_gl.stencil = -1;
		mask |= GL_STENCIL_BUFFER_BIT;
	}
	if (mask == 0)
		return D3D_OK;
	// Direct3D clears the viewport, or the rectangles within it.
	glEnable(GL_SCISSOR_TEST);
	const LONG vx0 = m_viewport.X, vy0 = m_viewport.Y;
	const LONG vx1 = vx0 + m_viewport.Width, vy1 = vy0 + m_viewport.Height;
	if (count == 0 || rects == nullptr)
	{
		glScissor(vx0, vy0, vx1 - vx0, vy1 - vy0);
		glClear(mask);
	}
	else
	{
		for (DWORD i = 0; i < count; ++i)
		{
			const LONG x0 = std::max(rects[i].x1, vx0), y0 = std::max(rects[i].y1, vy0);
			const LONG x1 = std::min(rects[i].x2, vx1), y1 = std::min(rects[i].y2, vy1);
			if (x1 > x0 && y1 > y0)
			{
				glScissor(x0, y0, x1 - x0, y1 - y0);
				glClear(mask);
			}
		}
	}
	glDisable(GL_SCISSOR_TEST);
	return D3D_OK;
}

HRESULT WebDevice::SetTransform(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix)
{
	switch (state)
	{
	case D3DTS_VIEW:
		if (memcmp(&m_view, matrix, sizeof(D3DMATRIX)) == 0)
			return D3D_OK;
		m_view = *matrix;
		m_worldViewDirty = true;
		++m_generation[WebFF::GROUP_LIGHTS];
#if RTS_ANDROID
		// The lights are in the camera's space: all of them change.
		for (uint32_t& generation : m_lightGeneration)
			++generation;
#endif
		break;
	case D3DTS_PROJECTION:
		if (memcmp(&m_projection, matrix, sizeof(D3DMATRIX)) == 0)
			return D3D_OK;
		m_projection = *matrix;
		++m_generation[WebFF::GROUP_PROJECTION];
		return D3D_OK;
	default:
		if (state == D3DTS_WORLD)
		{
			if (memcmp(&m_world, matrix, sizeof(D3DMATRIX)) == 0)
				return D3D_OK;
			m_world = *matrix;
			m_worldViewDirty = true;
		}
		else if (state >= D3DTS_TEXTURE0 && state <= D3DTS_TEXTURE7)
			m_textureMatrices[state - D3DTS_TEXTURE0] = *matrix;
		else
			return D3D_OK;
		break;
	}
	++m_generation[WebFF::GROUP_TRANSFORM];
	return D3D_OK;
}

HRESULT WebDevice::GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX* matrix)
{
	switch (state)
	{
	case D3DTS_VIEW: *matrix = m_view; break;
	case D3DTS_PROJECTION: *matrix = m_projection; break;
	default:
		if (state == D3DTS_WORLD)
			*matrix = m_world;
		else if (state >= D3DTS_TEXTURE0 && state <= D3DTS_TEXTURE7)
			*matrix = m_textureMatrices[state - D3DTS_TEXTURE0];
		else
			*matrix = identity();
		break;
	}
	return D3D_OK;
}

HRESULT WebDevice::MultiplyTransform(D3DTRANSFORMSTATETYPE state, CONST D3DMATRIX* matrix)
{
	D3DMATRIX current;
	GetTransform(state, &current);
	D3DMATRIX product;
	multiply(product, *matrix, current);
	return SetTransform(state, &product);
}

HRESULT WebDevice::SetViewport(CONST D3DVIEWPORT8* viewport)
{
	// TheSuperHackers @performance tedovichka 15/11/2026 The viewport it has changes nothing, as the states do; a new depth
	// range alone (MinZ, MaxZ) changes no uniform, which hold the rectangle only.
	if (memcmp(&m_viewport, viewport, sizeof(D3DVIEWPORT8)) == 0)
		return D3D_OK;
	const bool rectangle = viewport->X != m_viewport.X || viewport->Y != m_viewport.Y || viewport->Width != m_viewport.Width
		|| viewport->Height != m_viewport.Height;
	m_viewport = *viewport;
	m_viewportDirty = true;
	if (rectangle)
		++m_generation[WebFF::GROUP_VIEWPORT];
	return D3D_OK;
}

HRESULT WebDevice::SetMaterial(CONST D3DMATERIAL8* material)
{
	if (memcmp(&m_material, material, sizeof(D3DMATERIAL8)) == 0)
		return D3D_OK;
	m_material = *material;
	++m_generation[WebFF::GROUP_MATERIAL];
	return D3D_OK;
}

HRESULT WebDevice::SetLight(DWORD index, CONST D3DLIGHT8* light)
{
	if (index >= 8)
		return D3DERR_INVALIDCALL;
	if (memcmp(&m_lights[index], light, sizeof(D3DLIGHT8)) == 0)
		return D3D_OK;
	m_lights[index] = *light;
	++m_generation[WebFF::GROUP_LIGHTS];
#if RTS_ANDROID
	++m_lightGeneration[index];
#endif
	return D3D_OK;
}

HRESULT WebDevice::GetLight(DWORD index, D3DLIGHT8* light)
{
	if (index >= 8)
		return D3DERR_INVALIDCALL;
	*light = m_lights[index];
	return D3D_OK;
}

HRESULT WebDevice::LightEnable(DWORD index, BOOL enable)
{
	if (index >= 8)
		return D3DERR_INVALIDCALL;
	if ((m_lightEnabled[index] != FALSE) == (enable != FALSE))
		return D3D_OK;
	m_lightEnabled[index] = enable;
	++m_generation[WebFF::GROUP_LIGHTS];
#if RTS_ANDROID
	++m_lightGeneration[index];
#endif
	return D3D_OK;
}

HRESULT WebDevice::GetLightEnable(DWORD index, BOOL* enable)
{
	if (index >= 8)
		return D3DERR_INVALIDCALL;
	*enable = m_lightEnabled[index];
	return D3D_OK;
}

HRESULT WebDevice::SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
	if ((unsigned)state >= 256)
		return D3DERR_INVALIDCALL;
	// TheSuperHackers @performance tedovichka 10/11/2026 A state set to the value it has changes no group of uniforms.
	if (m_renderStates[state] == value)
		return D3D_OK;
	m_renderStates[state] = value;
	switch (state)
	{
	case D3DRS_AMBIENT: ++m_generation[WebFF::GROUP_AMBIENT]; break;
	case D3DRS_FOGSTART:
	case D3DRS_FOGEND:
	case D3DRS_FOGDENSITY: ++m_generation[WebFF::GROUP_FOG]; break;
	case D3DRS_TEXTUREFACTOR:
	case D3DRS_ALPHAREF:
	case D3DRS_FOGCOLOR: ++m_generation[WebFF::GROUP_PIXEL]; break;
	default: break;
	}
	return D3D_OK;
}

HRESULT WebDevice::GetRenderState(D3DRENDERSTATETYPE state, DWORD* value)
{
	if ((unsigned)state >= 256)
		return D3DERR_INVALIDCALL;
	*value = m_renderStates[state];
	return D3D_OK;
}

HRESULT WebDevice::GetTexture(DWORD stage, IDirect3DBaseTexture8** texture)
{
	if (stage >= 8)
		return D3DERR_INVALIDCALL;
	*texture = m_textures[stage];
	if (*texture != nullptr)
		(*texture)->AddRef();
	return D3D_OK;
}

HRESULT WebDevice::SetTexture(DWORD stage, IDirect3DBaseTexture8* texture)
{
	if (stage >= 8)
		return D3DERR_INVALIDCALL;
	if (texture != nullptr)
		texture->AddRef();
	if (m_textures[stage] != nullptr)
		m_textures[stage]->Release();
	m_textures[stage] = texture;
	return D3D_OK;
}

HRESULT WebDevice::GetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD* value)
{
	if (stage >= 8 || (unsigned)type >= 32)
		return D3DERR_INVALIDCALL;
	*value = m_stageStates[stage][type];
	return D3D_OK;
}

HRESULT WebDevice::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
	if (stage >= 8 || (unsigned)type >= 32)
		return D3DERR_INVALIDCALL;
	m_stageStates[stage][type] = value;
	return D3D_OK;
}

HRESULT WebDevice::SetVertexShader(DWORD handle)
{
	// The engine sets FVF codes only: the device makes no vertex shaders.
	m_fvf = handle;
	return D3D_OK;
}

HRESULT WebDevice::SetStreamSource(UINT stream, IDirect3DVertexBuffer8* buffer, UINT stride)
{
	if (stream != 0)
		return D3D_OK;
	if (buffer != nullptr)
		buffer->AddRef();
	if (m_stream != nullptr)
		m_stream->Release();
	m_stream = static_cast<WebVertexBuffer*>(buffer);
	m_streamStride = stride;
	return D3D_OK;
}

HRESULT WebDevice::GetStreamSource(UINT stream, IDirect3DVertexBuffer8** buffer, UINT* stride)
{
	*buffer = stream == 0 ? m_stream : nullptr;
	if (*buffer != nullptr)
		(*buffer)->AddRef();
	*stride = m_streamStride;
	return D3D_OK;
}

HRESULT WebDevice::SetIndices(IDirect3DIndexBuffer8* indices, UINT baseVertex)
{
	if (indices != nullptr)
		indices->AddRef();
	if (m_indices != nullptr)
		m_indices->Release();
	m_indices = static_cast<WebIndexBuffer*>(indices);
	m_baseVertex = baseVertex;
	return D3D_OK;
}

HRESULT WebDevice::GetIndices(IDirect3DIndexBuffer8** indices, UINT* baseVertex)
{
	*indices = m_indices;
	if (m_indices != nullptr)
		m_indices->AddRef();
	*baseVertex = m_baseVertex;
	return D3D_OK;
}

// ----------------------------------------------------------------------------------------------
// Drawing
// ----------------------------------------------------------------------------------------------
void WebDevice::updateWorldView()
{
	if (m_worldViewDirty)
	{
		multiply(m_worldView, m_world, m_view);
		m_worldViewDirty = false;
	}
}

void WebDevice::applyFixedState()
{
	const DWORD* rs = m_renderStates;

	// A draw of sprites blends its own way, whatever the states say: the color, which its shader gives with the alpha
	// multiplied in or without alpha, plus what is there times one minus the alpha.
	const bool sprites = m_spriteDraw != 0;
	const int blend = (rs[D3DRS_ALPHABLENDENABLE] || sprites) ? 1 : 0;
	if (blend != m_gl.blend)
	{
		blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
		m_gl.blend = blend;
	}
	if (blend)
	{
		GLenum src = sprites ? GL_ONE : blendFactor(rs[D3DRS_SRCBLEND]);
		GLenum dst = sprites ? GL_ONE_MINUS_SRC_ALPHA : blendFactor(rs[D3DRS_DESTBLEND]);
		if (sprites)
		{
		}
		else if (rs[D3DRS_SRCBLEND] == D3DBLEND_BOTHSRCALPHA)
		{
			src = GL_SRC_ALPHA;
			dst = GL_ONE_MINUS_SRC_ALPHA;
		}
		else if (rs[D3DRS_SRCBLEND] == D3DBLEND_BOTHINVSRCALPHA)
		{
			src = GL_ONE_MINUS_SRC_ALPHA;
			dst = GL_SRC_ALPHA;
		}
		if (src != m_gl.blendSrc || dst != m_gl.blendDst)
		{
			glBlendFunc(src, dst);
			m_gl.blendSrc = src;
			m_gl.blendDst = dst;
		}
		GLenum equation = GL_FUNC_ADD;
		switch (sprites ? (DWORD)D3DBLENDOP_ADD : rs[D3DRS_BLENDOP])
		{
		case D3DBLENDOP_SUBTRACT: equation = GL_FUNC_SUBTRACT; break;
		case D3DBLENDOP_REVSUBTRACT: equation = GL_FUNC_REVERSE_SUBTRACT; break;
		case D3DBLENDOP_MIN: equation = GL_MIN; break;
		case D3DBLENDOP_MAX: equation = GL_MAX; break;
		default: break;
		}
		if (equation != m_gl.blendEquation)
		{
			glBlendEquation(equation);
			m_gl.blendEquation = equation;
		}
	}

	const bool hasDepth = m_depthTarget != nullptr;
	const int depthTest = (hasDepth && rs[D3DRS_ZENABLE] != D3DZB_FALSE) ? 1 : 0;
	if (depthTest != m_gl.depthTest)
	{
		depthTest ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST);
		m_gl.depthTest = depthTest;
	}
	if (depthTest)
	{
		const GLenum func = compareFunc(rs[D3DRS_ZFUNC]);
		if (func != m_gl.depthFunc)
		{
			glDepthFunc(func);
			m_gl.depthFunc = func;
		}
		const int write = rs[D3DRS_ZWRITEENABLE] ? 1 : 0;
		if (write != m_gl.depthWrite)
		{
			glDepthMask(write ? GL_TRUE : GL_FALSE);
			m_gl.depthWrite = write;
		}
	}

	// The rows of the framebuffers are those of Direct3D, which turns the windings of GL around: the
	// faces clockwise for Direct3D are the front faces of GL.
	const int cull = rs[D3DRS_CULLMODE] == D3DCULL_NONE ? 0 : 1;
	if (cull != m_gl.cull)
	{
		cull ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE);
		m_gl.cull = cull;
	}
	if (cull)
	{
		const GLenum face = rs[D3DRS_CULLMODE] == D3DCULL_CW ? GL_FRONT : GL_BACK;
		if (face != m_gl.cullFace)
		{
			glCullFace(face);
			m_gl.cullFace = face;
		}
	}

	const int colorMask = (int)(rs[D3DRS_COLORWRITEENABLE] & 0xF);
	if (colorMask != m_gl.colorMask)
	{
		glColorMask(colorMask & 1, (colorMask >> 1) & 1, (colorMask >> 2) & 1, (colorMask >> 3) & 1);
		m_gl.colorMask = colorMask;
	}

	const int stencil = (hasDepth && rs[D3DRS_STENCILENABLE]) ? 1 : 0;
	if (stencil != m_gl.stencil)
	{
		stencil ? glEnable(GL_STENCIL_TEST) : glDisable(GL_STENCIL_TEST);
		m_gl.stencil = stencil;
		m_gl.stencilFunc = 0;
		m_gl.stencilFail = 0;
	}
	if (stencil)
	{
		const GLenum func = compareFunc(rs[D3DRS_STENCILFUNC]);
		if (func != m_gl.stencilFunc || (GLint)rs[D3DRS_STENCILREF] != m_gl.stencilRef || rs[D3DRS_STENCILMASK] != m_gl.stencilMask)
		{
			glStencilFunc(func, rs[D3DRS_STENCILREF], rs[D3DRS_STENCILMASK]);
			m_gl.stencilFunc = func;
			m_gl.stencilRef = rs[D3DRS_STENCILREF];
			m_gl.stencilMask = rs[D3DRS_STENCILMASK];
		}
		const GLenum fail = stencilOp(rs[D3DRS_STENCILFAIL]);
		const GLenum zfail = stencilOp(rs[D3DRS_STENCILZFAIL]);
		const GLenum pass = stencilOp(rs[D3DRS_STENCILPASS]);
		if (fail != m_gl.stencilFail || zfail != m_gl.stencilZFail || pass != m_gl.stencilPass)
		{
			glStencilOp(fail, zfail, pass);
			m_gl.stencilFail = fail;
			m_gl.stencilZFail = zfail;
			m_gl.stencilPass = pass;
		}
		if (rs[D3DRS_STENCILWRITEMASK] != m_gl.stencilWriteMask)
		{
			glStencilMask(rs[D3DRS_STENCILWRITEMASK]);
			m_gl.stencilWriteMask = rs[D3DRS_STENCILWRITEMASK];
		}
	}

	// ZBIAS of Direct3D 8: 0..16, the higher the nearer.
	const DWORD bias = rs[D3DRS_ZBIAS];
	const int offset = bias != 0 ? 1 : 0;
	if (offset != m_gl.polygonOffset)
	{
		offset ? glEnable(GL_POLYGON_OFFSET_FILL) : glDisable(GL_POLYGON_OFFSET_FILL);
		m_gl.polygonOffset = offset;
	}
	if (offset && m_gl.offsetUnits != -(float)bias)
	{
		glPolygonOffset(-0.5f * bias, -4.0f * bias);
		m_gl.offsetUnits = -(float)bias;
	}
}

void WebDevice::uploadUniforms(WebFF::Program* p)
{
	using namespace WebFF;
	if (p->generation[GROUP_TRANSFORM] != m_generation[GROUP_TRANSFORM])
	{
		if (p->key.instanced)
		{
			// The world-view matrices are the instances'; the view takes the lights of their sets into the camera's space.
			if (p->view >= 0)
				glUniformMatrix4fv(p->view, 1, GL_FALSE, &m_view._11);
		}
		else
		{
			updateWorldView();
			glUniformMatrix4fv(p->worldView, 1, GL_FALSE, &m_worldView._11);
		}
		for (int i = 0; i < p->key.stageCount; ++i)
			if (p->texMatrix[i] >= 0)
				glUniformMatrix4fv(p->texMatrix[i], 1, GL_FALSE, &m_textureMatrices[i]._11);
		p->generation[GROUP_TRANSFORM] = m_generation[GROUP_TRANSFORM];
	}
	if (p->generation[GROUP_PROJECTION] != m_generation[GROUP_PROJECTION])
	{
		glUniformMatrix4fv(p->projection, 1, GL_FALSE, &m_projection._11);
		p->generation[GROUP_PROJECTION] = m_generation[GROUP_PROJECTION];
	}
	if (p->generation[GROUP_VIEWPORT] != m_generation[GROUP_VIEWPORT])
	{
		const float width = (float)std::max<DWORD>(1, m_viewport.Width);
		const float height = (float)std::max<DWORD>(1, m_viewport.Height);
		glUniform4f(p->viewport, (float)m_viewport.X, (float)m_viewport.Y, width, height);
		glUniform2f(p->pixelOffset, 1.0f / width, 1.0f / height);
		p->generation[GROUP_VIEWPORT] = m_generation[GROUP_VIEWPORT];
	}
	// TheSuperHackers @performance tedovichka 05/11/2026 The material in one call and the lights in one call, each built
	// once for a change and not for each program. The lights were eight calls for each draw whose lights changed, nine in
	// ten of the vec4 uniforms of a battle (4% of its frame in all), and their transform into the camera ran for each
	// program again.
	if (p->key.lighting)
	{
		if (p->generation[GROUP_MATERIAL] != m_generation[GROUP_MATERIAL])
		{
			if (p->material >= 0)
			{
				if (m_materialBlockGeneration != m_generation[GROUP_MATERIAL])
				{
					float* block = m_materialBlock;
					memcpy(&block[MATERIAL_DIFFUSE * 4], &m_material.Diffuse.r, 16);
					memcpy(&block[MATERIAL_AMBIENT * 4], &m_material.Ambient.r, 16);
					memcpy(&block[MATERIAL_SPECULAR * 4], &m_material.Specular.r, 16);
					memcpy(&block[MATERIAL_EMISSIVE * 4], &m_material.Emissive.r, 16);
					block[MATERIAL_POWER * 4 + 0] = m_material.Power;
					block[MATERIAL_POWER * 4 + 1] = block[MATERIAL_POWER * 4 + 2] = block[MATERIAL_POWER * 4 + 3] = 0.0f;
					m_materialBlockGeneration = m_generation[GROUP_MATERIAL];
				}
				glUniform4fv(p->material, MATERIAL_VECTORS, m_materialBlock);
			}
			p->generation[GROUP_MATERIAL] = m_generation[GROUP_MATERIAL];
		}
		if (p->generation[GROUP_LIGHTS] != m_generation[GROUP_LIGHTS])
		{
			if (p->lighting >= 0)
			{
				if (m_lightingBlockGeneration != m_generation[GROUP_LIGHTS])
				{
					float* block = m_lightingBlock;
					const D3DMATRIX& v = m_view;
					for (int i = 0; i < MAX_LIGHTS; ++i)
					{
						const D3DLIGHT8& light = m_lights[i];
						memcpy(&block[lightingVector(i, LIGHT_DIFFUSE) * 4], &light.Diffuse.r, 16);
						memcpy(&block[lightingVector(i, LIGHT_SPECULAR) * 4], &light.Specular.r, 16);
						memcpy(&block[lightingVector(i, LIGHT_AMBIENT) * 4], &light.Ambient.r, 16);
						// Into the space of the camera, as Direct3D lights the vertices there.
						float* position = &block[lightingVector(i, LIGHT_POSITION) * 4];
						const D3DVECTOR& p0 = light.Position;
						position[0] = p0.x * v._11 + p0.y * v._21 + p0.z * v._31 + v._41;
						position[1] = p0.x * v._12 + p0.y * v._22 + p0.z * v._32 + v._42;
						position[2] = p0.x * v._13 + p0.y * v._23 + p0.z * v._33 + v._43;
						position[3] = 1.0f;
						float* direction = &block[lightingVector(i, LIGHT_DIRECTION) * 4];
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
						direction[0] = dx;
						direction[1] = dy;
						direction[2] = dz;
						direction[3] = 0.0f;
						float* attenuation = &block[lightingVector(i, LIGHT_ATTENUATION) * 4];
						attenuation[0] = light.Range > 0.0f ? light.Range : 1e30f;
						attenuation[1] = light.Attenuation0;
						attenuation[2] = light.Attenuation1;
						attenuation[3] = light.Attenuation2;
						// TheSuperHackers @performance tedovichka 15/11/2026 The cones of a spot light alone, which the programs
						// read for no other light: the cosines of all four lights at each change of the lights were 4% of a
						// battle's frame on a tablet.
						float* spot = &block[lightingVector(i, LIGHT_SPOT) * 4];
						const bool cone = light.Type == D3DLIGHT_SPOT;
						spot[0] = cone ? std::cos(light.Theta * 0.5f) : 0.0f;
						spot[1] = cone ? std::cos(light.Phi * 0.5f) : 0.0f;
						spot[2] = light.Falloff;
						spot[3] = 0.0f;
					}
					m_lightingBlockGeneration = m_generation[GROUP_LIGHTS];
				}
#if RTS_ANDROID
				// TheSuperHackers @performance tedovichka 15/11/2026 The Android app: only the lights that changed since the
				// program had them. The Mali's time in glUniform grows with the bytes: all four lights at each change of an
				// object's light environment, whose sun and fill lights stay, were a fifth of the render thread in a battle.
				for (int i = 0; i < p->lightingVectors / LIGHT_VECTORS; ++i)
				{
					if (p->lightGeneration[i] == m_lightGeneration[i])
						continue;
					glUniform4fv(p->lightingAt[i], LIGHT_VECTORS, &m_lightingBlock[lightingVector(i, LIGHT_DIFFUSE) * 4]);
					p->lightGeneration[i] = m_lightGeneration[i];
				}
#else
				if (p->lightingVectors > 0)
					glUniform4fv(p->lighting, p->lightingVectors, m_lightingBlock);
#endif
			}
			p->generation[GROUP_LIGHTS] = m_generation[GROUP_LIGHTS];
		}
		if (p->generation[GROUP_AMBIENT] != m_generation[GROUP_AMBIENT])
		{
			if (p->ambient >= 0)
			{
				float ambient[4];
				colorOf(m_renderStates[D3DRS_AMBIENT], ambient);
				glUniform4fv(p->ambient, 1, ambient);
			}
			p->generation[GROUP_AMBIENT] = m_generation[GROUP_AMBIENT];
		}
	}
	if (p->key.fogMode != FOG_NONE && p->generation[GROUP_FOG] != m_generation[GROUP_FOG])
	{
		const float start = asFloat(m_renderStates[D3DRS_FOGSTART]);
		const float end = asFloat(m_renderStates[D3DRS_FOGEND]);
		const float range = end - start;
		glUniform4f(p->fogParams, start, end, asFloat(m_renderStates[D3DRS_FOGDENSITY]), range != 0.0f ? 1.0f / range : 0.0f);
		p->generation[GROUP_FOG] = m_generation[GROUP_FOG];
	}
	if (p->generation[GROUP_PIXEL] != m_generation[GROUP_PIXEL])
	{
		float factor[4], fog[4];
		colorOf(m_renderStates[D3DRS_TEXTUREFACTOR], factor);
		colorOf(m_renderStates[D3DRS_FOGCOLOR], fog);
		glUniform4fv(p->textureFactor, 1, factor);
		glUniform1f(p->alphaRef, (float)(m_renderStates[D3DRS_ALPHAREF] & 0xFF));
		glUniform4fv(p->fogColor, 1, fog);
		p->generation[GROUP_PIXEL] = m_generation[GROUP_PIXEL];
	}
}

namespace
{
// The time of a draw call, into the statistics of the device, and its GPU time in a profiled frame.
struct DrawTimer
{
	const bool timed = theDrawsUntilTimed == 0;
	const double started = timed ? emscripten_get_now() : 0.0;
	const WebDevice* device;
	const UINT primitives;
	GLuint query = 0;
	DrawTimer(const WebDevice* d, UINT count) : device(d), primitives(count)
	{
		if (count > 0 && d->drawsWorld())
			theWorldDraws.fetch_add(1, std::memory_order_relaxed);
		// The draws of each part of the frame (dx8modern.h): with the render thread, the device that queues counts them.
		if (DX8Threaded::Device() == nullptr)
			DX8Modern::Count_Draw();
		if (theProfiling && count > 0)
		{
			glGenQueries(1, &query);
			glBeginQuery(0x88BF, query);
		}
	}
	~DrawTimer()
	{
		if (query != 0)
		{
			glEndQuery(0x88BF);
			theProfiled.push_back({ query, device->describeDraw(primitives) });
		}
		if (timed)
		{
			theDeviceStats.drawMs += (emscripten_get_now() - started) * DRAW_TIMED_EVERY;
			theDrawsUntilTimed = DRAW_TIMED_EVERY;
		}
		--theDrawsUntilTimed;
		++theDeviceStats.draws;
	}
};

} // namespace

std::string WebDevice::describeDraw(UINT primitiveCount) const
{
	const DWORD* rs = m_renderStates;
	std::string what;
	char text[160];
	snprintf(text, sizeof(text), "%u primitives, fvf %lx, z %s%s, ", primitiveCount, (unsigned long)m_fvf,
		rs[D3DRS_ZENABLE] ? "test" : "off", rs[D3DRS_ZWRITEENABLE] ? "+write" : "");
	what += text;
	if (rs[D3DRS_ALPHABLENDENABLE])
	{
		snprintf(text, sizeof(text), "blend %lu/%lu, ", (unsigned long)rs[D3DRS_SRCBLEND], (unsigned long)rs[D3DRS_DESTBLEND]);
		what += text;
	}
	if (rs[D3DRS_ALPHATESTENABLE])
		what += "alpha test, ";
	if (rs[D3DRS_STENCILENABLE])
		what += "stencil, ";
	for (int i = 0; i < 8; ++i)
	{
		const WebTexture* texture = static_cast<const WebTexture*>(m_textures[i]);
		if (texture == nullptr)
			continue;
		snprintf(text, sizeof(text), "tex%d %ux%u fmt %d levels %u, ", i, texture->width(), texture->height(),
			(int)texture->format(), texture->levelCount());
		what += text;
	}
	return what;
}

extern "C" EMSCRIPTEN_KEEPALIVE void web_profile_frame()
{
	theProfileNext = true;
}

// The page asks for the picture of the next frame (commanders.snapshot()). The render thread takes the request.
namespace
{
std::atomic<bool> theSnapshotNext{ false };
}

extern "C" EMSCRIPTEN_KEEPALIVE void web_snapshot()
{
	theSnapshotNext = true;
}

// The check of the page before a match (commanders.selfCheck()): the back buffer cleared to a color of test,
// presented and read back as the picture of a snapshot, which the page compares. Out of a match, where the
// screen of the engine is black under the lobby; its next frame draws everything again.
extern "C" EMSCRIPTEN_KEEPALIVE int web_self_check(unsigned int argb)
{
	if (theWebDevice == nullptr)
		return 0;
	// The device that the game calls: with the render thread, the one that queues to it.
	IDirect3DDevice8* device = DX8Threaded::Device();
	if (device == nullptr)
		device = theWebDevice;
	device->Clear(0, nullptr, D3DCLEAR_TARGET, (D3DCOLOR)argb, 1.0f, 0);
	theSnapshotNext = true;
	device->Present(nullptr, nullptr, nullptr, nullptr);
	return 1;
}

bool WebTakeSnapshotRequest()
{
	return theSnapshotNext.exchange(false);
}

// The WebGPU backend profiles its next frame itself (WebGpuDevice.cpp).
bool WebTakeProfileRequest()
{
	return theProfileNext.exchange(false);
}

// The program of the fixed function that the states of the device and the layout of the vertices ask for.
WebFF::Key WebDevice::shaderKey(const WebVertexLayout& layout) const
{
	using namespace WebFF;
	const DWORD* rs = m_renderStates;
	Key key;
	key.clear();
	key.rhw = layout.rhw;
	key.hasNormal = layout.normalOffset >= 0;
	key.hasDiffuse = layout.diffuseOffset >= 0;
	key.hasSpecular = layout.specularOffset >= 0;
	key.texcoordCount = layout.texcoordCount;
	for (int i = 0; i < layout.texcoordCount; ++i)
		key.texcoordSize[i] = layout.texcoordSize[i];
	key.lighting = rs[D3DRS_LIGHTING] && !layout.rhw;
	if (key.lighting)
	{
		for (int i = 0; i < MAX_LIGHTS; ++i)
			key.lightType[i] = m_lightEnabled[i] ? (uint8_t)m_lights[i].Type : 0;
		auto source = [&](DWORD s) -> uint8_t {
			if (!rs[D3DRS_COLORVERTEX])
				return D3DMCS_MATERIAL;
			if ((s == D3DMCS_COLOR1 && !key.hasDiffuse) || (s == D3DMCS_COLOR2 && !key.hasSpecular))
				return D3DMCS_MATERIAL;
			return (uint8_t)s;
		};
		key.diffuseSource = source(rs[D3DRS_DIFFUSEMATERIALSOURCE]);
		key.ambientSource = source(rs[D3DRS_AMBIENTMATERIALSOURCE]);
		key.specularSource = source(rs[D3DRS_SPECULARMATERIALSOURCE]);
		key.emissiveSource = source(rs[D3DRS_EMISSIVEMATERIALSOURCE]);
		key.normalize = rs[D3DRS_NORMALIZENORMALS] ? 1 : 0;
	}
	if (m_instancedDraw)
	{
		// The lights are those of each instance's set, whatever lights the device has; the shaders normalize always.
		key.instanced = m_instancedDraw;
		memset(key.lightType, 0, sizeof(key.lightType));
		key.normalize = 0;
		if (m_instancedDraw == DX8Modern::KIND_SHADOW_VOLUME + 1)
		{
			// A shadow volume is drawn into the stencil alone: its normals are those of the polygons at its edges.
			key.lighting = 0;
			key.diffuseSource = key.ambientSource = key.specularSource = key.emissiveSource = 0;
		}
	}
	key.specularEnable = rs[D3DRS_SPECULARENABLE] ? 1 : 0;
	if (rs[D3DRS_FOGENABLE])
	{
		const DWORD mode = rs[D3DRS_FOGTABLEMODE] != D3DFOG_NONE ? rs[D3DRS_FOGTABLEMODE] : rs[D3DRS_FOGVERTEXMODE];
		if (layout.rhw || mode == D3DFOG_NONE)
			key.fogMode = key.hasSpecular ? FOG_SPECULAR_ALPHA : FOG_NONE;
		else
			key.fogMode = mode == D3DFOG_LINEAR ? FOG_LINEAR : mode == D3DFOG_EXP ? FOG_EXP : FOG_EXP2;
		key.rangeFog = rs[D3DRS_RANGEFOGENABLE] ? 1 : 0;
	}
	key.alphaFunc = rs[D3DRS_ALPHATESTENABLE] ? (uint8_t)rs[D3DRS_ALPHAFUNC] : 0;
	for (int i = 0; i < MAX_STAGES; ++i)
	{
		const DWORD* tss = m_stageStates[i];
		if (tss[D3DTSS_COLOROP] == D3DTOP_DISABLE)
			break;
		Stage& stage = key.stages[i];
		stage.colorOp = (uint8_t)tss[D3DTSS_COLOROP];
		stage.colorArg0 = (uint8_t)tss[D3DTSS_COLORARG0];
		stage.colorArg1 = (uint8_t)tss[D3DTSS_COLORARG1];
		stage.colorArg2 = (uint8_t)tss[D3DTSS_COLORARG2];
		stage.alphaOp = (uint8_t)tss[D3DTSS_ALPHAOP];
		stage.alphaArg0 = (uint8_t)tss[D3DTSS_ALPHAARG0];
		stage.alphaArg1 = (uint8_t)tss[D3DTSS_ALPHAARG1];
		stage.alphaArg2 = (uint8_t)tss[D3DTSS_ALPHAARG2];
		stage.resultTemp = tss[D3DTSS_RESULTARG] == D3DTA_TEMP ? 1 : 0;
		stage.textured = m_textures[i] != nullptr && m_textures[i]->GetType() == D3DRTYPE_TEXTURE ? 1 : 0;
		const DWORD index = tss[D3DTSS_TEXCOORDINDEX];
		stage.texcoordIndex = (uint8_t)std::min<DWORD>(index & 0xFFFF, 7);
		stage.texgen = (uint8_t)((index >> 16) & 3);
		const DWORD transform = tss[D3DTSS_TEXTURETRANSFORMFLAGS];
		stage.transformCount = (uint8_t)std::min<DWORD>(transform & 0xFF, 4);
		stage.projected = (transform & D3DTTFF_PROJECTED) ? 1 : 0;
		key.stageCount = i + 1;
	}
	// A draw of sprites: the texture of stage 0 is that of each vertex's slot.
	if (m_spriteDraw && key.stageCount > 0)
	{
		key.sprites = 1;
		key.stages[0].textured = 1;
	}
	return key;
}

// The sampler of the states of a stage, for a texture with levels (mips) or without; made the first time.
GLuint WebDevice::stageSampler(const DWORD* tss, bool mips, bool count)
{
	const bool anisotropic = m_anisotropy && (tss[D3DTSS_MINFILTER] == D3DTEXF_ANISOTROPIC || tss[D3DTSS_MAGFILTER] == D3DTEXF_ANISOTROPIC);
	if (count)
	{
		++theDeviceStats.stageFilters[tss[D3DTSS_MINFILTER] & 3];
		if (anisotropic)
			theDeviceStats.anisotropy = std::max<int>(theDeviceStats.anisotropy, (int)std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16));
	}
	const uint32_t samplerKey = (tss[D3DTSS_ADDRESSU] & 7) | ((tss[D3DTSS_ADDRESSV] & 7) << 3) | ((tss[D3DTSS_MAGFILTER] & 3) << 6)
		| ((tss[D3DTSS_MINFILTER] & 3) << 8) | ((mips ? (tss[D3DTSS_MIPFILTER] & 3) : 0) << 10)
		| ((anisotropic ? std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16) : 0) << 12);
	GLuint& sampler = m_samplers[samplerKey];
	if (sampler == 0)
	{
		glGenSamplers(1, &sampler);
		glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, addressMode(tss[D3DTSS_ADDRESSU]));
		glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, addressMode(tss[D3DTSS_ADDRESSV]));
		const bool magLinear = tss[D3DTSS_MAGFILTER] != D3DTEXF_POINT;
		const bool minLinear = tss[D3DTSS_MINFILTER] != D3DTEXF_POINT;
		glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, magLinear ? GL_LINEAR : GL_NEAREST);
		GLenum minFilter = minLinear ? GL_LINEAR : GL_NEAREST;
		if (mips)
		{
			const bool mipLinear = tss[D3DTSS_MIPFILTER] == D3DTEXF_LINEAR;
			minFilter = minLinear ? (mipLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST)
				: (mipLinear ? GL_NEAREST_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_NEAREST);
		}
		glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, minFilter);
		if (anisotropic)
			glSamplerParameterf(sampler, GL_TEXTURE_MAX_ANISOTROPY_EXT, (float)std::max<DWORD>(1, std::min<DWORD>(tss[D3DTSS_MAXANISOTROPY], 16)));
	}
	return sampler;
}

bool WebDevice::prepareDraw(const WebVertexLayout& layout, GLuint buffer, uintptr_t offset, UINT stride)
{
	using namespace WebFF;
	if (layout.positionSize == 0)
		return false;
	bindTargets();
	applyFixedState();

	const Key key = shaderKey(layout);

	// Most draws want the program of the draw before: its key compares faster than the map finds it.
	Program* program = m_lastProgram;
	if (program == nullptr || !(key == m_lastKey))
	{
		program = getProgram(key);
		m_lastKey = key;
		m_lastProgram = program;
	}
	if (program == nullptr)
		return false;
	if (program->program != m_currentProgram)
	{
		glUseProgram(program->program);
		m_currentProgram = program->program;
	}
	uploadUniforms(program);

	// The textures of the stages, on their units, with the samplers of their stage states.
	for (int i = 0; i < key.stageCount && !key.sprites; ++i)
	{
		if (!key.stages[i].textured)
			continue;
		WebTexture* texture = static_cast<WebTexture*>(m_textures[i]);
		WebActiveTexture(i);
		texture->bind();
		const DWORD* tss = m_stageStates[i];
		WebBindSampler(i, stageSampler(tss, texture->levelCount() > 1 && tss[D3DTSS_MIPFILTER] != D3DTEXF_NONE, i == 0));
	}
	// TheSuperHackers @feature tedovichka 16/11/2026 A draw of sprites: the textures of its slots on the units from 0,
	// each sampled as stage 0 samples; black on the units of the slots it has not.
	for (int i = 0; key.sprites && i < SPRITE_TEXTURES; ++i)
	{
		WebTexture* texture = i < m_spriteDraw ? static_cast<WebTexture*>(m_spriteTextures[i]) : nullptr;
		WebActiveTexture(i);
		if (texture == nullptr)
		{
			if (m_blankTexture == 0)
			{
				const uint8_t black[4] = { 0, 0, 0, 255 };
				glGenTextures(1, &m_blankTexture);
				WebBindTexture(m_blankTexture);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
			}
			WebBindTexture(m_blankTexture);
			WebBindSampler(i, 0);
			continue;
		}
		texture->bind();
		const DWORD* tss = m_stageStates[0];
		WebBindSampler(i, stageSampler(tss, texture->levelCount() > 1 && tss[D3DTSS_MIPFILTER] != D3DTEXF_NONE, i == 0));
	}

	// The attributes of the vertices.
	WebBindBuffer(GL_ARRAY_BUFFER, buffer);
	// The pointers of the attributes hold the buffer they were set with: one given new data (streamVertices) keeps them.
	if (m_gl.attributeBuffer != buffer || m_gl.attributeFvf != m_fvf || m_gl.attributeOffset != offset || m_gl.attributeStride != stride)
	{
		uint32_t enabled = 0;
		const GLsizei s = (GLsizei)stride;
		glVertexAttribPointer(ATTR_POSITION, layout.positionSize, GL_FLOAT, GL_FALSE, s, (const void*)offset);
		enabled |= 1u << ATTR_POSITION;
		if (layout.normalOffset >= 0)
		{
			glVertexAttribPointer(ATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, s, (const void*)(offset + layout.normalOffset));
			enabled |= 1u << ATTR_NORMAL;
		}
		if (layout.diffuseOffset >= 0)
		{
			glVertexAttribPointer(ATTR_DIFFUSE, 4, GL_UNSIGNED_BYTE, GL_TRUE, s, (const void*)(offset + layout.diffuseOffset));
			enabled |= 1u << ATTR_DIFFUSE;
		}
		if (layout.specularOffset >= 0)
		{
			glVertexAttribPointer(ATTR_SPECULAR, 4, GL_UNSIGNED_BYTE, GL_TRUE, s, (const void*)(offset + layout.specularOffset));
			enabled |= 1u << ATTR_SPECULAR;
		}
		if (layout.blendOffset >= 0 && layout.texcoordCount < 8)
		{
			// The bytes as they are, 0 to 255: the shader of the skins makes the index of the bone of them.
			glVertexAttribPointer(ATTR_BLEND, 4, GL_UNSIGNED_BYTE, GL_FALSE, s, (const void*)(offset + layout.blendOffset));
			enabled |= 1u << ATTR_BLEND;
		}
		for (int i = 0; i < layout.texcoordCount; ++i)
		{
			glVertexAttribPointer(ATTR_TEXCOORD0 + i, layout.texcoordSize[i], GL_FLOAT, GL_FALSE, s, (const void*)(offset + layout.texcoordOffset[i]));
			enabled |= 1u << (ATTR_TEXCOORD0 + i);
		}
		const uint32_t changed = enabled ^ m_gl.enabledAttributes;
		for (int a = 0; a < 12; ++a)
		{
			if (changed & (1u << a))
				(enabled & (1u << a)) ? glEnableVertexAttribArray(a) : glDisableVertexAttribArray(a);
		}
		m_gl.enabledAttributes = enabled;
		m_gl.attributeBuffer = buffer;
		m_gl.attributeFvf = m_fvf;
		m_gl.attributeOffset = offset;
		m_gl.attributeStride = stride;
	}
	return true;
}

// The engine writes its dynamic vertex and index buffers again and again in one frame, each draw a part
// of them. Given to their GL buffers in parts (glBufferSubData) while earlier draws of the frame still
// read them, they split the pass of a GPU of tiles, which then stores the whole frame and loads it again:
// on every Mac, through ANGLE and Metal, dozens of times a frame, which cost a Retina screen most of its
// frame rate. Each draw from such a buffer takes its part into a buffer of its own instead, given whole.
GLuint WebDevice::streamVertices(const uint8_t* data, size_t bytes)
{
	WebBindBuffer(GL_ARRAY_BUFFER, m_userVertices);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, GL_STREAM_DRAW);
	theDeviceStats.uploadBytes += (double)bytes;
	return m_userVertices;
}

HRESULT WebDevice::DrawPrimitive(D3DPRIMITIVETYPE type, UINT startVertex, UINT primitiveCount)
{
	DrawTimer timer(this, primitiveCount);
	if (theWebGpu)
		return gpuDrawPrimitive(type, startVertex, primitiveCount);
	if (m_stream == nullptr || primitiveCount == 0)
		return D3D_OK;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GLsizei count = 0;
	const GLenum mode = primitiveMode(type, primitiveCount, count);
	WebBuffer& vertices = m_stream->buffer();
	GLuint buffer;
	GLint first = (GLint)startVertex;
	uintptr_t offset = 0;
	if (vertices.isDynamic())
	{
		const size_t start = (size_t)startVertex * m_streamStride;
		const size_t bytes = (size_t)count * m_streamStride;
		if (start + bytes > vertices.length())
			return D3D_OK;
		if (vertices.glSegment(start, start + bytes) && (start - vertices.glStart()) % 4 == 0)
		{
			buffer = vertices.glBuffer();
			offset = start - vertices.glStart();
		}
		else
			buffer = streamVertices(vertices.data() + start, bytes);
		first = 0;
	}
	else
	{
		buffer = vertices.upload();
	}
	if (!prepareDraw(layout, buffer, offset, m_streamStride))
		return D3D_OK;
	glDrawArrays(mode, first, count);
	return D3D_OK;
}

HRESULT WebDevice::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, UINT, UINT, UINT startIndex, UINT primitiveCount)
{
	DrawTimer timer(this, primitiveCount);
	if (theWebGpu)
		return gpuDrawIndexedPrimitive(type, startIndex, primitiveCount);
	if (m_stream == nullptr || m_indices == nullptr || primitiveCount == 0)
		return D3D_OK;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GLsizei count = 0;
	const GLenum mode = primitiveMode(type, primitiveCount, count);
	const bool wide = m_indices->format() == D3DFMT_INDEX32;
	const size_t indexSize = wide ? 4 : 2;
	const size_t indexStart = (size_t)startIndex * indexSize;
	const size_t indexBytes = (size_t)count * indexSize;
	WebBuffer& indices = m_indices->buffer();
	WebBuffer& vertices = m_stream->buffer();
	if (indexStart + indexBytes > indices.length())
		return D3D_OK;

	// WebGL draws without a base vertex: the attributes start at it instead.
	GLuint buffer;
	uintptr_t offset = (uintptr_t)m_baseVertex * m_streamStride;
	if (vertices.isDynamic())
	{
		// The vertices from the base vertex up to the last that the indices of the draw name: in the GL buffer of the
		// vertices when it holds them, else given in a buffer of their own.
		const uint8_t* named = indices.data() + indexStart;
		uint32_t last = 0;
		if (wide)
		{
			for (GLsizei i = 0; i < count; ++i)
			{
				uint32_t index;
				memcpy(&index, named + i * 4, 4);
				last = index > last ? index : last;
			}
		}
		else
		{
			for (GLsizei i = 0; i < count; ++i)
			{
				uint16_t index;
				memcpy(&index, named + i * 2, 2);
				last = index > last ? index : last;
			}
		}
		const size_t bytes = ((size_t)last + 1) * m_streamStride;
		if (offset + bytes > vertices.length())
			return D3D_OK;
		if (vertices.glSegment(offset, offset + bytes) && (offset - vertices.glStart()) % 4 == 0)
		{
			buffer = vertices.glBuffer();
			offset -= vertices.glStart();
		}
		else
		{
			buffer = streamVertices(vertices.data() + offset, bytes);
			offset = 0;
		}
	}
	else
	{
		buffer = vertices.upload();
	}
	if (!prepareDraw(layout, buffer, offset, m_streamStride))
		return D3D_OK;
	const GLenum indexType = wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
	if (indices.isDynamic())
	{
		if (indices.glSegment(indexStart, indexStart + indexBytes) && (indexStart - indices.glStart()) % indexSize == 0)
		{
			WebBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indices.glBuffer());
			glDrawElements(mode, count, indexType, (const void*)(uintptr_t)(indexStart - indices.glStart()));
		}
		else
		{
			WebBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_userIndices);
			glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)indexBytes, indices.data() + indexStart, GL_STREAM_DRAW);
			theDeviceStats.uploadBytes += (double)indexBytes;
			glDrawElements(mode, count, indexType, nullptr);
		}
	}
	else
	{
		indices.upload();
		glDrawElements(mode, count, indexType, (const void*)(uintptr_t)indexStart);
	}
	return D3D_OK;
}

HRESULT WebDevice::DrawPrimitiveUP(D3DPRIMITIVETYPE type, UINT primitiveCount, CONST void* data, UINT stride)
{
	DrawTimer timer(this, primitiveCount);
	if (theWebGpu)
		return gpuDrawPrimitiveUP(type, primitiveCount, data, stride);
	if (primitiveCount == 0)
		return D3D_OK;
	GLsizei count = 0;
	const GLenum mode = primitiveMode(type, primitiveCount, count);
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	WebBindBuffer(GL_ARRAY_BUFFER, m_userVertices);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * stride, data, GL_STREAM_DRAW);
	theDeviceStats.uploadBytes += (double)count * stride;
	if (!prepareDraw(layout, m_userVertices, 0, stride))
		return D3D_OK;
	glDrawArrays(mode, 0, count);
	return D3D_OK;
}

HRESULT WebDevice::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE type, UINT minIndex, UINT vertexCount, UINT primitiveCount,
	CONST void* indices, D3DFORMAT indexFormat, CONST void* data, UINT stride)
{
	DrawTimer timer(this, primitiveCount);
	if (theWebGpu)
		return gpuDrawIndexedPrimitiveUP(type, minIndex, vertexCount, primitiveCount, indices, indexFormat, data, stride);
	if (primitiveCount == 0)
		return D3D_OK;
	GLsizei count = 0;
	const GLenum mode = primitiveMode(type, primitiveCount, count);
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	WebBindBuffer(GL_ARRAY_BUFFER, m_userVertices);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(minIndex + vertexCount) * stride, data, GL_STREAM_DRAW);
	theDeviceStats.uploadBytes += (double)(minIndex + vertexCount) * stride;
	if (!prepareDraw(layout, m_userVertices, 0, stride))
		return D3D_OK;
	const bool wide = indexFormat == D3DFMT_INDEX32;
	WebBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_userIndices);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)count * (wide ? 4 : 2), indices, GL_STREAM_DRAW);
	glDrawElements(mode, count, wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, nullptr);
	return D3D_OK;
}

// ----------------------------------------------------------------------------------------------
// The modern renderer (dx8modern.h): instanced draws
// ----------------------------------------------------------------------------------------------
static_assert(sizeof(DX8Modern::LightSet) == 208 && sizeof(DX8Modern::LightSet) <= WebFF::LIGHT_SET_TEXELS * 16, "a light set is 13 texels of four floats");
static_assert(sizeof(DX8Modern::Instance) == 64, "an instance is four vectors of four floats");

// The world-view matrix of each instance is the product that a draw of Direct3D of the same mesh has (updateWorldView),
// made the same way from the same numbers: both paths give a vertex the same place, which the passes of one mesh that
// test the depth of each other need.
const float* WebDevice::instanceRecords(const void* instanceData, unsigned count, unsigned kind, bool asFloats, uint32_t second)
{
	const DX8Modern::Instance* instances = static_cast<const DX8Modern::Instance*>(instanceData);
	const DX8Modern::VolumeInstance* volumes = static_cast<const DX8Modern::VolumeInstance*>(instanceData);
	const bool volume = kind == DX8Modern::KIND_SHADOW_VOLUME;
	if (m_instanceRecords.size() < (size_t)count * 16)
		m_instanceRecords.resize((size_t)count * 16);
	float* out = m_instanceRecords.data();
	D3DMATRIX world;
	memset(&world, 0, sizeof(world));
	world._44 = 1.0f;
	const D3DMATRIX& v = m_view;
	for (unsigned i = 0; i < count; ++i, out += 16)
	{
		// The rows of a Matrix3D are the columns of the matrix of Direct3D (To_D3DMATRIX).
		const float* w = instances[i].world;
		if (kind == DX8Modern::KIND_SKINNED)
		{
			// The bones of the instance place its vertices in the world; the shader has the view.
			memset(out, 0, 12 * sizeof(float));
			if (asFloats)
			{
				out[12] = (float)instances[i].lightSet;
				out[13] = (float)instances[i].firstBone;
				out[14] = out[15] = 0.0f;
			}
			else
			{
				const uint32_t misc[4] = { instances[i].lightSet, second, instances[i].firstBone, 0 };
				memcpy(&out[12], misc, sizeof(misc));
			}
			continue;
		}
		world._11 = w[0]; world._12 = w[4]; world._13 = w[8];
		world._21 = w[1]; world._22 = w[5]; world._23 = w[9];
		world._31 = w[2]; world._32 = w[6]; world._33 = w[10];
		world._41 = w[3]; world._42 = w[7]; world._43 = w[11];
		D3DMATRIX worldView;
		multiply(worldView, world, m_view);
		out[0] = worldView._11; out[1] = worldView._12; out[2] = worldView._13; out[3] = worldView._41;
		out[4] = worldView._21; out[5] = worldView._22; out[6] = worldView._23; out[7] = worldView._42;
		out[8] = worldView._31; out[9] = worldView._32; out[10] = worldView._33; out[11] = worldView._43;
		if (volume)
		{
			// The light in the camera's space, where the vertex shader extrudes, and how far.
			const float* light = volumes[i].light;
			out[12] = light[0] * v._11 + light[1] * v._21 + light[2] * v._31 + v._41;
			out[13] = light[0] * v._12 + light[1] * v._22 + light[2] * v._32 + v._42;
			out[14] = light[0] * v._13 + light[1] * v._23 + light[2] * v._33 + v._43;
			out[15] = volumes[i].extrude;
		}
		else if (asFloats)
		{
			out[12] = (float)instances[i].lightSet;
			out[13] = 0.0f;
			out[14] = instances[i].uv[0];
			out[15] = instances[i].uv[1];
		}
		else
		{
			// The offset of the first texture coordinates as it is: the shader reads those two words as floats.
			const uint32_t misc[2] = { instances[i].lightSet, second };
			memcpy(&out[12], misc, sizeof(misc));
			out[14] = instances[i].uv[0];
			out[15] = instances[i].uv[1];
		}
	}
	return m_instanceRecords.data();
}

void WebDevice::Set_Light_Sets(unsigned first, unsigned count, const DX8Modern::LightSet* sets)
{
	if (count == 0)
		return;
	if (theWebGpu)
	{
		gpuSetLightSets(first, count, sets);
		return;
	}
	using namespace WebFF;
	const int rows = (int)((first + count + LIGHT_SETS_PER_ROW - 1) / LIGHT_SETS_PER_ROW);
	if (rows > m_lightSetRows)
	{
		int grown = m_lightSetRows > 0 ? m_lightSetRows : 16;
		while (grown < rows)
			grown *= 2;
		m_lightSetData.resize((size_t)grown * LIGHT_SET_WIDTH * 4, 0.0f);
		m_lightSetRows = grown;
	}
	for (unsigned i = 0; i < count; ++i)
	{
		const unsigned index = first + i;
		const size_t texel = (size_t)(index / LIGHT_SETS_PER_ROW) * LIGHT_SET_WIDTH + (size_t)(index % LIGHT_SETS_PER_ROW) * LIGHT_SET_TEXELS;
		memcpy(&m_lightSetData[texel * 4], &sets[i], sizeof(DX8Modern::LightSet));
	}
	const int last = (int)(first + count - 1);
	if (m_lightSetDirtyLast < m_lightSetDirtyFirst)
	{
		m_lightSetDirtyFirst = (int)first;
		m_lightSetDirtyLast = last;
	}
	else
	{
		m_lightSetDirtyFirst = std::min(m_lightSetDirtyFirst, (int)first);
		m_lightSetDirtyLast = std::max(m_lightSetDirtyLast, last);
	}
}

// WebGL: the texture of the light sets on its unit, with the sets given since the last draw that read it.
void WebDevice::bindLightSets()
{
	using namespace WebFF;
	WebActiveTexture(LIGHT_SET_UNIT);
	if (m_lightSetTexture == 0)
	{
		glGenTextures(1, &m_lightSetTexture);
		WebBindTexture(m_lightSetTexture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	WebBindTexture(m_lightSetTexture);
	WebBindSampler(LIGHT_SET_UNIT, 0);
	if (m_lightSetRows == 0)
	{
		// No set was given yet: one row of zeros, so that the texture is complete.
		m_lightSetRows = 16;
		m_lightSetData.resize((size_t)m_lightSetRows * LIGHT_SET_WIDTH * 4, 0.0f);
	}
	if (m_lightSetRowsGiven != m_lightSetRows)
	{
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, LIGHT_SET_WIDTH, m_lightSetRows, 0, GL_RGBA, GL_FLOAT, m_lightSetData.data());
		m_lightSetRowsGiven = m_lightSetRows;
		theDeviceStats.uploadBytes += (double)m_lightSetData.size() * 4.0;
		++theDeviceStats.lightSetUpdates;
	}
	else if (m_lightSetDirtyLast >= m_lightSetDirtyFirst)
	{
		const int firstRow = m_lightSetDirtyFirst / LIGHT_SETS_PER_ROW;
		const int lastRow = m_lightSetDirtyLast / LIGHT_SETS_PER_ROW;
		// The sets of one row: their texels alone. Of more rows: the rows whole.
		int x = 0, width = LIGHT_SET_WIDTH;
		if (firstRow == lastRow)
		{
			x = (m_lightSetDirtyFirst % LIGHT_SETS_PER_ROW) * LIGHT_SET_TEXELS;
			width = (m_lightSetDirtyLast % LIGHT_SETS_PER_ROW + 1) * LIGHT_SET_TEXELS - x;
		}
		const int height = lastRow - firstRow + 1;
		if (x == 0)
		{
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, firstRow, width, height, GL_RGBA, GL_FLOAT,
				&m_lightSetData[(size_t)firstRow * LIGHT_SET_WIDTH * 4]);
		}
		else
		{
			// A part of a row that starts within it: its rows in memory are longer than the part.
			glPixelStorei(GL_UNPACK_ROW_LENGTH, LIGHT_SET_WIDTH);
			glTexSubImage2D(GL_TEXTURE_2D, 0, x, firstRow, width, height, GL_RGBA, GL_FLOAT,
				&m_lightSetData[((size_t)firstRow * LIGHT_SET_WIDTH + x) * 4]);
			glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		}
		theDeviceStats.uploadBytes += (double)width * height * 16.0;
		++theDeviceStats.lightSetUpdates;
	}
	m_lightSetDirtyFirst = 0;
	m_lightSetDirtyLast = -1;
}

void WebDevice::Set_Bones(unsigned first, unsigned count, const float* bones)
{
	if (count == 0)
		return;
	if (theWebGpu)
	{
		gpuSetBones(first, count, bones);
		return;
	}
	using namespace WebFF;
	const int rows = (int)((first + count + BONES_PER_ROW - 1) / BONES_PER_ROW);
	if (rows > m_boneRows)
	{
		int grown = m_boneRows > 0 ? m_boneRows : 64;
		while (grown < rows)
			grown *= 2;
		m_boneData.resize((size_t)grown * BONE_WIDTH * 4, 0.0f);
		m_boneRows = grown;
	}
	// A row of the texture is 256 bones of three texels: the bones lie in it as they come, 12 floats each.
	memcpy(&m_boneData[(size_t)first * 12], bones, (size_t)count * 12 * sizeof(float));
	const int last = (int)(first + count - 1);
	if (m_boneDirtyLast < m_boneDirtyFirst)
	{
		m_boneDirtyFirst = (int)first;
		m_boneDirtyLast = last;
	}
	else
	{
		m_boneDirtyFirst = std::min(m_boneDirtyFirst, (int)first);
		m_boneDirtyLast = std::max(m_boneDirtyLast, last);
	}
}

// WebGL: the texture of the bones on its unit, with the bones given since the last draw that read it.
void WebDevice::bindBones()
{
	using namespace WebFF;
	WebActiveTexture(BONE_UNIT);
	if (m_boneTexture == 0)
	{
		glGenTextures(1, &m_boneTexture);
		WebBindTexture(m_boneTexture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	}
	WebBindTexture(m_boneTexture);
	WebBindSampler(BONE_UNIT, 0);
	if (m_boneRows == 0)
	{
		m_boneRows = 64;
		m_boneData.resize((size_t)m_boneRows * BONE_WIDTH * 4, 0.0f);
	}
	if (m_boneRowsGiven != m_boneRows)
	{
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, BONE_WIDTH, m_boneRows, 0, GL_RGBA, GL_FLOAT, m_boneData.data());
		m_boneRowsGiven = m_boneRows;
		theDeviceStats.uploadBytes += (double)m_boneData.size() * 4.0;
	}
	else if (m_boneDirtyLast >= m_boneDirtyFirst)
	{
		// The rows of the bones given since, whole.
		const int firstRow = m_boneDirtyFirst / BONES_PER_ROW;
		const int height = m_boneDirtyLast / BONES_PER_ROW - firstRow + 1;
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, firstRow, BONE_WIDTH, height, GL_RGBA, GL_FLOAT,
			&m_boneData[(size_t)firstRow * BONE_WIDTH * 4]);
		theDeviceStats.uploadBytes += (double)BONE_WIDTH * height * 16.0;
	}
	m_boneDirtyFirst = 0;
	m_boneDirtyLast = -1;
}

// TheSuperHackers @feature tedovichka 16/11/2026 The modern renderer: a draw of sprites is DrawIndexedPrimitive with
// the textures of the slots in place of the texture of stage 0 (shaderKey, prepareDraw; gpuDraw on WebGPU).
void WebDevice::Draw_Indexed_Sprites(unsigned minIndex, unsigned vertexCount, unsigned startIndex, unsigned primitiveCount,
	IDirect3DBaseTexture8* const* textures, unsigned textureCount)
{
	if (textureCount == 0 || primitiveCount == 0)
		return;
	if (textureCount > (unsigned)WebFF::SPRITE_TEXTURES)
		textureCount = (unsigned)WebFF::SPRITE_TEXTURES;
	for (unsigned i = 0; i < (unsigned)WebFF::SPRITE_TEXTURES; ++i)
	{
		// What is no plain texture has no slot's texture: black, as Direct3D samples a stage without one.
		IDirect3DBaseTexture8* texture = i < textureCount ? textures[i] : nullptr;
		m_spriteTextures[i] = texture != nullptr && texture->GetType() == D3DRTYPE_TEXTURE ? texture : nullptr;
	}
	m_spriteDraw = (uint8_t)textureCount;
	++theDeviceStats.spriteDraws;
	DrawIndexedPrimitive(D3DPT_TRIANGLELIST, minIndex, vertexCount, startIndex, primitiveCount);
	m_spriteDraw = 0;
}

void WebDevice::Draw_Indexed_Instanced(unsigned type, unsigned, unsigned, unsigned startIndex, unsigned primitiveCount,
	const void* instances, unsigned instanceCount, unsigned kind)
{
	DrawTimer timer(this, primitiveCount);
	++theDeviceStats.instancedDraws;
	theDeviceStats.instances += (int)instanceCount;
	if (theWebGpu)
	{
		gpuDrawIndexedInstanced((D3DPRIMITIVETYPE)type, startIndex, primitiveCount, instances, instanceCount, kind);
		return;
	}
	if (m_stream == nullptr || m_indices == nullptr || primitiveCount == 0 || instanceCount == 0)
		return;
	const WebVertexLayout layout = WebVertexLayout::of(m_fvf);
	GLsizei count = 0;
	const GLenum mode = primitiveMode((D3DPRIMITIVETYPE)type, primitiveCount, count);
	const bool wide = m_indices->format() == D3DFMT_INDEX32;
	const size_t indexSize = wide ? 4 : 2;
	const size_t indexStart = (size_t)startIndex * indexSize;
	const size_t indexBytes = (size_t)count * indexSize;
	WebBuffer& indices = m_indices->buffer();
	WebBuffer& vertices = m_stream->buffer();
	if (indexStart + indexBytes > indices.length())
		return;
	if (vertices.isDynamic() || indices.isDynamic())
	{
		// The engine draws instanced only the meshes of its static buffers.
		static bool told = false;
		if (!told)
			printf("WebD3D8: an instanced draw from a dynamic buffer is left out\n");
		told = true;
		return;
	}

	// WebGL draws without a base vertex: the attributes start at it instead.
	const GLuint buffer = vertices.upload();
	const uintptr_t offset = (uintptr_t)m_baseVertex * m_streamStride;
	m_instancedDraw = (uint8_t)(kind + 1);
	const bool ready = prepareDraw(layout, buffer, offset, m_streamStride);
	m_instancedDraw = 0;
	if (!ready)
		return;
	if (kind == DX8Modern::KIND_RIGID || kind == DX8Modern::KIND_SKINNED)
		bindLightSets();
	if (kind == DX8Modern::KIND_SKINNED)
		bindBones();

	// The instances of the draw, given whole to their buffer, as the vertices of a draw are to theirs (streamVertices).
	const float* records = instanceRecords(instances, instanceCount, kind, true, 0);
	WebBindBuffer(GL_ARRAY_BUFFER, m_instanceBuffer);
	glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)instanceCount * 64, records, GL_STREAM_DRAW);
	theDeviceStats.uploadBytes += (double)instanceCount * 64.0;
	if (!m_instanceArrays)
	{
		// Once: the attributes keep their buffer, which each draw fills from its start.
		for (int a = 0; a < WebFF::ATTR_INSTANCE_COUNT; ++a)
		{
			glVertexAttribPointer(WebFF::ATTR_INSTANCE0 + a, 4, GL_FLOAT, GL_FALSE, 64, (const void*)(uintptr_t)(a * 16));
			glEnableVertexAttribArray(WebFF::ATTR_INSTANCE0 + a);
			glVertexAttribDivisor(WebFF::ATTR_INSTANCE0 + a, 1);
		}
		m_instanceArrays = true;
	}
	indices.upload();
	glDrawElementsInstanced(mode, count, wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, (const void*)(uintptr_t)indexStart, (GLsizei)instanceCount);
}

// ----------------------------------------------------------------------------------------------
// IDirect3D8
// ----------------------------------------------------------------------------------------------
namespace
{

class WebDirect3D : public WebUnknown<IDirect3D8>
{
public:
	STDMETHOD(RegisterSoftwareDevice)(void*) override { return D3DERR_NOTAVAILABLE; }
	STDMETHOD_(UINT, GetAdapterCount)() override { return 1; }
	STDMETHOD(GetAdapterIdentifier)(UINT adapter, DWORD, D3DADAPTER_IDENTIFIER8* identifier) override
	{
		if (adapter != 0)
			return D3DERR_INVALIDCALL;
		memset(identifier, 0, sizeof(*identifier));
		strcpy(identifier->Driver, theWebGpu ? "webgpu" : "webgl2");
		strcpy(identifier->Description, theWebGpu ? "WebGPU" : "WebGL 2");
		identifier->DriverVersion.HighPart = (6 << 16) | 14;
		identifier->DriverVersion.LowPart = (10 << 16) | 1;
		identifier->WHQLLevel = 1;
		return D3D_OK;
	}
	STDMETHOD_(UINT, GetAdapterModeCount)(UINT adapter) override
	{
		return adapter == 0 ? (UINT)(sizeof(MODES) / sizeof(MODES[0]) * 2) : 0;
	}
	STDMETHOD(EnumAdapterModes)(UINT adapter, UINT mode, D3DDISPLAYMODE* out) override
	{
		const UINT count = sizeof(MODES) / sizeof(MODES[0]);
		if (adapter != 0 || mode >= count * 2)
			return D3DERR_INVALIDCALL;
		out->Width = MODES[mode % count].width;
		out->Height = MODES[mode % count].height;
		out->RefreshRate = 60;
		out->Format = MODE_FORMATS[mode / count];
		return D3D_OK;
	}
	STDMETHOD(GetAdapterDisplayMode)(UINT adapter, D3DDISPLAYMODE* mode) override
	{
		if (adapter != 0)
			return D3DERR_INVALIDCALL;
		mode->Width = 1920;
		mode->Height = 1080;
		mode->RefreshRate = 60;
		mode->Format = D3DFMT_X8R8G8B8;
		return D3D_OK;
	}
	STDMETHOD(CheckDeviceType)(UINT adapter, D3DDEVTYPE, D3DFORMAT display, D3DFORMAT backBuffer, BOOL) override
	{
		if (adapter != 0)
			return D3DERR_INVALIDCALL;
		const bool ok = (display == D3DFMT_X8R8G8B8 || display == D3DFMT_R5G6B5 || display == D3DFMT_A8R8G8B8)
			&& (backBuffer == D3DFMT_X8R8G8B8 || backBuffer == D3DFMT_R5G6B5 || backBuffer == D3DFMT_A8R8G8B8 || backBuffer == D3DFMT_UNKNOWN);
		return ok ? D3D_OK : D3DERR_NOTAVAILABLE;
	}
	STDMETHOD(CheckDeviceFormat)(UINT adapter, D3DDEVTYPE, D3DFORMAT, DWORD usage, D3DRESOURCETYPE type, D3DFORMAT format) override
	{
		if (adapter != 0)
			return D3DERR_INVALIDCALL;
		if (usage & D3DUSAGE_DEPTHSTENCIL)
			return (format == D3DFMT_D24S8 || format == D3DFMT_D24X8 || format == D3DFMT_D16 || format == D3DFMT_D32) ? D3D_OK : D3DERR_NOTAVAILABLE;
		if (usage & D3DUSAGE_RENDERTARGET)
			return (format == D3DFMT_A8R8G8B8 || format == D3DFMT_X8R8G8B8 || format == D3DFMT_R5G6B5) ? D3D_OK : D3DERR_NOTAVAILABLE;
		if (type == D3DRTYPE_CUBETEXTURE || type == D3DRTYPE_VOLUMETEXTURE)
			return D3DERR_NOTAVAILABLE;
		return isTextureFormat(format) ? D3D_OK : D3DERR_NOTAVAILABLE;
	}
	STDMETHOD(CheckDeviceMultiSampleType)(UINT, D3DDEVTYPE, D3DFORMAT, BOOL, D3DMULTISAMPLE_TYPE type) override
	{
		return type == D3DMULTISAMPLE_NONE ? D3D_OK : D3DERR_NOTAVAILABLE;
	}
	STDMETHOD(CheckDepthStencilMatch)(UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, D3DFORMAT) override { return D3D_OK; }
	STDMETHOD(GetDeviceCaps)(UINT adapter, D3DDEVTYPE, D3DCAPS8* caps) override
	{
		if (adapter != 0)
			return D3DERR_INVALIDCALL;
		memset(caps, 0, sizeof(*caps));
		caps->DeviceType = D3DDEVTYPE_HAL;
		caps->AdapterOrdinal = 0;
		caps->Caps2 = D3DCAPS2_CANRENDERWINDOWED | D3DCAPS2_DYNAMICTEXTURES | D3DCAPS2_FULLSCREENGAMMA;
		caps->PresentationIntervals = D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE;
		caps->CursorCaps = D3DCURSORCAPS_COLOR;
		caps->DevCaps = D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY | D3DDEVCAPS_TLVERTEXSYSTEMMEMORY
			| D3DDEVCAPS_TLVERTEXVIDEOMEMORY | D3DDEVCAPS_TEXTURESYSTEMMEMORY | D3DDEVCAPS_TEXTUREVIDEOMEMORY
			| D3DDEVCAPS_DRAWPRIMTLVERTEX | D3DDEVCAPS_CANRENDERAFTERFLIP | D3DDEVCAPS_DRAWPRIMITIVES2
			| D3DDEVCAPS_DRAWPRIMITIVES2EX | D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_HWRASTERIZATION;
		caps->PrimitiveMiscCaps = D3DPMISCCAPS_MASKZ | D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW
			| D3DPMISCCAPS_COLORWRITEENABLE | D3DPMISCCAPS_BLENDOP | D3DPMISCCAPS_TSSARGTEMP;
		caps->RasterCaps = D3DPRASTERCAPS_DITHER | D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX | D3DPRASTERCAPS_FOGTABLE
			| D3DPRASTERCAPS_MIPMAPLODBIAS | D3DPRASTERCAPS_ZBIAS | D3DPRASTERCAPS_FOGRANGE | D3DPRASTERCAPS_ZFOG
			| (theAnisotropy ? D3DPRASTERCAPS_ANISOTROPY : 0);
		caps->ZCmpCaps = caps->AlphaCmpCaps = 0xFF;
		caps->SrcBlendCaps = caps->DestBlendCaps = 0x1FFF;
		caps->ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB | D3DPSHADECAPS_SPECULARGOURAUDRGB | D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD;
		caps->TextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_PROJECTED | D3DPTEXTURECAPS_MIPMAP;
		caps->TextureFilterCaps = D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR | D3DPTFILTERCAPS_MIPFPOINT
			| D3DPTFILTERCAPS_MIPFLINEAR | D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MAGFLINEAR
			| (theAnisotropy ? (D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC) : 0);
		caps->CubeTextureFilterCaps = 0;
		caps->TextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR | D3DPTADDRESSCAPS_CLAMP
			| D3DPTADDRESSCAPS_BORDER | D3DPTADDRESSCAPS_INDEPENDENTUV;
		caps->LineCaps = D3DLINECAPS_TEXTURE | D3DLINECAPS_ZTEST | D3DLINECAPS_BLEND | D3DLINECAPS_ALPHACMP | D3DLINECAPS_FOG;
		caps->MaxTextureWidth = caps->MaxTextureHeight = 4096;
		caps->MaxTextureRepeat = 8192;
		caps->MaxTextureAspectRatio = 4096;
		caps->MaxAnisotropy = theAnisotropy ? 16 : 1;
		caps->MaxVertexW = 1e10f;
		caps->GuardBandLeft = caps->GuardBandTop = -1e8f;
		caps->GuardBandRight = caps->GuardBandBottom = 1e8f;
		caps->StencilCaps = 0xFF;
		caps->FVFCaps = 8;
		caps->TextureOpCaps = 0xFFFFFFFF & ~(D3DTEXOPCAPS_BUMPENVMAP | D3DTEXOPCAPS_BUMPENVMAPLUMINANCE);
		caps->MaxTextureBlendStages = WebFF::MAX_STAGES;
		caps->MaxSimultaneousTextures = WebFF::MAX_STAGES;
		caps->VertexProcessingCaps = D3DVTXPCAPS_TEXGEN | D3DVTXPCAPS_MATERIALSOURCE7 | D3DVTXPCAPS_DIRECTIONALLIGHTS
			| D3DVTXPCAPS_POSITIONALLIGHTS | D3DVTXPCAPS_LOCALVIEWER;
		caps->MaxActiveLights = WebFF::MAX_LIGHTS;
		caps->MaxUserClipPlanes = 0;
		caps->MaxVertexBlendMatrices = 0;
		caps->MaxPointSize = 1.0f;
		caps->MaxPrimitiveCount = 0xFFFFFF;
		caps->MaxVertexIndex = 0xFFFFFF;
		caps->MaxStreams = 1;
		caps->MaxStreamStride = 256;
		caps->VertexShaderVersion = 0;
		caps->MaxVertexShaderConst = 0;
		caps->PixelShaderVersion = 0;
		caps->MaxPixelShaderValue = 1.0f;
		return D3D_OK;
	}
	STDMETHOD_(HMONITOR, GetAdapterMonitor)(UINT) override { return nullptr; }
	STDMETHOD(CreateDevice)(UINT adapter, D3DDEVTYPE, HWND window, DWORD, D3DPRESENT_PARAMETERS* parameters, IDirect3DDevice8** device) override
	{
		*device = nullptr;
		if (adapter != 0 || parameters == nullptr || (theContext == 0 && !theWebGpu))
			return D3DERR_NOTAVAILABLE;
		if (parameters->BackBufferWidth == 0)
			parameters->BackBufferWidth = 800;
		if (parameters->BackBufferHeight == 0)
			parameters->BackBufferHeight = 600;
		if (parameters->BackBufferFormat == D3DFMT_UNKNOWN)
			parameters->BackBufferFormat = D3DFMT_X8R8G8B8;
		parameters->hDeviceWindow = window;
		// With the render thread (dx8threaded.cpp) the device is made there: its objects of WebGPU are that thread's.
		struct Make { WebDirect3D* d3d; D3DPRESENT_PARAMETERS* parameters; WebDevice* device; };
		Make make = { this, parameters, nullptr };
		DX8Threaded::RunOnThread([](void* context)
		{
			Make* m = static_cast<Make*>(context);
			m->device = new WebDevice(m->d3d, *m->parameters);
		}, &make);
		*device = make.device;
		return D3D_OK;
	}
};

} // namespace

#ifdef RTS_NATIVE_WEBGPU
// The Windows engine (native/NativeDevice.cpp): beside the Direct3DCreate8 of d3d8.dll, which the engine still has.
IDirect3D8* WINAPI Commanders_Direct3DCreate8(UINT)
#else
IDirect3D8* WINAPI Direct3DCreate8(UINT)
#endif
{
	// TheSuperHackers @performance tedovichka 10/11/2026 The render thread, when the page asks for it (dx8threaded.cpp): the
	// canvas goes to its worker, which has a device of WebGPU of its own when the page gave one here, and WebGPU or WebGL
	// starts there. Without a device of WebGPU on the thread (the page draws on WebGL, or the thread's worker got none) it
	// is WebGL, on the same canvas, which no context took yet.
	bool threadGpu = false;
	const bool threaded = !theWebGpu && theContext == 0 ? DX8Threaded::StartThread(&threadGpu) : DX8Threaded::Requested();
	// A device of WebGPU, when the page gave one: the canvas is then configured for it, and has no WebGL.
	if (!theWebGpu && theContext == 0 && (threaded ? threadGpu : web_gpu_available()))
	{
		bool started = false;
		DX8Threaded::RunOnThread([](void* context) { *static_cast<bool*>(context) = WebGpuStart(800, 600, &theS3TC); }, &started);
		if (started)
		{
			theWebGpu = true;
			theAnisotropy = true;
			printf("WebD3D8: WebGPU, DXT textures %s, the canvas %s\n", theS3TC ? "yes" : "no (decoded on the CPU)", WebGpuCanvasFormat());
		}
		else
			printf("WebD3D8: the device of WebGPU did not start\n");
	}
	else if (threaded && web_gpu_available() && !theWebGpu && theContext == 0)
		printf("WebD3D8: the render thread got no device of WebGPU: WebGL2 draws\n");
	// The context of WebGL2 comes now, before the device, so that the formats it can have are known: on the render thread
	// when it runs, whose worker the context then belongs to.
	if (theContext == 0 && !theWebGpu)
	{
		DX8Threaded::RunOnThread([](void*)
		{
			theContext = web_gl_create(800, 600);
			if (theContext == 0)
				return;
			theS3TC = emscripten_webgl_enable_extension(theContext, "WEBGL_compressed_texture_s3tc");
			theAnisotropy = emscripten_webgl_enable_extension(theContext, "EXT_texture_filter_anisotropic");
			theGpuTimer = emscripten_webgl_enable_extension(theContext, "EXT_disjoint_timer_query_webgl2");
		}, nullptr);
		if (theContext == 0)
		{
			printf("WebD3D8: this browser gives no WebGL2 context\n");
			return nullptr;
		}
		printf("WebD3D8: WebGL2, DXT textures %s, anisotropic filtering %s\n", theS3TC ? "yes" : "no (decoded on the CPU)", theAnisotropy ? "yes" : "no");
	}
	return new WebDirect3D;
}
