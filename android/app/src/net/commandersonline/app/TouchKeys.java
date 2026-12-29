package net.commandersonline.app;

import android.content.Context;
import android.graphics.PorterDuff;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.DisplayCutout;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/**
 * The keys of the fingers over the game, as the engine page has them (web/page/main.js, touchKeysView), in the same places
 * and sizes (its CSS pixels are dp here): at the left the teams 1 to 5 (a tap chooses one, as its key; held, it makes the
 * choice that team); at the right the keys held, Shift, Ctrl and Alt (each held until pressed again), and Stop; at the top
 * the chat, the control bar (F9), the camera back (a click of the middle button), the command center (H), the last event
 * (Space), the menu (Esc), and last the help of them all (TouchHelp, the page's createTouchHelp). They are not keys that take
 * a focus: what they do goes to the engine as its keyboard. While the help is open a touch on a key closes it and does
 * nothing else, as on the page.
 */
final class TouchKeys extends FrameLayout {
	/** Where the keys go: the engine's input, in the pixels of the game for the camera's middle click; the help; the chat. */
	interface Sink {
		void send(EngineInput input);
		int gameWidth();
		int gameHeight();
		/** The key with the question mark: the help of the keys opens over the game. */
		void openHelp();
		void closeHelp();
		boolean helpOpen();
		/** The chat key, before its Enter: the lobby's line that the game opens next gets the keyboard of the screen. */
		void chat();
	}

	// DirectInput's scan codes, as the engine page's DIK table.
	static final int DIK_ESCAPE = 0x01, DIK_1 = 0x02, DIK_ENTER = 0x1C, DIK_LCONTROL = 0x1D, DIK_S = 0x1F, DIK_H = 0x23,
		DIK_LSHIFT = 0x2A, DIK_LALT = 0x38, DIK_SPACE = 0x39, DIK_F9 = 0x43;

	static final long TEAM_HOLD_MS = 450; // TOUCH_TEAM_HOLD_MS
	static final long DONE_MS = 300;      // how long a held team key stays lit
	// The colors of the page (web/page/index.html): --accent and --text, #111 on a lit key, and the border, the ground and
	// the pressed state of its keys.
	static final int ACCENT = 0xFFD9A441;
	static final int TEXT = 0xFFE6E6E6;
	static final int DARK = 0xFF111111;
	static final int BORDER = 0x99D9A441;
	static final int GROUND = 0x9E101214;
	static final int PRESSED = 0x59D9A441;
	// The sizes of the page in its CSS pixels: keys of 40 with 6 between them, at least 8 from the edges (or the cutout's
	// safe inset), the columns centred on 41 % of the height, the top row centred on the width.
	static final float KEY = 40, GAP = 6, EDGE = 8, COLUMNS_AT = 0.41f;

	private final Sink mSink;
	private final Handler mHandler = new Handler(Looper.getMainLooper());
	private final float mDensity;
	private final List<Key> mTeams = new ArrayList<>();
	private final List<Key> mHeld = new ArrayList<>();
	private final List<Key> mTop = new ArrayList<>();
	private Key mHelpKey;
	private int mInsetLeft, mInsetTop, mInsetRight; // the cutout's safe insets, in pixels

	/** A key: its view, its name among the words of the help and the key of the keyboard it names there, and its state. */
	private final class Key {
		final View view;
		final String help;
		final String keyName;
		final boolean question;
		final int code; // of a key held until pressed again, else 0
		boolean on, pressed, done, held, closing;
		Runnable onPress, onHold;
		final Runnable holdTimer = this::holdTimeUp;

		Key(View view, String help, String keyName, boolean question, int code) {
			this.view = view;
			this.help = help;
			this.keyName = keyName;
			this.question = question;
			this.code = code;
		}

		private void holdTimeUp() {
			held = true;
			if (onHold != null)
				onHold.run();
			pressed = false;
			done = true;
			paint(this);
			mHandler.postDelayed(() -> {
				done = false;
				paint(this);
			}, DONE_MS);
		}
	}

