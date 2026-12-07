#!/usr/bin/env bash
# Exit 0 with the line of it when someone plays a game on this machine (as user_plays of the suite's lib/common.sh: Steam,
# the client of Commanders Online), or runs a native app of their own (not one of the runs under the test work folder);
# 1 otherwise. The
# patterns are in this file, so that no command line of the run that asks matches them.
for pid in $(pgrep -f 'CommandersOnlineGame\.exe|SteamLaunch AppId|steam_app_[0-9]|usr/bin/commanders-online|CommandersEngine\.exe|CommandersOnline\.exe'); do
	mapfile -d '' argv < "/proc/$pid/cmdline" 2>/dev/null || continue
	[ "${#argv[@]}" -gt 0 ] || continue
	case "${argv[0]##*/}" in grep|pgrep|flock|timeout|sleep|tail|ssh|watch|bash|sh) continue ;; esac
	[[ "${argv[*]}" == *commanders-host* ]] && continue
	echo "$pid ${argv[*]}" | cut -c1-160
	exit 0
done
exit 1
