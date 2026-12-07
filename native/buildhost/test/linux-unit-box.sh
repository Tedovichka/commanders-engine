#!/usr/bin/env bash
# The Linux half of linux-unit.sh, in the distrobox commanders-linux-kit: shell-test built and run, with the made site
# over HTTP/1.1 (linux-unit.sh serves it) and over HTTP/2 (nghttpd here, with a certificate of an authority of the run,
# which the box trusts while the test runs; its key is gone already).
#   linux-unit-box.sh <tree> <out folder> <json folder> <address of the site> <port of HTTP/2> <authority pem> <cert pem> <key pem>
set -uo pipefail
D="$1"; OUT="$2"; J="$3"; SITE="$4"; H2="$5"; AUTHORITY="$6"; CERT="$7"; KEY="$8"
g++ -std=c++17 -O1 -I"$D/native/shell/src" -I"$J" "$D/native/shell/test/shell-test.cpp" "$D/native/shell/src/PlatformLinux.cpp" \
	"$D/native/shell/src/GameFiles.cpp" "$D/native/shell/src/WatchRelay.cpp" -o "$OUT/shell-test" $(pkg-config --cflags --libs libsoup-3.0 gio-2.0) -pthread || exit 1
ANCHOR=/usr/local/share/ca-certificates/commanders-unit-test.crt
NGHTTPD=""
trap '[ -n "$NGHTTPD" ] && kill "$NGHTTPD" 2> /dev/null; sudo rm -f "$ANCHOR"; sudo update-ca-certificates --fresh > /dev/null 2>&1' EXIT
sudo cp "$AUTHORITY" "$ANCHOR" && sudo update-ca-certificates > /dev/null 2>&1 || exit 1
nghttpd -d "$OUT/site" "$H2" "$KEY" "$CERT" > "$OUT/nghttpd.log" 2>&1 &
NGHTTPD=$!
sleep 1
"$OUT/shell-test" "$OUT/home" "$SITE" "$OUT/site" "https://127.0.0.1:$H2/"
