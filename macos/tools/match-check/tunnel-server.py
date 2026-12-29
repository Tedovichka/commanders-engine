#!/usr/bin/env python3
"""A stand-in for the lobby's tunnel on the loopback, a WebSocket server without TLS, for the check of a match's way
through the macOS app without a game server (macos/tools/match-check.sh): it writes down each datagram of the game that
the shell brings, and answers the second with the game server's reject of an unknown token (G S <version> 3 0 1,
NetAuthority/Protocol.h).  tunnel-server.py <port> <log>

With four more arguments it is the lobby's direct way too, the same server behind TLS with a certificate of its own,
as the lobby has one, on an address that is not the loopback's (the system treats the loopback apart): what comes
that way has "direct: " before its lines.  tunnel-server.py <port> <log> <direct port> <certificate> <key> <address>"""
import base64, hashlib, socket, ssl, struct, sys, threading, time

port, log_path = int(sys.argv[1]), sys.argv[2]
lock = threading.Lock()

def log(text):
    with lock:
        with open(log_path, "a") as f:
            f.write("%.3f %s\n" % (time.time(), text))

def read(conn, count):
    data = b""
    while len(data) < count:
        chunk = conn.recv(count - len(data))
        if not chunk:
            raise EOFError
        data += chunk
    return data

def serve(conn, way=""):
    seen = 0
    try:
        data = b""
        while b"\r\n\r\n" not in data:
            chunk = conn.recv(4096)
            if not chunk:
                return
            data += chunk
        head = data.split(b"\r\n\r\n", 1)[0].decode(errors="replace")
        log(way + "request: " + head.split("\r\n")[0])
        key = [l for l in head.split("\r\n") if l.lower().startswith("sec-websocket-key:")][0].split(":", 1)[1].strip()
        accept = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
        conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n").encode())
        while True:
            first, second = read(conn, 2)
            opcode, length = first & 0x0F, second & 0x7F
            if length == 126:
                length = struct.unpack(">H", read(conn, 2))[0]
            elif length == 127:
                length = struct.unpack(">Q", read(conn, 8))[0]
            mask = read(conn, 4) if second & 0x80 else b"\0\0\0\0"
            payload = bytes(b ^ mask[i % 4] for i, b in enumerate(read(conn, length)))
            if opcode == 8:
                log(way + "closed by the shell")
                return
            if opcode == 9:
                conn.sendall(bytes([0x8A, len(payload)]) + payload)
                continue
            if opcode == 2:
                seen += 1
                log(way + "datagram %d of the game: %d bytes, %s" % (seen, length, payload[:24].hex()))
                if seen == 2 and length >= 3:
                    reject = bytes([0x47, 0x53, payload[2], 3, 0, 1])
                    conn.sendall(bytes([0x82, len(reject)]) + reject)
                    log(way + "answered with a reject: " + reject.hex())
    except Exception as e:
        log(way + "ended: %r" % (e,))
    finally:
        conn.close()

def direct_way(direct_port, certificate, key, address):
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certificate, key)
    listener = socket.socket()
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind((address, direct_port))
    listener.listen(8)
    while True:
        conn, _ = listener.accept()
        def handshake(conn=conn):
            try:
                secure = context.wrap_socket(conn, server_side=True)
            except Exception as e:
                # A client that ends the handshake: it did not take the certificate.
                log("direct: the handshake of TLS ended: %r" % (e,))
                conn.close()
                return
            log("direct: the handshake of TLS is done, " + str(secure.version()))
            serve(secure, "direct: ")
        threading.Thread(target=handshake, daemon=True).start()

if len(sys.argv) >= 7:
    threading.Thread(target=direct_way, args=(int(sys.argv[3]), sys.argv[4], sys.argv[5], sys.argv[6]), daemon=True).start()
server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("127.0.0.1", port))
server.listen(8)
print("listening", flush=True)
while True:
    conn, _ = server.accept()
    threading.Thread(target=serve, args=(conn,), daemon=True).start()
