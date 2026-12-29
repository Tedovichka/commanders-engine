#!/usr/bin/env bash
# Checks of the macOS shell's platform (macos/shell/PlatformMac.mm) with no window, no GPU and nothing beyond the
# loopback address:
# - the hashes of files, a download into a file, a file that is not there, a download given up; the tunnel's WebSocket
#   against an echo server (macos/tools/shell-check/platform-check.cpp);
# - the pin of the direct way (native/buildhost/test/pin-test.cpp, the test of the Windows and Linux shells): against a
#   server with a self-signed certificate, no pin and a wrong pin are refused before the request goes out, the right pin
#   connects, and both again after it; the server must have seen the token twice.
#   macos/tools/shell-check.sh
# Its files go into build/macos-shell-check of this worktree. Ports 8661-8663 of the loopback.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")"
JSON="${JSON_DIR:-$HOME/work/toolchain/shell-third-party/json-3.11.3}"
OUT="$TREE/build/macos-shell-check"
rm -rf "$OUT"; mkdir -p "$OUT/site"
# The platform with what it answers from the player's zip of the game (GameZipMac.h).
SOURCES=("$TREE/macos/shell/PlatformMac.mm" "$TREE/macos/shell/GameZipMac.cpp" "$TREE/android/common/GameZip.cpp")
FLAGS=(-std=c++20 -O1 -arch arm64 -mmacosx-version-min=26.0 -fobjc-arc -I"$TREE/native/shell/src" -I"$TREE/macos/shell" -I"$TREE/android/common"
	-I"$JSON" -framework AppKit -framework Security -framework Foundation)
xcrun clang++ "${FLAGS[@]}" "$HERE/shell-check/platform-check.cpp" "${SOURCES[@]}" -o "$OUT/platform-check" || exit 1
xcrun clang++ "${FLAGS[@]}" "$TREE/native/buildhost/test/pin-test.cpp" "${SOURCES[@]}" -o "$OUT/pin-test" || exit 1

# The site: files of no bytes, of one piece and of two, with their hashes.
python3 -I - "$OUT/site" <<'PY'
import hashlib, os, sys
site = sys.argv[1]
PIECE = 16 * 1024 * 1024
def piece_hash(path):
    digests = hashlib.sha256()
    with open(path, 'rb') as f:
        while piece := f.read(PIECE):
            digests.update(hashlib.sha256(piece).digest())
    return digests.hexdigest()
files = {'empty.big': b'', 'small.big': os.urandom(1000), 'two-pieces.big': os.urandom(PIECE + 5)}
with open(f'{site}/hashes.txt', 'w') as out:
    for name, data in files.items():
        with open(f'{site}/{name}', 'wb') as f:
            f.write(data)
        out.write(f'{name} {hashlib.sha256(data).hexdigest()} {piece_hash(f"{site}/{name}")}\n')
PY
SERVERS=()
trap 'kill "${SERVERS[@]}" 2> /dev/null' EXIT
python3 -m http.server 8661 --bind 127.0.0.1 --directory "$OUT/site" > "$OUT/http.log" 2>&1 &
SERVERS+=($!)
python3 -u "$HERE/shell-check/echo-server.py" 8662 > "$OUT/echo.log" 2>&1 &
SERVERS+=($!)
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$OUT/key.pem" -out "$OUT/cert.pem" -days 2 -subj "/CN=commanders-direct-test" 2> /dev/null
PIN=$(openssl x509 -in "$OUT/cert.pem" -outform der | shasum -a 256 | cut -d' ' -f1)
python3 -u "$TREE/native/buildhost/test/pin-server.py" 8663 "$OUT/cert.pem" "$OUT/key.pem" "$OUT/pin-server.log" > "$OUT/pin-server.out" 2>&1 &
SERVERS+=($!)
sleep 1
RC=0
echo "--- the platform"
"$OUT/platform-check" "$OUT/site" "http://127.0.0.1:8661/" "ws://127.0.0.1:8662/" || RC=1
echo "--- the pin of the direct way"
"$OUT/pin-test" "wss://127.0.0.1:8663/play/0123456789abcdef?token=SECRETTOKEN" "$PIN" || RC=1
sleep 1
echo "--- what the server of the pin saw:"; cat "$OUT/pin-server.log"
TOKENS=$(grep -c SECRETTOKEN "$OUT/pin-server.log")
echo "requests that carried the token: $TOKENS (2 expected)"
[ "$TOKENS" = 2 ] || RC=1
[ "$RC" = 0 ] && echo "shell-check: passed" || echo "shell-check: FAILED"
exit "$RC"
