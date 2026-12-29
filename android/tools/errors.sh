#!/bin/bash
# The errors of an Android build log, one line each with its place, without the long command lines:
#   android/tools/errors.sh <log>     (on build host)
grep -E '(error|fatal error): |undefined reference|undefined symbol' "$1" | sed -E 's#^/home/[^ ]*/tree/##' | sort | uniq -c | sort -rn
