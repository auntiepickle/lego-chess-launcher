#!/usr/bin/env bash
# Tests home-network play on Linux without the game, a disc image or a screen.
#   tests/lantest.sh host    on one computer
#   tests/lantest.sh join    on the other, within 90 seconds
# On Windows the other half is: bin\lantest.exe host (or join)
# Needs about 1.2 GB; it uses this folder's Wine, or downloads it to data/.
set -u
HERE=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")/.." && pwd -P)
. "$HERE/lib/common.sh"
case ${1:-} in host|join) ;; *) say "usage: tests/lantest.sh host|join"; exit 2 ;; esac
mkdir -p "$DATA"; [ -f "$WINEDIR/.ok" ] || : > "$LOG"
setup_wine; wine_env; unset DISPLAY WAYLAND_DISPLAY
T=$DATA/lantest; export WINEPREFIX=$T/prefix LEGOCHESS_LANLOG='C:\t\lan.log'; mkdir -p "$WINEPREFIX"
[ -f "$T/ok" ] || { step "Preparing Wine (once)"; wine wineboot -i >> "$LOG" 2>&1; wine_stop "$WINEPREFIX" 60; rm -f "$WINEPREFIX/dosdevices/z:"; : > "$T/ok"; }
t=$WINEPREFIX/drive_c/t; mkdir -p "$t"; cp "$HERE/bin/dplayx.dll" "$HERE/bin/lantest.exe" "$t/"; rm -f "$t/lan.log"
wine 'C:\t\lantest.exe' "$1" 2>> "$LOG" | sed -u 's/\r$//' | tee "$T/out"
say "--- details"; cat "$t/lan.log"
wine_stop "$WINEPREFIX" 5
grep -q '^PASS' "$T/out"
