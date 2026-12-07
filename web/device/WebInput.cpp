// The input of the browser port. The page listens on its canvas and the worker hands each event to the
// engine between its frames (engine-worker.js): the mouse as the messages that the window procedure of
// Windows gives Win32Mouse (W3DMouse draws the cursor), the keys as the scan codes of DirectInput, which
// the page maps from KeyboardEvent.code.
#include "PreRTS.h"

#include <emscripten.h>

#include "Common/GlobalData.h"
#include "Common/OptionPreferences.h"
#include "GameClient/Gamepad.h"
#include "GameClient/InGameUI.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Keyboard.h"
#include "GameClient/View.h"
#include "Win32Device/GameClient/Win32Mouse.h"

extern Win32Mouse* TheWin32Mouse;

extern "C" {
// web_library.js: the cursor of the pad, which the page draws over the canvas (main.js).
void web_pad_cursor(int on, int x, int y);
}

namespace
{
struct KeyEvent
{
	UnsignedByte key;
	Bool down;
};

// The keys since the last frame, which the keyboard takes in its update.
const Int KEY_QUEUE_SIZE = 256;
KeyEvent theKeys[KEY_QUEUE_SIZE];
Int theFirstKey = 0;
Int theKeyCount = 0;
Bool theCapsLock = FALSE;
// The keys that went down and not up yet, which come up when the page loses the focus.
Bool theKeyHeld[256];

// The keys that hold others. Keyboard::updateKeys gives every key of a frame the modifiers as they are at the end of the
// frame, so a frame takes either these or the other keys, never both: Ctrl down, 1, and Ctrl up in one frame, as the
// team key of the fingers sends them, would be a 1 without Ctrl, which chooses the team instead of making it.
Bool isModifierKey(UnsignedByte key)
{
	return key == KEY_CAPS || key == KEY_LCTRL || key == KEY_RCTRL || key == KEY_LSHIFT || key == KEY_RSHIFT
		|| key == KEY_LALT || key == KEY_RALT;
}

// What the keys given to the keyboard in this frame so far are.
enum KeyBatch
{
	BATCH_EMPTY,
	BATCH_MODIFIERS,
	BATCH_KEYS,
};
KeyBatch theBatch = BATCH_EMPTY;

Int theCursorX = 0;
Int theCursorY = 0;

class WebKeyboard : public Keyboard
{
public:
	virtual Bool getCapsState() override { return theCapsLock; }

protected:
	// The next key of this frame, or none: none once the queue is empty, and none before a key of the other kind than
	// those given in this frame (isModifierKey), which waits for the next frame.
	virtual void getKey(KeyboardIO* key) override
	{
		key->key = KEY_NONE;
		if (theKeyCount == 0)
		{
			theBatch = BATCH_EMPTY;
			return;
		}
		const KeyEvent& event = theKeys[theFirstKey];
		const KeyBatch kind = isModifierKey(event.key) ? BATCH_MODIFIERS : BATCH_KEYS;
		if (theBatch != BATCH_EMPTY && theBatch != kind)
		{
			theBatch = BATCH_EMPTY;
			return;
		}
		theBatch = kind;
		theFirstKey = (theFirstKey + 1) % KEY_QUEUE_SIZE;
		--theKeyCount;
		key->key = event.key;
		key->state = event.down ? KEY_STATE_DOWN : KEY_STATE_UP;
		key->status = KeyboardIO::STATUS_UNUSED;
	}
};
} // namespace

Keyboard* CreateWebKeyboard()
{
	return NEW WebKeyboard;
}

void web_input_cursor_position(int* x, int* y)
{
	*x = theCursorX;
	*y = theCursorY;
}

namespace
{
// The page shows the cursor of the pad where the pad put it, and the canvas its own again when the mouse takes it back.
void showPadCursor(Bool pad, Int x, Int y)
{
	web_pad_cursor(pad ? 1 : 0, x, y);
}
} // namespace

