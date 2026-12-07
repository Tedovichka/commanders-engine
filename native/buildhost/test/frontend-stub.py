#!/usr/bin/env python3
"""A stand-in for the shell on the LobbyFrontend connection, for tests of the engine on its own: listens on 127.0.0.1,
prints the port, logs every message of the game, and after its hello sends what the arguments say.
  frontend-stub.py <seconds> [startmatch=<config path>] [quit-after-hello]"""
import socket, struct, sys, time

seconds = float(sys.argv[1])
actions = sys.argv[2:]
server = socket.socket()
server.bind(("127.0.0.1", 0))
server.listen(1)
print("port", server.getsockname()[1], flush=True)
# The engine up within 90 s, as the shell's tests wait for it.
server.settimeout(min(seconds, 90))
conn, _ = server.accept()
conn.settimeout(0.5)
started = time.time()
buf = b""
names = {1: "hello", 7: "matchEnded", 8: "resize", 9: "showPage", 10: "settings", 11: "loading", 12: "waiting"}

def send(kind, payload=b""):
    conn.sendall(struct.pack("<IB", len(payload) + 1, kind) + payload)

while time.time() - started < seconds:
    try:
        data = conn.recv(65536)
        if not data:
            print("closed by the game", flush=True)
            break
        buf += data
    except socket.timeout:
        pass
    while len(buf) >= 5:
        length, kind = struct.unpack_from("<IB", buf)
        if len(buf) < 4 + length:
            break
        payload = buf[5:4 + length]
        buf = buf[4 + length:]
        t = time.time() - started
        if kind == 1:
            proto, w, h, crc = struct.unpack_from("<IHHI", payload)
            print(f"{t:6.1f} hello protocol={proto} {w}x{h} checksum={crc:08X}", flush=True)
            for a in actions:
                if a.startswith("startmatch="):
                    send(2, a[len("startmatch="):].encode())
                    print(f"{t:6.1f} -> start match {a}", flush=True)
                elif a == "quit-after-hello":
                    send(3)
                    print(f"{t:6.1f} -> quit", flush=True)
        elif kind == 10:
            print(f"{t:6.1f} settings {payload.decode(errors='replace').replace(chr(10), ' ')[:300]}", flush=True)
        else:
            print(f"{t:6.1f} {names.get(kind, kind)} {payload.hex()[:80]}", flush=True)
