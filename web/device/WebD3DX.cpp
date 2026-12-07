// D3DX, the helper library of Direct3D 8, for the browser port: the math, as the Linux server has it
// (linux-server/device/ServerD3DX.cpp of feature/linux-server), and the textures on the interfaces of
// the device: they are made by it, their mip levels filtered and their surfaces converted on the CPU.
// No shaders: the device has none.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <d3dx8.h>

#include "WebFormats.h"

using WebFormats::RGBA;

namespace
{

D3DXMATRIX identity()
{
	D3DXMATRIX m;
	memset(&m, 0, sizeof(m));
	m._11 = m._22 = m._33 = m._44 = 1.0f;
	return m;
}

// A surface as RGBA of eight bits: decoded from the surface, or to encode into it.
bool readSurface(IDirect3DSurface8* surface, const RECT* rect, std::vector<RGBA>& pixels, int& width, int& height)
{
	D3DSURFACE_DESC desc;
	if (FAILED(surface->GetDesc(&desc)))
		return false;
	if (!WebFormats::isConvertible(desc.Format) && !WebFormats::isCompressed(desc.Format))
		return false;
	D3DLOCKED_RECT locked;
	if (FAILED(surface->LockRect(&locked, nullptr, D3DLOCK_READONLY)))
		return false;
	std::vector<RGBA> all(desc.Width * desc.Height);
	WebFormats::decodeLevel(desc.Format, static_cast<const uint8_t*>(locked.pBits), locked.Pitch, desc.Width, desc.Height, all.data());
	surface->UnlockRect();
	const RECT full = { 0, 0, (LONG)desc.Width, (LONG)desc.Height };
	const RECT& r = rect != nullptr ? *rect : full;
	width = r.right - r.left;
	height = r.bottom - r.top;
	pixels.resize(width * height);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x)
			pixels[y * width + x] = all[(r.top + y) * desc.Width + r.left + x];
	return true;
}

bool writeSurface(IDirect3DSurface8* surface, const RECT* rect, const std::vector<RGBA>& pixels, int width, int height)
{
	D3DSURFACE_DESC desc;
	if (FAILED(surface->GetDesc(&desc)) || !WebFormats::isConvertible(desc.Format))
		return false;
	D3DLOCKED_RECT locked;
	if (FAILED(surface->LockRect(&locked, rect, 0)))
		return false;
	const int size = WebFormats::bytesPerPixel(desc.Format);
	for (int y = 0; y < height; ++y)
	{
		uint8_t* row = static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch;
		for (int x = 0; x < width; ++x)
			WebFormats::encodePixel(desc.Format, row + x * size, pixels[y * width + x]);
	}
	surface->UnlockRect();
	return true;
}

// The pixels of a source of srcWidth x srcHeight resized to width x height: nearest for D3DX_FILTER_NONE
// and POINT, the average of the source pixels under each pixel otherwise.
std::vector<RGBA> resize(const std::vector<RGBA>& source, int srcWidth, int srcHeight, int width, int height, DWORD filter)
{
	if (srcWidth == width && srcHeight == height)
		return source;
	std::vector<RGBA> out(width * height);
	const bool nearest = (filter & 0xFF) == D3DX_FILTER_NONE || (filter & 0xFF) == D3DX_FILTER_POINT;
	for (int y = 0; y < height; ++y)
	{
		const int y0 = y * srcHeight / height;
		const int y1 = std::max(y0 + 1, (y + 1) * srcHeight / height);
		for (int x = 0; x < width; ++x)
		{
			const int x0 = x * srcWidth / width;
			const int x1 = std::max(x0 + 1, (x + 1) * srcWidth / width);
			if (nearest)
			{
				out[y * width + x] = source[y0 * srcWidth + x0];
				continue;
			}
			unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
			for (int sy = y0; sy < y1; ++sy)
				for (int sx = x0; sx < x1; ++sx)
				{
					const RGBA& c = source[sy * srcWidth + sx];
					r += c.r; g += c.g; b += c.b; a += c.a; ++n;
				}
			out[y * width + x] = { (uint8_t)(r / n), (uint8_t)(g / n), (uint8_t)(b / n), (uint8_t)(a / n) };
		}
	}
	return out;
}

} // namespace

