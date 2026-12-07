// A GDI of fonts and bitmaps for the browser port, see win32_compat.h: a font is its name, size and
// weight, which the 2D canvas of the worker draws (web_library.js); a DC holds the font and the bitmap
// selected into it; a bitmap is a DIB section of 24 bits, top-down, in the memory of the engine.
#include "win32_compat.h"

#include <cstdlib>
#include <string>

extern "C" {
// web_library.js: a font of the canvas, its metrics, the width of a character, and a character drawn
// white on black into 24-bit rows.
int web_gdi_font_create(const char* face, int height, int width, int bold);
void web_gdi_font_destroy(int font);
void web_gdi_font_metrics(int font, int* height, int* ascent, int* descent, int* averageWidth, int* maxWidth);
int web_gdi_text_width(int font, int character);
void web_gdi_draw_char(int font, int character, int x, int y, unsigned char* bits, int width, int height, int stride);
}

namespace
{
enum GdiKind { GDI_FONT, GDI_BITMAP, GDI_DC };

struct GdiObject
{
	GdiKind kind;
};

struct GdiFont : GdiObject
{
	int font = 0;
};

struct GdiBitmap : GdiObject
{
	int width = 0;
	int height = 0;
	int stride = 0;
	unsigned char* bits = nullptr;
};

struct GdiDC : GdiObject
{
	GdiFont* font = nullptr;
	GdiBitmap* bitmap = nullptr;
};
} // namespace

HDC GetDC(HWND)
{
	// The screen has no DC of its own; the DCs that the engine makes from it draw into their bitmaps.
	return nullptr;
}

int ReleaseDC(HWND, HDC)
{
	return 1;
}

HDC CreateCompatibleDC(HDC)
{
	GdiDC* dc = new GdiDC;
	dc->kind = GDI_DC;
	return dc;
}

BOOL DeleteDC(HDC dc)
{
	delete static_cast<GdiDC*>(dc);
	return TRUE;
}

HFONT CreateFont(int height, int width, int, int, int weight, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const char* face)
{
	GdiFont* font = new GdiFont;
	font->kind = GDI_FONT;
	// A negative height is the height of the characters, as the engine asks for; a positive one the
	// height of the cell, which the canvas takes as the size too.
	font->font = web_gdi_font_create(face != nullptr ? face : "Arial", height < 0 ? -height : height, width, weight >= FW_BOLD ? 1 : 0);
	return font;
}

HGDIOBJ SelectObject(HDC handle, HGDIOBJ object)
{
	GdiDC* dc = static_cast<GdiDC*>(handle);
	GdiObject* selected = static_cast<GdiObject*>(object);
	if (dc == nullptr || selected == nullptr)
		return nullptr;
	if (selected->kind == GDI_FONT)
	{
		GdiFont* old = dc->font;
		dc->font = static_cast<GdiFont*>(selected);
		return old;
	}
	if (selected->kind == GDI_BITMAP)
	{
		GdiBitmap* old = dc->bitmap;
		dc->bitmap = static_cast<GdiBitmap*>(selected);
		return old;
	}
	return nullptr;
}

BOOL DeleteObject(HGDIOBJ object)
{
	GdiObject* gdi = static_cast<GdiObject*>(object);
	if (gdi == nullptr)
		return FALSE;
	if (gdi->kind == GDI_FONT)
	{
		web_gdi_font_destroy(static_cast<GdiFont*>(gdi)->font);
		delete static_cast<GdiFont*>(gdi);
	}
	else if (gdi->kind == GDI_BITMAP)
	{
		free(static_cast<GdiBitmap*>(gdi)->bits);
		delete static_cast<GdiBitmap*>(gdi);
	}
	return TRUE;
}

BOOL GetTextMetrics(HDC handle, TEXTMETRIC* metrics)
{
	GdiDC* dc = static_cast<GdiDC*>(handle);
	memset(metrics, 0, sizeof(*metrics));
	if (dc == nullptr || dc->font == nullptr)
		return FALSE;
	int height = 0, ascent = 0, descent = 0, average = 0, maximum = 0;
	web_gdi_font_metrics(dc->font->font, &height, &ascent, &descent, &average, &maximum);
	metrics->tmHeight = height;
	metrics->tmAscent = ascent;
	metrics->tmDescent = descent;
	metrics->tmAveCharWidth = average;
	metrics->tmMaxCharWidth = maximum;
	metrics->tmWeight = FW_NORMAL;
	metrics->tmFirstChar = 0x20;
	metrics->tmLastChar = 0xFF;
	metrics->tmDefaultChar = '?';
	metrics->tmBreakChar = ' ';
	return TRUE;
}

HBITMAP CreateDIBSection(HDC, const BITMAPINFO* info, UINT, void** bits, HANDLE, DWORD)
{
	const BITMAPINFOHEADER& header = info->bmiHeader;
	if (header.biBitCount != 24 || header.biWidth <= 0 || header.biHeight == 0)
		return nullptr;
	GdiBitmap* bitmap = new GdiBitmap;
	bitmap->kind = GDI_BITMAP;
	bitmap->width = header.biWidth;
	bitmap->height = header.biHeight < 0 ? -header.biHeight : header.biHeight;
	bitmap->stride = ((bitmap->width * 3) + 3) & ~3;
	bitmap->bits = static_cast<unsigned char*>(calloc(bitmap->stride, bitmap->height));
	if (bits != nullptr)
		*bits = bitmap->bits;
	return bitmap;
}

COLORREF SetBkColor(HDC, COLORREF)
{
	// Black: the only one the engine sets.
	return 0;
}

COLORREF SetTextColor(HDC, COLORREF)
{
	// White: the only one the engine sets.
	return 0;
}

BOOL ExtTextOutW(HDC handle, int x, int y, UINT, const RECT*, const wchar_t* text, UINT count, const INT*)
{
	GdiDC* dc = static_cast<GdiDC*>(handle);
	if (dc == nullptr || dc->font == nullptr || dc->bitmap == nullptr)
		return FALSE;
	// The engine draws one character at a time into a bitmap of its own, which this clears (ETO_OPAQUE).
	GdiBitmap* bitmap = dc->bitmap;
	memset(bitmap->bits, 0, bitmap->stride * bitmap->height);
	for (UINT i = 0; i < count; ++i)
	{
		web_gdi_draw_char(dc->font->font, text[i], x, y, bitmap->bits, bitmap->width, bitmap->height, bitmap->stride);
		x += web_gdi_text_width(dc->font->font, text[i]);
	}
	return TRUE;
}

BOOL GetTextExtentPoint32W(HDC handle, const wchar_t* text, int count, SIZE* size)
{
	GdiDC* dc = static_cast<GdiDC*>(handle);
	size->cx = 0;
	size->cy = 0;
	if (dc == nullptr || dc->font == nullptr)
		return FALSE;
	int height = 0, ascent = 0, descent = 0, average = 0, maximum = 0;
	web_gdi_font_metrics(dc->font->font, &height, &ascent, &descent, &average, &maximum);
	for (int i = 0; i < count; ++i)
		size->cx += web_gdi_text_width(dc->font->font, text[i]);
	size->cy = height;
	return TRUE;
}
