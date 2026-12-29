// The macOS app: what the files of Objective-C++ of macos/platform share of the window (MacWindow.mm).
#pragma once

#import <AppKit/AppKit.h>

/// In the main thread: the cursor over the game's view from now on; nil for none.
void MacWindow_useCursor(NSCursor* cursor);
/// From any thread: whether the app has a window (not in a headless run).
bool MacWindow_exists();
