#!/usr/bin/env bash
# The SDK packages that the Android app builds with, straight from Google's SDK repository (no sdkmanager, so no Java
# for it), into the SDK of build host beside the emulator and platform-tools that android-setup2.sh put there:
#   android/tools/setup-sdk.sh            the NDK, build-tools and platform of android/tools/sdk-packages.txt
#   PICK=1 android/tools/setup-sdk.sh     prints the newest stable of each instead, to update that file by hand
# Each archive is checked by the SHA-1 of the repository and unpacked as sdkmanager would place it. The owner accepted
# the Android SDK license (13 Nov 2026).
set -euo pipefail
ROOT="${ANDROID_ROOT:-/srv/games/commanders/android}"
SDK="$ROOT/sdk"
DL="$ROOT/dl"
HERE="$(cd "$(dirname "$0")" && pwd -P)"
mkdir -p "$SDK" "$DL"
python3 -I - "$HERE/sdk-packages.txt" "${PICK:-0}" > "$DL/android-app-picked.txt" <<'PY'
import sys, urllib.request, xml.etree.ElementTree as ET
base = "https://dl.google.com/android/repository/"
wanted_file, pick = sys.argv[1], sys.argv[2] == "1"
def get(url):
    with urllib.request.urlopen(url, timeout=120) as r:
        return r.read()
def local(tag):
    return tag.split('}')[-1]
def child(el, name):
    for c in el:
        if local(c.tag) == name:
            return c
    return None
root = ET.fromstring(get(base + "repository2-3.xml"))
channels = {c.get('id'): c.text for c in root if local(c.tag) == 'channel'}
packages = {}
for p in root:
    if local(p.tag) != 'remotePackage':
        continue
    ch = child(p, 'channelRef')
    if ch is not None and channels.get(ch.get('ref')) != 'stable':
        continue
    archives = child(p, 'archives')
    for a in (archives if archives is not None else []):
        host = child(a, 'host-os')
        arch = child(a, 'host-arch')
        if host is not None and host.text != 'linux':
            continue
        if arch is not None and arch.text not in ('x64',):
            continue
        complete = child(a, 'complete')
        packages[p.get('path')] = (base + child(complete, 'url').text, child(complete, 'checksum').text)
def version(path):
    tail = path.split(';')[-1].replace('android-', '')
    out = []
    for part in tail.replace('-', '.').split('.'):
        out.append(int(part) if part.isdigit() else -1)
    return out
if pick:
    for prefix in ('ndk;', 'build-tools;', 'platforms;android-', 'cmake;'):
        names = [n for n in packages if n.startswith(prefix) and all(c.isdigit() or c in '.-' for c in n.split(';')[-1].replace('android-', ''))]
        print(max(names, key=version))
    sys.exit(0)
for line in open(wanted_file):
    name = line.split('#')[0].strip()
    if name:
        url, sha1 = packages[name]
        print(name, url, sha1)
PY
if [ "${PICK:-0}" = 1 ]; then
	cat "$DL/android-app-picked.txt"
	exit 0
fi
while read -r name url sha1; do
	dir="$SDK/$(echo "$name" | tr ';' '/')"
	[ -d "$dir" ] && { echo "$name: there"; continue; }
	file="$DL/$(basename "$url")"
	[ -f "$file" ] || { curl -sSfL --retry 3 -o "$file.part" "$url" && mv "$file.part" "$file"; }
	echo "$sha1  $file" | sha1sum -c -
	# Most archives hold one folder (android-ndk-r30, android-37.2, ...), which takes the name of the package's path;
	# cmake's holds its files at the top, so the unpacked folder itself does.
	tmp="$(mktemp -d "$DL/unpack.XXXXXX")"
	unzip -q "$file" -d "$tmp"
	mkdir -p "$(dirname "$dir")"
	if [ "$(find "$tmp" -mindepth 1 -maxdepth 1 | wc -l)" = 1 ] && [ -d "$(find "$tmp" -mindepth 1 -maxdepth 1)" ]; then
		mv "$(find "$tmp" -mindepth 1 -maxdepth 1)" "$dir"
		rmdir "$tmp"
	else
		mv "$tmp" "$dir"
	fi
	echo "$name: $dir"
done < "$DL/android-app-picked.txt"
echo SETUP-SDK-DONE
