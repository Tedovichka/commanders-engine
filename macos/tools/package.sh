#!/usr/bin/env bash
# The macOS app of the site, for the players: built from the commit of this worktree in a build folder of its own, and
# packed as a zip that keeps its signature (docs/macos/PLAN.md, "The app of the site").
#   macos/tools/package.sh <the site's version, as v315> [-j N]
#   macos/tools/package.sh upload      the zip made last goes to build host as it is (the one that was checked)
#   SITE_COMMIT  the commit of the site's engine that the app is for: the newest of commanders/main that this branch
#                holds, unless given. The app names it to the lobby's page as its version, and the page tells an app
#                of another version than the site's to download the site's (the app does not update itself).
#   UPLOAD=1     the zip goes to build host too, where the kits take it (tools/buildhost/remote/make-kit.sh):
#                /srv/games/commanders/mac-release/CommandersOnline-mac.zip and the copy by its name, as the
#                app for Android has its place in apk-release. build host as tools/buildhost/common.sh reaches it.
# What differs from the build of this worktree (macos/build.sh):
#   - no arguments in the app: it opens the site's lobby (play.commanders-online.net) and asks its player for the game;
#   - a shell without --screenshot and --test-script;
#   - the identifier net.commandersonline.app, the version of the site, the commit of the site's engine as above.
# Signed ad hoc, for Apple Silicon and macOS 26 or newer: a Mac asks its owner to allow the app in System Settings,
# Privacy & Security, the first time it opens.
# Out: build/macos-release/CommandersOnline-mac-<version>-<commit>.zip, and CommandersOnline-mac.zip beside it.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
TREE="$HOME/work/$(basename "$(cd "$HERE/../.." && pwd -P)")"
[ -d "$TREE/macos" ] || TREE="$(cd "$HERE/../.." && pwd -P)"
BUILD="$TREE/build/macos-release"

# upload <the zip by its name>: to build host, where the kits take it, with the copy that the kits read.
upload() {
	local name="$1" sha
	sha="$(shasum -a 256 "$BUILD/$name" | cut -d' ' -f1)"
	[ -f "$HOME/.config/commanders/local.env" ] && . "$HOME/.config/commanders/local.env"
	local host="${BUILDHOST_HOST:?BUILDHOST_HOST=user@address of build host, in ~/.config/commanders/local.env}"
	local key="${BUILDHOST_KEY:-$HOME/.ssh/commanders_buildhost}"
	local place=/srv/games/commanders/mac-release
	ssh -i "$key" -o IdentitiesOnly=yes "$host" "mkdir -p $place"
	scp -q -i "$key" -o IdentitiesOnly=yes "$BUILD/$name" "$host:$place/$name"
	local there
	there="$(ssh -i "$key" -o IdentitiesOnly=yes "$host" "cp $place/$name $place/CommandersOnline-mac.zip.part && mv $place/CommandersOnline-mac.zip.part $place/CommandersOnline-mac.zip \
		&& sha256sum $place/$name $place/CommandersOnline-mac.zip | cut -d' ' -f1 | sort -u")"
	[ "$there" = "$sha" ] || { echo "the zip on build host is not this one: $there" >&2; exit 1; }
	echo "on build host: $place/CommandersOnline-mac.zip and $place/$name, sha256 $sha"
}

VERSION="${1:-}"
if [ "$VERSION" = upload ]; then
	[ -f "$BUILD/CommandersOnline-mac.zip" ] || { echo "no zip in $BUILD: macos/tools/package.sh <version>" >&2; exit 2; }
	SHA="$(shasum -a 256 "$BUILD/CommandersOnline-mac.zip" | cut -d' ' -f1)"
	NAME=""
	for named in "$BUILD"/CommandersOnline-mac-v*.zip; do
		[ -f "$named" ] && [ "$(shasum -a 256 "$named" | cut -d' ' -f1)" = "$SHA" ] && NAME="$(basename "$named")"
	done
	[ -n "$NAME" ] || { echo "no copy of $BUILD/CommandersOnline-mac.zip by its name beside it" >&2; exit 1; }
	upload "$NAME"
	exit 0
fi
case "$VERSION" in
v[0-9]*) ;;
*) echo "the site's version first, as v315" >&2; exit 2 ;;
esac
NUMBER="${VERSION#v}"
shift
cd "$TREE"
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "uncommitted changes: the app of the site is built from a commit" >&2; exit 2; }
COMMIT="$(git rev-parse HEAD | cut -c1-8)"
SITE="${SITE_COMMIT:-$(git merge-base HEAD commanders/main | cut -c1-8)}"
[ -n "$SITE" ] || { echo "no commit of the site's engine: SITE_COMMIT" >&2; exit 2; }
APP="$BUILD/CommandersOnline.app"
NAME="CommandersOnline-mac-$VERSION-$COMMIT.zip"

