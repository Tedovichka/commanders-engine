// The macOS app: the cursors of the game, as Windows shows them on the desktop and the page in the browser (main.js):
// Win32Mouse loads the animated cursors of Data/Cursors (.ani) and sets one, and web/device/WebCursor.cpp hands each
// file over once and says which one shows. Here each frame of a file becomes a cursor of AppKit, and the one that is
// set shows over the game's view frame by frame at the pace of the file.
#import <AppKit/AppKit.h>

#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#include "MacWindowInternal.h"

namespace
{

struct Step
{
	size_t frame;
	double seconds;
};

struct AnimatedCursor
{
	NSMutableArray<NSCursor*>* frames;
	std::vector<Step> steps;
};

// In the main thread only.
std::map<int, AnimatedCursor> theCursors;
int theCursorId = 0;
size_t theCursorStep = 0;
unsigned theCursorRun = 0;	// what a timer of a cursor that is no longer set finds changed

uint16_t read16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t read32(const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)); }

// The picture of an icon: a DIB of twice its height, the colors bottom up and then the AND mask, whose set bits are the
// transparent pixels. A picture of 32 bits with alpha takes its alpha instead. Rows of RGBA from the top, or nothing.
std::vector<uint8_t> dibPixels(const uint8_t* dib, size_t size, int* outWidth, int* outHeight)
{
	std::vector<uint8_t> pixels;
	if (size < 40)
		return pixels;
	const uint32_t headerSize = read32(dib);
	const int width = (int32_t)read32(dib + 4);
	const int height = (int32_t)read32(dib + 8) / 2;
	const int bits = read16(dib + 14);
	const uint32_t used = read32(dib + 32);
	if (width <= 0 || height <= 0 || width > 256 || height > 256 || (bits != 1 && bits != 4 && bits != 8 && bits != 24 && bits != 32))
		return pixels;
	const size_t paletteSize = bits <= 8 ? (used != 0 ? used : (size_t)1 << bits) : 0;
	const size_t palette = headerSize;
	const size_t colors = palette + paletteSize * 4;
	const size_t colorStride = (((size_t)width * bits + 31) >> 5) << 2;
	const size_t mask = colors + colorStride * height;
	const size_t maskStride = (((size_t)width + 31) >> 5) << 2;
	if (mask > size)
		return pixels;
	const bool hasMask = mask + maskStride * height <= size;
	bool alphaUsed = false;
	if (bits == 32)
	{
		for (size_t i = 0; i < (size_t)width * height; ++i)
			alphaUsed = alphaUsed || dib[colors + i * 4 + 3] != 0;
	}
	pixels.resize((size_t)width * height * 4);
	for (int y = 0; y < height; ++y)
	{
		const size_t row = colors + (size_t)(height - 1 - y) * colorStride;
		const size_t maskRow = mask + (size_t)(height - 1 - y) * maskStride;
		for (int x = 0; x < width; ++x)
		{
			uint8_t b, g, r, a = 255;
			if (bits == 32 || bits == 24)
			{
				const size_t at = row + (size_t)x * (bits >> 3);
				b = dib[at];
				g = dib[at + 1];
				r = dib[at + 2];
				if (alphaUsed)
					a = dib[at + 3];
			}
			else
			{
				const size_t bit = (size_t)x * bits;
				const unsigned index = (dib[row + (bit >> 3)] >> (8 - bits - (bit & 7))) & ((1u << bits) - 1);
				const size_t at = palette + (size_t)index * 4;
				b = dib[at];
				g = dib[at + 1];
				r = dib[at + 2];
			}
			if (!alphaUsed && hasMask && ((dib[maskRow + (x >> 3)] >> (7 - (x & 7))) & 1))
				a = 0;
			uint8_t* out = &pixels[((size_t)y * width + x) * 4];
			out[0] = r;
			out[1] = g;
			out[2] = b;
			out[3] = a;
		}
	}
	*outWidth = width;
	*outHeight = height;
	return pixels;
}

// One frame, a CUR file: its first picture with the hot spot, as a cursor.
NSCursor* cursorFrame(const uint8_t* bytes, size_t size)
{
	if (size < 22)
		return nil;
	const bool isCursor = read16(bytes + 2) == 2;
	const int hotX = isCursor ? read16(bytes + 10) : 0;
	const int hotY = isCursor ? read16(bytes + 12) : 0;
	const uint32_t length = read32(bytes + 14);
	const uint32_t offset = read32(bytes + 18);
	if ((size_t)offset + length > size)
		return nil;
	const uint8_t* image = bytes + offset;
	NSImage* picture = nil;
	if (length >= 8 && image[0] == 0x89 && image[1] == 0x50)
		picture = [[NSImage alloc] initWithData:[NSData dataWithBytes:image length:length]];
	else
	{
		int width = 0, height = 0;
		const std::vector<uint8_t> pixels = dibPixels(image, length, &width, &height);
		if (pixels.empty())
			return nil;
		NSBitmapImageRep* bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr pixelsWide:width pixelsHigh:height
			bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
			bitmapFormat:NSBitmapFormatAlphaNonpremultiplied bytesPerRow:width * 4 bitsPerPixel:32];
		memcpy(bitmap.bitmapData, pixels.data(), pixels.size());
		picture = [[NSImage alloc] initWithSize:NSMakeSize(width, height)];
		[picture addRepresentation:bitmap];
	}
	return picture != nil ? [[NSCursor alloc] initWithImage:picture hotSpot:NSMakePoint(hotX, hotY)] : nil;
}

