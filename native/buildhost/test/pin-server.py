#!/usr/bin/env python3
"""A WebSocket server over TLS with a self-signed certificate, for the test of the pin of the direct way (pin-test.cpp):
logs the request line of each connection, or that none came (a client that refused the certificate), answers the
upgrade and sends one binary message.  pin-server.py <port> <cert.pem> <key.pem> <log>"""
import base64, hashlib, socket, ssl, sys, threading

port, cert, key, log_path = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)
log = open(log_path, "a", buffering=1)

def serve(raw):
    try:
        conn = context.wrap_socket(raw, server_side=True)
    except Exception as e:
        log.write(f"handshake failed: {e}\n")
        return
    conn.settimeout(5)
    # Requests one after the other on the connection: a check without the token (no upgrade) is answered 404 and the
    # connection stays, as the client's request with the token may come over it.
    data = b""
    number = 0
    while True:
        try:
            while b"\r\n\r\n" not in data:
                chunk = conn.recv(4096)
                if not chunk:
                    break
                data += chunk
        except Exception:
            pass
        if b"\r\n\r\n" not in data:
            if number == 0:
                log.write("no request came\n")
            conn.close()
            return
        head, data = data.split(b"\r\n\r\n", 1)
        head = head.decode(errors="replace")
        number += 1
        log.write(f"request {number} of the connection: " + head.split("\r\n")[0] + "\n")
        key_line = [l for l in head.split("\r\n") if l.lower().startswith("sec-websocket-key:")]
        if not key_line:
            conn.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: keep-alive\r\n\r\n")
            continue
        accept = base64.b64encode(hashlib.sha1((key_line[0].split(":", 1)[1].strip() + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
        conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n").encode())
        payload = b"pinned-ok"
        conn.sendall(bytes([0x82, len(payload)]) + payload)
        try:
            conn.recv(1024)
        except Exception:
            pass
        conn.close()
        return

server = socket.socket()
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("127.0.0.1", port))
server.listen(8)
print("listening", flush=True)
while True:
    raw, _ = server.accept()
    threading.Thread(target=serve, args=(raw,), daemon=True).start()