	TouchKeys(Context context, Sink sink) {
		super(context);
		mSink = sink;
		mDensity = getResources().getDisplayMetrics().density;
		for (int team = 1; team <= 5; team++) {
			final int code = DIK_1 + team - 1;
			Key key = key(mTeams, "Team " + team, String.valueOf(team), 0, null, null, false, 0);
			key.onPress = () -> press(code);
			// Held, the choice becomes the team at once, as Ctrl with the key (unless the key of Ctrl holds it already).
			key.onHold = () -> {
				Key ctrl = held(DIK_LCONTROL);
				EngineInput input = new EngineInput();
				if (ctrl == null || !ctrl.on)
					input.key(DIK_LCONTROL, true);
				input.key(code, true);
				input.key(code, false);
				if (ctrl == null || !ctrl.on)
					input.key(DIK_LCONTROL, false);
				mSink.send(input);
			};
		}
		holdKey(DIK_LSHIFT, "Add to the choice", R.drawable.key_shift, "shift", "Shift");
		holdKey(DIK_LCONTROL, "Fire at the point", R.drawable.key_ctrl, "ctrl", "Ctrl");
		holdKey(DIK_LALT, "Waypoints", R.drawable.key_alt, "alt", "Alt");
		key(mHeld, "Stop", null, R.drawable.key_stop, "stop", "S", false, 0).onPress = () -> press(DIK_S);
		key(mTop, "Chat", null, R.drawable.key_chat, "chat", "Enter", false, 0).onPress = () -> {
			mSink.chat();
			press(DIK_ENTER);
		};
		key(mTop, "Control bar", null, R.drawable.key_bar, "bar", "F9", false, 0).onPress = () -> press(DIK_F9);
		key(mTop, "Camera back", null, R.drawable.key_camera, "camera", "", false, 0).onPress = this::cameraBack;
		key(mTop, "Command center", null, R.drawable.key_home, "home", "H", false, 0).onPress = () -> press(DIK_H);
		key(mTop, "Last event", null, R.drawable.key_event, "event", "Space", false, 0).onPress = () -> press(DIK_SPACE);
		key(mTop, "Menu", null, R.drawable.key_menu, "menu", "Esc", false, 0).onPress = () -> press(DIK_ESCAPE);
		mHelpKey = key(mTop, "Help", null, R.drawable.key_help, "help", "", true, 0);
		mHelpKey.onPress = mSink::openHelp;

		// Clear of a cutout of the screen, as the page's max(8px, env(safe-area-inset-*)).
		setOnApplyWindowInsetsListener((view, insets) -> {
			int left = 0, top = 0, right = 0;
			if (Build.VERSION.SDK_INT >= 28) {
				DisplayCutout cutout = insets.getDisplayCutout();
				if (cutout != null) {
					left = cutout.getSafeInsetLeft();
					top = cutout.getSafeInsetTop();
					right = cutout.getSafeInsetRight();
				}
			}
			if (left != mInsetLeft || top != mInsetTop || right != mInsetRight) {
				mInsetLeft = left;
				mInsetTop = top;
				mInsetRight = right;
				requestLayout();
			}
			return insets;
		});
	}

	private Key key(List<Key> group, String label, String text, int icon, String help, String keyName, boolean question, int code) {
		final View view;
		if (text != null) {
			TextView digit = new TextView(getContext());
			digit.setText(text);
			digit.setTextSize(TypedValue.COMPLEX_UNIT_DIP, 16);
			digit.setGravity(Gravity.CENTER);
			digit.setIncludeFontPadding(false);
			// The page's font: 600 16px system-ui.
			digit.setTypeface(Build.VERSION.SDK_INT >= 28 ? Typeface.create(Typeface.SANS_SERIF, 600, false)
				: Typeface.create("sans-serif-medium", Typeface.NORMAL));
			view = digit;
		} else {
			ImageView image = new ImageView(getContext());
			image.setImageResource(icon);
			image.setScaleType(ImageView.ScaleType.CENTER);
			view = image;
		}
		view.setContentDescription(label);
		Key key = new Key(view, help, keyName, question, code);
		paint(key);
		view.setOnTouchListener((v, event) -> touch(key, event));
		group.add(key);
		addView(view);
		return key;
	}

