package net.commandersonline.app;

import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.webkit.WebMessage;
import android.webkit.WebMessagePort;

import org.json.JSONObject;

import java.io.File;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

/**
 * What the shell of native/shell (libshell.so, android/shell) reaches of Java: the lobby's WebView and its message port, the
 * Activity's window, HTTP, the WebSocket of the game tunnel, and the engine's process. Static methods, called from the shell's
 * threads; the WebView's own work goes to the main thread.
 */
final class ShellBridge {
	static final String TAG = "CommandersShell";

	private static ShellActivity sActivity;
	private static final Handler sMain = new Handler(Looper.getMainLooper());
	private static volatile String sPageOrigin = "";
	private static volatile String[] sOrigins = new String[0];
	private static WebMessagePort sPort;
	private static volatile File sZeroHour;
	private static volatile File sGenerals;
	private static boolean sLoaded;
	private static volatile String sTouchHelp;

	static boolean load() {
		if (sLoaded)
			return true;
		try {
			System.loadLibrary("shell");
			sLoaded = true;
		} catch (Throwable error) {
			Log.e(TAG, "The shell's library did not load", error);
		}
		return sLoaded;
	}

	static void attach(ShellActivity activity) {
		sActivity = activity;
		String texts = sTouchHelp;
		if (texts != null)
			sMain.post(() -> activity.setTouchHelp(texts));
	}

	static void detach(ShellActivity activity) {
		if (sActivity == activity)
			sActivity = null;
	}

	static ShellActivity activity() {
		return sActivity;
	}

	// ---- The page ----

	static void pageStarted(String url) {
		sPageOrigin = originOf(url);
		sPort = null;
	}

	static String originOf(String url) {
		try {
			Uri uri = Uri.parse(url);
			if (uri.getScheme() == null || uri.getHost() == null)
				return "";
			int port = uri.getPort();
			return uri.getScheme() + "://" + uri.getHost() + (port > 0 ? ":" + port : "");
		} catch (Exception error) {
			return "";
		}
	}

	static boolean allowedOrigin(String origin) {
		for (String allowed : sOrigins)
			if (allowed.equals(origin))
				return true;
		return false;
	}

	/** The page's bridge asks for its port: the main frame of an allowed origin gets one, and its calls come over it. */
	static void ready() {
		sMain.post(() -> {
			ShellActivity activity = sActivity;
			if (activity == null || activity.webView() == null || !allowedOrigin(sPageOrigin))
				return;
			WebMessagePort[] ports = activity.webView().createWebMessageChannel();
			sPort = ports[0];
			sPort.setWebMessageCallback(new WebMessagePort.WebMessageCallback() {
				@Override
				public void onMessage(WebMessagePort port, WebMessage message) {
					if (port != sPort)
						return;
					try {
						JSONObject call = new JSONObject(message.getData());
						nativeCall(call.getString("id"), call.getString("name"), call.getJSONArray("params").toString());
					} catch (Exception error) {
						Log.w(TAG, "A call of the page could not be read", error);
					}
				}
			});
			activity.webView().postWebMessage(new WebMessage("commanders-port", new WebMessagePort[] { ports[1] }), Uri.parse(sPageOrigin));
		});
	}

	static String bridgeScript() {
		return sLoaded ? nativeBridgeScript() : "";
	}

	// ---- Called by the shell (webview::webview of android/shell) ----

	static void navigate(String url) {
		sMain.post(() -> {
			if (sActivity != null && sActivity.webView() != null)
				sActivity.webView().loadUrl(url);
		});
	}

	static void setHtml(String html) {
		sMain.post(() -> {
			if (sActivity != null && sActivity.webView() != null)
				sActivity.webView().loadDataWithBaseURL(null, html, "text/html", "UTF-8", null);
		});
	}

	static void evaluate(String js) {
		sMain.post(() -> {
			if (sActivity != null && sActivity.webView() != null && allowedOrigin(sPageOrigin))
				sActivity.webView().evaluateJavascript(js, null);
		});
	}

