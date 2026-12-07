#!/usr/bin/env bash
# The unit tests of the shell (native/shell/test/shell-test.cpp), no window, no GPU:
# - Linux, built and run in the distrobox commanders-linux-kit as the kits (linux-unit-box.sh): the Proton that runs the
#   engine, against a Steam folder the test makes under a HOME of its own (never the machine's own Steam); the environment the
#   engine gets back from the bundle's launcher; the mods of prepareMod, from a site of a made mod served on the loopback
#   (port 8657); downloads over HTTP/2 (8658) in a thread beside a main loop, the crash of v139;
# - Windows, built with llvm-mingw and run under Proton's wine in the prefix of the native client: the same mods, by
#   WinHTTP and BCrypt;
# - on both, the relay of a spectator's engine (WatchRelay) against the same site.
#   run-slot.sh linux-unit.sh <tree of the shell's sources>
set -uo pipefail
D="$1"; OUT=$HOME/commanders-host/native-client/linux-unit
J=$HOME/buildroot/native/third_party/json-3.11.3
PORT=8657
rm -rf "$OUT"; mkdir -p "$OUT"
# The site: a mod "testmod" of two versions (a.big unchanged, b.big changed, mod.ini in "files") and an index of a wrong
# hash, as tools/mods/make-mod-index.py of the lobby writes them; files/ with the piece hashes the shell must find.
python3 -I - "$OUT/site" <<'EOF'
import hashlib, json, os, sys
site = sys.argv[1]
PIECE = 16 * 1024 * 1024
def piece_hash(path):
    digests = hashlib.sha256()
    with open(path, 'rb') as f:
        while piece := f.read(PIECE):
            digests.update(hashlib.sha256(piece).digest())
    return digests.hexdigest()
def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)
two = os.urandom(PIECE + 5)
write(f'{site}/files/empty.big', b'')
write(f'{site}/files/two-pieces.big', two)
with open(f'{site}/files/hashes.txt', 'w') as f:
    for name in ('empty.big', 'two-pieces.big'):
        f.write(f'{name} {piece_hash(f"{site}/files/{name}")}\n')
mods = f'{site}/mods/testmod'
a, b1, b2 = os.urandom(PIECE + 1024), os.urandom(1000), os.urandom(2000)
for version, files in (('1', {'a.big': a, 'b.big': b1}), ('2', {'a.big': a, 'b.big': b2}), ('bad', {'a.big': a})):
    for name, data in files.items():
        write(f'{mods}/{version}/{name}', data)
    write(f'{mods}/{version}/mod.ini', f'; Commanders Online: how the engine runs mod testmod {version}\nHide = Data/Scripts\n'.encode())
    entry = lambda n: {'name': n, 'url': f'{version}/{n}', 'size': os.path.getsize(f'{mods}/{version}/{n}'), 'hash': piece_hash(f'{mods}/{version}/{n}')}
    archives = [entry(n) for n in files]
    if version == 'bad':
        archives[0]['hash'] = '0' * 64
    index = {'id': 'testmod', 'version': version, 'size': sum(x['size'] for x in archives), 'archives': archives, 'files': [entry('mod.ini')]}
    write(f'{mods}/index-{version}.json', json.dumps(index).encode())
EOF
python3 -m http.server "$PORT" --bind 127.0.0.1 --directory "$OUT/site" > "$OUT/server.log" 2>&1 8>&- &
SERVER=$!
trap 'kill "$SERVER" 2> /dev/null' EXIT
sleep 1
# The same site over HTTP/2 (port 8658), as the site behind Cloudflare answers: a certificate of 127.0.0.1 of an authority
# of the run, whose key goes before the box trusts it.
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$OUT/ca.key" -out "$OUT/ca.pem" -days 2 -subj "/CN=commanders unit test authority" \
	-addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign" 2> /dev/null
openssl req -newkey rsa:2048 -nodes -keyout "$OUT/h2-key.pem" -out "$OUT/h2.csr" -subj "/CN=127.0.0.1" 2> /dev/null
printf 'subjectAltName=IP:127.0.0.1\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n' > "$OUT/h2.ext"
openssl x509 -req -in "$OUT/h2.csr" -CA "$OUT/ca.pem" -CAkey "$OUT/ca.key" -CAcreateserial -days 2 -extfile "$OUT/h2.ext" -out "$OUT/h2.pem" 2> /dev/null
rm -f "$OUT/ca.key"
taskset -c "${CPUS:-16-21}" distrobox enter commanders-linux-kit -- bash "$(dirname "$0")/linux-unit-box.sh" "$D" "$OUT" "$J" \
	"http://127.0.0.1:$PORT/" 8658 "$OUT/ca.pem" "$OUT/h2.pem" "$OUT/h2-key.pem" 8>&-
RC=$?
L=$HOME/work/toolchain/llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64
(
	. "$(dirname "$0")/wine-env.sh"
	taskset -c "${CPUS:-16-21}" "$L/bin/x86_64-w64-mingw32-clang++" -std=c++17 -O1 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
		-D_WIN32_WINNT=0x0A00 -I"$D/native/shell/src" -I"$J" "$D/native/shell/test/shell-test.cpp" "$D/native/shell/src/PlatformWin.cpp" \
		"$D/native/shell/src/GameFiles.cpp" "$D/native/shell/src/WatchRelay.cpp" -o "$OUT/shell-test.exe" -static -lws2_32 -lwinhttp -lbcrypt \
		-lcrypt32 -lshlwapi -lole32 -lshell32 -ladvapi32 -lversion -luser32 || exit 1
	echo "--- Windows, under wine"
	"$WINE" "$OUT/shell-test.exe" "$(win "$OUT/home-win")" "http://127.0.0.1:$PORT/" "$(win "$OUT/site")" 2> /dev/null 8>&- | tr -d '\r'
	status=${PIPESTATUS[0]}
	"$WINESERVER" -k 2> /dev/null
	exit "$status"
) || RC=1
exit "$RC"
