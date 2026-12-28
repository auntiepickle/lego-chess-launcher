#!/usr/bin/env bash
# Starts LEGO Chess. The first run sets everything up inside this folder.
set -u
HERE=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")" && pwd -P)
. "$HERE/lib/common.sh"
. "$HERE/lib/sharper.sh"

usage() {
    cat <<'T'
./play.sh            start the game (sets it up first if needed)
./play.sh --setup    only set it up
./play.sh --hd       full screen and sharp, from now on (this is the standard)
./play.sh --original the original 1998 graphics, from now on
./play.sh --window   sharp, in a window, from now on
./play.sh --sharper  make sharper pictures on this PC (about half an hour)
./play.sh --sharper-films   the same for the films (takes much longer)
./play.sh --video    the game's own video settings
./play.sh --check    look for problems, change nothing
./play.sh --update   get the newest scripts (only in a copy made with git clone)
./play.sh --reset    remove the installed game and Wine; keeps your saves
./play.sh --debug    start the game and write Wine's messages to data/log.txt
T
}

check() {
    local m img ok=0
    preflight || ok=1
    m=$(missing_libs); [ -z "$m" ] || { say "Missing 64-bit system libraries: $m"; ok=1; }
    [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] || { say "No desktop session found; the game needs one."; ok=1; }
    if img=$(find_image); then say "Disc image: ${img#"$HERE"/}"; else say "Disc image: none (only needed for setup)"; fi
    if [ -f "$WINEDIR/.ok" ]; then say "Wine: $WINE_VER, in this folder"; else say "Wine: will be downloaded"; fi
    if ready; then say "Game: installed"; else say "Game: not installed yet"; fi
    say "Graphics: $(graphics); sharper pictures: $(hd_state pictures), films: $(hd_state films)"
    say "Saves: $(find "$SAVES" -type f \( -iname '*.lcs' -o -iname '*.lcp' \) 2>/dev/null | wc -l) files in saves/"
    if [ $ok = 0 ]; then say "All good."; else say "There are problems; see above."; fi
    return $ok
}

# Remembers the graphics choice and drops one made in the game's video settings.
choose() {
    take_lock; setup_all
    echo "$1" > "$CHOICE"
    ( wine_env; export WINEPREFIX=$PREFIX; cd "$PREFIX/$GAME_REL" && wine hdmode.exe off ) >> "$LOG" 2>&1 < /dev/null
    run_game
}

run_game() {
    local rc
    m=$(missing_libs); [ -z "$m" ] || warn "Warning: missing system libraries: $m"
    [ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ] || die "No desktop session found; the game needs one."
    wine_env; export WINEPREFIX=$PREFIX
    trap 'WINEPREFIX=$PREFIX "$WINEDIR/bin/wineserver" -k 2>/dev/null 9>&-' INT TERM HUP
    cd "$PREFIX/$GAME_REL" || die "The game folder is gone. Run ./play.sh again."
    put_helpers .
    # Picks the screen mode for this start; the game runs without it too.
    wine hdmode.exe >> "$LOG" 2>&1 < /dev/null
    # In the background, so that ending this script ends the game too.
    wine 'Lego Chess.exe' "$@" >> "$LOG" 2>&1 < /dev/null & wait $!; rc=$?
    cd "$HERE"
    wine_stop "$PREFIX" 5
    return $rc
}

case ${1:-} in
    -h|--help) usage ;;
    --check) check ;;
    --reset)
        take_lock
        ! hd_running || hd_stop
        wine_stop "$PREFIX" 1
        find "$DATA" -mindepth 1 -maxdepth 1 ! -name hd -exec rm -rf {} +
        rmdir "$DATA" 2>/dev/null
        say "Removed the installed game and Wine. Your saves are still in saves/."
        [ ! -d "$HD" ] || say "The sharper pictures are still in data/hd/." ;;
    --update) can_update || die "This folder was not made with git clone. Download the newest version instead; your saves/ and disc/ can be copied over."; update_scripts ;;
    --setup) take_lock; setup_all ;;
    --hd) choose hd ;;
    --original) choose original ;;
    --window) choose window ;;
    --sharper) hd_make pictures ;;
    --sharper-films) hd_make films ;;
    --video) take_lock; setup_all; run_game /video ;;
    --debug) take_lock; setup_all; : > "$LOG"; export LEGOCHESS_WINEDEBUG=fixme-all,+loaddll; run_game ;;
    '') take_lock; setup_all; run_game ;;
    *) usage; exit 2 ;;
esac