	static void resolve(String id, int status, String result) {
		sMain.post(() -> {
			WebMessagePort port = sPort;
			if (port == null)
				return;
			try {
				JSONObject answer = new JSONObject();
				answer.put("id", id);
				answer.put("status", status);
				answer.put("result", result);
				port.postMessage(new WebMessage(answer.toString()));
			} catch (Exception error) {
				Log.w(TAG, "An answer to the page could not be sent", error);
			}
		});
	}

	static void post() {
		sMain.post(ShellBridge::nativeRunDispatched);
	}

	static void finish() {
		sMain.post(() -> {
			if (sActivity != null)
				sActivity.finish();
		});
	}

	// ---- Called by the shell's window (WindowAndroid.cpp) ----

	static void setUp(String[] origins, boolean debug) {
		sOrigins = origins;
		sMain.post(() -> android.webkit.WebView.setWebContentsDebuggingEnabled(debug));
	}

	static String pageOrigin() {
		return sPageOrigin;
	}

	static void mapGameFiles(String zeroHour, String generals) {
		sZeroHour = zeroHour.isEmpty() ? null : new File(zeroHour);
		sGenerals = generals.isEmpty() ? null : new File(generals);
	}

	/** The address under which the page fetches the files of the game (ShellActivity's virtual host). */
	static String gameFilesBase(String which) {
		return ShellActivity.GAME_FILES_ORIGIN + "/" + which + "/";
	}

	/** A file of the game for the page, read only: zh/<path> or generals/<path>; null when it is not one. */
	static File gameFile(String which, String path) {
		File root = "generals".equals(which) ? sGenerals : sZeroHour;
		if (root == null || path.contains("..") || path.startsWith("/"))
			return null;
		File file = new File(root, path);
		return file.isFile() ? file : null;
	}

	/** The lobby's words of the help of the keys of the fingers (commandersNative.setTouchHelp): a JSON object. */
	static void setTouchHelp(String texts) {
		sTouchHelp = texts;
		sMain.post(() -> {
			if (sActivity != null)
				sActivity.setTouchHelp(texts);
		});
	}

	static void place(int what) {
		sMain.post(() -> {
			if (sActivity != null)
				sActivity.place(what);
		});
	}

	static int[] gameSize() {
		ShellActivity activity = sActivity;
		return activity != null ? activity.gameSize() : new int[] { 1280, 720 };
	}

	static String dataFolder() {
		ShellActivity activity = sActivity;
		File base = activity != null ? activity.getExternalFilesDir(null) : null;
		return base != null ? new File(base, "shell").getAbsolutePath() : "";
	}

	/** The game brought into the app's storage through the system's pickers: the folder of the copy, or "". */
	static String chooseFolder() {
		ShellActivity activity = sActivity;
		return activity != null ? activity.importGame() : "";
	}

	// ---- The engine's process (EngineService in :engine) ----

	static int engineStart(String[] args) {
		ShellActivity activity = sActivity;
		return activity != null ? activity.startEngineForShell(args) : 0;
	}

	/** Whether the engine's process ended, within the time. */
	static boolean engineWait(int pid, int ms) {
		long until = System.currentTimeMillis() + Math.max(0, ms);
		do {
			if (!alive(pid))
				return true;
			if (ms <= 0)
				return false;
			try {
				Thread.sleep(20);
			} catch (InterruptedException interrupted) {
				return false;
			}
		} while (System.currentTimeMillis() < until);
		return !alive(pid);
	}

	/**
	 * Whether a process of the app is there: the signal 0, which tests without sending. Not /proc/<pid>: Android hides the
	 * processes of an app that is not debuggable there, its own ones too, and the shell then took a release build's engine
	 * for ended as soon as it started (15 Nov 2026, a player's "the engine's process did not start").
	 */
	private static boolean alive(int pid) {
		try {
			android.system.Os.kill(pid, 0);
			return true;
		} catch (android.system.ErrnoException error) {
			return error.errno != android.system.OsConstants.ESRCH;
		}
	}

