#!/usr/bin/env bash
# The icon of the macOS app from the icon of the lobby's apps for Windows: the largest picture of the .ico (256 pixels),
# in the sizes that macOS asks for up to that one, as an .icns. Made again only when the .ico is newer.
#   macos/tools/make-icns.sh <the .ico> <the .icns>
# With the system's own tools (sips, iconutil) and Python's standard library; nothing shows.
set -euo pipefail
ICO="$1"
ICNS="$2"
[ -f "$ICNS" ] && [ ! "$ICO" -nt "$ICNS" ] && exit 0
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
python3 -I - "$ICO" "$WORK/largest.png" << 'EOF'
import struct, sys
data = open(sys.argv[1], 'rb').read()
best = None
for i in range(struct.unpack_from('<H', data, 4)[0]):
    width, _, _, _, _, _, size, offset = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
    width = width or 256
    picture = data[offset:offset + size]
    if picture[:8] == b'\x89PNG\r\n\x1a\n' and (best is None or width > best[0]):
        best = (width, picture)
if best is None:
    sys.exit('no PNG picture in ' + sys.argv[1])
open(sys.argv[2], 'wb').write(best[1])
EOF
SET="$WORK/AppIcon.iconset"
mkdir "$SET"
# name: pixels. The sizes above the picture's own (512 and its double) are left out.
for entry in 16x16:16 16x16@2x:32 32x32:32 32x32@2x:64 128x128:128 128x128@2x:256 256x256:256; do
	sips -z "${entry##*:}" "${entry##*:}" "$WORK/largest.png" --out "$SET/icon_${entry%%:*}.png" > /dev/null
done
iconutil -c icns "$SET" -o "$ICNS"