# Nothing of an app made before stays in it.
rm -rf "$APP"
mkdir -p "$BUILD"
MACOS_BUILD="$BUILD" SHELL_COMMIT="$SITE" SHELL_TEST_HOOKS=OFF APP_VERSION="$NUMBER" APP_BUILD="$NUMBER.$(git rev-list --count HEAD)" \
	APP_IDENTIFIER=net.commandersonline.app bash "$TREE/macos/build.sh" "$@" > "$BUILD/package-build.log" 2>&1 \
	|| { tail -40 "$BUILD/package-build.log" >&2; echo "the build failed: $BUILD/package-build.log" >&2; exit 1; }
[ ! -e "$APP/Contents/Resources/arguments.txt" ] || { echo "the app has arguments of a test" >&2; exit 1; }
# (grep reads all of it: one that stops at its first find ends strings with a signal, which pipefail takes for a failure.)
if strings "$APP/Contents/MacOS/CommandersOnline" | grep -- "--test-script" > /dev/null; then
	echo "the shell of the app has the hooks of the checks" >&2
	exit 1
fi
# What the app is, for whoever has it in hand and for the kit that takes it (tools/buildhost/remote/make-kit.sh takes
# only an app of the kit's engine).
printf 'version %s\ncommit %s\nsite %s\n' "$VERSION" "$COMMIT" "$SITE" > "$APP/Contents/Resources/version.txt"
# Nothing of the Mac that built it goes to the players: no folder of it for the engine to look for Dawn in, no debug
# information (which names the build's files; the names of the functions stay, for the engine's word on a crash), and
# no name of a source file by this Mac's folders (macos/CMakeLists.txt and macos/tools/build-dawn.sh see to those).
for rpath in $(otool -l "$APP/Contents/MacOS/CommandersEngine" | awk '$1 == "path" { print $2 }' | grep -v '^@' || true); do
	install_name_tool -delete_rpath "$rpath" "$APP/Contents/MacOS/CommandersEngine" 2> /dev/null
done
strip -S "$APP/Contents/MacOS/CommandersEngine" "$APP/Contents/MacOS/CommandersOnline" 2> /dev/null
for binary in MacOS/CommandersOnline MacOS/CommandersEngine Frameworks/libwebgpu_dawn.dylib; do
	FOUND="$(strings -a "$APP/Contents/$binary" | grep -c -e "/Users/" -e "$HOME" || true)"
	[ "$FOUND" = 0 ] || { echo "$binary names folders of this Mac in $FOUND places: strings -a ... | grep /Users/" >&2; exit 1; }
	[ "$(nm -ap "$APP/Contents/$binary" 2> /dev/null | grep -c ' OSO \| SO ' || true)" = 0 ] || { echo "$binary has debug information" >&2; exit 1; }
done
# The attributes that the files got on the way (the Finder's, the system's) are no part of the app, and the signature
# takes none: off, and the signature again, the parts before the whole.
xattr -cr "$APP"
codesign --force --sign - "$APP/Contents/Frameworks/libwebgpu_dawn.dylib"
codesign --force --sign - "$APP/Contents/MacOS/CommandersEngine"
codesign --force --sign - "$APP"
codesign --verify --deep --strict "$APP"

# The zip, as Apple names the way to pack an app with its signature, and the same app out of it again.
rm -f "$BUILD/$NAME" "$BUILD/CommandersOnline-mac.zip"
ditto -c -k --keepParent "$APP" "$BUILD/$NAME"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
ditto -x -k "$BUILD/$NAME" "$WORK"
codesign --verify --deep --strict "$WORK/CommandersOnline.app"
diff -r "$APP" "$WORK/CommandersOnline.app" > /dev/null || { echo "the app out of the zip is not the app that went in" >&2; exit 1; }
cp "$BUILD/$NAME" "$BUILD/CommandersOnline-mac.zip"

SIZE="$(stat -f %z "$BUILD/$NAME")"
SHA="$(shasum -a 256 "$BUILD/$NAME" | cut -d' ' -f1)"
echo "$BUILD/$NAME"
echo "the app $VERSION-$COMMIT of branch $(git rev-parse --abbrev-ref HEAD), for the site's engine $SITE"
echo "size $SIZE"
echo "sha256 $SHA"
for program in CommandersOnline CommandersEngine; do
	echo "$program: $(lipo -archs "$APP/Contents/MacOS/$program"), macOS $(vtool -show-build "$APP/Contents/MacOS/$program" 2> /dev/null | awk '$1 == "minos" { print $2 }' || true) or newer"
done

if [ "${UPLOAD:-0}" = 1 ]; then
	upload "$NAME"
fi