extern "C" {

D3DXMATRIX* WINAPI D3DXMatrixMultiply(D3DXMATRIX* pOut, CONST D3DXMATRIX* pM1, CONST D3DXMATRIX* pM2)
{
	D3DXMATRIX r;
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
			r.m[i][j] = pM1->m[i][0] * pM2->m[0][j] + pM1->m[i][1] * pM2->m[1][j]
				+ pM1->m[i][2] * pM2->m[2][j] + pM1->m[i][3] * pM2->m[3][j];
	*pOut = r;
	return pOut;
}

D3DXMATRIX* WINAPI D3DXMatrixTranspose(D3DXMATRIX* pOut, CONST D3DXMATRIX* pM)
{
	D3DXMATRIX r;
	for (int i = 0; i < 4; ++i)
		for (int j = 0; j < 4; ++j)
			r.m[i][j] = pM->m[j][i];
	*pOut = r;
	return pOut;
}

D3DXMATRIX* WINAPI D3DXMatrixInverse(D3DXMATRIX* pOut, FLOAT* pDeterminant, CONST D3DXMATRIX* pM)
{
	const float* a = &pM->m[0][0];
	float inv[16];
	inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
	inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
	inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
	inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
	inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
	inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
	inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
	inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
	inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
	inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
	inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
	inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
	inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
	inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
	inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
	inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

	const float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
	if (pDeterminant != nullptr)
		*pDeterminant = det;
	if (det == 0.0f)
		return nullptr;
	float* out = &pOut->m[0][0];
	for (int i = 0; i < 16; ++i)
		out[i] = inv[i] / det;
	return pOut;
}

D3DXMATRIX* WINAPI D3DXMatrixScaling(D3DXMATRIX* pOut, FLOAT sx, FLOAT sy, FLOAT sz)
{
	*pOut = identity();
	pOut->_11 = sx;
	pOut->_22 = sy;
	pOut->_33 = sz;
	return pOut;
}

D3DXMATRIX* WINAPI D3DXMatrixTranslation(D3DXMATRIX* pOut, FLOAT x, FLOAT y, FLOAT z)
{
	*pOut = identity();
	pOut->_41 = x;
	pOut->_42 = y;
	pOut->_43 = z;
	return pOut;
}

D3DXMATRIX* WINAPI D3DXMatrixRotationZ(D3DXMATRIX* pOut, FLOAT Angle)
{
	*pOut = identity();
	const float c = cosf(Angle);
	const float s = sinf(Angle);
	pOut->_11 = c;
	pOut->_12 = s;
	pOut->_21 = -s;
	pOut->_22 = c;
	return pOut;
}

D3DXVECTOR4* WINAPI D3DXVec3Transform(D3DXVECTOR4* pOut, CONST D3DXVECTOR3* pV, CONST D3DXMATRIX* pM)
{
	D3DXVECTOR4 r;
	r.x = pV->x * pM->_11 + pV->y * pM->_21 + pV->z * pM->_31 + pM->_41;
	r.y = pV->x * pM->_12 + pV->y * pM->_22 + pV->z * pM->_32 + pM->_42;
	r.z = pV->x * pM->_13 + pV->y * pM->_23 + pV->z * pM->_33 + pM->_43;
	r.w = pV->x * pM->_14 + pV->y * pM->_24 + pV->z * pM->_34 + pM->_44;
	*pOut = r;
	return pOut;
}

UINT WINAPI D3DXGetFVFVertexSize(DWORD FVF)
{
	UINT size = 0;
	switch (FVF & D3DFVF_POSITION_MASK)
	{
	case D3DFVF_XYZ: size = 3 * sizeof(float); break;
	case D3DFVF_XYZRHW: size = 4 * sizeof(float); break;
	case D3DFVF_XYZB1: size = 4 * sizeof(float); break;
	case D3DFVF_XYZB2: size = 5 * sizeof(float); break;
	case D3DFVF_XYZB3: size = 6 * sizeof(float); break;
	case D3DFVF_XYZB4: size = 7 * sizeof(float); break;
	case D3DFVF_XYZB5: size = 8 * sizeof(float); break;
	}
	if (FVF & D3DFVF_NORMAL)
		size += 3 * sizeof(float);
	if (FVF & D3DFVF_PSIZE)
		size += sizeof(float);
	if (FVF & D3DFVF_DIFFUSE)
		size += sizeof(DWORD);
	if (FVF & D3DFVF_SPECULAR)
		size += sizeof(DWORD);
	const UINT textures = (FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
	for (UINT i = 0; i < textures; ++i)
	{
		static const UINT floats[4] = { 2, 3, 4, 1 }; // D3DFVF_TEXTUREFORMAT2, 3, 4, 1
		size += floats[(FVF >> (16 + i * 2)) & 3] * sizeof(float);
	}
	return size;
}

HRESULT WINAPI D3DXGetErrorStringA(HRESULT hr, LPSTR pBuffer, UINT BufferLen)
{
	if (pBuffer != nullptr && BufferLen > 0)
		snprintf(pBuffer, BufferLen, "Direct3D error 0x%08lx", (unsigned long)hr);
	return S_OK;
}

HRESULT WINAPI D3DXCreateTexture(LPDIRECT3DDEVICE8 pDevice, UINT Width, UINT Height, UINT MipLevels, DWORD Usage,
	D3DFORMAT Format, D3DPOOL Pool, LPDIRECT3DTEXTURE8* ppTexture)
{
	*ppTexture = nullptr;
	if (pDevice == nullptr)
		return D3DERR_INVALIDCALL;
	// As D3DX: a size of 0 is 1, the blocks of DXT take whole blocks of four, a count of 0 is the whole chain.
	if (Width == 0 || Width == D3DX_DEFAULT)
		Width = 1;
	if (Height == 0 || Height == D3DX_DEFAULT)
		Height = 1;
	if (WebFormats::isCompressed(Format))
	{
		Width = (Width + 3) & ~3u;
		Height = (Height + 3) & ~3u;
	}
	UINT levels = 1;
	for (UINT size = std::max(Width, Height); size > 1; size >>= 1)
		++levels;
	if (MipLevels != 0 && MipLevels != D3DX_DEFAULT)
		levels = std::min(levels, MipLevels);
	return pDevice->CreateTexture(Width, Height, levels, Usage, Format, Pool, ppTexture);
}

HRESULT WINAPI D3DXCreateCubeTexture(LPDIRECT3DDEVICE8, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
	LPDIRECT3DCUBETEXTURE8* ppCubeTexture)
{
	// The device has no cube maps.
	*ppCubeTexture = nullptr;
	return D3DERR_NOTAVAILABLE;
}

HRESULT WINAPI D3DXCreateVolumeTexture(LPDIRECT3DDEVICE8, UINT, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL,
	LPDIRECT3DVOLUMETEXTURE8* ppVolumeTexture)
{
	// The device has no volume textures.
	*ppVolumeTexture = nullptr;
	return D3DERR_NOTAVAILABLE;
}

HRESULT WINAPI D3DXCreateTextureFromFileExA(LPDIRECT3DDEVICE8, LPCSTR, UINT, UINT, UINT, DWORD, D3DFORMAT,
	D3DPOOL, DWORD, DWORD, D3DCOLOR, D3DXIMAGE_INFO*, PALETTEENTRY*, LPDIRECT3DTEXTURE8* ppTexture)
{
	// The engine loads its textures itself (textureloader.cpp).
	*ppTexture = nullptr;
	return E_FAIL;
}

HRESULT WINAPI D3DXLoadSurfaceFromSurface(LPDIRECT3DSURFACE8 pDestSurface, CONST PALETTEENTRY*, CONST RECT* pDestRect,
	LPDIRECT3DSURFACE8 pSrcSurface, CONST PALETTEENTRY*, CONST RECT* pSrcRect, DWORD Filter, D3DCOLOR)
{
	if (pDestSurface == nullptr || pSrcSurface == nullptr)
		return D3DERR_INVALIDCALL;
	D3DSURFACE_DESC destDesc;
	if (FAILED(pDestSurface->GetDesc(&destDesc)))
		return D3DERR_INVALIDCALL;
	std::vector<RGBA> pixels;
	int width = 0, height = 0;
	if (!readSurface(pSrcSurface, pSrcRect, pixels, width, height))
		return D3DERR_INVALIDCALL;
	const RECT full = { 0, 0, (LONG)destDesc.Width, (LONG)destDesc.Height };
	const RECT& dest = pDestRect != nullptr ? *pDestRect : full;
	const int destWidth = dest.right - dest.left;
	const int destHeight = dest.bottom - dest.top;
	const std::vector<RGBA> resized = resize(pixels, width, height, destWidth, destHeight, Filter);
	return writeSurface(pDestSurface, pDestRect, resized, destWidth, destHeight) ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT WINAPI D3DXFilterTexture(LPDIRECT3DBASETEXTURE8 pBaseTexture, CONST PALETTEENTRY*, UINT SrcLevel, DWORD Filter)
{
	if (pBaseTexture == nullptr || pBaseTexture->GetType() != D3DRTYPE_TEXTURE)
		return D3DERR_INVALIDCALL;
	IDirect3DTexture8* texture = static_cast<IDirect3DTexture8*>(pBaseTexture);
	const UINT levels = texture->GetLevelCount();
	if (SrcLevel == D3DX_DEFAULT)
		SrcLevel = 0;
	for (UINT level = SrcLevel + 1; level < levels; ++level)
	{
		IDirect3DSurface8* source = nullptr;
		IDirect3DSurface8* dest = nullptr;
		texture->GetSurfaceLevel(level - 1, &source);
		texture->GetSurfaceLevel(level, &dest);
		const HRESULT hr = D3DXLoadSurfaceFromSurface(dest, nullptr, nullptr, source, nullptr, nullptr,
			Filter == D3DX_DEFAULT ? D3DX_FILTER_BOX : Filter, 0);
		source->Release();
		dest->Release();
		if (FAILED(hr))
			return hr;
	}
	return D3D_OK;
}

HRESULT WINAPI D3DXAssembleShader(LPCVOID, UINT, DWORD, LPD3DXBUFFER* ppConstants,
	LPD3DXBUFFER* ppCompiledShader, LPD3DXBUFFER* ppCompilationErrors)
{
	// The device has no shaders: the engine takes its paths for cards without them.
	if (ppConstants != nullptr)
		*ppConstants = nullptr;
	if (ppCompiledShader != nullptr)
		*ppCompiledShader = nullptr;
	if (ppCompilationErrors != nullptr)
		*ppCompilationErrors = nullptr;
	return E_FAIL;
}

} // extern "C"
