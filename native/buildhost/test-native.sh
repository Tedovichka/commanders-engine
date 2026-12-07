#!/usr/bin/env bash
# The check of the native client, from the editing machine (tools/test): the scripts of native/buildhost/test to the Linux
# test machine (BUILDHOST_HOST), then
# native-mvp.sh there with the newest builds of the engine and the shells (build-engine.sh, build-shell.sh, and of
# build-shell-linux.sh the bundle, else the program), against the stand proxy of the native client (stand-proxy.mjs on
# 8650), or the lobby given. Its exit code is the check's.
#   native/buildhost/test-native.sh [lobby url, http://127.0.0.1:8650/app/] [engine exe there, or "site"] [shell exe there]
#                                 [Linux shell there, or "none"]
set -uo pipefail
. "$HOME/work/tools/buildhost/common.sh"
HERE_TEST="$(cd "$(dirname "$0")/test" && pwd -P)"
URL="${1:-http://127.0.0.1:8650/app/}"
T=commanders-host/native-client
tar --no-xattrs -C "$HERE_TEST" -cf - . | "${SSH[@]}" "mkdir -p ~/$T/tool && tar -xf - -C ~/$T/tool"
ENGINE="${2:-}"; SHELL_EXE="${3:-}"; LINUX_SHELL="${4:-}"
"${SSH[@]}" "N=~/buildroot/native; E=$(printf %q "$ENGINE"); S=$(printf %q "$SHELL_EXE"); LS=$(printf %q "$LINUX_SHELL")
	[ -n \"\$E\" ] || E=\$(ls -t \$N/CommandersEngine-*.exe | head -1); [ -n \"\$S\" ] || S=\$(ls -t \$N/CommandersOnline-*.exe | head -1)
	[ -n \"\$LS\" ] || LS=\$(ls -t \$N/CommandersOnline-*-linux.tar.gz \$N/commanders-online-* 2> /dev/null | head -1); [ \"\$LS\" = none ] && LS=
	echo \"engine \$E, shell \$S, Linux shell \${LS:-none}\"
	SHELL_SRC=\$N/tree LINUX_SHELL=\"\$LS\" bash ~/$T/tool/native-mvp.sh \"\$S\" \"\$E\" $(printf %q "$URL")"
