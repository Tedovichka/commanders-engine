package net.commandersonline.app;

import android.util.SparseIntArray;
import android.view.KeyEvent;

/** A keyboard of the device (Bluetooth, DeX) as the game's: Android's key codes as DirectInput's scan codes, as the engine
 *  page maps KeyboardEvent.code (web/page/main.js, DIK). */
final class KeyCodes {
	private static final SparseIntArray DIK = new SparseIntArray();

	static {
		int[] letters = { 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14,
			0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C };
		for (int i = 0; i < 26; i++)
			DIK.put(KeyEvent.KEYCODE_A + i, letters[i]);
		DIK.put(KeyEvent.KEYCODE_0, 0x0B);
		for (int i = 1; i <= 9; i++)
			DIK.put(KeyEvent.KEYCODE_0 + i, 0x01 + i);
		for (int i = 0; i < 10; i++)
			DIK.put(KeyEvent.KEYCODE_F1 + i, 0x3B + i);
		DIK.put(KeyEvent.KEYCODE_F11, 0x57);
		DIK.put(KeyEvent.KEYCODE_F12, 0x58);
		int[][] others = {
			{ KeyEvent.KEYCODE_ESCAPE, 0x01 }, { KeyEvent.KEYCODE_ENTER, 0x1C }, { KeyEvent.KEYCODE_NUMPAD_ENTER, 0x9C },
			{ KeyEvent.KEYCODE_SPACE, 0x39 }, { KeyEvent.KEYCODE_TAB, 0x0F }, { KeyEvent.KEYCODE_DEL, 0x0E },
			{ KeyEvent.KEYCODE_FORWARD_DEL, 0xD3 }, { KeyEvent.KEYCODE_SHIFT_LEFT, 0x2A }, { KeyEvent.KEYCODE_SHIFT_RIGHT, 0x36 },
			{ KeyEvent.KEYCODE_CTRL_LEFT, 0x1D }, { KeyEvent.KEYCODE_CTRL_RIGHT, 0x9D }, { KeyEvent.KEYCODE_ALT_LEFT, 0x38 },
			{ KeyEvent.KEYCODE_ALT_RIGHT, 0xB8 }, { KeyEvent.KEYCODE_DPAD_UP, 0xC8 }, { KeyEvent.KEYCODE_DPAD_DOWN, 0xD0 },
			{ KeyEvent.KEYCODE_DPAD_LEFT, 0xCB }, { KeyEvent.KEYCODE_DPAD_RIGHT, 0xCD }, { KeyEvent.KEYCODE_PAGE_UP, 0xC9 },
			{ KeyEvent.KEYCODE_PAGE_DOWN, 0xD1 }, { KeyEvent.KEYCODE_MOVE_HOME, 0xC7 }, { KeyEvent.KEYCODE_MOVE_END, 0xCF },
			{ KeyEvent.KEYCODE_INSERT, 0xD2 }, { KeyEvent.KEYCODE_MINUS, 0x0C }, { KeyEvent.KEYCODE_EQUALS, 0x0D },
			{ KeyEvent.KEYCODE_LEFT_BRACKET, 0x1A }, { KeyEvent.KEYCODE_RIGHT_BRACKET, 0x1B }, { KeyEvent.KEYCODE_BACKSLASH, 0x2B },
			{ KeyEvent.KEYCODE_SEMICOLON, 0x27 }, { KeyEvent.KEYCODE_APOSTROPHE, 0x28 }, { KeyEvent.KEYCODE_GRAVE, 0x29 },
			{ KeyEvent.KEYCODE_COMMA, 0x33 }, { KeyEvent.KEYCODE_PERIOD, 0x34 }, { KeyEvent.KEYCODE_SLASH, 0x35 },
			{ KeyEvent.KEYCODE_CAPS_LOCK, 0x3A }, { KeyEvent.KEYCODE_NUMPAD_0, 0x52 }, { KeyEvent.KEYCODE_NUMPAD_1, 0x4F },
			{ KeyEvent.KEYCODE_NUMPAD_2, 0x50 }, { KeyEvent.KEYCODE_NUMPAD_3, 0x51 }, { KeyEvent.KEYCODE_NUMPAD_4, 0x4B },
			{ KeyEvent.KEYCODE_NUMPAD_5, 0x4C }, { KeyEvent.KEYCODE_NUMPAD_6, 0x4D }, { KeyEvent.KEYCODE_NUMPAD_7, 0x47 },
			{ KeyEvent.KEYCODE_NUMPAD_8, 0x48 }, { KeyEvent.KEYCODE_NUMPAD_9, 0x49 }, { KeyEvent.KEYCODE_NUMPAD_ADD, 0x4E },
			{ KeyEvent.KEYCODE_NUMPAD_SUBTRACT, 0x4A }, { KeyEvent.KEYCODE_NUMPAD_MULTIPLY, 0x37 }, { KeyEvent.KEYCODE_NUMPAD_DIVIDE, 0xB5 },
			{ KeyEvent.KEYCODE_NUMPAD_DOT, 0x53 } };
		for (int[] pair : others)
			DIK.put(pair[0], pair[1]);
	}

	/** DirectInput's scan code of the key, 0 for none. */
	static int toDik(int keyCode) {
		return DIK.get(keyCode, 0);
	}
}
