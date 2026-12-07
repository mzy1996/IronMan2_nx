#!/usr/bin/env bash
# Host harness runner.
#
# The msys2 (Cygwin) runtime cannot create its shared-memory directory object when the executable
# itself lives on some volumes: on this machine every Cygwin binary started from J: dies at startup
# with `NtCreateDirectoryObject(... msys-2.0S5-...): 0xC0000022` (access denied), while the same
# file runs fine from C:.  So run a copy from the local temp dir; every input is an absolute path.
set -e
cd "$(dirname "$0")"
HERE=$(pwd)
RUN=/c/Users/Administrator/AppData/Local/Temp/ironman2_host_run
mkdir -p "$RUN"
cp -f build/ironman2_host.exe "$RUN/ironman2_host.exe"
export NX_WATCHES="${NX_WATCHES:-$HERE/watches.txt}"
cd "$RUN"
exec ./ironman2_host.exe \
    "$HERE/../shim/build/shim.elf" \
    "$HERE/host_log.txt" \
    "${NX_DATA_ROOT:-$HERE/data}" \
    "${NX_GAME_APP:-$HERE/../../extract_103/Payload/IronMan2.app}" \
    "$@"