	private void holdKey(int code, String label, int icon, String help, String keyName) {
		Key key = key(mHeld, label, null, icon, help, keyName, false, code);
		key.onPress = () -> {
			key.on = !key.on;
			paint(key);
			EngineInput input = new EngineInput();
			input.key(code, key.on);
			mSink.send(input);
		};
	}

	/** As the page's touchButton: onPress when the finger lifts; with onHold, a finger held for TEAM_HOLD_MS does it. */
	private boolean touch(Key key, MotionEvent event) {
		switch (event.getActionMasked()) {
			case MotionEvent.ACTION_DOWN:
				// The touch closes the help of the keys, and does nothing else.
				key.closing = mSink.helpOpen();
				if (key.closing)
					return true;
				key.held = false;
				key.pressed = true;
				paint(key);
				if (key.onHold != null) {
					mHandler.removeCallbacks(key.holdTimer);
					mHandler.postDelayed(key.holdTimer, TEAM_HOLD_MS);
				}
				return true;
			case MotionEvent.ACTION_UP:
				mHandler.removeCallbacks(key.holdTimer);
				key.pressed = false;
				paint(key);
				if (key.closing) {
					key.closing = false;
					mSink.closeHelp();
					return true;
				}
				if (!key.held)
					key.onPress.run();
				key.held = false;
				return true;
			case MotionEvent.ACTION_CANCEL:
				mHandler.removeCallbacks(key.holdTimer);
				key.closing = false;
				key.held = false;
				key.pressed = false;
				paint(key);
				return true;
			default:
				return true;
		}
	}

	/** The page's states of a key: lit (.on, .done) over pressed over plain; the help's key drawn in the accent. */
	private void paint(Key key) {
		boolean lit = key.on || key.done;
		GradientDrawable circle = new GradientDrawable();
		circle.setShape(GradientDrawable.OVAL);
		circle.setColor(lit ? ACCENT : key.pressed ? PRESSED : GROUND);
		circle.setStroke(Math.max(1, Math.round(mDensity)), BORDER);
		key.view.setBackground(circle);
		int color = lit ? DARK : key.question ? ACCENT : TEXT;
		if (key.view instanceof ImageView)
			((ImageView) key.view).setColorFilter(color, PorterDuff.Mode.SRC_IN);
		else
			((TextView) key.view).setTextColor(color);
	}

	/** The help is open (the key with the question mark lit) or closed. */
	void setHelpOn(boolean on) {
		mHelpKey.on = on;
		paint(mHelpKey);
	}

	/** The word for "Help" in the lobby's language, for the reader of the screen. */
	void setHelpLabel(String label) {
		if (label != null && !label.isEmpty())
			mHelpKey.view.setContentDescription(label);
	}

	@Override
	protected void onMeasure(int widthSpec, int heightSpec) {
		setMeasuredDimension(MeasureSpec.getSize(widthSpec), MeasureSpec.getSize(heightSpec));
		int size = MeasureSpec.makeMeasureSpec(px(KEY), MeasureSpec.EXACTLY);
		for (int i = 0; i < getChildCount(); i++)
			getChildAt(i).measure(size, size);
	}

