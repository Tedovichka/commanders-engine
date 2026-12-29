#!/usr/bin/env python3
"""A WebSocket server without TLS that sends each binary message back, for the check of the tunnel's WebSocket of the
macOS shell (macos/tools/shell-check.sh).  echo-server.py <port>"""
import base64, hashlib, socket, struct, sys, threading

port = int(sys.argv[1])

def read(conn, count):
    data = b""
    while len(data) < count:
        chunk = conn.recv(count - len(data))
        if not chunk:
            raise EOFError
        data += chunk
    return data

def serve(conn):
    try:
        data = b""
        while b"\r\n\r\n" not in data:
            chunk = conn.recv(4096)
            if not chunk:
                return
            data += chunk
        head = data.split(b"\r\n\r\n", 1)[0].decode(errors="replace")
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
                return
            if opcode == 9:
                conn.sendall(bytes([0x8A, len(payload)]) + payload)
                continue
            if opcode == 2:
                header = bytes([0x82, length]) if length < 126 else bytes([0x82, 126]) + struct.pack(">H", length) if length < 65536 \
                    else bytes([0x82, 127]) + struct.pack(">Q", length)
                conn.sendall(header + payload)
    except Exception:
        pass
    finally:
        conn.close()

server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("127.0.0.1", port))
server.listen(8)
print("listening", flush=True)
while True:
    conn, _ = server.accept()
    threading.Thread(target=serve, args=(conn,), daemon=True).start()
