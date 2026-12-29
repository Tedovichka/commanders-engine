// The macOS app: the fonts of the game's GDI (web/compat/gdi_web.cpp) drawn by CoreText, as the page draws them with a
// 2D canvas (web_library.js) and the Android app with android.graphics: the game's face when the Mac has it (Arial,
// Times New Roman and Courier New come with macOS), else Arial; the size as the height of its em, narrower or wider
// to the average width GDI was asked for; the glyphs drawn one at a time, their coverage into the engine's bitmap.
// CoreText finds a font of the system for a character that the face has no glyph for, in any script.
// Called from the engine's thread only.
#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace
{

struct Font
{
	CTFontRef font = nullptr;
	CGFloat scaleX = 1.0;
	int ascent = 0;
	int descent = 0;
	int average = 1;
	int widest = 1;
};

std::vector<Font> theFonts;

// The line of one character (a code unit of UTF-16, as the game's strings have them) in the font.
CTLineRef lineOf(const Font& font, int character)
{
	const UniChar unit = (UniChar)character;
	CFStringRef string = CFStringCreateWithCharacters(kCFAllocatorDefault, &unit, 1);
	const void* keys[] = { kCTFontAttributeName, kCTForegroundColorFromContextAttributeName };
	const void* values[] = { font.font, kCFBooleanTrue };
	CFDictionaryRef attributes = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
		&kCFTypeDictionaryValueCallBacks);
	CFAttributedStringRef text = CFAttributedStringCreate(kCFAllocatorDefault, string, attributes);
	CTLineRef line = CTLineCreateWithAttributedString(text);
	CFRelease(text);
	CFRelease(attributes);
	CFRelease(string);
	return line;
}

CGFloat widthOf(const Font& font, int character)
{
	CTLineRef line = lineOf(font, character);
	const CGFloat width = (CGFloat)CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);
	CFRelease(line);
	return width;
}

// The font of the name when the system has that family, else null: CoreText gives another font for a name it has not.
CTFontRef fontNamed(CFStringRef name, CGFloat size)
{
	CTFontRef font = CTFontCreateWithName(name, size, nullptr);
	if (font == nullptr)
		return nullptr;
	CFStringRef family = CTFontCopyFamilyName(font);
	CFStringRef full = CTFontCopyFullName(font);
	const bool same = (family != nullptr && CFStringCompare(family, name, kCFCompareCaseInsensitive) == kCFCompareEqualTo)
		|| (full != nullptr && CFStringCompare(full, name, kCFCompareCaseInsensitive) == kCFCompareEqualTo);
	if (family != nullptr)
		CFRelease(family);
	if (full != nullptr)
		CFRelease(full);
	if (!same)
	{
		CFRelease(font);
		return nullptr;
	}
	return font;
}

} // namespace

extern "C" {

int web_gdi_font_create(const char* face, int height, int width, int bold)
{
	const CGFloat size = height > 0 ? height : 1;
	CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, face != nullptr && face[0] != 0 ? face : "Arial", kCFStringEncodingUTF8);
	CTFontRef base = name != nullptr ? fontNamed(name, size) : nullptr;
	if (name != nullptr)
		CFRelease(name);
	if (base == nullptr)
		base = fontNamed(CFSTR("Arial"), size);
	if (base == nullptr)
		base = CTFontCreateWithName(CFSTR("Helvetica"), size, nullptr);
	if (base == nullptr)
		return -1;
	Font font;
	font.font = base;
	if (bold)
	{
		if (CTFontRef heavy = CTFontCreateCopyWithSymbolicTraits(base, size, nullptr, kCTFontBoldTrait, kCTFontBoldTrait))
		{
			CFRelease(base);
			font.font = heavy;
		}
	}
	const CGFloat x = widthOf(font, 'x');
	// GDI makes a font of a given average width narrower or wider: the width of x, as tmAveCharWidth.
	font.scaleX = width > 0 && x > 0 ? width / x : 1.0;
	font.ascent = (int)std::ceil(CTFontGetAscent(font.font));
	font.descent = (int)std::ceil(CTFontGetDescent(font.font));
	font.average = std::max(1, (int)std::lround(x * font.scaleX));
	CGFloat widest = 0;
	for (const char* c = "WM@%&mw"; *c != 0; ++c)
		widest = std::max(widest, widthOf(font, *c));
	font.widest = (int)std::ceil(widest * font.scaleX) + 1;
	theFonts.push_back(font);
	return (int)theFonts.size() - 1;
}

void web_gdi_font_destroy(int)
{
}

void web_gdi_font_metrics(int font, int* height, int* ascent, int* descent, int* averageWidth, int* maxWidth)
{
	*height = *ascent = *descent = *averageWidth = *maxWidth = 0;
	if (font < 0 || font >= (int)theFonts.size())
		return;
	const Font& f = theFonts[font];
	*height = f.ascent + f.descent;
	*ascent = f.ascent;
	*descent = f.descent;
	*averageWidth = f.average;
	*maxWidth = f.widest;
}

int web_gdi_text_width(int font, int character)
{
	if (font < 0 || font >= (int)theFonts.size())
		return 0;
	const Font& f = theFonts[font];
	return (int)std::lround(widthOf(f, character) * f.scaleX);
}

/// The character at x, y (the top of its cell) on a bitmap cleared to black, as 24-bit grey rows of the stride.
void web_gdi_draw_char(int font, int character, int x, int y, unsigned char* bits, int width, int height, int stride)
{
	for (int row = 0; row < height; ++row)
		memset(bits + row * stride, 0, (size_t)width * 3);
	if (font < 0 || font >= (int)theFonts.size() || width <= 0 || height <= 0)
		return;
	const Font& f = theFonts[font];
	static std::vector<uint8_t> coverage;
	coverage.assign((size_t)width * height, 0);
	static CGColorSpaceRef grey = CGColorSpaceCreateDeviceGray();
	CGContextRef context = CGBitmapContextCreate(coverage.data(), (size_t)width, (size_t)height, 8, (size_t)width, grey, kCGImageAlphaNone);
	if (context == nullptr)
		return;
	CGContextSetGrayFillColor(context, 1.0, 1.0);
	CGContextSetShouldAntialias(context, true);
	CGContextSetShouldSmoothFonts(context, false);
	// The rows of the context go up from its bottom: the baseline is the font's ascent under the top of the cell.
	CGContextTranslateCTM(context, x, height - (y + f.ascent));
	CGContextScaleCTM(context, f.scaleX, 1.0);
	CGContextSetTextPosition(context, 0, 0);
	CTLineRef line = lineOf(f, character);
	CTLineDraw(line, context);
	CFRelease(line);
	CGContextRelease(context);
	for (int row = 0; row < height; ++row)
	{
		unsigned char* out = bits + row * stride;
		const uint8_t* in = coverage.data() + (size_t)row * width;
		for (int col = 0; col < width; ++col)
		{
			*out++ = in[col];
			*out++ = in[col];
			*out++ = in[col];
		}
	}
}

} // extern "C"
