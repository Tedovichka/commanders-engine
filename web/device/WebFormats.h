// The pixel formats of Direct3D 8 that the game uses, for the CPU of the browser port: their sizes, and
// their pixels to and from RGBA of eight bits each, for D3DX (WebD3DX.cpp) and for the textures of the
// device on WebGL2 (WebD3D8.cpp). DXT blocks decode; nothing encodes them.
#pragma once

#include <d3d8.h>

#include <cstdint>

namespace WebFormats
{

struct RGBA
{
	uint8_t r, g, b, a;
};

// Bytes of a pixel, 0 for the block formats.
int bytesPerPixel(D3DFORMAT format);

bool isCompressed(D3DFORMAT format);

// Bytes of a block of 4x4 pixels of a DXT format.
int bytesPerBlock(D3DFORMAT format);

// The bytes of one row of a level: of pixels, or of blocks of four rows for DXT.
int pitch(D3DFORMAT format, int width);

// The rows of the pitch above in a level: height, or height/4 rounded up for DXT.
int rows(D3DFORMAT format, int height);

// The bytes of a level of width x height.
int levelSize(D3DFORMAT format, int width, int height);

// Whether decodePixel and encodePixel know the format.
bool isConvertible(D3DFORMAT format);

RGBA decodePixel(D3DFORMAT format, const uint8_t* pixel);
void encodePixel(D3DFORMAT format, uint8_t* pixel, const RGBA& color);

// The 16 pixels of a DXT1/2/3/4/5 block, in rows.
void decodeBlock(D3DFORMAT format, const uint8_t* block, RGBA* pixels);

// A whole level into RGBA rows of width pixels.
void decodeLevel(D3DFORMAT format, const uint8_t* data, int pitch, int width, int height, RGBA* out);

} // namespace WebFormats
