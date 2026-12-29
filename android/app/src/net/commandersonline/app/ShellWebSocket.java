package net.commandersonline.app;

import android.net.Uri;

import java.io.BufferedInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.security.cert.Certificate;
import java.security.cert.X509Certificate;
import java.util.Base64;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.atomic.AtomicLong;

import javax.net.ssl.HostnameVerifier;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;
import javax.net.ssl.TrustManager;
import javax.net.ssl.X509TrustManager;

/**
 * The WebSocket of the game tunnel (GameTunnel.cpp of native/shell, through shell::WebSocket of PlatformAndroid.cpp): the
 * framework has no client of its own, so this is one, RFC 6455 over a Socket or an SSLSocket, binary messages, one reader
 * and one writer. With a pin (the SHA-256 of the DER bytes of a certificate, the direct way of the lobby past Cloudflare) the
 * server must show that certificate, whatever its name and issuer, right after the TLS handshake and before anything of the
 * request goes out, as libsoup's check of TLS_HANDSHAKED does on Linux; without one, the system's trust and the host's name.
 */
final class ShellWebSocket {
	private static final AtomicLong sNext = new AtomicLong(1);
	private static final Map<Long, ShellWebSocket> sOpen = new HashMap<>();

	private final Socket mSocket;
	private final InputStream mIn;
	private final OutputStream mOut;
	private final Object mWriteLock = new Object();
	private final SecureRandom mRandom = new SecureRandom();
	private volatile boolean mClosed;

	private ShellWebSocket(Socket socket) throws IOException {
		mSocket = socket;
		mIn = new BufferedInputStream(socket.getInputStream(), 65536);
		mOut = socket.getOutputStream();
	}

	static ShellWebSocket of(long handle) {
		synchronized (sOpen) {
			return sOpen.get(handle);
		}
	}

	static void close(long handle) {
		ShellWebSocket socket;
		synchronized (sOpen) {
			socket = sOpen.remove(handle);
		}
		if (socket != null)
			socket.closeNow();
	}

