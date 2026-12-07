#!/usr/bin/env bash
# The Linux shell for players: one folder, CommandersOnline/, with the shell and the WebKitGTK, GTK, GLib and libsoup it
# was built with, and what they need but what every desktop has of its own (glibc, the GPU's drivers, X11, Wayland,
# fontconfig, D-Bus), in a tar.gz that keeps the x bits. Built in a box of an old base (on the build machine the distrobox commanders-linux-kit,
# Ubuntu 22.04: glibc 2.35), it runs on the systems that are newer. After build-shell-linux.sh of the same tree:
#   native/kit/bundle-shell-linux.sh <tree> [<output>, build/shell-linux/CommandersOnline-linux.tar.gz]
# Its folder: CommandersOnline (a link to usr/bin/commanders-online, which a file manager runs), README.txt, usr/bin and
# usr/lib. The program sets up the bundle's libraries itself when it starts from usr/bin (enterBundle, WindowGtk.cpp).
# - Each program and library finds the others in usr/lib by its RUNPATH ($ORIGIN): no LD_LIBRARY_PATH reaches the engine.
# - WebKitGTK starts its processes from a path built into it, /usr/lib/x86_64-linux-gnu/webkit2gtk-4.1, which becomes
#   ././/lib/x86_64-linux-gnu/webkit2gtk-4.1 (as long), relative to usr/, the program's working folder.
set -euo pipefail
D="$(cd "$1" && pwd -P)"; OUT="${2:-$D/build/shell-linux/CommandersOnline-linux.tar.gz}"
HERE="$(cd "$(dirname "$0")" && pwd -P)"
L=/usr/lib/x86_64-linux-gnu
WEBKIT=webkit2gtk-4.1
STAGE="$D/build/shell-linux/bundle"
B="$STAGE/CommandersOnline"
U="$B/usr"
WK="$U/lib/x86_64-linux-gnu/$WEBKIT"
rm -rf "$STAGE"
mkdir -p "$U/bin" "$WK/injected-bundle" "$U/lib/gio/modules" "$U/lib/gstreamer-1.0" "$U/share/glib-2.0/schemas" "$U/share/doc"
install -m 755 "$D/build/shell-linux/commanders-online" "$U/bin/"
for process in WebKitNetworkProcess WebKitWebProcess WebKitGPUProcess; do install -m 755 "$L/$WEBKIT/$process" "$WK/"; done
cp "$L/$WEBKIT/injected-bundle/libwebkit2gtkinjectedbundle.so" "$WK/injected-bundle/"
cp "$L/gio/modules/libgiognutls.so" "$U/lib/gio/modules/"
: > "$U/lib/gdk-pixbuf-loaders.cache"
cp /usr/share/glib-2.0/schemas/org.gtk.Settings.*.gschema.xml "$U/share/glib-2.0/schemas/"
glib-compile-schemas "$U/share/glib-2.0/schemas"
ln -s usr/bin/commanders-online "$B/CommandersOnline"
cp "$HERE/linux/README.txt" "$B/"

# The libraries: all that the programs need, but the system's own (the excludelist of AppImage, in short), and
# Wayland's, which the system's Mesa (its EGL, which WebKitGTK loads) needs of its own version.
SYSTEM='^(ld-linux-x86-64|libc|libm|libdl|libpthread|librt|libresolv|libutil|libnsl|libanl|libmvec|libBrokenLocale|libthread_db|libstdc\+\+|libgcc_s|libGL|libGLX|libGLdispatch|libEGL|libOpenGL|libGLESv1_CM|libGLESv2|libgbm|libdrm.*|libvulkan|libX11|libX11-xcb|libxcb.*|libXau|libXdmcp|libfontconfig|libfreetype|libharfbuzz|libexpat|libz|libuuid|libp11-kit|libdbus-1|libsystemd|libudev|libasound|libcom_err|libwayland-client|libwayland-server|libwayland-egl|libwayland-cursor)\.so'
PROGRAMS=("$U/bin/commanders-online" "$WK"/WebKit*Process "$WK/injected-bundle/libwebkit2gtkinjectedbundle.so" "$U/lib/gio/modules/libgiognutls.so")
missing=$(ldd "${PROGRAMS[@]}" | grep "not found" || true)
[ -z "$missing" ] || { echo "libraries not found: $missing" >&2; exit 1; }
ldd "${PROGRAMS[@]}" | awk '$2 == "=>" && $3 ~ /^\// { print $3 }' | sort -u | while read -r lib; do
	base=$(basename "$lib")
	[[ $base =~ $SYSTEM ]] && continue
	cp -L "$lib" "$U/lib/$base"
	# The package of each, for its license and version.
	dpkg -S "$lib" 2>/dev/null || dpkg -S "${lib/#\/usr\/lib\//\/lib\/}" 2>/dev/null || dpkg -S "${lib/#\/lib\//\/usr\/lib\/}" 2>/dev/null || true
done | cut -d: -f1 | sort -u > "$STAGE/packages"
for package in $(cat "$STAGE/packages") libwebkit2gtk-4.1-0 glib-networking; do
	[ -f "/usr/share/doc/$package/copyright" ] && mkdir -p "$U/share/doc/$package" && cp "/usr/share/doc/$package/copyright" "$U/share/doc/$package/"
done
{ echo "The libraries in usr/lib, from these packages of Ubuntu 22.04 (their sources: https://packages.ubuntu.com, jammy):"
  dpkg-query -W -f '${Package} ${Version}\n' $(cat "$STAGE/packages") libwebkit2gtk-4.1-0 glib-networking 2>/dev/null | sort -u; } > "$U/share/doc/PACKAGES.txt"

# Each finds the others by $ORIGIN.
patchelf --set-rpath '$ORIGIN/../lib' "$U/bin/commanders-online"
for process in "$WK"/WebKit*Process; do patchelf --set-rpath '$ORIGIN/../..' "$process"; done
patchelf --set-rpath '$ORIGIN/../../..' "$WK/injected-bundle/libwebkit2gtkinjectedbundle.so"
patchelf --set-rpath '$ORIGIN/../..' "$U/lib/gio/modules/libgiognutls.so"
for lib in "$U"/lib/*.so*; do patchelf --set-rpath '$ORIGIN' "$lib"; done
# WebKitGTK's processes, relative to usr/ of the folder.
python3 -I - "$U/lib/libwebkit2gtk-4.1.so.0" <<'EOF'
import sys
path = sys.argv[1]
data = open(path, "rb").read()
old = b"/usr/lib/x86_64-linux-gnu/webkit2gtk-4.1"
new = b"././/lib/x86_64-linux-gnu/webkit2gtk-4.1"
assert len(old) == len(new)
count = data.count(old)
if count == 0:
    sys.exit("no path of WebKitGTK's processes in " + path)
open(path, "wb").write(data.replace(old, new))
print(f"WebKitGTK's processes from ././/lib/x86_64-linux-gnu/{old.decode().rsplit('/', 1)[1]} ({count} places)")
EOF
# What it asks of the system's glibc: the newest version of its symbols.
echo "glibc it needs: $(find "$B" -type f \( -name '*.so*' -o -perm -u+x \) -exec objdump -T {} + 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"
mkdir -p "$(dirname "$OUT")"
tar -C "$STAGE" --owner=0 --group=0 -czf "$OUT" CommandersOnline
echo "$(du -sh "$B" | cut -f1) in $(ls "$U"/lib/*.so* | wc -l) libraries; $OUT: $(du -h "$OUT" | cut -f1)"