	@Override
	protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
		float width = (right - left) / mDensity, height = (bottom - top) / mDensity;
		float fromLeft = Math.max(EDGE, mInsetLeft / mDensity);
		float fromRight = Math.max(EDGE, mInsetRight / mDensity);
		float fromTop = Math.max(EDGE, mInsetTop / mDensity);
		column(mTeams, fromLeft, height * COLUMNS_AT - extent(mTeams.size()) / 2);
		column(mHeld, width - fromRight - KEY, height * COLUMNS_AT - extent(mHeld.size()) / 2);
		float x = width / 2 - extent(mTop.size()) / 2;
		for (Key key : mTop) {
			put(key.view, x, fromTop);
			x += KEY + GAP;
		}
	}

	/** The length of a row or a column of keys, in CSS pixels. */
	private static float extent(int keys) {
		return keys * KEY + Math.max(0, keys - 1) * GAP;
	}

	private void column(List<Key> keys, float x, float y) {
		for (Key key : keys) {
			put(key.view, x, y);
			y += KEY + GAP;
		}
	}

	private void put(View view, float x, float y) {
		int left = Math.round(x * mDensity), top = Math.round(y * mDensity);
		view.layout(left, top, left + view.getMeasuredWidth(), top + view.getMeasuredHeight());
	}

	private int px(float css) {
		return Math.round(css * mDensity);
	}

	/**
	 * Where the keys are, for the help (TouchHelp): in CSS pixels of the screen, the column of the teams and that of the keys
	 * held as the boxes of their keys, and each key held and each key of the top row with its name among the words of the
	 * help and the key of the keyboard it names there, as the page hands them to createTouchHelp.
	 */
	String helpLayout() {
		try {
			JSONObject layout = new JSONObject();
			layout.put("teams", box(mTeams));
			layout.put("heldColumn", box(mHeld));
			layout.put("held", named(mHeld));
			layout.put("top", named(mTop));
			return layout.toString();
		} catch (JSONException error) {
			return "null";
		}
	}

	private JSONArray named(List<Key> keys) throws JSONException {
		JSONArray out = new JSONArray();
		for (Key key : keys) {
			JSONObject one = new JSONObject();
			one.put("name", key.help);
			one.put("key", key.keyName);
			List<Key> alone = new ArrayList<>();
			alone.add(key);
			one.put("box", box(alone));
			out.put(one);
		}
		return out;
	}

	private JSONObject box(List<Key> keys) throws JSONException {
		int left = Integer.MAX_VALUE, top = Integer.MAX_VALUE, right = Integer.MIN_VALUE, bottom = Integer.MIN_VALUE;
		for (Key key : keys) {
			left = Math.min(left, key.view.getLeft());
			top = Math.min(top, key.view.getTop());
			right = Math.max(right, key.view.getRight());
			bottom = Math.max(bottom, key.view.getBottom());
		}
		JSONObject box = new JSONObject();
		box.put("left", left / (double) mDensity);
		box.put("top", top / (double) mDensity);
		box.put("width", (right - left) / (double) mDensity);
		box.put("height", (bottom - top) / (double) mDensity);
		return box;
	}

	private Key held(int code) {
		for (Key key : mHeld)
			if (key.code == code)
				return key;
		return null;
	}

	private void press(int code) {
		EngineInput input = new EngineInput();
		input.key(code, true);
		input.key(code, false);
		mSink.send(input);
	}

	/** A click of the middle button in the middle of the screen: the camera's height, angle and pitch as they start. */
	private void cameraBack() {
		int x = mSink.gameWidth() / 2;
		int y = mSink.gameHeight() / 2;
		EngineInput input = new EngineInput();
		input.mouse(EngineInput.WM_MOUSEMOVE, x, y, 0);
		input.mouse(EngineInput.WM_MBUTTONDOWN, x, y, EngineInput.MK_MBUTTON);
		input.mouse(EngineInput.WM_MBUTTONUP, x, y, 0);
		input.mouseOutside();
		mSink.send(input);
	}

	/** The keys held come up: the keys go away, or the game loses the fingers. */
	void releaseHolds() {
		EngineInput input = new EngineInput();
		for (Key key : mHeld) {
			if (key.on) {
				key.on = false;
				paint(key);
				input.key(key.code, false);
			}
		}
		mSink.send(input);
	}
}
