#!/bin/sh
# Test cursor confinement (0172, 0180) without moving or capturing the Mac's cursor.
# Usage: tests/winemac/run-fullscreen-cursor.sh [patched Wine tree, default build/finewine-runtime-src]
set -eu
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
SRC="${1:-$REPO/build/finewine-runtime-src}/dlls"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
awk '/^    - \(BOOL\) applyCursorClip:/{p=1} p{print} p&&/^    - \(BOOL\) clippingCursor$/{q=1} q&&/^    }/{exit}' \
    "$SRC/winemac.drv/cocoa_app.m" > "$WORK/mac.inc"
awk '/^static void clip_cursor_location\(/{p=1} /^@implementation WineEventTapClipCursorHandler/{p=0}
     /^@implementation WineConfinementClipCursorHandler/{p=1} p{print}' \
    "$SRC/winemac.drv/cocoa_cursorclipping.m" > "$WORK/handler.inc"
awk '/^static void (suspend_cursor_clip|update_cursor_clip)\(/{p=1} p{print} /^}/{p=0}' \
    "${SRC%/dlls}/server/queue.c" > "$WORK/server.inc"
awk '/^BOOL process_wine_clipcursor\(/{p=1} p{print} p&&/^}/{exit}' "$SRC/win32u/input.c" > "$WORK/win.inc"
awk '/^#define SET_CURSOR_(CLIP|NOCLIP|FSCLIP|RESTORE) /' "${SRC%/dlls}/include/wine/server_protocol.h" > "$WORK/flags.inc"
clang -fno-objc-arc -fsanitize=address -Wall -Werror -g -framework Cocoa -I "$WORK" -I "$SRC/winemac.drv" \
    "$REPO/tests/winemac/fullscreen-cursor.m" -o "$WORK/t"
"$WORK/t"
