#!/bin/sh
# The emulator of the Windows executables. Catch2 takes an argument that starts with "/" for an
# option on Windows, so the Unix path after --out (test discovery) is given as a path of Wine.
n=$#
previous=
while [ "$n" -gt 0 ]; do
    arg=$1
    shift
    if [ "$previous" = --out ]; then
        case $arg in /*) arg="z:$arg" ;; esac
    fi
    set -- "$@" "$arg"
    previous=$arg
    n=$((n - 1))
done
exec wine "$@"
