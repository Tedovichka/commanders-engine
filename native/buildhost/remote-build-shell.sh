#!/usr/bin/env bash
# Run on the Linux build machine by build-shell.sh, in the distrobox commanders-webbuild: cores and jobs as arguments. The build is the
# kit's (native/kit/build-shell.sh), and the exe is kept under the name of its commit: the suite's build,
# CommandersOnline-test.exe, as test-native.sh runs it with --test-script and --screenshot, which the site's exe lacks.
set -euo pipefail
CPUS="${1:-16-21}"; JOBS="${2:-6}"
D=$HOME/buildroot/native/tree
cd "$D"; . ./.source
SUFFIX=$SOURCE_SHORT; [ "$SOURCE_DIRTY" = true ] && SUFFIX=$SOURCE_SHORT-dirty
bash native/kit/build-shell.sh "$D" "" "$CPUS" "$JOBS" > /dev/null
cp build/shell/CommandersOnline-test.exe "$HOME/buildroot/native/CommandersOnline-$SUFFIX.exe"
ls -la "$HOME/buildroot/native/CommandersOnline-$SUFFIX.exe"
