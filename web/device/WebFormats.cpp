// The pixel formats of Direct3D 8 on the CPU, see WebFormats.h.
#include "WebFormats.h"

#include <cstring>
#include <vector>

namespace WebFormats
{

int bytesPerPixel(D3DFORMAT format)
{
	switch (format)
	{
	case D3DFMT_A8R8G8B8:
	case D3DFMT_X8R8G8B8:
	case D3DFMT_A2B10G10R10:
	case D3DFMT_G16R16:
	case D3DFMT_X8L8V8U8:
	case D3DFMT_Q8W8V8U8:
	case D3DFMT_V16U16:
	case D3DFMT_W11V11U10:
	case D3DFMT_A2W10V10U10:
	case D3DFMT_D32:
	case D3DFMT_D24S8:
	case D3DFMT_D24X8:
	case D3DFMT_D24X4S4:
		return 4;
	case D3DFMT_R8G8B8:
		return 3;
	case D3DFMT_R5G6B5:
	case D3DFMT_X1R5G5B5:
	case D3DFMT_A1R5G5B5:
	case D3DFMT_A4R4G4B4:
	case D3DFMT_X4R4G4B4:
	case D3DFMT_A8R3G3B2:
	case D3DFMT_A8L8:
	case D3DFMT_A8P8:
	case D3DFMT_V8U8:
	case D3DFMT_L6V5U5:
	case D3DFMT_D16:
	case D3DFMT_D16_LOCKABLE:
	case D3DFMT_D15S1:
	case D3DFMT_INDEX16:
		return 2;
	case D3DFMT_R3G3B2:
	case D3DFMT_A8:
	case D3DFMT_P8:
	case D3DFMT_L8:
	case D3DFMT_A4L4:
		return 1;
	default:
		return 0;
	}
}

bool isCompressed(D3DFORMAT format)
{
	return format == D3DFMT_DXT1 || format == D3DFMT_DXT2 || format == D3DFMT_DXT3 || format == D3DFMT_DXT4 || format == D3DFMT_DXT5;
}

int bytesPerBlock(D3DFORMAT format)
{
	return format == D3DFMT_DXT1 ? 8 : 16;
}

int pitch(D3DFORMAT format, int width)
{
	if (isCompressed(format))
		return ((width + 3) / 4) * bytesPerBlock(format);
	return width * bytesPerPixel(format);
}

int rows(D3DFORMAT format, int height)
{
	return isCompressed(format) ? (height + 3) / 4 : height;
}

int levelSize(D3DFORMAT format, int width, int height)
{
	return pitch(format, width) * rows(format, height);
}

bool isConvertible(D3DFORMAT format)
{
	switch (format)
	{
	case D3DFMT_A8R8G8B8:
	case D3DFMT_X8R8G8B8:
	case D3DFMT_R8G8B8:
	case D3DFMT_R5G6B5:
	case D3DFMT_X1R5G5B5:
	case D3DFMT_A1R5G5B5:
	case D3DFMT_A4R4G4B4:
	case D3DFMT_X4R4G4B4:
	case D3DFMT_R3G3B2:
	case D3DFMT_A8R3G3B2:
	case D3DFMT_A8:
	case D3DFMT_L8:
	case D3DFMT_A8L8:
	case D3DFMT_A4L4:
		return true;
	default:
		return false;
	}
}

namespace
{
inline uint8_t expand(unsigned value, int bits)
{
	switch (bits)
	{
	case 1: return value ? 255 : 0;
	case 2: return (uint8_t)(value * 85);
	case 3: return (uint8_t)((value << 5) | (value << 2) | (value >> 1));
	case 4: return (uint8_t)((value << 4) | value);
	case 5: return (uint8_t)((value << 3) | (value >> 2));
	case 6: return (uint8_t)((value << 2) | (value >> 4));
	default: return (uint8_t)value;
	}
}

inline unsigned reduce(uint8_t value, int bits)
{
	return (unsigned)value >> (8 - bits);
}

inline uint16_t read16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline void write16(uint8_t* p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
} // namespace

RGBA decodePixel(D3DFORMAT format, const uint8_t* p)
{
	RGBA c = { 0, 0, 0, 255 };
	switch (format)
	{
	case D3DFMT_A8R8G8B8: c = { p[2], p[1], p[0], p[3] }; break;
	case D3DFMT_X8R8G8B8: c = { p[2], p[1], p[0], 255 }; break;
	case D3DFMT_R8G8B8: c = { p[2], p[1], p[0], 255 }; break;
	case D3DFMT_R5G6B5:
	{
		const unsigned v = read16(p);
		c = { expand((v >> 11) & 31, 5), expand((v >> 5) & 63, 6), expand(v & 31, 5), 255 };
		break;
	}
	case D3DFMT_X1R5G5B5:
	case D3DFMT_A1R5G5B5:
	{
		const unsigned v = read16(p);
		c = { expand((v >> 10) & 31, 5), expand((v >> 5) & 31, 5), expand(v & 31, 5),
			(uint8_t)(format == D3DFMT_A1R5G5B5 ? expand(v >> 15, 1) : 255) };
		break;
	}
	case D3DFMT_A4R4G4B4:
	case D3DFMT_X4R4G4B4:
	{
		const unsigned v = read16(p);
		c = { expand((v >> 8) & 15, 4), expand((v >> 4) & 15, 4), expand(v & 15, 4),
			(uint8_t)(format == D3DFMT_A4R4G4B4 ? expand(v >> 12, 4) : 255) };
		break;
	}
	case D3DFMT_R3G3B2: c = { expand(p[0] >> 5, 3), expand((p[0] >> 2) & 7, 3), expand(p[0] & 3, 2), 255 }; break;
	case D3DFMT_A8R3G3B2: c = { expand(p[0] >> 5, 3), expand((p[0] >> 2) & 7, 3), expand(p[0] & 3, 2), p[1] }; break;
	// A texture of alpha only has black for its color, as Direct3D samples it.
	case D3DFMT_A8: c = { 0, 0, 0, p[0] }; break;
	case D3DFMT_L8: c = { p[0], p[0], p[0], 255 }; break;
	case D3DFMT_A8L8: c = { p[0], p[0], p[0], p[1] }; break;
	case D3DFMT_A4L4: c = { expand(p[0] & 15, 4), expand(p[0] & 15, 4), expand(p[0] & 15, 4), expand(p[0] >> 4, 4) }; break;
	default: break;
	}
	return c;
}

void encodePixel(D3DFORMAT format, uint8_t* p, const RGBA& c)
{
	switch (format)
	{
	case D3DFMT_A8R8G8B8: p[0] = c.b; p[1] = c.g; p[2] = c.r; p[3] = c.a; break;
	case D3DFMT_X8R8G8B8: p[0] = c.b; p[1] = c.g; p[2] = c.r; p[3] = 255; break;
	case D3DFMT_R8G8B8: p[0] = c.b; p[1] = c.g; p[2] = c.r; break;
	case D3DFMT_R5G6B5: write16(p, (reduce(c.r, 5) << 11) | (reduce(c.g, 6) << 5) | reduce(c.b, 5)); break;
	case D3DFMT_X1R5G5B5: write16(p, 0x8000 | (reduce(c.r, 5) << 10) | (reduce(c.g, 5) << 5) | reduce(c.b, 5)); break;
	case D3DFMT_A1R5G5B5: write16(p, (reduce(c.a, 1) << 15) | (reduce(c.r, 5) << 10) | (reduce(c.g, 5) << 5) | reduce(c.b, 5)); break;
	case D3DFMT_A4R4G4B4: write16(p, (reduce(c.a, 4) << 12) | (reduce(c.r, 4) << 8) | (reduce(c.g, 4) << 4) | reduce(c.b, 4)); break;
	case D3DFMT_X4R4G4B4: write16(p, 0xF000 | (reduce(c.r, 4) << 8) | (reduce(c.g, 4) << 4) | reduce(c.b, 4)); break;
	case D3DFMT_R3G3B2: p[0] = (uint8_t)((reduce(c.r, 3) << 5) | (reduce(c.g, 3) << 2) | reduce(c.b, 2)); break;
	case D3DFMT_A8R3G3B2: p[0] = (uint8_t)((reduce(c.r, 3) << 5) | (reduce(c.g, 3) << 2) | reduce(c.b, 2)); p[1] = c.a; break;
	case D3DFMT_A8: p[0] = c.a; break;
	case D3DFMT_L8: p[0] = (uint8_t)((c.r * 77 + c.g * 150 + c.b * 29) >> 8); break;
	case D3DFMT_A8L8: p[0] = (uint8_t)((c.r * 77 + c.g * 150 + c.b * 29) >> 8); p[1] = c.a; break;
	case D3DFMT_A4L4: p[0] = (uint8_t)((reduce(c.a, 4) << 4) | reduce((uint8_t)((c.r * 77 + c.g * 150 + c.b * 29) >> 8), 4)); break;
	default: break;
	}
}

namespace
{
void decodeColors(const uint8_t* block, RGBA* palette, bool dxt1)
{
	const unsigned c0 = read16(block);
	const unsigned c1 = read16(block + 2);
	palette[0] = { expand((c0 >> 11) & 31, 5), expand((c0 >> 5) & 63, 6), expand(c0 & 31, 5), 255 };
	palette[1] = { expand((c1 >> 11) & 31, 5), expand((c1 >> 5) & 63, 6), expand(c1 & 31, 5), 255 };
	if (!dxt1 || c0 > c1)
	{
		palette[2] = { (uint8_t)((2 * palette[0].r + palette[1].r) / 3), (uint8_t)((2 * palette[0].g + palette[1].g) / 3),
			(uint8_t)((2 * palette[0].b + palette[1].b) / 3), 255 };
		palette[3] = { (uint8_t)((palette[0].r + 2 * palette[1].r) / 3), (uint8_t)((palette[0].g + 2 * palette[1].g) / 3),
			(uint8_t)((palette[0].b + 2 * palette[1].b) / 3), 255 };
	}
	else
	{
		palette[2] = { (uint8_t)((palette[0].r + palette[1].r) / 2), (uint8_t)((palette[0].g + palette[1].g) / 2),
			(uint8_t)((palette[0].b + palette[1].b) / 2), 255 };
		palette[3] = { 0, 0, 0, 0 };
	}
}
} // namespace

void decodeBlock(D3DFORMAT format, const uint8_t* block, RGBA* pixels)
{
	const bool dxt1 = format == D3DFMT_DXT1;
	const uint8_t* colorBlock = dxt1 ? block : block + 8;
	RGBA palette[4];
	decodeColors(colorBlock, palette, dxt1);
	const uint32_t indices = (uint32_t)colorBlock[4] | ((uint32_t)colorBlock[5] << 8) | ((uint32_t)colorBlock[6] << 16) | ((uint32_t)colorBlock[7] << 24);
	for (int i = 0; i < 16; ++i)
		pixels[i] = palette[(indices >> (2 * i)) & 3];

	if (format == D3DFMT_DXT2 || format == D3DFMT_DXT3)
	{
		for (int i = 0; i < 16; ++i)
		{
			const unsigned a = (block[i / 2] >> ((i & 1) * 4)) & 15;
			pixels[i].a = expand(a, 4);
		}
	}
	else if (format == D3DFMT_DXT4 || format == D3DFMT_DXT5)
	{
		uint8_t alphas[8];
		alphas[0] = block[0];
		alphas[1] = block[1];
		if (alphas[0] > alphas[1])
		{
			for (int i = 1; i < 7; ++i)
				alphas[i + 1] = (uint8_t)(((7 - i) * alphas[0] + i * alphas[1]) / 7);
		}
		else
		{
			for (int i = 1; i < 5; ++i)
				alphas[i + 1] = (uint8_t)(((5 - i) * alphas[0] + i * alphas[1]) / 5);
			alphas[6] = 0;
			alphas[7] = 255;
		}
		uint64_t bits = 0;
		for (int i = 0; i < 6; ++i)
			bits |= (uint64_t)block[2 + i] << (8 * i);
		for (int i = 0; i < 16; ++i)
			pixels[i].a = alphas[(bits >> (3 * i)) & 7];
	}
}

namespace
{
// The 16-bit formats through a table of all their 65536 values, made the first time it is needed: the
// shroud of the map (A4R4G4B4 or R5G6B5) is decoded again whenever it changes, on WebGPU, which has no
// such formats.
const RGBA* table16(D3DFORMAT format)
{
	static const D3DFORMAT FORMATS[] = { D3DFMT_R5G6B5, D3DFMT_X1R5G5B5, D3DFMT_A1R5G5B5, D3DFMT_A4R4G4B4, D3DFMT_X4R4G4B4 };
	static std::vector<RGBA> tables[sizeof(FORMATS) / sizeof(FORMATS[0])];
	for (size_t i = 0; i < sizeof(FORMATS) / sizeof(FORMATS[0]); ++i)
	{
		if (FORMATS[i] != format)
			continue;
		if (tables[i].empty())
		{
			tables[i].resize(65536);
			for (unsigned v = 0; v < 65536; ++v)
			{
				const uint8_t bytes[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
				tables[i][v] = decodePixel(format, bytes);
			}
		}
		return tables[i].data();
	}
	return nullptr;
}
} // namespace

void decodeLevel(D3DFORMAT format, const uint8_t* data, int levelPitch, int width, int height, RGBA* out)
{
	if (const RGBA* table = table16(format))
	{
		for (int y = 0; y < height; ++y)
		{
			const uint8_t* row = data + y * levelPitch;
			RGBA* to = out + y * width;
			for (int x = 0; x < width; ++x)
				to[x] = table[row[x * 2] | (row[x * 2 + 1] << 8)];
		}
		return;
	}
	if (isCompressed(format))
	{
		const int blockBytes = bytesPerBlock(format);
		RGBA pixels[16];
		for (int by = 0; by < (height + 3) / 4; ++by)
		{
			for (int bx = 0; bx < (width + 3) / 4; ++bx)
			{
				decodeBlock(format, data + by * levelPitch + bx * blockBytes, pixels);
				for (int y = 0; y < 4; ++y)
				{
					const int py = by * 4 + y;
					if (py >= height)
						break;
					for (int x = 0; x < 4; ++x)
					{
						const int px = bx * 4 + x;
						if (px < width)
							out[py * width + px] = pixels[y * 4 + x];
					}
				}
			}
		}
		return;
	}
	const int size = bytesPerPixel(format);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x)
			out[y * width + x] = decodePixel(format, data + y * levelPitch + x * size);
}

} // namespace WebFormats
