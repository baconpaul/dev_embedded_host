#!/bin/sh
# usage: expect_output.sh <text>... -- <command> [args...]
# runs the command; fails unless it exits 0 and its output holds every text; 77 is a skip
set -f
texts=""
while [ $# -gt 0 ] && [ "$1" != "--" ]; do
    texts="$texts$1
"
    shift
done
if [ "$1" != "--" ] || [ $# -lt 2 ]; then
    echo "usage: expect_output.sh <text>... -- <command> [args...]"
    exit 2
fi
shift
out=$("$@" 2>&1)
rc=$?
printf '%s\n' "$out"
if [ $rc -eq 77 ]; then
    exit 77
fi
if [ $rc -ne 0 ]; then
    echo "expect_output: exit code $rc"
    exit 1
fi
IFS='
'
for t in $texts; do
    if ! printf '%s\n' "$out" | grep -qF -- "$t"; then
        echo "expect_output: missing '$t'"
        exit 1
    fi
done
