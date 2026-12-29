package net.commandersonline.app;

import android.app.Service;
import android.content.Intent;
import android.os.Binder;
import android.os.IBinder;
import android.os.Parcel;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.util.Log;
import android.view.Surface;

/**
 * The engine of the game, in a process of its own (":engine", AndroidManifest.xml), as CommandersEngine.exe runs under the
 * desktop shell: the shell binds it, starts the engine with its arguments, hands it the Surface of its SurfaceView and the
 * player's input, and starts the process again when it ends (docs/android/PLAN.md). The engine talks to the shell's
 * EngineHost over loopback TCP with LobbyFrontend's messages, as on the desktop.
 */
public final class EngineService extends Service {
	static final String TAG = "CommandersEngine";

	/** The calls of the Binder (EngineLink is the other side). */
	static final int CALL_START = IBinder.FIRST_CALL_TRANSACTION;
	static final int CALL_SURFACE = IBinder.FIRST_CALL_TRANSACTION + 1;
	static final int CALL_INPUT = IBinder.FIRST_CALL_TRANSACTION + 2;
	static final int CALL_PID = IBinder.FIRST_CALL_TRANSACTION + 3;
	/** The player's zip of the game, read in place (GameZip.h): its descriptor, before the start. */
	static final int CALL_GAME_ZIP = IBinder.FIRST_CALL_TRANSACTION + 4;
	static final String DESCRIPTOR = "net.commandersonline.app.Engine";

	private static boolean sLoaded;
	private static boolean sStarted;
	/** Why the engine's library did not load, for the shell's message; "" when it did. */
	private static String sLoadError = "";

	private final Binder mBinder = new Binder() {
		@Override
		protected boolean onTransact(int code, Parcel data, Parcel reply, int flags) {
			if (code < FIRST_CALL_TRANSACTION || code > LAST_CALL_TRANSACTION)
				return false;
			data.enforceInterface(DESCRIPTOR);
			switch (code) {
				case CALL_START:
					start(data.createStringArray());
					break;
				case CALL_SURFACE:
					Surface surface = data.readInt() != 0 ? Surface.CREATOR.createFromParcel(data) : null;
					if (sLoaded)
						nativeSetSurface(surface);
					break;
				case CALL_INPUT:
					int[] events = data.createIntArray();
					if (sLoaded && sStarted && events != null)
						nativeInput(events);
					break;
				case CALL_PID:
					break;
				case CALL_GAME_ZIP:
					ParcelFileDescriptor zip = data.readInt() != 0 ? ParcelFileDescriptor.CREATOR.createFromParcel(data) : null;
					if (sLoaded && !sStarted)
						nativeSetGameZip(zip != null ? zip.detachFd() : -1);
					else if (zip != null) {
						try {
							zip.close();
						} catch (java.io.IOException ignored) {
						}
					}
					break;
				default:
					return false;
			}
			if (reply != null) {
				reply.writeInt(Process.myPid());
				reply.writeString(sLoaded ? "" : sLoadError);
			}
			return true;
		}
	};

	@Override
	public void onCreate() {
		super.onCreate();
		EngineFonts.init(this);
		try {
			System.loadLibrary("commanders");
			sLoaded = true;
		} catch (Throwable error) {
			Log.e(TAG, "The engine's library did not load", error);
			sLoadError = String.valueOf(error.getMessage() != null ? error.getMessage() : error);
		}
	}

	@Override
	public IBinder onBind(Intent intent) {
		return mBinder;
	}

	private static synchronized void start(String[] args) {
		if (!sLoaded || sStarted || args == null)
			return;
		sStarted = true;
		Log.i(TAG, "The engine starts: " + String.join(" ", args));
		nativeStart(args);
	}

	/** The engine's thread ended (AndroidJni.cpp): its process goes, which the shell sees as the end of its engine. */
	static void engineEnded(int code) {
		Log.i(TAG, "The engine ended with " + code + ": its process ends");
		Process.killProcess(Process.myPid());
	}

	private static native void nativeStart(String[] args);
	private static native void nativeSetSurface(Surface surface);
	private static native void nativeInput(int[] events);
	private static native void nativeSetGameZip(int fd);
}
