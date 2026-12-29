package net.commandersonline.app;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Message;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.webkit.ConsoleMessage;
import android.webkit.CookieManager;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.io.File;
import java.io.FileInputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * The shell of Commanders Online on Android (docs/android/PLAN.md): one window, the game's Surface under the lobby. The
 * lobby is the site in a WebView, with window.commandersNative of the shell (libshell.so: native/shell's Shell.cpp) as in the
 * desktop apps. The engine runs in a process of its own (EngineService), which the shell starts and ends as the desktop
 * shell does CommandersEngine.exe; this Activity hands it the Surface of its SurfaceView and the player's fingers as the mouse
 * of the game (TouchGestures, TouchKeys and its help TouchHelp, as the engine page has them), and a mouse as the mouse of the
 * game, as the page takes one. While a match shows the WebView hides over the game.
 *
 * For tests, the intent's "engineOnly" runs the engine alone (its main menu, a skirmish) with the intent's "engineArgs", and
 * "url" names another lobby (a debuggable build only). A debuggable build shows the engine alone over the lock screen of a
 * locked test device, and the lobby too with the intent's "overLockScreen".
 */
public final class ShellActivity extends Activity implements SurfaceHolder.Callback, EngineLink.Listener {
	static final String TAG = "CommandersShell";
	static final String LOBBY_URL = "https://play.commanders-online.net/app/";
	/** The virtual host of the game's files for the page (readGameFile, the previews of the maps). */
	static final String GAME_FILES_ORIGIN = "https://commanders-game.local";
	static final String GAME_FILES_HOST = "commanders-game.local";

	// EngineHost::Window of native/shell.
	static final int WINDOW_LOBBY = 0, WINDOW_MATCH = 1, WINDOW_PAGE = 2, WINDOW_GAME = 3;

	private SurfaceView mGameView;
	private WebView mWebView;
	private TouchKeys mTouchKeys;
	private TouchHelp mTouchHelp;
	/** Whether the fingers play (the page's touchPlaying): a mouse takes the game back, and the keys go. */
	private boolean mTouchPlaying;
	/** When the chat key was pressed: the lobby's line that the game opens then gets the keyboard of the screen. */
	private long mChatAt = -1;
	/** Esc closed the help: its up goes no further either. */
	private boolean mEscapeClosedHelp;
	private EngineLink mEngine;
	private boolean mEngineOnly;
	private boolean mEngineStarted;
	/** An engine has drawn into the Surface: the next one gets another (freshSurface). */
	private boolean mSurfaceUsed;
	private CountDownLatch mEngineConnected;
	private int mPlace = WINDOW_LOBBY;
	private TouchGestures mGestures;
	private final Handler mHandler = new Handler(Looper.getMainLooper());
	private final Runnable mGestureTimer = this::gestureTimer;
	/** The resolution of the game, the size of the Surface's buffers. */
	private int mGameWidth;
	private int mGameHeight;
	// The player's zip of the game, read in place (GameZip): the panel over everything that says how its reading went.
	static final int REQUEST_ZIP = 7;
	private FrameLayout mRoot;
	private LinearLayout mImportPanel;
	private TextView mImportText;
	private ProgressBar mImportBar;
	private Button mImportButton;
	private boolean mImporting;

	/** The share of the screen's pixels that the game draws; the compositor stretches its frames over the screen. */
	static final float RENDER_SCALE = 0.75f;

	@Override
	protected void onCreate(Bundle state) {
		super.onCreate(state);
		Window window = getWindow();
		window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
		if (Build.VERSION.SDK_INT >= 28)
			window.getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
		Intent intent = getIntent();
		mEngineOnly = intent != null && intent.getBooleanExtra("engineOnly", false);
		// The engine alone of a test build on a locked test device, or the lobby where the test asks (the intent's
		// "overLockScreen"): over the lock screen, which stays locked.
		boolean overLock = mEngineOnly || (intent != null && intent.getBooleanExtra("overLockScreen", false));
		if (overLock && debuggable() && Build.VERSION.SDK_INT >= 27) {
			setShowWhenLocked(true);
			setTurnScreenOn(true);
		}
		FrameLayout root = new FrameLayout(this);
		mRoot = root;
		mGameView = new SurfaceView(this);
		mGameView.getHolder().addCallback(this);
		mGameView.setOnTouchListener((view, event) -> onGameTouch(event));
		mGameView.setOnGenericMotionListener((view, event) -> onGameHover(event));
		root.addView(mGameView, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
		// The keys of the fingers over the game, shown while a match shows once a finger played it, as on the engine page.
		mTouchKeys = new TouchKeys(this, new TouchKeys.Sink() {
			@Override
			public void send(EngineInput input) {
				mEngine.input(input.events());
			}

			@Override
			public int gameWidth() {
				return mGameWidth;
			}

			@Override
			public int gameHeight() {
				return mGameHeight;
			}

			@Override
			public void openHelp() {
				mTouchHelp.open(mTouchKeys.helpLayout());
				mTouchKeys.setHelpOn(true);
			}

			@Override
			public void closeHelp() {
				mTouchHelp.close();
			}

			@Override
			public boolean helpOpen() {
				return mTouchHelp.isOpen();
			}

			@Override
			public void chat() {
				mChatAt = SystemClock.uptimeMillis();
			}
		});
		mTouchKeys.setVisibility(View.GONE);
		root.addView(mTouchKeys, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
		mTouchHelp = new TouchHelp(this, root, mTouchKeys, () -> mTouchKeys.setHelpOn(false));
		// A test of the help's words in a language of the lobby, with the engine alone: the intent's "touchHelpFile", a JSON
		// object as the lobby gives (a debuggable build only).
		String wordsFile = intent != null ? intent.getStringExtra("touchHelpFile") : null;
		if (mEngineOnly && wordsFile != null && debuggable()) {
			try {
				setTouchHelp(new String(java.nio.file.Files.readAllBytes(new File(wordsFile).toPath()), java.nio.charset.StandardCharsets.UTF_8));
			} catch (IOException error) {
				Log.w(TAG, "the words of the help could not be read: " + error);
			}
		}
		if (!mEngineOnly) {
			mWebView = new WebView(this);
			root.addView(mWebView, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));
		}
		setContentView(root);
		mGestures = new TouchGestures(getResources().getDisplayMetrics().density);
		// The resolution of the game: a share of the whole screen's pixels (its bars included: the game covers them), at least
		// 640x480, of the screen's shape held sideways. Known before any Surface, so that the engine also starts while the
		// screen is off (it then draws into a pbuffer).
		android.util.DisplayMetrics screen = new android.util.DisplayMetrics();
		getWindowManager().getDefaultDisplay().getRealMetrics(screen);
		int wide = Math.max(screen.widthPixels, screen.heightPixels);
		int high = Math.min(screen.widthPixels, screen.heightPixels);
		float scale = RENDER_SCALE;
		if (intent != null && intent.hasExtra("renderScale") && debuggable())
			scale = Math.max(0.3f, Math.min(1f, intent.getFloatExtra("renderScale", RENDER_SCALE)));
		mGameWidth = Math.max(640, Math.round(wide * scale) & ~1);
		mGameHeight = Math.max(480, Math.round(high * scale) & ~1);
		mEngine = new EngineLink(this, this);
		if (mEngineOnly) {
			// The engine alone reads the player's zip as the lobby's engine does (GameZip): the one the app keeps.
			if (ShellBridge.load()) {
				String problem = GameZip.restore(this, new File(getExternalFilesDir(null), "game"));
				if (!problem.isEmpty())
					Log.w(TAG, "The kept zip of the game is no game: " + problem);
			}
			mEngine.bind();
		} else {
			startLobby(intent);
			importFrom(intent);
		}
	}

	@Override
	protected void onNewIntent(Intent intent) {
		super.onNewIntent(intent);
		setIntent(intent);
		if (!mEngineOnly)
			importFrom(intent);
	}

	@Override
	protected void onResume() {
		super.onResume();
		hideSystemBars();
		if (mWebView != null)
			mWebView.onResume();
	}

	@Override
	protected void onPause() {
		super.onPause();
		// The lobby keeps its connection and its timers in the background: a match goes on (the tunnel is the shell's).
	}

	@Override
	public void onWindowFocusChanged(boolean focused) {
		super.onWindowFocusChanged(focused);
		if (focused)
			hideSystemBars();
		else if (mPlace == WINDOW_GAME || mEngineOnly) {
			// As the page when its tab loses the focus: the cursor is outside, the keys that are down come up.
			EngineInput input = new EngineInput();
			input.mouseOutside();
			input.releaseKeys();
			mEngine.input(input.events());
			mTouchKeys.releaseHolds();
		}
	}

	@Override
	protected void onDestroy() {
		ShellBridge.detach(this);
		mEngine.unbind();
		if (mWebView != null)
			mWebView.destroy();
		super.onDestroy();
	}

	@Override
	public void onBackPressed() {
		if (mTouchHelp.isOpen()) {
			mTouchHelp.close();
			return;
		}
		if (mPlace == WINDOW_GAME) {
			// The menu of the match, as Esc: the game asks the lobby for its page.
			EngineInput input = new EngineInput();
			input.key(TouchKeys.DIK_ESCAPE, true);
			input.key(TouchKeys.DIK_ESCAPE, false);
			mEngine.input(input.events());
			return;
		}
		if (mWebView != null && mWebView.canGoBack()) {
			mWebView.goBack();
			return;
		}
		// The app goes to the background and keeps its lobby, as Home does.
		moveTaskToBack(true);
	}

	private void hideSystemBars() {
		View decor = getWindow().getDecorView();
		if (Build.VERSION.SDK_INT >= 30) {
			WindowInsetsController controller = decor.getWindowInsetsController();
			if (controller != null) {
				controller.hide(WindowInsets.Type.systemBars());
				controller.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
			}
		} else {
			decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN
				| View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
				| View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
		}
	}

	boolean debuggable() {
		return (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
	}

	// ---- The lobby ----

	WebView webView() {
		return mWebView;
	}

	int[] gameSize() {
		return new int[] { mGameWidth, mGameHeight };
	}

	/** The bridge's object in every page of the WebView: only the script of the bridge and the ask for its port. */
	private final class BridgeObject {
		@JavascriptInterface
		public String bridgeScript() {
			return ShellBridge.bridgeScript();
		}

		@JavascriptInterface
		public void ready() {
			ShellBridge.ready();
		}
	}

	@SuppressLint({ "SetJavaScriptEnabled", "AddJavascriptInterface" })
	private void startLobby(Intent intent) {
		ShellBridge.attach(this);
		if (!ShellBridge.load()) {
			mWebView.loadData("<p style='color:#e9edf2;background:#0d1015'>Commanders Online could not start its shell.</p>", "text/html", "UTF-8");
			return;
		}
		WebSettings settings = mWebView.getSettings();
		settings.setJavaScriptEnabled(true);
		settings.setDomStorageEnabled(true);
		settings.setDatabaseEnabled(true);
		settings.setMediaPlaybackRequiresUserGesture(false);
		settings.setAllowFileAccess(false);
		settings.setAllowContentAccess(false);
		settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
		settings.setSupportMultipleWindows(true);
		settings.setJavaScriptCanOpenWindowsAutomatically(false);
		settings.setUserAgentString(settings.getUserAgentString() + " CommandersOnlineApp/" + versionName());
		CookieManager.getInstance().setAcceptCookie(true);
		CookieManager.getInstance().setAcceptThirdPartyCookies(mWebView, false);
		mWebView.setBackgroundColor(0xFF0D1015);
		mWebView.addJavascriptInterface(new BridgeObject(), "CommandersAndroid");
		mWebView.setWebViewClient(new WebViewClient() {
			@Override
			public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
				if (!request.isForMainFrame())
					return false;
				String url = request.getUrl().toString();
				if (url.startsWith("about:") || ShellBridge.allowedOrigin(ShellBridge.originOf(url)))
					return false;
				openOutside(request.getUrl());
				return true;
			}

			@Override
			public void onPageStarted(WebView view, String url, Bitmap favicon) {
				ShellBridge.pageStarted(url);
				// A lobby of before its index.html's line still gets the bridge, as early as the WebView lets an app.
				if (ShellBridge.allowedOrigin(ShellBridge.originOf(url)))
					view.evaluateJavascript(ShellBridge.bridgeScript(), null);
			}

			@Override
			public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
				return GAME_FILES_HOST.equals(request.getUrl().getHost()) ? gameFile(request) : null;
			}
		});
		mWebView.setWebChromeClient(new WebChromeClient() {
			@Override
			public boolean onCreateWindow(WebView view, boolean dialog, boolean userGesture, Message result) {
				// A new window of the page: its address in the system's browser.
				WebView.HitTestResult hit = view.getHitTestResult();
				if (hit != null && hit.getExtra() != null)
					openOutside(Uri.parse(hit.getExtra()));
				return false;
			}

			@Override
			public boolean onConsoleMessage(ConsoleMessage message) {
				if (debuggable())
					Log.i(TAG, "page: " + message.message());
				return true;
			}
		});
		String url = LOBBY_URL;
		String given = intent != null ? intent.getStringExtra("url") : null;
		if (given != null && !given.isEmpty() && debuggable())
			url = given;
		File storage = getExternalFilesDir(null);
		// The player's zip of an earlier run, before the shell looks for the game; one that cannot be read is asked for again.
		File gameFolder = new File(storage, "game");
		gameFolder.mkdirs();
		final String zipProblem = GameZip.restore(this, gameFolder);
		ShellBridge.nativeStart(url, gameFolder.getAbsolutePath(), new File(storage, "userdata").getAbsolutePath(),
			mGameWidth, mGameHeight, debuggable());
		if (!zipProblem.isEmpty()) {
			showImportPanel();
			importFinished(getString(R.string.zip_gone));
		}
		if (debuggable() && intent != null && intent.getBooleanExtra("zipBench", false)) {
			// A measure of reading the zip in place against a file of the app's storage (GameZip.bench), into the shell's log.
			final File copy = new File(storage, "bench.big");
			new Thread(() -> {
				for (String line : GameZip.bench(copy).split("\n"))
					if (!line.isEmpty())
						ShellBridge.nativeLog("zip bench: " + line);
			}, "ZipBench").start();
		}
		// The device in the shell's log, which a report of the player carries.
		android.app.ActivityManager.MemoryInfo memory = new android.app.ActivityManager.MemoryInfo();
		android.app.ActivityManager manager = (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE);
		if (manager != null)
			manager.getMemoryInfo(memory);
		ShellBridge.nativeLog("the device: " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + " (API "
			+ Build.VERSION.SDK_INT + "), " + String.join(" ", Build.SUPPORTED_ABIS) + ", " + Math.round(memory.totalMem / 1e8) / 10.0
			+ " GB of memory, the app " + versionName());
	}

	private String versionName() {
		try {
			return getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
		} catch (Exception error) {
			return "0";
		}
	}

	private void openOutside(Uri uri) {
		try {
			startActivity(new Intent(Intent.ACTION_VIEW, uri));
		} catch (Exception error) {
			Log.w(TAG, "No app opens " + uri, error);
		}
	}

	/** A file of the game for the page: zh/<path> or generals/<path>, read only, with ranges, for the lobby's origin. */
	private WebResourceResponse gameFile(WebResourceRequest request) {
		Map<String, String> headers = new HashMap<>();
		String origin = ShellBridge.pageOrigin();
		headers.put("Access-Control-Allow-Origin", origin.isEmpty() ? "null" : origin);
		headers.put("Access-Control-Allow-Headers", "Range");
		headers.put("Access-Control-Expose-Headers", "Content-Length, Content-Range");
		headers.put("Cross-Origin-Resource-Policy", "cross-origin");
		if ("OPTIONS".equals(request.getMethod()))
			return new WebResourceResponse("text/plain", null, 204, "No Content", headers, null);
		List<String> segments = request.getUrl().getPathSegments();
		String which = segments.size() >= 2 ? segments.get(0) : "";
		String path = segments.size() >= 2 ? String.join("/", segments.subList(1, segments.size())) : "";
		// A file of the player's zip, read in place: a slice of it.
		long[] zipped = path.isEmpty() || path.contains("..") ? null : GameZip.entry(new File(getExternalFilesDir(null),
			"game/" + ("generals".equals(which) ? "ZH_Generals/" : "") + path).getAbsolutePath());
		File file = zipped != null || path.isEmpty() ? null : ShellBridge.gameFile(which, path);
		if (file == null && zipped == null)
			return new WebResourceResponse("text/plain", null, 404, "Not Found", headers, null);
		try {
			long length = zipped != null ? zipped[1] : file.length();
			long start = 0, end = length - 1;
			int status = 200;
			String reason = "OK";
			String range = request.getRequestHeaders().get("Range");
			if (range == null)
				range = request.getRequestHeaders().get("range");
			if (range != null && range.startsWith("bytes=")) {
				String[] parts = range.substring(6).split("-", 2);
				if (!parts[0].isEmpty())
					start = Long.parseLong(parts[0].trim());
				if (parts.length > 1 && !parts[1].trim().isEmpty())
					end = Math.min(end, Long.parseLong(parts[1].trim()));
				status = 206;
				reason = "Partial Content";
				headers.put("Content-Range", "bytes " + start + "-" + end + "/" + length);
			}
			headers.put("Content-Length", String.valueOf(Math.max(0, end - start + 1)));
			headers.put("Accept-Ranges", "bytes");
			final long count = Math.max(0, end - start + 1);
			if (zipped != null)
				return new WebResourceResponse("application/octet-stream", null, status, reason, headers, GameZip.slice(zipped[0] + start, count));
			FileInputStream in = new FileInputStream(file);
			in.skip(start);
			InputStream bounded = new FilterInputStream(in) {
				long left = count;

				@Override
				public int read() throws IOException {
					if (left <= 0)
						return -1;
					int b = super.read();
					if (b >= 0)
						left--;
					return b;
				}

				@Override
				public int read(byte[] buffer, int offset, int size) throws IOException {
					if (left <= 0)
						return -1;
					int n = super.read(buffer, offset, (int) Math.min(size, left));
					if (n > 0)
						left -= n;
					return n;
				}
			};
			return new WebResourceResponse("application/octet-stream", null, status, reason, headers, bounded);
		} catch (IOException error) {
			return new WebResourceResponse("text/plain", null, 500, "Error", headers, null);
		}
	}

	/** Where the shell's window shows what (EngineHost::Window): the game over the lobby while its match shows. */
	void place(int what) {
		mPlace = what;
		boolean game = what == WINDOW_GAME;
		if (mWebView != null) {
			mWebView.setVisibility(game ? View.GONE : View.VISIBLE);
			if (!game)
				mWebView.requestFocus();
		}
		showTouchKeys();
		// The chat key opened the lobby's line over the game: the keyboard of the screen comes up with it, as on the page,
		// where the lobby opens the line within the touch (touchchat). Here the touch was on the key, not on the page.
		if (what == WINDOW_PAGE && mWebView != null && mChatAt >= 0 && SystemClock.uptimeMillis() - mChatAt < 3000)
			keyboardForChat(0);
		mChatAt = -1;
	}

	/** The keyboard of the screen for the line that the lobby's page focuses, once it has (within two seconds). */
	private void keyboardForChat(int tries) {
		mWebView.evaluateJavascript("(() => { const e = document.activeElement; return !!e && (e.tagName === 'INPUT' "
			+ "|| e.tagName === 'TEXTAREA' || e.isContentEditable); })()", focused -> {
			if ("true".equals(focused)) {
				mWebView.requestFocus();
				InputMethodManager keyboard = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
				if (keyboard != null)
					keyboard.showSoftInput(mWebView, 0);
			} else if (tries < 20 && mPlace == WINDOW_PAGE)
				mHandler.postDelayed(() -> keyboardForChat(tries + 1), 100);
		});
	}

	/** The lobby's words of the help of the keys (commandersNative.setTouchHelp), a JSON object. */
	void setTouchHelp(String texts) {
		mTouchHelp.setTexts(texts);
		try {
			org.json.JSONObject words = new org.json.JSONObject(texts);
			mTouchKeys.setHelpLabel(words.optString("help"));
			Log.i(TAG, "the lobby's words of the help of the keys: " + words.length() + ", \"" + words.optString("help") + "\", "
				+ words.optString("dir", "ltr"));
		} catch (org.json.JSONException ignored) {
		}
	}

	// ---- The game from the player's zip, read in place (GameZip) ----

	/**
	 * The lobby's choice of the game (Shell.cpp's chooseGameFolder): the system's picker of one file, for the player's zip of
	 * the game, never of a folder. Answers at once with "" (no folder): the shell takes the game once the zip is read.
	 */
	String importGame() {
		runOnUiThread(this::pickZip);
		return "";
	}

	private void pickZip() {
		if (mImporting)
			return;
		Intent pick = new Intent(Intent.ACTION_OPEN_DOCUMENT);
		pick.addCategory(Intent.CATEGORY_OPENABLE);
		pick.setType("*/*");
		// Zips as their apps label them, and as files of no known kind, as some file managers label a zip.
		pick.putExtra(Intent.EXTRA_MIME_TYPES, new String[] { "application/zip", "application/x-zip-compressed", "application/x-zip",
			"application/octet-stream" });
		if (Build.VERSION.SDK_INT >= 26)
			pick.putExtra(DocumentsContract.EXTRA_INITIAL_URI,
				Uri.parse("content://com.android.externalstorage.documents/document/primary%3ADownload"));
		try {
			startActivityForResult(pick, REQUEST_ZIP);
		} catch (ActivityNotFoundException missing) {
			showImportPanel();
			importFinished(getString(R.string.import_no_picker));
		}
	}

	@Override
	protected void onActivityResult(int request, int result, Intent data) {
		super.onActivityResult(request, result, data);
		if (request == REQUEST_ZIP && result == RESULT_OK && data != null && data.getData() != null)
			useZip(data.getData());
	}

	/** A zip that the player opened with the app or shared to it: the game as one picked. */
	private void importFrom(Intent intent) {
		if (intent == null)
			return;
		Uri zip = null;
		if (Intent.ACTION_VIEW.equals(intent.getAction()))
			zip = intent.getData();
		else if (Intent.ACTION_SEND.equals(intent.getAction()))
			zip = intent.getParcelableExtra(Intent.EXTRA_STREAM);
		if (zip != null)
			useZip(zip);
	}

	/**
	 * The zip as the game, read where it lies: its permission kept for the next starts when the system lets it be (the
	 * picker's do; a zip opened with the app from some file managers serves this run only), its files checked, and the
	 * shell starts the engine on it. An unpacked copy of an earlier version of the app goes.
	 */
	private void useZip(Uri zip) {
		if (mImporting)
			return;
		mImporting = true;
		showImportPanel();
		mImportText.setText(getString(R.string.import_reading));
		mImportButton.setVisibility(View.GONE);
		final File game = new File(getExternalFilesDir(null), "game");
		new Thread(() -> {
			boolean keep = false;
			try {
				getContentResolver().takePersistableUriPermission(zip, Intent.FLAG_GRANT_READ_URI_PERMISSION);
				keep = true;
			} catch (SecurityException notPersistable) {
				Log.i(TAG, "The zip's permission is for this run only: " + notPersistable.getMessage());
			}
			String problem = GameZip.use(this, zip, game, keep);
			if (problem.isEmpty()) {
				if (!game.isDirectory() || new File(game, "INIZH.big").isFile())
					GameZip.deleteUnpacked(game);
				game.mkdirs();
				ShellBridge.gameImported();
			}
			final String shown = problem.isEmpty() ? null : zipProblem(problem);
			runOnUiThread(() -> importFinished(shown));
		}, "GameZip").start();
	}

	/** What the player reads of why a zip is no game (GameZip.h's words). */
	private String zipProblem(String problem) {
		switch (problem) {
			case "notzip":
				return getString(R.string.import_not_zip);
			case "compressed":
				return getString(R.string.zip_compressed);
			case "nozerohour":
				return getString(R.string.import_no_zero_hour);
			case "nogenerals":
				return getString(R.string.import_no_generals);
			case "damaged":
				return getString(R.string.zip_damaged);
			default:
				return getString(R.string.zip_unreadable);
		}
	}

	/** The zip is the game now (null), or a problem for the player to read. */
	private void importFinished(String problem) {
		mImporting = false;
		if (problem == null) {
			mImportText.setText(getString(R.string.import_done));
			mImportBar.setVisibility(View.GONE);
			mImportButton.setVisibility(View.GONE);
			mHandler.postDelayed(this::hideImportPanel, 1500);
		} else {
			mImportText.setText(problem);
			mImportBar.setVisibility(View.GONE);
			mImportButton.setVisibility(View.VISIBLE);
			mImportButton.setText(getString(R.string.import_ok));
			mImportButton.setOnClickListener(view -> hideImportPanel());
		}
	}

	private void showImportPanel() {
		if (mImportPanel == null) {
			float dp = getResources().getDisplayMetrics().density;
			mImportPanel = new LinearLayout(this);
			mImportPanel.setOrientation(LinearLayout.VERTICAL);
			mImportPanel.setGravity(Gravity.CENTER_HORIZONTAL);
			int pad = Math.round(24 * dp);
			mImportPanel.setPadding(pad, pad, pad, pad);
			GradientDrawable panel = new GradientDrawable();
			panel.setColor(0xF2151A21);
			panel.setCornerRadius(12 * dp);
			panel.setStroke(Math.round(dp), 0xFF2A313B);
			mImportPanel.setBackground(panel);
			mImportPanel.setClickable(true);
			TextView title = new TextView(this);
			title.setText(getString(R.string.import_title));
			title.setTextColor(0xFFF0A641);
			title.setTextSize(20);
			mImportPanel.addView(title);
			mImportText = new TextView(this);
			mImportText.setTextColor(0xFFE9EDF2);
			mImportText.setTextSize(16);
			mImportText.setGravity(Gravity.CENTER_HORIZONTAL);
			mImportText.setPadding(0, Math.round(12 * dp), 0, Math.round(12 * dp));
			mImportPanel.addView(mImportText, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
				LinearLayout.LayoutParams.WRAP_CONTENT));
			mImportBar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
			mImportBar.setMax(1000);
			mImportPanel.addView(mImportBar, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
				LinearLayout.LayoutParams.WRAP_CONTENT));
			mImportButton = new Button(this);
			mImportButton.setTextColor(Color.WHITE);
			LinearLayout.LayoutParams button = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
				LinearLayout.LayoutParams.WRAP_CONTENT);
			button.topMargin = Math.round(12 * dp);
			mImportPanel.addView(mImportButton, button);
			FrameLayout.LayoutParams place = new FrameLayout.LayoutParams(Math.round(460 * dp), FrameLayout.LayoutParams.WRAP_CONTENT,
				Gravity.CENTER);
			mRoot.addView(mImportPanel, place);
		}
		mImportBar.setVisibility(View.VISIBLE);
		mImportBar.setIndeterminate(true);
		mImportPanel.setVisibility(View.VISIBLE);
		mImportPanel.bringToFront();
	}

	private void hideImportPanel() {
		if (mImportPanel != null && !mImporting)
			mImportPanel.setVisibility(View.GONE);
	}

	// ---- The engine ----

	/** The arguments of the engine alone: the game of the app's storage, its user data, its log, the size of the frames. */
	private String[] engineArgs() {
		File storage = getExternalFilesDir(null);
		File game = new File(storage, "game");
		List<String> args = new ArrayList<>(Arrays.asList(
			"--zh", game.getAbsolutePath(),
			"--generals", new File(game, "ZH_Generals").getAbsolutePath(),
			"--language", "english",
			"--log", new File(storage, "engine.log").getAbsolutePath(),
			"--resolution", mGameWidth + "x" + mGameHeight,
			"-userDataDir", new File(storage, "userdata").getAbsolutePath(),
			"-win"));
		Intent intent = getIntent();
		String extra = intent != null ? intent.getStringExtra("engineArgs") : null;
		if (extra != null && !extra.trim().isEmpty())
			args.addAll(Arrays.asList(extra.trim().split("\\s+")));
		// The Community Patch of the app's storage, when it is there and no -mod was given.
		File patch = new File(storage, "patch");
		if (!args.contains("-mod") && patch.isDirectory()) {
			args.add("-mod");
			args.add(patch.getAbsolutePath());
		}
		return args.toArray(new String[0]);
	}

	private void startEngineWhenReady() {
		if (mEngineStarted || !mEngine.connected() || mGameWidth <= 0)
			return;
		mEngineStarted = true;
		Surface current = freshSurface();
		mEngine.surface(current != null && current.isValid() ? current : null);
		mEngine.gameZip(GameZip.descriptor());
		mEngine.start(engineArgs());
	}

	/**
	 * The Surface for an engine that starts. Android does not hear that the process that drew into a SurfaceView ended: the
	 * Surface stays that process's ("already connected"), and the frames of the next one show nowhere. Every engine gets a
	 * Surface of its own: the view makes another when it goes and comes back.
	 */
	private Surface freshSurface() {
		if (mSurfaceUsed) {
			mGameView.setVisibility(View.INVISIBLE);
			mGameView.setVisibility(View.VISIBLE);
		}
		mSurfaceUsed = true;
		return mGameView.getHolder().getSurface();
	}

	/**
	 * The shell starts the engine (ChildProcess::start of PlatformAndroid.cpp, from a thread of the shell): the engine's
	 * process bound, the Surface handed over, the engine started with the shell's arguments. Its pid, or 0.
	 */
	/** Why the last start of the engine failed, for the shell's message (ShellBridge.engineStartError). */
	private volatile String mEngineStartError = "";

	String engineStartError() {
		return mEngineStartError;
	}

	/**
	 * The engine's process for the shell (PlatformAndroid.cpp's ChildProcess): bound, started with the arguments, its pid; 0
	 * when it did not come, with the reason in engineStartError. A slow phone takes its time to load the engine's library,
	 * and a process that the shell has just ended may still be going when the next one is asked for: it waits long, and
	 * binds once more when the first bind brought nothing.
	 */
	int startEngineForShell(String[] args) {
		mEngineStartError = "";
		boolean came = false;
		for (int attempt = 0; attempt < 2 && !came; ++attempt) {
			CountDownLatch connected = new CountDownLatch(1);
			final boolean again = attempt > 0;
			mHandler.post(() -> {
				mEngineConnected = connected;
				if (again)
					mEngine.unbind();
				if (mEngine.connected() && !mEngineStarted)
					connected.countDown();
				else
					mEngine.bind();
			});
			try {
				came = connected.await(again ? 30 : 45, TimeUnit.SECONDS);
			} catch (InterruptedException interrupted) {
				return 0;
			}
			if (!came)
				Log.w(TAG, "The engine's process did not come in time (attempt " + (attempt + 1) + ")");
		}
		if (!came) {
			mEngineStartError = "its process did not come within 75 s";
			return 0;
		}
		return ShellBridge.onMain(() -> {
			if (!mEngine.connected()) {
				mEngineStartError = "its process went before it started";
				return 0;
			}
			if (!mEngine.loadError().isEmpty()) {
				mEngineStartError = "the engine's library did not load on this device: " + mEngine.loadError();
				return 0;
			}
			mEngineStarted = true;
			Surface current = freshSurface();
			mEngine.surface(current != null && current.isValid() ? current : null);
			mEngine.gameZip(GameZip.descriptor());
			// The engine's own arguments first: the folders of the game come from the shell's -setCwd.
			List<String> all = new ArrayList<>(Arrays.asList("--resolution", mGameWidth + "x" + mGameHeight));
			all.addAll(Arrays.asList(args));
			// A test of a debuggable build: more arguments for the engine that the lobby starts (the intent's
			// "engineExtraArgs", say "--modern 0").
			Intent intent = getIntent();
			String extra = intent != null ? intent.getStringExtra("engineExtraArgs") : null;
			if (extra != null && !extra.trim().isEmpty() && debuggable())
				all.addAll(Arrays.asList(extra.trim().split("\\s+")));
			mEngine.start(all.toArray(new String[0]));
			return mEngine.pid();
		}, 10000, 0);
	}

	/** The shell ends the engine's process: its end is not a crash of the app. */
	void engineEnding() {
		mHandler.post(() -> {
			mEngineStarted = false;
			mEngine.unbind();
		});
	}

	@Override
	public void engineConnected(int pid) {
		Log.i(TAG, "The engine's process is up: " + pid);
		if (mEngineOnly)
			startEngineWhenReady();
		else if (mEngineConnected != null)
			mEngineConnected.countDown();
	}

	@Override
	public void engineGone() {
		mHandler.post(() -> {
			if (mEngineOnly) {
				Log.i(TAG, "The engine ended: the app closes");
				finish();
				return;
			}
			// The shell sees the end of its engine (its connection ends) and starts it again when the lobby needs it.
			Log.i(TAG, "The engine's process ended");
			mEngineStarted = false;
			mEngine.unbind();
		});
	}

	// ---- The game's Surface ----

	@Override
	public void surfaceCreated(SurfaceHolder holder) {
	}

	@Override
	public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
		if (mEngineStarted)
			mEngine.surface(holder.getSurface());
		else if (mEngineOnly)
			startEngineWhenReady();
	}

	@Override
	public void surfaceDestroyed(SurfaceHolder holder) {
		mEngine.surface(null);
	}

	// ---- A keyboard of the device: its keys to the engine while the game shows ----

	@Override
	public boolean dispatchKeyEvent(KeyEvent event) {
		// Esc closes the help of the keys where it is open, and goes no further: neither its down nor its up.
		if (event.getKeyCode() == KeyEvent.KEYCODE_ESCAPE) {
			if (event.getAction() == KeyEvent.ACTION_DOWN && mTouchHelp.isOpen()) {
				mTouchHelp.close();
				mEscapeClosedHelp = true;
				return true;
			}
			if (event.getAction() == KeyEvent.ACTION_UP && mEscapeClosedHelp) {
				mEscapeClosedHelp = false;
				return true;
			}
		}
		if ((mPlace == WINDOW_GAME || mEngineOnly) && event.getKeyCode() != KeyEvent.KEYCODE_BACK) {
			int code = KeyCodes.toDik(event.getKeyCode());
			if (code != 0 && (event.getAction() == KeyEvent.ACTION_DOWN || event.getAction() == KeyEvent.ACTION_UP)) {
				if (event.getRepeatCount() == 0) {
					EngineInput input = new EngineInput();
					input.key(code, event.getAction() == KeyEvent.ACTION_DOWN);
					mEngine.input(input.events());
				}
				return true;
			}
		}
		return super.dispatchKeyEvent(event);
	}

	// ---- The fingers ----

	private boolean onGameTouch(MotionEvent event) {
		if (isMouse(event))
			return onMouse(event);
		long now = SystemClock.uptimeMillis();
		int action = event.getActionMasked();
		int index = event.getActionIndex();
		List<TouchGestures.Action> out = new ArrayList<>();
		switch (action) {
			case MotionEvent.ACTION_DOWN:
			case MotionEvent.ACTION_POINTER_DOWN:
				sendTouchMode();
				out.addAll(mGestures.down(event.getPointerId(index), event.getX(index), event.getY(index), now));
				break;
			case MotionEvent.ACTION_MOVE:
				for (int i = 0; i < event.getPointerCount(); i++)
					out.addAll(mGestures.move(event.getPointerId(i), event.getX(i), event.getY(i)));
				break;
			case MotionEvent.ACTION_UP:
			case MotionEvent.ACTION_POINTER_UP:
				out.addAll(mGestures.up(event.getPointerId(index), event.getX(index), event.getY(index), now));
				break;
			case MotionEvent.ACTION_CANCEL:
				for (int i = 0; i < event.getPointerCount(); i++)
					out.addAll(mGestures.cancel(event.getPointerId(i)));
				break;
			default:
				return true;
		}
		run(out);
		return true;
	}

	private void gestureTimer() {
		run(mGestures.timer(SystemClock.uptimeMillis()));
	}

	/**
	 * While the fingers play, the game takes its orders from the left button, as on the engine page (said at every touch:
	 * options that the lobby gives again in the meantime set the setting of the player again); the keys show, and stay for
	 * the next matches until a mouse plays.
	 */
	private void sendTouchMode() {
		mEngine.input(new int[] { EngineInput.TOUCH_MODE, 1, 0, 0, 0, 0 });
		if (!mTouchPlaying) {
			mTouchPlaying = true;
			// The page of the help, ready for its key, a moment after the first touch.
			mHandler.postDelayed(mTouchHelp::prepare, 1000);
		}
		showTouchKeys();
	}

	/** The keys show in a match once a finger played it, and not while the lobby covers it (the page's showTouchKeys). */
	private void showTouchKeys() {
		boolean shown = mTouchPlaying && (mEngineOnly || mPlace == WINDOW_GAME);
		if (!shown) {
			mTouchHelp.close();
			mTouchKeys.releaseHolds();
		}
		mTouchKeys.setVisibility(shown ? View.VISIBLE : View.GONE);
	}

	// ---- A mouse, or a pen: the mouse of the game, as the engine page takes the pointers that are not fingers ----

	static final long DOUBLE_CLICK_MS = 500; // the page's: GetDoubleClickTime of compat/
	static final int MK_SHIFT = 0x04, MK_CONTROL = 0x08;
	private static final int[] MOUSE_BITS = { EngineInput.MK_LBUTTON, EngineInput.MK_RBUTTON, EngineInput.MK_MBUTTON };
	private static final int[] MOUSE_DOWN = { EngineInput.WM_LBUTTONDOWN, EngineInput.WM_RBUTTONDOWN, EngineInput.WM_MBUTTONDOWN };
	private static final int[] MOUSE_UP = { EngineInput.WM_LBUTTONUP, EngineInput.WM_RBUTTONUP, EngineInput.WM_MBUTTONUP };
	private static final int[] MOUSE_DOUBLE = { EngineInput.WM_LBUTTONDBLCLK, 0x0206, 0x0209 }; // WM_RBUTTONDBLCLK, WM_MBUTTONDBLCLK
	private int mMouseButtons;
	private final long[] mMouseDownAt = { -1, -1, -1 };
	private final float[] mMouseDownX = new float[3];
	private final float[] mMouseDownY = new float[3];

	private static boolean isMouse(MotionEvent event) {
		int tool = event.getToolType(event.getActionIndex());
		return tool == MotionEvent.TOOL_TYPE_MOUSE || tool == MotionEvent.TOOL_TYPE_STYLUS || tool == MotionEvent.TOOL_TYPE_ERASER
			|| event.isFromSource(InputDevice.SOURCE_MOUSE);
	}

	/** The buttons of the game that a mouse or a pen holds now: a pen's tip on the screen is the left button, its barrel the right. */
	private static int mouseButtons(MotionEvent event) {
		int action = event.getActionMasked();
		if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL)
			return 0;
		int state = event.getButtonState();
		int tool = event.getToolType(event.getActionIndex());
		int buttons = 0;
		if (tool == MotionEvent.TOOL_TYPE_STYLUS || tool == MotionEvent.TOOL_TYPE_ERASER) {
			buttons |= EngineInput.MK_LBUTTON;
			if ((state & (MotionEvent.BUTTON_STYLUS_PRIMARY | MotionEvent.BUTTON_SECONDARY)) != 0)
				buttons |= EngineInput.MK_RBUTTON;
			return buttons;
		}
		if ((state & MotionEvent.BUTTON_PRIMARY) != 0)
			buttons |= EngineInput.MK_LBUTTON;
		if ((state & MotionEvent.BUTTON_SECONDARY) != 0)
			buttons |= EngineInput.MK_RBUTTON;
		if ((state & MotionEvent.BUTTON_TERTIARY) != 0)
			buttons |= EngineInput.MK_MBUTTON;
		// A pad of a laptop that taps without a button: the left one.
		if (buttons == 0 && action == MotionEvent.ACTION_DOWN)
			buttons = EngineInput.MK_LBUTTON;
		return buttons;
	}

	private static int modifiers(MotionEvent event) {
		int meta = event.getMetaState();
		return ((meta & KeyEvent.META_SHIFT_ON) != 0 ? MK_SHIFT : 0) | ((meta & KeyEvent.META_CTRL_ON) != 0 ? MK_CONTROL : 0);
	}

	/**
	 * A mouse or a pen on the game, as the page's pointer events: each button that comes down or up as its message of
	 * Windows (a second press near the first within the double click time a double click), the moves with the buttons held;
	 * a press takes the game from the fingers (the page's touchMode(false)), and their keys go.
	 */
	private boolean onMouse(MotionEvent event) {
		int action = event.getActionMasked();
		int index = event.getActionIndex();
		float viewX = event.getX(index), viewY = event.getY(index);
		int buttons = mouseButtons(event);
		int[] at = gamePosition(viewX, viewY);
		int modifiers = modifiers(event);
		float near = 4 * getResources().getDisplayMetrics().density;
		EngineInput input = new EngineInput();
		for (int b = 0; b < MOUSE_BITS.length; b++) {
			int bit = MOUSE_BITS[b];
			boolean was = (mMouseButtons & bit) != 0, now = (buttons & bit) != 0;
			if (now && !was) {
				mouseMode();
				long t = event.getEventTime();
				boolean twice = mMouseDownAt[b] >= 0 && t - mMouseDownAt[b] < DOUBLE_CLICK_MS && Math.abs(viewX - mMouseDownX[b]) < near
					&& Math.abs(viewY - mMouseDownY[b]) < near;
				mMouseDownAt[b] = twice ? -1 : t;
				mMouseDownX[b] = viewX;
				mMouseDownY[b] = viewY;
				mMouseButtons |= bit;
				input.mouse(twice ? MOUSE_DOUBLE[b] : MOUSE_DOWN[b], at[0], at[1], mMouseButtons | modifiers);
			} else if (!now && was) {
				mMouseButtons &= ~bit;
				input.mouse(MOUSE_UP[b], at[0], at[1], mMouseButtons | modifiers);
			}
		}
		if (action == MotionEvent.ACTION_MOVE)
			input.mouse(EngineInput.WM_MOUSEMOVE, at[0], at[1], mMouseButtons | modifiers);
		else if (action == MotionEvent.ACTION_CANCEL)
			input.mouseOutside();
		mEngine.input(input.events());
		return true;
	}

	/** A mouse or a pen over the game without a button: the cursor moves; the wheel. */
	private boolean onGameHover(MotionEvent event) {
		int action = event.getActionMasked();
		if (action != MotionEvent.ACTION_HOVER_MOVE && action != MotionEvent.ACTION_HOVER_ENTER && action != MotionEvent.ACTION_SCROLL)
			return false;
		int[] at = gamePosition(event.getX(), event.getY());
		EngineInput input = new EngineInput();
		if (action == MotionEvent.ACTION_SCROLL) {
			float wheel = event.getAxisValue(MotionEvent.AXIS_VSCROLL);
			if (wheel == 0)
				return false;
			input.wheel(at[0], at[1], mMouseButtons | modifiers(event), wheel > 0 ? 120 : -120);
		} else
			input.mouse(EngineInput.WM_MOUSEMOVE, at[0], at[1], mMouseButtons | modifiers(event));
		mEngine.input(input.events());
		return true;
	}

	/** A mouse plays: the game takes its orders as the player's options say again, and the keys of the fingers go. */
	private void mouseMode() {
		if (!mTouchPlaying)
			return;
		mTouchPlaying = false;
		mEngine.input(new int[] { EngineInput.TOUCH_MODE, 0, 0, 0, 0, 0 });
		showTouchKeys();
	}

	/** A point of the view in the pixels of the game, as the page's gamePosition: rounded down, within the game. */
	private int[] gamePosition(float viewX, float viewY) {
		float width = mGameView.getWidth() > 0 ? mGameView.getWidth() : mGameWidth;
		float height = mGameView.getHeight() > 0 ? mGameView.getHeight() : mGameHeight;
		int x = (int) Math.floor(viewX * mGameWidth / width);
		int y = (int) Math.floor(viewY * mGameHeight / height);
		return new int[] { Math.max(0, Math.min(mGameWidth - 1, x)), Math.max(0, Math.min(mGameHeight - 1, y)) };
	}

	/** What the gestures did, as the engine page's runTouch sends it to its worker. */
	private void run(List<TouchGestures.Action> actions) {
		EngineInput input = new EngineInput();
		for (TouchGestures.Action a : actions) {
			int[] at = gamePosition(a.x, a.y);
			int x = at[0], y = at[1];
			switch (a.type) {
				case TouchGestures.MOVE: input.mouse(EngineInput.WM_MOUSEMOVE, x, y, 0); break;
				case TouchGestures.LEFT_DOWN: input.mouse(EngineInput.WM_LBUTTONDOWN, x, y, EngineInput.MK_LBUTTON); break;
				case TouchGestures.LEFT_DOUBLE: input.mouse(EngineInput.WM_LBUTTONDBLCLK, x, y, EngineInput.MK_LBUTTON); break;
				case TouchGestures.DRAG: input.mouse(EngineInput.WM_MOUSEMOVE, x, y, EngineInput.MK_LBUTTON); break;
				case TouchGestures.LEFT_UP: input.mouse(EngineInput.WM_LBUTTONUP, x, y, 0); break;
				case TouchGestures.RIGHT_CLICK:
					input.mouse(EngineInput.WM_RBUTTONDOWN, x, y, EngineInput.MK_RBUTTON);
					input.mouse(EngineInput.WM_RBUTTONUP, x, y, 0);
					break;
				case TouchGestures.PAN: {
					int[] to = gamePosition(a.toX, a.toY);
					input.cameraPan(x, y, to[0], to[1]);
					break;
				}
				case TouchGestures.ZOOM: input.cameraZoom(a.factor); break;
				case TouchGestures.OUTSIDE: input.mouseOutside(); break;
			}
		}
		mEngine.input(input.events());
		mHandler.removeCallbacks(mGestureTimer);
		long at = mGestures.nextTimer();
		if (at >= 0)
			mHandler.postAtTime(mGestureTimer, at);
	}
}