	/** A handle of the open WebSocket, or 0 with why in error[0]. */
	static long open(String address, int timeoutMs, String pin, String[] headers, String[] error) {
		Socket socket = null;
		try {
			Uri uri = Uri.parse(address);
			String scheme = uri.getScheme() == null ? "" : uri.getScheme().toLowerCase(Locale.ROOT);
			boolean secure = scheme.equals("wss") || scheme.equals("https");
			if (!secure && !scheme.equals("ws") && !scheme.equals("http"))
				throw new IOException("not a WebSocket address: " + address);
			String host = uri.getHost();
			int port = uri.getPort() > 0 ? uri.getPort() : secure ? 443 : 80;
			String path = (uri.getEncodedPath() == null || uri.getEncodedPath().isEmpty() ? "/" : uri.getEncodedPath())
				+ (uri.getEncodedQuery() != null ? "?" + uri.getEncodedQuery() : "");
			Socket plain = new Socket();
			plain.connect(new InetSocketAddress(host, port), timeoutMs);
			plain.setTcpNoDelay(true);
			plain.setSoTimeout(timeoutMs);
			socket = plain;
			if (secure) {
				boolean pinned = pin != null && !pin.isEmpty();
				SSLSocketFactory factory;
				if (pinned) {
					// Any certificate passes the handshake; the pin below is the check.
					SSLContext context = SSLContext.getInstance("TLS");
					context.init(null, new TrustManager[] { new X509TrustManager() {
						@Override public void checkClientTrusted(X509Certificate[] chain, String type) {}
						@Override public void checkServerTrusted(X509Certificate[] chain, String type) {}
						@Override public X509Certificate[] getAcceptedIssuers() { return new X509Certificate[0]; }
					} }, null);
					factory = context.getSocketFactory();
				} else
					factory = (SSLSocketFactory) SSLSocketFactory.getDefault();
				SSLSocket tls = (SSLSocket) factory.createSocket(plain, host, port, true);
				SSLParameters parameters = tls.getSSLParameters();
				if (!pinned)
					parameters.setEndpointIdentificationAlgorithm("HTTPS");
				tls.setSSLParameters(parameters);
				tls.startHandshake();
				socket = tls;
				if (pinned) {
					Certificate[] chain = tls.getSession().getPeerCertificates();
					String shown = chain.length > 0 ? hex(MessageDigest.getInstance("SHA-256").digest(chain[0].getEncoded())) : "";
					if (!shown.equalsIgnoreCase(pin))
						throw new IOException("the direct way showed another certificate than the lobby's");
				} else {
					HostnameVerifier verifier = HttpsURLConnection.getDefaultHostnameVerifier();
					if (!verifier.verify(host, tls.getSession()))
						throw new IOException("the certificate is not of " + host);
				}
			}
			byte[] nonce = new byte[16];
			new SecureRandom().nextBytes(nonce);
			String key = Base64.getEncoder().encodeToString(nonce);
			StringBuilder request = new StringBuilder();
			request.append("GET ").append(path).append(" HTTP/1.1\r\n");
			request.append("Host: ").append(host).append(port == (secure ? 443 : 80) ? "" : ":" + port).append("\r\n");
			request.append("Upgrade: websocket\r\nConnection: Upgrade\r\n");
			request.append("Sec-WebSocket-Key: ").append(key).append("\r\n");
			request.append("Sec-WebSocket-Version: 13\r\n");
			request.append("User-Agent: CommandersOnline-Shell/1 (Android)\r\n");
			for (int i = 0; i + 1 < headers.length; i += 2)
				request.append(headers[i]).append(": ").append(headers[i + 1]).append("\r\n");
			request.append("\r\n");
			ShellWebSocket ws = new ShellWebSocket(socket);
			ws.mOut.write(request.toString().getBytes(StandardCharsets.UTF_8));
			ws.mOut.flush();
			String status = ws.readLine();
			if (status == null || !status.matches("HTTP/1\\.[01] 101.*"))
				throw new IOException("the server did not take the WebSocket: " + status);
			String accept = null;
			for (String line; (line = ws.readLine()) != null && !line.isEmpty(); ) {
				int colon = line.indexOf(':');
				if (colon > 0 && line.substring(0, colon).trim().equalsIgnoreCase("Sec-WebSocket-Accept"))
					accept = line.substring(colon + 1).trim();
			}
			String expected = Base64.getEncoder().encodeToString(MessageDigest.getInstance("SHA-1")
				.digest((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").getBytes(StandardCharsets.US_ASCII)));
			if (!expected.equals(accept))
				throw new IOException("the server's WebSocket answer is wrong");
			// The connection may sit idle between the game's bursts: no timeout for the reads from now on.
			socket.setSoTimeout(0);
			long handle = sNext.getAndIncrement();
			synchronized (sOpen) {
				sOpen.put(handle, ws);
			}
			return handle;
		} catch (Exception failure) {
			error[0] = failure.getMessage() != null ? failure.getMessage() : failure.toString();
			if (socket != null) {
				try {
					socket.close();
				} catch (IOException ignored) {
				}
			}
			return 0;
		}
	}

	private static String hex(byte[] bytes) {
		StringBuilder out = new StringBuilder();
		for (byte b : bytes)
			out.append(String.format(Locale.ROOT, "%02x", b & 0xff));
		return out.toString();
	}

	private String readLine() throws IOException {
		StringBuilder line = new StringBuilder();
		for (int c; (c = mIn.read()) >= 0; ) {
			if (c == '\n')
				return line.toString().replaceAll("\r$", "");
			line.append((char) c);
			if (line.length() > 8192)
				throw new IOException("a line of the answer is too long");
		}
		return line.length() > 0 ? line.toString() : null;
	}

	/** A binary message, masked as a client's must be. */
	boolean send(byte[] data) {
		return sendFrame(0x2, data);
	}

	private boolean sendFrame(int opcode, byte[] data) {
		if (mClosed)
			return false;
		try {
			int length = data.length;
			byte[] header = new byte[14];
			int at = 0;
			header[at++] = (byte) (0x80 | opcode);
			if (length < 126)
				header[at++] = (byte) (0x80 | length);
			else if (length < 65536) {
				header[at++] = (byte) (0x80 | 126);
				header[at++] = (byte) (length >> 8);
				header[at++] = (byte) length;
			} else {
				header[at++] = (byte) (0x80 | 127);
				for (int i = 7; i >= 0; i--)
					header[at++] = (byte) (((long) length) >> (8 * i));
			}
			byte[] mask = new byte[4];
			mRandom.nextBytes(mask);
			System.arraycopy(mask, 0, header, at, 4);
			at += 4;
			byte[] masked = new byte[length];
			for (int i = 0; i < length; i++)
				masked[i] = (byte) (data[i] ^ mask[i & 3]);
			synchronized (mWriteLock) {
				mOut.write(header, 0, at);
				mOut.write(masked);
				mOut.flush();
			}
			return true;
		} catch (IOException error) {
			closeNow();
			return false;
		}
	}

	private void readFully(byte[] buffer, int length) throws IOException {
		for (int read = 0; read < length; ) {
			int count = mIn.read(buffer, read, length - read);
			if (count < 0)
				throw new IOException("the WebSocket closed");
			read += count;
		}
	}

	/** The next whole message, or null once the connection ended. Pings are answered, closes end it. */
	byte[] receive() {
		ByteArrayOutputStream message = new ByteArrayOutputStream();
		try {
			byte[] head = new byte[8];
			while (!mClosed) {
				readFully(head, 2);
				boolean fin = (head[0] & 0x80) != 0;
				int opcode = head[0] & 0x0f;
				long length = head[1] & 0x7f;
				if (length == 126) {
					readFully(head, 2);
					length = ((head[0] & 0xff) << 8) | (head[1] & 0xff);
				} else if (length == 127) {
					readFully(head, 8);
					length = 0;
					for (int i = 0; i < 8; i++)
						length = (length << 8) | (head[i] & 0xff);
				}
				if (length > 64L * 1024 * 1024)
					throw new IOException("a message of the WebSocket is too long");
				byte[] payload = new byte[(int) length];
				readFully(payload, payload.length);
				if (opcode == 0x8) {
					sendFrame(0x8, new byte[0]);
					closeNow();
					return null;
				}
				if (opcode == 0x9) {
					sendFrame(0xA, payload);
					continue;
				}
				if (opcode == 0xA)
					continue;
				message.write(payload);
				if (fin)
					return message.toByteArray();
			}
		} catch (IOException error) {
			closeNow();
		}
		return null;
	}

	private void closeNow() {
		mClosed = true;
		try {
			mSocket.close();
		} catch (IOException ignored) {
		}
	}
}
