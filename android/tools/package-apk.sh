#!/bin/bash
# The APK of Commanders Online, from the engine that android/build.sh built and the Java and resources of android/app,
# with the SDK's tools only (no Gradle), in the distrobox commanders-android:
#   android/tools/package-apk.sh <build folder> <out.apk>
# DEBUGGABLE=1 makes it debuggable (run-as, the engine's log), for tests; VERSION_CODE and VERSION_NAME name the version.
# ASAN=1 packs an engine built with ANDROID_ASAN (build/android-asan): the sanitizer's runtime and wrap.sh, which loads it
# into the app's processes, with the libraries extracted as wrap.sh needs; debuggable.
# The APK is signed with the key of KEYSTORE (with its password in KEYSTORE_PASS, a file), which stays on build host:
# /srv/games/commanders/android/keys by default.
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$(cd "$1" && pwd)"
OUT="$2"
SDK="${ANDROID_SDK:-/srv/games/commanders/android/sdk}"
package() { sed -n "s/^$1;//p" "$HERE/tools/sdk-packages.txt"; }
TOOLS="$SDK/build-tools/$(package build-tools)"
PLATFORM="$SDK/platforms/android-$(package platforms | sed 's/^android-//')/android.jar"
NDK="$SDK/ndk/$(package ndk)"
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
KEYS="${ANDROID_KEYS:-/srv/games/commanders/android/keys}"
KEYSTORE="${KEYSTORE:-$KEYS/commanders-release.jks}"
KEYSTORE_PASS="${KEYSTORE_PASS:-$KEYS/commanders-release.pass}"
VERSION_CODE="${VERSION_CODE:-1}"
VERSION_NAME="${VERSION_NAME:-0.1}"
WORK="$BUILD/apk"
rm -rf "$WORK"
mkdir -p "$WORK/classes" "$WORK/dex" "$WORK/gen" "$WORK/lib/arm64-v8a" "$WORK/assets"

# The help of the keys of the fingers, the engine page's own (TouchHelp.java).
python3 "$HERE/tools/touch-help.py" "$WORK/assets/touch-help.html"

# What the APK is, for the kit that takes it (tools/buildhost/remote/make-kit.sh takes only the APK of its own engine): its
# version and the commit of its engine, which its shell names to the lobby.
printf 'version %s\ncommit %s\n' "$VERSION_NAME" "$(sed -n 's/^short=//p' "$BUILD/build-info.txt" | cut -c1-8)" > "$WORK/assets/version.txt"

# The resources and the manifest.
"$TOOLS/aapt2" compile --dir "$HERE/app/res" -o "$WORK/res.zip"
MANIFEST="$HERE/app/AndroidManifest.xml"
if [ "${ASAN:-0}" = 1 ]; then
	sed 's/android:extractNativeLibs="false"/android:extractNativeLibs="true"/' "$MANIFEST" > "$WORK/AndroidManifest.xml"
	MANIFEST="$WORK/AndroidManifest.xml"
	DEBUGGABLE=1
fi
LINK=(--manifest "$MANIFEST" -I "$PLATFORM" --min-sdk-version 26 --target-sdk-version 36
	--version-code "$VERSION_CODE" --version-name "$VERSION_NAME" --java "$WORK/gen" -A "$WORK/assets" -o "$WORK/base.apk" "$WORK/res.zip")
[ "${DEBUGGABLE:-0}" = 1 ] && LINK+=(--debug-mode)
"$TOOLS/aapt2" link "${LINK[@]}"

# The Java of the app, on the framework alone.
javac -encoding UTF-8 -source 17 -target 17 -nowarn -Xlint:-options -classpath "$PLATFORM" -d "$WORK/classes" \
	$(find "$HERE/app/src" "$WORK/gen" -name '*.java')
"$TOOLS/d8" --release --min-api 26 --lib "$PLATFORM" --output "$WORK/dex" $(find "$WORK/classes" -name '*.class')

# The engine without its symbols (the build keeps them), stored uncompressed and aligned to pages, so that Android maps it
# from the APK (extractNativeLibs false).
"$STRIP" --strip-unneeded -o "$WORK/lib/arm64-v8a/libcommanders.so" "$BUILD/libcommanders.so"
# The shell (android/shell), built beside the engine.
"$STRIP" --strip-unneeded -o "$WORK/lib/arm64-v8a/libshell.so" "$BUILD-shell/libshell.so"
if [ "${ASAN:-0}" = 1 ]; then
	cp "$(find "$NDK/toolchains/llvm/prebuilt/linux-x86_64/lib/clang" -name libclang_rt.asan-aarch64-android.so | head -1)" "$WORK/lib/arm64-v8a/"
	cat > "$WORK/lib/arm64-v8a/wrap.sh" <<WRAP
#!/system/bin/sh
HERE="\$(cd "\$(dirname "\$0")" && pwd)"
export ASAN_OPTIONS=log_to_syslog=true,allow_user_segv_handler=1,detect_container_overflow=0,alloc_dealloc_mismatch=0,poison_array_cookie=0,quarantine_size_mb=${ASAN_QUARANTINE_MB:-512},halt_on_error=1
export LD_PRELOAD="\$HERE/libclang_rt.asan-aarch64-android.so"
exec "\$@"
WRAP
	chmod 755 "$WORK/lib/arm64-v8a/wrap.sh"
fi
# No folder of the build machine goes to the players (the engine's -ffile-prefix-map sees to it).
for binary in libcommanders.so libshell.so; do
	FOUND="$("${STRIP%strip}strings" -a "$WORK/lib/arm64-v8a/$binary" | grep -c -e "$HOME" || true)"
	[ "$FOUND" = 0 ] || { echo "$binary names folders of this machine in $FOUND places" >&2; exit 1; }
done
cp "$WORK/base.apk" "$WORK/unaligned.apk"
(cd "$WORK/dex" && zip -q -X "$WORK/unaligned.apk" classes.dex)
(cd "$WORK" && zip -q -X -0 -r "$WORK/unaligned.apk" lib)
"$TOOLS/zipalign" -f -P 16 4 "$WORK/unaligned.apk" "$WORK/aligned.apk"
"$TOOLS/apksigner" sign --ks "$KEYSTORE" --ks-pass "file:$KEYSTORE_PASS" --out "$OUT" "$WORK/aligned.apk"
"$TOOLS/apksigner" verify "$OUT"
ls -l "$OUT"
