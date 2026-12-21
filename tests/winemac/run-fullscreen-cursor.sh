#!/bin/sh
# Test runtime patch 0168's cursor handling without moving or capturing the Mac's cursor.
# Usage: tests/winemac/run-fullscreen-cursor.sh [patched Wine tree, default build/finewine-runtime-src]
set -eu
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="${1:-$REPO/build/finewine-runtime-src}/dlls"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
awk '/^    static NSRect wine_screen_frame\(NSScreen\* screen\)/{p=1} p{print} p&&/^    - \(BOOL\) clippingCursor$/{q=1} q&&/^    }/{exit}' \
    "$SRC/winemac.drv/cocoa_app.m" > "$WORK/mac.inc"
awk '/^BOOL process_wine_clipcursor\(/{p=1} p{print} p&&/^}/{exit}' "$SRC/win32u/input.c" > "$WORK/win.inc"
awk '/^#define SET_CURSOR_(CLIP|NOCLIP|FSCLIP) /' "${SRC%/dlls}/include/wine/server_protocol.h" > "$WORK/flags.inc"
clang -fno-objc-arc -fsanitize=address -Wall -Werror -g -framework Cocoa -I "$WORK" \
    "$REPO/tests/winemac/fullscreen-cursor.m" -o "$WORK/t"
"$WORK/t"
