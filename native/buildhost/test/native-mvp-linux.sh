#!/usr/bin/env bash
# The check of the native client for Linux on the Linux test machine in one command, with an exit code (the native tier of tools/test,
# beside native-mvp.sh of Windows):
#   native-mvp-linux.sh <the bundle's .tar.gz, or the program commanders-online> <engine exe, or "site"> <lobby url> [custom map id]
# The bundle runs on the test machine as a player has it, the engine under Proton's Wine in the prefix of the native client (never
# Steam's prefix of Zero Hour). What native-mvp.sh does with the shell it is given: with SHELL_SRC the unit tests of the
# Linux shell and the pin of the direct way, then A (a match on a custom map, the chat line, Esc, SURRENDER, the
# results) and B (the settings kept by a new start).
LINUX_SHELL="" exec bash "$(dirname "$0")/native-mvp.sh" "$@"
