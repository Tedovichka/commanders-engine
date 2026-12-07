# The environment of the native client's tests on the Linux test machine: Proton's Wine, the prefix of this session, a headless display.
T=$HOME/commanders-host/native-client
WINE="$HOME/.local/share/Steam/steamapps/common/Proton - Experimental/files/bin/wine"
WINESERVER="$(dirname "$WINE")/wineserver"
# NATIVE_PREFIX: a prefix of the run's own, so that runs go side by side (the suite's app cases): its own wineserver,
# which a wineserver -k of another run does not reach, and no lock.
export WINEPREFIX="${NATIVE_PREFIX:-$T/pfx}" WINEDEBUG=${WINEDEBUG:--all}
export XDG_RUNTIME_DIR=/run/user/1000
while IFS= read -r setting; do export "$setting"; done < <(systemctl --user show-environment | grep -E '^(DBUS_SESSION_BUS_ADDRESS)=')
win() { printf 'Z:%s' "${1//\//\\}"; }
# One run at a time in the prefix: the runs share its wineserver, and the wineserver -k at the end of one ends the Wine of
# the other (a pin test once ended the shell of the suite's native case). The lock waits for the run before it.
# What the scripts start closes its descriptor (8>&-), so a Wine left behind never keeps it; a script that a script
# holding it starts does not take it again.
if [ -z "${COMMANDERS_PREFIX_LOCKED:-}" ] && [ -z "${NATIVE_PREFIX:-}" ]; then
	exec 8> "$T/.prefix.lock"
	flock -w 3600 8 || { echo "the prefix of the native client stayed busy for an hour" >&2; exit 3; }
	export COMMANDERS_PREFIX_LOCKED=1
fi
