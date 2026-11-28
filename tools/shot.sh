#!/bin/sh
# tools/shot.sh <example-name> [wait-seconds]
# Runs examples/<name>/<name>.3dsx in a portable Citra (CITRA env var = path to citra.exe of a
# portable copy, Vulkan renderer) and writes screenshots/<name>.png (+ .png.err = Citra log).
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
name=$1
wait=${2:-8}
[ -f "$here/tools/local.env" ] && . "$here/tools/local.env"
: "${CITRA:?set CITRA to a portable citra.exe}"
mkdir -p "$here/screenshots"
rom=$(cygpath -w "$here/examples/$name/$name.3dsx")
out=$(cygpath -w "$here/screenshots/$name.png")
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$here/tools/citra-shot.ps1")" \
  -Rom "$rom" -Out "$out" -Citra "$(cygpath -w "$CITRA")" -Wait "$wait"
