#!/usr/bin/env bash
# Kills setup at several moments, then checks that the next run repairs it.
# usage: tests/repair.sh <disc image> [wine tarball, to skip the download]
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd); IMG=$(readlink -f "$1"); TAR=${2:+$(readlink -f "$2")}
W=$(mktemp -d "${TMPDIR:-$SRC/..}/legochess test.XXXX"); F="$W/a folder"; mkdir -p "$W/home" "$F"
trap 'rm -rf "$W"' EXIT
(cd "$SRC" && tar -c --exclude=./data --exclude=./saves --exclude=./disc --exclude=./.git .) | tar -x -C "$F"
mkdir -p "$F/disc" "$F/data/downloads"; ln -s "$IMG" "$F/disc/" ; cp --reflink=auto "$(readlink -f "$IMG")" "$F/disc/image.${IMG##*.}"; rm "$F/disc/${IMG##*/}"
fail=0; ok() { if "${@:2}"; then echo "ok    $1"; else echo "FAIL  $1"; fail=1; fi; }
run() { env -i HOME="$W/home" PATH=/usr/bin:/bin "$F/play.sh" "$@" < /dev/null 2>&1; }
good=data/downloads/wine-11.0-amd64-wow64.tar.xz
head -c 5000000 /dev/urandom > "$F/$good.part"
[ -z "$TAR" ] || { head -c 1000000 "$TAR" > "$F/$good"; }     # a cut-off file must be noticed
bad_noticed() { ( HERE=$F; . "$F/lib/common.sh"; ! sha_ok "$F/$good" $WINE_SHA ); }
ok "damaged download is noticed" bad_noticed
[ -z "$TAR" ] || cp "$TAR" "$F/$good"
for t in ${KILL_AT:-1 3 5 7 9 11}; do
    setsid bash -c 'echo $$ > "$1/pid"; exec env -i HOME="$1/home" PATH=/usr/bin:/bin "$2/play.sh" --setup' _ "$W" "$F" > "$W/out" 2>&1 < /dev/null &
    sleep "$t"; kill -9 -- -"$(cat "$W/pid")" 2>/dev/null; wait 2>/dev/null
    pkill -9 -f "$F/data/wine" ; sleep .3
    echo "      killed after ${t}s, at: $(grep -v '^$' "$W/out" | tail -1)"
done
run --setup | sed 's/^/      /'
ok "setup finishes afterwards" [ -f "$F/data/prefix/drive_c/LEGO Chess/Lego Chess.exe" ]
ok "all 877 files, less those moved" [ "$(find "$F/data/prefix/drive_c/LEGO Chess" -type f | wc -l)" = 877 ]
echo keep > "$F/saves/prof9.lcp"; rm "$F/data/prefix/drive_c/LEGO Chess/Lego Chess.exe"
run --setup >/dev/null
ok "a deleted game file is put back" [ -f "$F/data/prefix/drive_c/LEGO Chess/Lego Chess.exe" ]
ok "saves survive that" grep -q keep "$F/saves/prof9.lcp"
run --reset >/dev/null
ok "reset removes the install" [ ! -e "$F/data" ]
ok "reset keeps saves" grep -q keep "$F/saves/prof9.lcp"
ok "nothing written to HOME" [ -z "$(ls -A "$W/home")" ]
exit $fail