// A RIFF ACON file: its frames as cursors, and its steps, each a frame and how long it shows.
bool parseAnimatedCursor(const uint8_t* bytes, size_t size, AnimatedCursor& cursor)
{
	if (size < 12 || memcmp(bytes, "RIFF", 4) != 0 || memcmp(bytes + 8, "ACON", 4) != 0)
		return false;
	uint32_t displayRate = 10;
	std::vector<uint32_t> rates, sequence;
	cursor.frames = [NSMutableArray array];
	for (size_t at = 12; at + 8 <= size;)
	{
		const uint32_t length = read32(bytes + at + 4);
		const size_t data = at + 8;
		if (data + length > size)
			break;
		if (memcmp(bytes + at, "anih", 4) == 0 && length >= 32)
			displayRate = read32(bytes + data + 28) != 0 ? read32(bytes + data + 28) : 10;
		else if (memcmp(bytes + at, "rate", 4) == 0 || memcmp(bytes + at, "seq ", 4) == 0)
		{
			std::vector<uint32_t>& into = bytes[at] == 'r' ? rates : sequence;
			for (size_t i = 0; i + 4 <= length; i += 4)
				into.push_back(read32(bytes + data + i));
		}
		else if (memcmp(bytes + at, "LIST", 4) == 0 && length >= 4 && memcmp(bytes + data, "fram", 4) == 0)
		{
			for (size_t sub = data + 4; sub + 8 <= data + length;)
			{
				const uint32_t subLength = read32(bytes + sub + 4);
				if (sub + 8 + subLength > size)
					break;
				if (memcmp(bytes + sub, "icon", 4) == 0)
				{
					if (NSCursor* frame = cursorFrame(bytes + sub + 8, subLength))
						[cursor.frames addObject:frame];
				}
				sub += 8 + subLength + (subLength & 1);
			}
		}
		at = data + length + (length & 1);
	}
	if (cursor.frames.count == 0)
		return false;
	const size_t count = !sequence.empty() ? sequence.size() : cursor.frames.count;
	for (size_t i = 0; i < count; ++i)
	{
		const size_t frame = !sequence.empty() ? sequence[i] : i;
		// The rates are in jiffies, sixtieths of a second.
		const uint32_t rate = i < rates.size() && rates[i] != 0 ? rates[i] : displayRate;
		cursor.steps.push_back({ frame < cursor.frames.count ? frame : 0, rate / 60.0 });
	}
	return true;
}

// The step of the cursor that is set, and the next one after its time.
void showStep(unsigned run)
{
	if (run != theCursorRun)
		return;
	const auto found = theCursors.find(theCursorId);
	if (found == theCursors.end())
	{
		MacWindow_useCursor(nil);
		return;
	}
	const AnimatedCursor& cursor = found->second;
	const Step& step = cursor.steps[theCursorStep % cursor.steps.size()];
	MacWindow_useCursor(cursor.frames[step.frame]);
	if (cursor.steps.size() > 1)
	{
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(step.seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
			if (run != theCursorRun)
				return;
			theCursorStep = (theCursorStep + 1) % theCursors[theCursorId].steps.size();
			showStep(run);
		});
	}
}

void useCursor(int id)
{
	theCursorId = id;
	theCursorStep = 0;
	showStep(++theCursorRun);
}

} // namespace

extern "C" {

// web/device/WebCursor.cpp: the bytes of a cursor file of the game, once, under the number it is set by.
void web_cursor_file(int id, const uint8_t* bytes, int size)
{
	if (!MacWindow_exists() || bytes == nullptr || size <= 0)
		return;
	NSData* data = [NSData dataWithBytes:bytes length:(NSUInteger)size];
	dispatch_async(dispatch_get_main_queue(), ^{
		AnimatedCursor cursor;
		if (!parseAnimatedCursor((const uint8_t*)data.bytes, data.length, cursor))
			return;
		theCursors[id] = cursor;
		if (id == theCursorId)
			useCursor(id);
	});
}

// The cursor of that number shows from now on; none for a number without a file.
void web_cursor_use(int id)
{
	if (!MacWindow_exists())
		return;
	dispatch_async(dispatch_get_main_queue(), ^{ useCursor(id); });
}

} // extern "C"