	/** Why the last start of the engine failed, "" when none did. */
	static String engineStartError() {
		ShellActivity activity = sActivity;
		return activity != null ? activity.engineStartError() : "the app's window is gone";
	}

	static void engineTerminate(int pid) {
		ShellActivity activity = sActivity;
		if (activity != null)
			activity.engineEnding();
		android.os.Process.killProcess(pid);
	}

	// ---- HTTP: the body goes to the shell piece by piece (nativeHttpChunk) ----

	static String httpGet(String address, String[] headers, long receiver) {
		HttpURLConnection connection = null;
		int status = 0;
		try {
			connection = (HttpURLConnection) new URL(address).openConnection();
			connection.setConnectTimeout(15000);
			connection.setReadTimeout(60000);
			connection.setRequestProperty("User-Agent", "CommandersOnline-Shell/1 (Android)");
			for (int i = 0; i + 1 < headers.length; i += 2)
				connection.setRequestProperty(headers[i], headers[i + 1]);
			status = connection.getResponseCode();
			long total = connection.getContentLengthLong();
			InputStream in = status >= 400 ? connection.getErrorStream() : connection.getInputStream();
			if (in != null) {
				byte[] chunk = new byte[256 * 1024];
				int read;
				try {
					while ((read = in.read(chunk)) > 0)
						if (!nativeHttpChunk(receiver, chunk, read, status, total))
							return status + "\ncancelled";
				} finally {
					in.close();
				}
			}
			nativeHttpChunk(receiver, chunk0(), 0, status, total);
			return status + "\n";
		} catch (Exception error) {
			return status + "\nthe request of " + address + " failed: " + error;
		} finally {
			if (connection != null)
				connection.disconnect();
		}
	}

	private static byte[] chunk0() {
		return new byte[0];
	}

	// ---- The WebSocket of the game tunnel (ShellWebSocket) ----

	static long webSocketOpen(String url, int timeoutMs, String pin, String[] headers, String[] error) {
		return ShellWebSocket.open(url, timeoutMs, pin, headers, error);
	}

	static boolean webSocketSend(long handle, byte[] data) {
		ShellWebSocket socket = ShellWebSocket.of(handle);
		return socket != null && socket.send(data);
	}

	static byte[] webSocketReceive(long handle) {
		ShellWebSocket socket = ShellWebSocket.of(handle);
		return socket != null ? socket.receive() : null;
	}

	static void webSocketClose(long handle) {
		ShellWebSocket.close(handle);
	}

	// ---- The shell ----

	static native void nativeStart(String url, String game, String userData, int width, int height, boolean debug);
	static native String nativeBridgeScript();
	static native void nativeCall(String id, String name, String request);
	static native void nativeRunDispatched();
	static native boolean nativeHttpChunk(long receiver, byte[] data, int length, int status, long total);
	static native void nativeGameImported();
	static native void nativeLog(String line);
	static native String nativeSetGameZip(int fd, String gameFolder);
	static native long[] nativeGameZipEntry(String path);

	/** The player's zip of the game is the game folder now (GameZip): the shell starts the engine on it. */
	static void gameImported() {
		if (sLoaded)
			nativeGameImported();
	}

	/** Runs the work on the main thread and waits for its answer, from a thread of the shell. */
	static <T> T onMain(java.util.concurrent.Callable<T> work, long timeoutMs, T otherwise) {
		if (Looper.myLooper() == Looper.getMainLooper()) {
			try {
				return work.call();
			} catch (Exception error) {
				return otherwise;
			}
		}
		AtomicReference<T> result = new AtomicReference<>(otherwise);
		CountDownLatch done = new CountDownLatch(1);
		sMain.post(() -> {
			try {
				result.set(work.call());
			} catch (Exception error) {
				Log.w(TAG, "Work on the main thread failed", error);
			}
			done.countDown();
		});
		try {
			done.await(timeoutMs, TimeUnit.MILLISECONDS);
		} catch (InterruptedException interrupted) {
			return otherwise;
		}
		return result.get();
	}
}
