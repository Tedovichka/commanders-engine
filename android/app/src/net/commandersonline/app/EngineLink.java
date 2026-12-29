package net.commandersonline.app;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.IBinder;
import android.os.Parcel;
import android.os.RemoteException;
import android.util.Log;
import android.view.Surface;

/**
 * The shell's side of EngineService: it binds the engine's process with the priority of the shell (BIND_IMPORTANT), so
 * that Android keeps the engine while the shell shows, starts the engine with its arguments, and hands it the Surface and
 * the player's input. Calls go one way; the engine takes them at its next frame.
 */
final class EngineLink implements ServiceConnection {
	interface Listener {
		/** The engine's process is up and bound. */
		void engineConnected(int pid);
		/** The engine's process ended (the engine quit, crashed or was ended). */
		void engineGone();
	}

	private final Context mContext;
	private final Listener mListener;
	private IBinder mBinder;
	private int mPid;
	private String mLoadError = "";
	private boolean mBound;

	EngineLink(Context context, Listener listener) {
		mContext = context;
		mListener = listener;
	}

	void bind() {
		if (mBound)
			return;
		Intent intent = new Intent(mContext, EngineService.class);
		mBound = mContext.bindService(intent, this, Context.BIND_AUTO_CREATE | Context.BIND_IMPORTANT);
	}

	void unbind() {
		if (!mBound)
			return;
		mContext.unbindService(this);
		mBound = false;
		mBinder = null;
	}

	boolean connected() {
		return mBinder != null;
	}

	int pid() {
		return mPid;
	}

	/** Why the engine's library did not load in its process, "" when it did. */
	String loadError() {
		return mLoadError;
	}

	@Override
	public void onServiceConnected(ComponentName name, IBinder binder) {
		mBinder = binder;
		try {
			binder.linkToDeath(() -> {
				Log.i(EngineService.TAG, "The engine's process ended");
				mBinder = null;
				mListener.engineGone();
			}, 0);
		} catch (RemoteException gone) {
			mBinder = null;
			mListener.engineGone();
			return;
		}
		mPid = callPid();
		mListener.engineConnected(mPid);
	}

	@Override
	public void onServiceDisconnected(ComponentName name) {
		mBinder = null;
	}

	/** The engine's process: its pid and why its library did not load, from one synchronous call. */
	private int callPid() {
		IBinder binder = mBinder;
		if (binder == null)
			return 0;
		Parcel data = Parcel.obtain();
		Parcel reply = Parcel.obtain();
		try {
			data.writeInterfaceToken(EngineService.DESCRIPTOR);
			binder.transact(EngineService.CALL_PID, data, reply, 0);
			int pid = reply.readInt();
			String error = reply.dataAvail() > 0 ? reply.readString() : "";
			mLoadError = error != null ? error : "";
			return pid;
		} catch (RemoteException gone) {
			return 0;
		} finally {
			data.recycle();
			reply.recycle();
		}
	}

	/** The player's zip of the game for the engine's process, or none: its descriptor goes over Binder, before the start. */
	void gameZip(android.os.ParcelFileDescriptor zip) {
		call(EngineService.CALL_GAME_ZIP, data -> {
			if (zip != null) {
				data.writeInt(1);
				zip.writeToParcel(data, 0);
			} else
				data.writeInt(0);
		}, false);
	}

	void start(String[] args) {
		call(EngineService.CALL_START, data -> data.writeStringArray(args), false);
	}

	/** The Surface of the game, or none: synchronous, so that the engine has it before the shell goes on. */
	void surface(Surface surface) {
		call(EngineService.CALL_SURFACE, data -> {
			if (surface != null && surface.isValid()) {
				data.writeInt(1);
				surface.writeToParcel(data, 0);
			} else
				data.writeInt(0);
		}, false);
	}

	void input(int[] events) {
		if (events.length > 0)
			call(EngineService.CALL_INPUT, data -> data.writeIntArray(events), true);
	}

	private interface Writer {
		void write(Parcel data);
	}

	/** The pid of the engine's process from a synchronous call; 0 for one way or when it is gone. */
	private int call(int code, Writer writer, boolean oneWay) {
		IBinder binder = mBinder;
		if (binder == null)
			return 0;
		Parcel data = Parcel.obtain();
		Parcel reply = oneWay ? null : Parcel.obtain();
		try {
			data.writeInterfaceToken(EngineService.DESCRIPTOR);
			if (writer != null)
				writer.write(data);
			binder.transact(code, data, reply, oneWay ? IBinder.FLAG_ONEWAY : 0);
			return reply != null ? reply.readInt() : 0;
		} catch (RemoteException gone) {
			return 0;
		} finally {
			data.recycle();
			if (reply != null)
				reply.recycle();
		}
	}
}