extern "C" {

// A message of the mouse (WM_MOUSEMOVE, WM_LBUTTONDOWN, ...) at x, y of the screen of the game, with the
// buttons that are down (MK_*) and the turn of the wheel for WM_MOUSEWHEEL.
EMSCRIPTEN_KEEPALIVE void web_input_mouse(int message, int x, int y, int buttons, int wheel)
{
	theCursorX = x;
	theCursorY = y;
	if (TheWin32Mouse == nullptr)
		return;
	// The pad has the cursor: a mouse at rest that moves a pixel stays out of it, a mouse that moves or clicks takes it back.
	if (!Gamepad::onMouse(x, y, message != WM_MOUSEMOVE))
		return;
	// As the window procedure of WinMain.cpp: the cursor came over the window, and the game may scroll at
	// its edges.
	if (!TheWin32Mouse->isCursorInside())
		TheWin32Mouse->onCursorMovedInside();
	const WPARAM wParam = message == WM_MOUSEWHEEL ? MAKEWPARAM(buttons, wheel) : (WPARAM)buttons;
	TheWin32Mouse->addWin32Event(message, wParam, MAKELPARAM(x, y), (DWORD)emscripten_get_now());
}

// The pointer left the canvas, the tab lost the focus, or the lobby covered the match: the cursor is
// outside the window. A page cannot hold the cursor in it, so the game does not scroll at the edge where
// the cursor was last.
EMSCRIPTEN_KEEPALIVE void web_input_mouse_outside()
{
	// The cursor of the pad stays inside, wherever the pointer of the page went.
	if (Gamepad::ownsCursor())
		return;
	if (TheWin32Mouse != nullptr && TheWin32Mouse->isCursorInside())
		TheWin32Mouse->onCursorMovedOutside();
}

// A key of DirectInput that went down or up, and whether caps lock is on.
EMSCRIPTEN_KEEPALIVE void web_input_key(int scanCode, int down, int capsLock)
{
	theCapsLock = capsLock != 0;
	if (scanCode <= 0 || scanCode > 0xFE || theKeyCount == KEY_QUEUE_SIZE)
		return;
	KeyEvent& event = theKeys[(theFirstKey + theKeyCount) % KEY_QUEUE_SIZE];
	event.key = (UnsignedByte)scanCode;
	event.down = down != 0;
	++theKeyCount;
	theKeyHeld[scanCode] = down != 0;
}

// The page lost the focus, as to the chat of the lobby over the game, and the keys that are down come up,
// as when Windows takes the keyboard away: their own ups go to what has the focus then.
EMSCRIPTEN_KEEPALIVE void web_input_release_keys()
{
	for (int scanCode = 1; scanCode <= 0xFE; ++scanCode)
	{
		if (theKeyHeld[scanCode])
			web_input_key(scanCode, 0, theCapsLock ? 1 : 0);
	}
}

// Two fingers moved from fromX, fromY to toX, toY of the screen of the game: the camera moves by as much ground,
// so that the ground under the fingers stays under them, as long as both points are on the ground. Not while the
// game takes no input, or the camera is the script's.
EMSCRIPTEN_KEEPALIVE void web_input_camera_pan(int fromX, int fromY, int toX, int toY)
{
	if (TheTacticalView == nullptr || (TheInGameUI != nullptr && !TheInGameUI->getInputEnabled()))
		return;
	const ICoord2D from = { fromX, fromY };
	const ICoord2D to = { toX, toY };
	Coord3D fromGround;
	Coord3D toGround;
	if (!TheTacticalView->screenToTerrain(&from, &fromGround) || !TheTacticalView->screenToTerrain(&to, &toGround))
		return;
	Coord3D center = TheTacticalView->getPosition();
	center.x += fromGround.x - toGround.x;
	center.y += fromGround.y - toGround.y;
	// A point on the ground: lookAt looks for the ground under a point above it.
	center.z = 0.0f;
	TheTacticalView->userLookAt(&center);
}

// The pinch of two fingers: factor above 1 takes the camera nearer (fingers apart), below 1 farther, within the
// heights that the wheel of the mouse keeps to.
EMSCRIPTEN_KEEPALIVE void web_input_camera_zoom(float factor)
{
	if (TheTacticalView == nullptr || !(factor > 0.0f) || (TheInGameUI != nullptr && !TheInGameUI->getInputEnabled()))
		return;
	const Real height = TheTacticalView->getHeightAboveGround();
	TheTacticalView->userZoom(height / factor - height);
}

// The fingers give the left button only (a tap is its click), so while they play the orders are the left button's, as
// in the game's own mode: in the alternate one the left button on the ground drops the choice and orders nothing. The
// page says it at every touch, since options given again set the player's mode again; the mouse (on 0) brings back
// the mode of the player's options.
EMSCRIPTEN_KEEPALIVE void web_input_touch_mode(int on)
{
	if (TheWritableGlobalData == nullptr)
		return;
	if (on)
	{
		TheWritableGlobalData->m_useAlternateMouse = FALSE;
	}
	else
	{
		OptionPreferences prefs;
		TheWritableGlobalData->m_useAlternateMouse = prefs.getAlternateMouseModeEnabled();
	}
}

// The pad of the page (main.js), whenever it changes: its buttons in the standard layout of the Gamepad API (a bit for each,
// GamepadState::Button), its sticks from -1 to 1, and whether the page keeps it, while the lobby covers the match or the
// page is hidden. The engine updates the pad with it every frame (GameClient/Gamepad.h).
EMSCRIPTEN_KEEPALIVE void web_input_gamepad(int buttons, float leftX, float leftY, float rightX, float rightY, int connected, int blocked)
{
	Gamepad::showCursor = showPadCursor;
	GamepadState state;
	state.buttons = (UnsignedInt)buttons;
	state.axes[GamepadState::AXIS_LEFT_X] = leftX;
	state.axes[GamepadState::AXIS_LEFT_Y] = leftY;
	state.axes[GamepadState::AXIS_RIGHT_X] = rightX;
	state.axes[GamepadState::AXIS_RIGHT_Y] = rightY;
	state.connected = connected != 0;
	state.blocked = blocked != 0;
	Gamepad::setState(state);
}

} // extern "C"
