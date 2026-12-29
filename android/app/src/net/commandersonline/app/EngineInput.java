package net.commandersonline.app;

import java.util.Arrays;

/**
 * The player's input for the engine, as the engine page's worker hands it to web/device/WebInput.cpp: six numbers an
 * event, which EngineService queues for the engine's thread (AndroidMain.cpp, InputKind).
 */
final class EngineInput {
	static final int MOUSE = 1, MOUSE_OUTSIDE = 2, KEY = 3, RELEASE_KEYS = 4, CAMERA_PAN = 5, CAMERA_ZOOM = 6, TOUCH_MODE = 7;

	static final int WM_MOUSEMOVE = 0x0200, WM_LBUTTONDOWN = 0x0201, WM_LBUTTONUP = 0x0202, WM_LBUTTONDBLCLK = 0x0203,
		WM_RBUTTONDOWN = 0x0204, WM_RBUTTONUP = 0x0205, WM_MBUTTONDOWN = 0x0207, WM_MBUTTONUP = 0x0208, WM_MOUSEWHEEL = 0x020A;
	static final int MK_LBUTTON = 1, MK_RBUTTON = 2, MK_MBUTTON = 0x10;

	private int[] mEvents = new int[6 * 8];
	private int mCount;

	private void add(int kind, int a, int b, int c, int d, int e) {
		if (mCount + 6 > mEvents.length)
			mEvents = Arrays.copyOf(mEvents, mEvents.length * 2);
		mEvents[mCount++] = kind;
		mEvents[mCount++] = a;
		mEvents[mCount++] = b;
		mEvents[mCount++] = c;
		mEvents[mCount++] = d;
		mEvents[mCount++] = e;
	}

	void mouse(int message, int x, int y, int buttons) {
		add(MOUSE, message, x, y, buttons, 0);
	}

	void wheel(int x, int y, int buttons, int delta) {
		add(MOUSE, WM_MOUSEWHEEL, x, y, buttons, delta);
	}

	void mouseOutside() {
		add(MOUSE_OUTSIDE, 0, 0, 0, 0, 0);
	}

	/** A key as DirectInput's scan code (DIK_*), as the engine page sends its keys. */
	void key(int scanCode, boolean down) {
		add(KEY, scanCode, down ? 1 : 0, 0, 0, 0);
	}

	void releaseKeys() {
		add(RELEASE_KEYS, 0, 0, 0, 0, 0);
	}

	void cameraPan(int fromX, int fromY, int toX, int toY) {
		add(CAMERA_PAN, fromX, fromY, toX, toY, 0);
	}

	void cameraZoom(float factor) {
		add(CAMERA_ZOOM, Math.round(factor * 1000000f), 0, 0, 0, 0);
	}

	void touchMode(boolean on) {
		add(TOUCH_MODE, on ? 1 : 0, 0, 0, 0, 0);
	}

	int[] events() {
		return Arrays.copyOf(mEvents, mCount);
	}
}
