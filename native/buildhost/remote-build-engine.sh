#!/usr/bin/env bash
# Run on the Linux build machine by build-engine.sh, in the distrobox commanders-webbuild: cores and jobs as arguments. The build is the
# kit's (native/kit/build-native-engine.sh), and the exe is kept under the name of its commit.
set -euo pipefail
CPUS="${1:-16-21}"; JOBS="${2:-6}"
D=$HOME/buildroot/native/tree
cd "$D"; . ./.source
bash native/kit/build-native-engine.sh "$D" "" "$CPUS" "$JOBS" > /dev/null
SUFFIX=$SOURCE_SHORT; [ "$SOURCE_DIRTY" = true ] && SUFFIX=$SOURCE_SHORT-dirty
cp build/kit-native/GeneralsMD/generalszh.exe "$HOME/buildroot/native/CommandersEngine-$SUFFIX.exe"
ls -la "$HOME/buildroot/native/CommandersEngine-$SUFFIX.exe"
