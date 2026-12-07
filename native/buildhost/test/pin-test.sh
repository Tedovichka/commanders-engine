#!/usr/bin/env bash
# The test of the pin of the direct way, no window, no GPU:  run-slot.sh pin-test.sh <tree of the shell's sources>
# - Windows: pin-test.exe (built with the shell's sources) under Proton's Wine, against pin-server.py with a self-signed
#   certificate.
# - Linux, when the distrobox commanders-native is there: pin-test-linux (pin-test-linux.sh) against another such server,
#   and against a server whose certificate an authority of the run signed, which the box trusts while the test runs.
# The servers of a self-signed certificate must see the token twice (the right pin, once more after it), the one of the
# authority's certificate once (no pin).
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
. "$HERE/wine-env.sh"
D="$1"; OUT="$T/pin"; rm -rf "$OUT"; mkdir -p "$OUT"
L=$HOME/work/toolchain/llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64
J=$HOME/buildroot/native/third_party/json-3.11.3
CPUS="${CPUS:-16-21}"
taskset -c "$CPUS" $L/bin/x86_64-w64-mingw32-clang++ -std=c++17 -O1 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 \
	-I"$D/native/shell/src" -I"$J" "$HERE/pin-test.cpp" "$D/native/shell/src/PlatformWin.cpp" -o "$OUT/pin-test.exe" -static \
	-lwinhttp -lbcrypt -lcrypt32 -lshlwapi -lole32 -lshell32 -ladvapi32 || exit 1
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$OUT/key.pem" -out "$OUT/cert.pem" -days 2 -subj "/CN=commanders-direct-test" 2> /dev/null
PIN=$(openssl x509 -in "$OUT/cert.pem" -outform der | sha256sum | cut -d' ' -f1)
SERVERS=()
trap 'kill "${SERVERS[@]}" 2> /dev/null' EXIT
serve() { python3 -u "$HERE/pin-server.py" "$1" "$2" "$3" "$4" > "$4.out" 2>&1 8>&- & SERVERS+=($!); }
# The token of each request of a server's log: as many as expected, or the test fails.
RC=0
expect_tokens() {
	echo "--- what the server of $1 saw:"; cat "$2"
	local tokens; tokens=$(grep -c "$3" "$2")
	echo "requests that carried the token: $tokens ($4 expected)"
	[ "$tokens" = "$4" ] || RC=1
}
PORT=8652
serve $PORT "$OUT/cert.pem" "$OUT/key.pem" "$OUT/server.log"
sleep 1
"$WINE" "$OUT/pin-test.exe" "wss://127.0.0.1:$PORT/play/0123456789abcdef?token=SECRETTOKEN" "$PIN" 2>/dev/null 8>&- | tr -d '\r'
[ "${PIPESTATUS[0]}" = 0 ] || RC=1
sleep 1
expect_tokens Windows "$OUT/server.log" SECRETTOKEN 2
"$WINESERVER" -k 2>/dev/null
if grep -q " commanders-native " <<< "$(distrobox list 2> /dev/null)"; then
	# An authority for this run only: it signs the certificate of 127.0.0.1, and its key goes before the box trusts it.
	openssl req -x509 -newkey rsa:2048 -nodes -keyout "$OUT/ca.key" -out "$OUT/ca.pem" -days 2 -subj "/CN=commanders pin test authority" \
		-addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign" 2> /dev/null
	openssl req -newkey rsa:2048 -nodes -keyout "$OUT/signed-key.pem" -out "$OUT/signed.csr" -subj "/CN=127.0.0.1" 2> /dev/null
	printf 'subjectAltName=IP:127.0.0.1\nbasicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\n' > "$OUT/signed.ext"
	openssl x509 -req -in "$OUT/signed.csr" -CA "$OUT/ca.pem" -CAkey "$OUT/ca.key" -CAcreateserial -days 2 -extfile "$OUT/signed.ext" \
		-out "$OUT/signed.pem" 2> /dev/null
	rm -f "$OUT/ca.key"
	serve 8655 "$OUT/cert.pem" "$OUT/key.pem" "$OUT/server-linux.log"
	serve 8656 "$OUT/signed.pem" "$OUT/signed-key.pem" "$OUT/server-signed.log"
	sleep 1
	taskset -c "$CPUS" distrobox enter commanders-native -- bash "$HERE/pin-test-linux.sh" "$D" "$OUT" "$J" \
		"wss://127.0.0.1:8655/play/0123456789abcdef?token=SECRETTOKEN" "$PIN" "wss://127.0.0.1:8656/play/0123456789abcdef?token=SIGNEDTOKEN" \
		"$OUT/ca.pem" 8>&-
	[ $? = 0 ] || RC=1
	sleep 1
	expect_tokens Linux "$OUT/server-linux.log" SECRETTOKEN 2
	expect_tokens "Linux, the authority's certificate" "$OUT/server-signed.log" SIGNEDTOKEN 1
fi
exit "$RC"
