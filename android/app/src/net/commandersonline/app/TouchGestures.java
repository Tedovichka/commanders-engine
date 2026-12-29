package net.commandersonline.app;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * The fingers on the game as the mouse that the game takes, a port of createTouchGestures of the engine page
 * (web/page/main.js, tested there by touch-gestures.test.mjs), in pixels of the view:
 * - a tap: a click of the left button where the finger landed, a unit chosen or an order given as by the mouse;
 * - a second tap near the first and soon after it: a double click, all the units of that kind on the screen;
 * - a finger that moves: the box of the left button from where it landed (one finger more does not end it);
 * - a finger held still: the cursor rests there, for the tooltip of a button of the game, and its lift clicks nothing;
 * - two fingers that touch and lift without moving: a click of the right button between them;
 * - two fingers that move: the camera follows the point between them, and their pinch takes it nearer or farther.
 * The distances are the page's in its CSS pixels, which the view's density turns into the view's pixels.
 */
final class TouchGestures {
	static final int MOVE = 1, LEFT_DOWN = 2, DRAG = 3, LEFT_UP = 4, LEFT_DOUBLE = 5, RIGHT_CLICK = 6, PAN = 7, ZOOM = 8, OUTSIDE = 9;

	/** What a gesture does: the mouse at x, y; the camera from one point to another; the zoom by a factor (nearer above 1). */
	static final class Action {
		final int type;
		final float x, y, toX, toY, factor;

		Action(int type, float x, float y) {
			this(type, x, y, 0, 0, 0);
		}

		Action(int type, float x, float y, float toX, float toY, float factor) {
			this.type = type;
			this.x = x;
			this.y = y;
			this.toX = toX;
			this.toY = toY;
			this.factor = factor;
		}
	}

	static final long DOUBLE_MS = 400; // the second tap of a double at most this long after the first
	static final long HOLD_MS = 450;   // a finger held still this long rests the cursor
	static final long TWO_TAP_MS = 400; // two fingers lifted within this of the second's touch, still: the right button

	private final float mSlop;           // a finger that moved less is still where it landed
	private final float mDoubleDistance; // and the second tap of a double at most this far from the first

	private enum State { IDLE, PENDING, HOLD, BOX, TWO, DONE }

	private static final class Finger {
		float x, y, startX, startY;
	}

	private State mState = State.IDLE;
	private final Map<Integer, Finger> mFingers = new HashMap<>();
	private int mFirstId;
	private float mFirstX, mFirstY;
	private long mHoldAt = -1;
	private int[] mTwoIds;
	private long mTwoAt;
	private boolean mTwoMoved;
	private float mMidX, mMidY, mSpread;
	private boolean mHasLastTap;
	private float mLastTapX, mLastTapY;
	private long mLastTapT;

	TouchGestures(float density) {
		mSlop = 10 * density;
		mDoubleDistance = 32 * density;
	}

	private static float distance(float ax, float ay, float bx, float by) {
		return (float) Math.hypot(ax - bx, ay - by);
	}

	private void ended() {
		mState = mFingers.size() > 0 ? State.DONE : State.IDLE;
		mHoldAt = -1;
		mTwoIds = null;
	}

	/** The point between the two fingers and their spread. */
	private float[] between() {
		Finger a = mFingers.get(mTwoIds[0]);
		Finger b = mFingers.get(mTwoIds[1]);
		return new float[] { (a.x + b.x) / 2, (a.y + b.y) / 2, distance(a.x, a.y, b.x, b.y) };
	}

	List<Action> down(int id, float x, float y, long t) {
		List<Action> out = new ArrayList<>();
		Finger finger = new Finger();
		finger.x = finger.startX = x;
		finger.y = finger.startY = y;
		mFingers.put(id, finger);
		if (mState == State.IDLE) {
			mState = State.PENDING;
			mFirstId = id;
			mFirstX = x;
			mFirstY = y;
			mHoldAt = t + HOLD_MS;
			return out;
		}
		if ((mState == State.PENDING || mState == State.HOLD) && mFingers.size() == 2) {
			if (mState == State.HOLD)
				out.add(new Action(OUTSIDE, 0, 0));
			mState = State.TWO;
			mHoldAt = -1;
			mHasLastTap = false;
			mTwoIds = new int[] { mFirstId, id };
			mTwoAt = t;
			mTwoMoved = false;
			float[] now = between();
			mMidX = now[0];
			mMidY = now[1];
			mSpread = now[2];
		}
		return out;
	}

