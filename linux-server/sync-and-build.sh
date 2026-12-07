#!/usr/bin/env bash
# From an editing machine: copies this tree to the Linux machine that builds the server and builds it there in
# its distrobox, with the commit of the tree for the log of the server.
#   linux-server/sync-and-build.sh [ninja target]
# BUILD_HOST, BUILD_KEY and BUILD_BOX name the machine, the SSH key and the distrobox; BUILD_DIR the
# folder of the tree there, under the home; SERVER_ARCH the processor, x86_64 or i686, built in
# build/linux-server-<arch>. SERVER_PROFILE=1 builds with frame pointers for perf, in
# build/linux-server-<arch>-prof.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd -P)"
[ -f "$HOME/.config/commanders/local.env" ] && . "$HOME/.config/commanders/local.env"
HOST="${BUILD_HOST:-${BUILDHOST_HOST:?BUILDHOST_HOST=user@address of the Linux machine, in ~/.config/commanders/local.env}}"
KEY="${BUILD_KEY:-$HOME/.ssh/commanders_buildhost}"
BOX="${BUILD_BOX:-commanders-build}"
DIR="${BUILD_DIR:-src/commanders-linux}"
ARCH="${SERVER_ARCH:-x86_64}"
OUT="build/linux-server-$ARCH"
PROFILE=OFF
if [ "${SERVER_PROFILE:-0}" = 1 ]; then
	OUT="$OUT-prof"
	PROFILE=ON
fi
SSH=(ssh -i "$KEY" -o IdentitiesOnly=yes "$HOST")
rsync -a --delete --exclude='/build/' --exclude='.git' -e "ssh -i $KEY -o IdentitiesOnly=yes" "$HERE/" "$HOST:$DIR/"
cd "$HERE"
SHA="$(git rev-parse HEAD)"
SHORT="$(git rev-parse --short=8 HEAD)"
DATE="$(git log -1 --format=%cd --date=format:'%Y-%m-%d %H:%M:%S %z')"
STAMP="$(git log -1 --format=%ct)"
COUNT="$(git rev-list --count HEAD)"
DIRTY=false; git diff --quiet HEAD || DIRTY=true
"${SSH[@]}" "distrobox enter $BOX -- bash -c 'cd ~/$DIR && cmake -S linux-server -B $OUT -G Ninja \
	-DSERVER_ARCH=$ARCH -DSERVER_FRAME_POINTERS=$PROFILE -DSERVER_MARCH=${SERVER_MARCH:-x86-64} -DDEPS_DIR=\$HOME/src/deps -DGIT_HEAD_SHA1=$SHA -DGIT_HEAD_SHORT_SHA1=$SHORT \"-DGIT_COMMIT_DATE_ISO8601=$DATE\" \
	-DGIT_COMMIT_TSTAMP=$STAMP -DGIT_REV_LIST_COUNT=$COUNT -DGIT_IS_DIRTY=$DIRTY > /dev/null && nice -n 10 ninja -C $OUT -k 0 ${1:-}'"
