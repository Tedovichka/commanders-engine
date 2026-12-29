package net.commandersonline.app;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Color;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.JavascriptInterface;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

/**
 * The help of the keys of the fingers, which the key with the question mark opens: the engine page's own (createTouchHelp
 * and touchHelpPlaces of web/page/main.js, with the page's style), which android/tools/touch-help.py copies into the APK's
 * assets/touch-help.html at each build, in a WebView of its own over the game and under the keys (TouchKeys), as the page
 * puts it under its keys: the match dimmed, next to each key its name, and the gestures in the middle; the smaller words
 * on a low screen. The app hands it the places of its keys at each opening. The match plays on under it; a touch anywhere
 * closes it and does nothing else, and so do Esc and Back. Its words are the lobby's, in the lobby's language
 * (commandersNative.setTouchHelp, which the lobby calls as it calls the page's commanders.setTouchHelp); English until the
 * lobby gives them, and in the engine alone.
 */
final class TouchHelp {
	interface Listener {
		/** The help closed, by a touch on it or by close(). */
		void closed();
	}

	private final Context mContext;
	private final FrameLayout mRoot;
	private final View mKeys;
	private final Listener mListener;
	private final Handler mMain = new Handler(Looper.getMainLooper());
	private WebView mView;
	private boolean mReady;
	private boolean mOpen;
	private String mLayout;          // the places of the keys for the opening that waits for the page
	private String mTexts = "null";  // the lobby's words, a JSON object

	TouchHelp(Context context, FrameLayout root, View keys, Listener listener) {
		mContext = context;
		mRoot = root;
		mKeys = keys;
		mListener = listener;
	}

	/** The page of the help, loaded while the keys show, so that the first opening is at once. */
	@SuppressLint({ "SetJavaScriptEnabled", "AddJavascriptInterface" })
	void prepare() {
		if (mView != null)
			return;
		mView = new WebView(mContext);
		mView.setBackgroundColor(Color.TRANSPARENT);
		mView.setVisibility(View.INVISIBLE);
		mView.setVerticalScrollBarEnabled(false);
		mView.setHorizontalScrollBarEnabled(false);
		mView.getSettings().setJavaScriptEnabled(true);
		mView.getSettings().setTextZoom(100);
		// The page's own: what it says when a touch closes the help.
		mView.addJavascriptInterface(new Object() {
			@JavascriptInterface
			public void closed() {
				mMain.post(() -> hide(true));
			}
		}, "AndroidHelp");
		mView.setWebViewClient(new WebViewClient() {
			@Override
			public void onPageFinished(WebView view, String url) {
				mReady = true;
				mView.evaluateJavascript("commandersHelp.setTexts(" + mTexts + ")", null);
				if (mOpen && mLayout != null)
					show(mLayout);
			}
		});
		// Over the game, under the keys.
		mRoot.addView(mView, mRoot.indexOfChild(mKeys), new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
			ViewGroup.LayoutParams.MATCH_PARENT));
		mView.loadUrl("file:///android_asset/touch-help.html");
	}

	boolean isOpen() {
		return mOpen;
	}

	/** Opens over the game, with the keys where layout says (TouchKeys.helpLayout). */
	void open(String layout) {
		prepare();
		mOpen = true;
		mLayout = layout;
		if (mReady)
			show(layout);
	}

	private void show(String layout) {
		mView.evaluateJavascript("commandersHelp.open(" + layout + ", " + mTexts + ")", value -> {
			if (mOpen)
				setShown(true);
		});
	}

	void close() {
		hide(false);
	}

	/**
	 * Shown or not, with a layout: the window over the game's SurfaceView keeps a transparent region of its views, which
	 * only a layout reckons again, and a view that turns from invisible to visible gets none by itself; without it the
	 * help would show only within the box of the keys.
	 */
	private void setShown(boolean shown) {
		mView.setVisibility(shown ? View.VISIBLE : View.INVISIBLE);
		mView.requestLayout();
	}

	private void hide(boolean byTouch) {
		if (!mOpen)
			return;
		mOpen = false;
		mLayout = null;
		if (mView != null) {
			setShown(false);
			if (!byTouch && mReady)
				mView.evaluateJavascript("commandersHelp.close()", null);
		}
		mListener.closed();
	}

	/** The lobby's words of the help (a JSON object by the names of the page's TOUCH_HELP_TEXTS), again when they change. */
	void setTexts(String texts) {
		mTexts = texts != null && texts.startsWith("{") ? texts : "null";
		if (mReady)
			mView.evaluateJavascript("commandersHelp.setTexts(" + mTexts + ")", null);
	}
}
