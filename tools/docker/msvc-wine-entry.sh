#!/bin/sh
# Starts Wine for the user of the container, then runs the command.
set -e
export HOME=/tmp WINEPREFIX=/tmp/wine WINEDEBUG=-all
mkdir -p "$WINEPREFIX"
# wineserver holds the open files of every process; the default limit is too low for a parallel build
ulimit -n "$(ulimit -Hn)"
/usr/lib/x86_64-linux-gnu/wine/wineserver -p
wineboot --init >/tmp/wineboot.log 2>&1 || { cat /tmp/wineboot.log >&2; exit 1; }

# The DLLs of the debug runtime, which Wine does not have
redist=$(echo /opt/msvc/VC/Redist/MSVC/*/debug_nonredist/x64/Microsoft.VC*.DebugCRT)
ucrt=$(echo "/opt/msvc/Windows Kits/10/bin"/*/x64/ucrt)
export WINEPATH="z:$redist;z:$ucrt"
exec "$@"
