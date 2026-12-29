package net.commandersonline.app;

import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.system.ErrnoException;
import android.system.Os;

import java.io.File;
import java.io.FileDescriptor;
import java.io.IOException;
import java.io.InputStream;
import java.util.Locale;
import java.util.Random;

/**
 * The player's zip of the game, read in place as on iPhone and iPad (android/common/GameZip.h): the one file the player
 * picked, or opened with the app, stays where it lies. The app keeps the permission to read it (persisted from the
 * system's picker) and one descriptor of it, from which the shell reads the game folder, and which goes to the engine's
 * process at each start. Nothing of it is copied. A zip that cannot be read any more (moved, deleted, its permission gone)
 * is forgotten, and the lobby asks for it again.
 */
final class GameZip {
	private static final String PREFERENCES = "game";
	private static final String KEY = "zip";
	private static ParcelFileDescriptor sZip;

	private GameZip() {
	}

	static synchronized ParcelFileDescriptor descriptor() {
		return sZip;
	}

	static synchronized boolean active() {
		return sZip != null;
	}

	/**
	 * The zip as the game folder: "" when it is the game now, else why not, in GameZip.h's words ("compressed",
	 * "nozerohour", ...) or "unreadable". keep: whether it comes again at the next start (its permission was persisted).
	 */
	static String use(Context context, Uri uri, File gameFolder, boolean keep) {
		ParcelFileDescriptor zip;
		try {
			zip = context.getContentResolver().openFileDescriptor(uri, "r");
		} catch (Exception error) {
			return "unreadable";
		}
		if (zip == null)
			return "unreadable";
		gameFolder.mkdirs();
		String problem = ShellBridge.nativeSetGameZip(zip.getFd(), gameFolder.getAbsolutePath());
		if (problem == null || !problem.isEmpty()) {
			close(zip);
			return problem != null ? problem : "unreadable";
		}
		synchronized (GameZip.class) {
			close(sZip);
			sZip = zip;
		}
		SharedPreferences.Editor editor = preferences(context).edit();
		if (keep)
			editor.putString(KEY, uri.toString());
		else
			editor.remove(KEY);
		editor.apply();
		return "";
	}

	/** The zip of the last start as the game again: "" when it is, or none was kept; else why not (it is then forgotten). */
	static String restore(Context context, File gameFolder) {
		String kept = preferences(context).getString(KEY, null);
		if (kept == null)
			return "";
		String problem = use(context, Uri.parse(kept), gameFolder, true);
		if (!problem.isEmpty())
			preferences(context).edit().remove(KEY).apply();
		return problem;
	}

	/** Where a file of the game folder lies in the zip ({ offset, size }), or null. */
	static long[] entry(String path) {
		return active() ? ShellBridge.nativeGameZipEntry(path) : null;
	}

	/** count bytes of the zip from an offset, for the lobby's page. */
	static InputStream slice(long offset, long count) {
		final ParcelFileDescriptor zip = descriptor();
		if (zip == null)
			return null;
		final FileDescriptor fd = zip.getFileDescriptor();
		return new InputStream() {
			long at = offset;
			long left = count;

			@Override
			public int read() throws IOException {
				byte[] one = new byte[1];
				return read(one, 0, 1) == 1 ? one[0] & 0xff : -1;
			}

			@Override
			public int read(byte[] buffer, int from, int size) throws IOException {
				if (left <= 0)
					return -1;
				try {
					int got = Os.pread(fd, buffer, from, (int) Math.min(size, left), at);
					if (got <= 0)
						return -1;
					at += got;
					left -= got;
					return got;
				} catch (ErrnoException error) {
					throw new IOException(error);
				}
			}
		};
	}

	/**
	 * A debuggable build's measure of reading the zip in place against a file of the app's own storage: random reads of
	 * 1 KiB, 64 KiB and 1 MiB with pread, and 512 MiB read in order, through each descriptor. Lines for the shell's log.
	 */
	static String bench(File copy) {
		StringBuilder out = new StringBuilder();
		ParcelFileDescriptor zip = descriptor();
		if (zip != null)
			out.append("the zip in place: ").append(benchOne(zip.getFileDescriptor(), zip.getStatSize())).append('\n');
		if (copy != null && copy.isFile()) {
			try (ParcelFileDescriptor file = ParcelFileDescriptor.open(copy, ParcelFileDescriptor.MODE_READ_ONLY)) {
				out.append("a file of the app's storage (").append(copy.getName()).append("): ")
					.append(benchOne(file.getFileDescriptor(), copy.length())).append('\n');
			} catch (IOException error) {
				out.append("the copy could not be read: ").append(error.getMessage()).append('\n');
			}
		}
		return out.toString();
	}

	private static String benchOne(FileDescriptor fd, long size) {
		StringBuilder out = new StringBuilder();
		Random random = new Random(1);
		int[][] sizes = { { 1 << 10, 2000 }, { 64 << 10, 400 }, { 1 << 20, 100 } };
		byte[] buffer = new byte[1 << 20];
		try {
			for (int[] test : sizes) {
				long start = SystemClock.elapsedRealtimeNanos();
				for (int i = 0; i < test[1]; ++i) {
					long at = (long) (random.nextDouble() * Math.max(1, size - test[0]));
					Os.pread(fd, buffer, 0, test[0], at);
				}
				double seconds = (SystemClock.elapsedRealtimeNanos() - start) / 1e9;
				out.append(String.format(Locale.ROOT, "%d KiB random: %.0f us a read, %.1f MB/s; ", test[0] >> 10,
					seconds * 1e6 / test[1], test[0] * (double) test[1] / seconds / 1e6));
			}
			long total = Math.min(size, 512L << 20);
			long from = Math.max(0, (size - total) / 2);
			long start = SystemClock.elapsedRealtimeNanos();
			for (long done = 0; done < total; ) {
				int got = Os.pread(fd, buffer, 0, (int) Math.min(buffer.length, total - done), from + done);
				if (got <= 0)
					break;
				done += got;
			}
			double seconds = (SystemClock.elapsedRealtimeNanos() - start) / 1e9;
			out.append(String.format(Locale.ROOT, "%d MiB in order: %.1f MB/s", total >> 20, total / seconds / 1e6));
		} catch (ErrnoException | java.io.InterruptedIOException error) {
			out.append("read failed: ").append(error.getMessage());
		}
		return out.toString();
	}

	private static SharedPreferences preferences(Context context) {
		return context.getSharedPreferences(PREFERENCES, Context.MODE_PRIVATE);
	}

	private static void close(ParcelFileDescriptor zip) {
		if (zip == null)
			return;
		try {
			zip.close();
		} catch (IOException ignored) {
		}
	}

	/** The files of an earlier unpacked copy of the game, which a zip read in place makes needless. */
	static void deleteUnpacked(File gameFolder) {
		File[] children = gameFolder.listFiles();
		if (children == null)
			return;
		for (File child : children)
			deleteTree(child);
	}

	private static void deleteTree(File file) {
		if (file.isDirectory()) {
			File[] children = file.listFiles();
			if (children != null)
				for (File child : children)
					deleteTree(child);
		}
		file.delete();
	}
}
