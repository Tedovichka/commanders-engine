// The cursors of the game in the browser, as Windows shows them on the desktop: Win32Mouse loads the
// animated cursors of Data/Cursors (.ani) with LoadCursorFromFile and shows one with SetCursor. Here the
// page gets the bytes of each file once and shows the cursor that is set as the cursor of the canvas,
// frame by frame at the pace of the file (main.js).
#include "PreRTS.h"

#include <vector>

#include "Common/LocalFileSystem.h"
#include "Common/file.h"

extern "C" {
// web_library.js
void web_cursor_file(int id, const uint8_t* bytes, int size);
void web_cursor_use(int id);
}

namespace
{
int theCursorCount = 0;
HCURSOR theCursor = nullptr;
} // namespace

HCURSOR LoadCursorFromFile(const char* path)
{
	// The local file system finds the file whatever the case of its name, as Windows does.
	File* file = TheLocalFileSystem != nullptr ? TheLocalFileSystem->openFile(path, File::READ | File::BINARY) : nullptr;
	if (file == nullptr)
		return nullptr;
	const Int size = file->size();
	std::vector<uint8_t> bytes(size > 0 ? static_cast<size_t>(size) : 0);
	const Int read = size > 0 ? file->read(bytes.data(), size) : 0;
	file->close();
	if (size < 12 || read != size)
		return nullptr;
	const int id = ++theCursorCount;
	web_cursor_file(id, bytes.data(), size);
	return reinterpret_cast<HCURSOR>(static_cast<intptr_t>(id));
}

HCURSOR SetCursor(HCURSOR cursor)
{
	// The mouse sets its cursor in every frame: the page hears of the changes only.
	const HCURSOR previous = theCursor;
	if (cursor != theCursor)
	{
		theCursor = cursor;
		web_cursor_use(static_cast<int>(reinterpret_cast<intptr_t>(cursor)));
	}
	return previous;
}