	List<Action> move(int id, float x, float y) {
		List<Action> out = new ArrayList<>();
		Finger finger = mFingers.get(id);
		if (finger == null)
			return out;
		finger.x = x;
		finger.y = y;
		if ((mState == State.PENDING || mState == State.HOLD) && id == mFirstId) {
			if (distance(x, y, mFirstX, mFirstY) <= mSlop)
				return out;
			if (mState == State.PENDING)
				out.add(new Action(MOVE, mFirstX, mFirstY));
			mState = State.BOX;
			mHoldAt = -1;
			mHasLastTap = false;
			out.add(new Action(LEFT_DOWN, mFirstX, mFirstY));
			out.add(new Action(DRAG, x, y));
			return out;
		}
		if (mState == State.BOX && id == mFirstId) {
			out.add(new Action(DRAG, x, y));
			return out;
		}
		if (mState != State.TWO || (id != mTwoIds[0] && id != mTwoIds[1]))
			return out;
		if (!mTwoMoved) {
			boolean still = true;
			for (int other : mTwoIds) {
				Finger f = mFingers.get(other);
				if (distance(f.x, f.y, f.startX, f.startY) > mSlop)
					still = false;
			}
			if (still)
				return out;
			mTwoMoved = true;
		}
		float[] now = between();
		if (mSpread > 0 && now[2] > 0 && now[2] != mSpread)
			out.add(new Action(ZOOM, 0, 0, 0, 0, now[2] / mSpread));
		if (now[0] != mMidX || now[1] != mMidY)
			out.add(new Action(PAN, mMidX, mMidY, now[0], now[1], 0));
		mMidX = now[0];
		mMidY = now[1];
		mSpread = now[2];
		return out;
	}

	List<Action> up(int id, float x, float y, long t) {
		List<Action> out = new ArrayList<>();
		Finger finger = mFingers.remove(id);
		if (finger == null)
			return out;
		if (mState == State.PENDING && id == mFirstId) {
			boolean isDouble = mHasLastTap && t - mLastTapT <= DOUBLE_MS && distance(mFirstX, mFirstY, mLastTapX, mLastTapY) <= mDoubleDistance;
			float atX = isDouble ? mLastTapX : mFirstX;
			float atY = isDouble ? mLastTapY : mFirstY;
			out.add(new Action(MOVE, atX, atY));
			out.add(new Action(isDouble ? LEFT_DOUBLE : LEFT_DOWN, atX, atY));
			out.add(new Action(LEFT_UP, atX, atY));
			out.add(new Action(OUTSIDE, 0, 0));
			mHasLastTap = !isDouble;
			mLastTapX = mFirstX;
			mLastTapY = mFirstY;
			mLastTapT = t;
		} else if (mState == State.HOLD && id == mFirstId) {
			out.add(new Action(OUTSIDE, 0, 0));
		} else if (mState == State.BOX && id == mFirstId) {
			out.add(new Action(DRAG, x, y));
			out.add(new Action(LEFT_UP, x, y));
			out.add(new Action(OUTSIDE, 0, 0));
		} else if (mState == State.TWO && (id == mTwoIds[0] || id == mTwoIds[1])) {
			Finger other = mFingers.get(mTwoIds[0] == id ? mTwoIds[1] : mTwoIds[0]);
			if (!mTwoMoved && t - mTwoAt <= TWO_TAP_MS) {
				float mx = other != null ? (other.x + finger.x) / 2 : finger.x;
				float my = other != null ? (other.y + finger.y) / 2 : finger.y;
				out.add(new Action(MOVE, mx, my));
				out.add(new Action(RIGHT_CLICK, mx, my));
			}
			out.add(new Action(OUTSIDE, 0, 0));
		} else {
			if (mState == State.DONE && mFingers.isEmpty())
				mState = State.IDLE;
			return out;
		}
		ended();
		return out;
	}

	/** The system took the touch: a box ends where it was, as the game needs the button up. */
	List<Action> cancel(int id) {
		List<Action> out = new ArrayList<>();
		Finger finger = mFingers.remove(id);
		if (finger == null)
			return out;
		if (mState == State.IDLE || mState == State.DONE) {
			if (mFingers.isEmpty())
				mState = State.IDLE;
			return out;
		}
		if (mState == State.BOX && id != mFirstId)
			return out;
		if (mState == State.TWO && id != mTwoIds[0] && id != mTwoIds[1])
			return out;
		if (mState == State.BOX)
			out.add(new Action(LEFT_UP, finger.x, finger.y));
		out.add(new Action(OUTSIDE, 0, 0));
		ended();
		return out;
	}

	/** The time has come for a finger held still: the cursor rests where it landed. */
	List<Action> timer(long t) {
		List<Action> out = new ArrayList<>();
		if (mState != State.PENDING || mHoldAt < 0 || t < mHoldAt)
			return out;
		mState = State.HOLD;
		mHoldAt = -1;
		mHasLastTap = false;
		out.add(new Action(MOVE, mFirstX, mFirstY));
		return out;
	}

	/** When timer is to be called, or -1. */
	long nextTimer() {
		return mState == State.PENDING ? mHoldAt : -1;
	}
}
