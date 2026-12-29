#!/usr/bin/env bash
# LEGO Chess: setup menu. It only offers what works on this PC.
set -u
HERE=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")" && pwd -P)
. "$HERE/lib/common.sh"
. "$HERE/lib/sharper.sh"
. "$HERE/lib/hooks.sh"

LABELS=() ACTIONS=()
opt() { LABELS+=("$1"); ACTIONS+=("$2"); }
build_menu() {
    LABELS=() ACTIONS=()
    if ready; then opt "Play LEGO Chess" "play"; else opt "Set up LEGO Chess" "setup"; fi
    if has_omarchy; then
        if omarchy_added; then opt "Remove from Omarchy" remove_omarchy; else opt "Add to Omarchy (launcher and game mode)" add_omarchy; fi
    elif has_launcher; then
        if launcher_added; then opt "Remove from the app launcher" remove_launcher; else opt "Add to the app launcher" add_launcher; fi
    fi
    if has_steam && ! steam_added; then opt "Add to Steam" add_steam; fi
    if ready; then opt "Graphics" graphics_menu; fi
    if can_update; then opt "Update the scripts" update; fi
    opt "Check for problems" check
    if [ -e "$WINEDIR" ] || [ -e "$PREFIX" ]; then opt "Reset (keeps your saves)" reset; fi
}

now() { [ "$(graphics)" != "$1" ] || printf ' (now)'; }
opt_sharper() { # pictures|films  how long
    case $(hd_state "$1") in
        done) opt "Remove the sharper $1" "remove_$1" ;;
        part) opt "Go on making sharper $1" "make_$1"; opt "Remove the unfinished sharper $1" "remove_$1" ;;
        *)    opt "Make sharper $1 on this PC ($2)" "make_$1" ;;
    esac
}
build_graphics() {
    LABELS=() ACTIONS=()
    opt "Play full screen and sharp$(now hd)" play_hd
    opt "Play sharp in a window$(now window)" play_window
    opt "Play with the original 1998 graphics$(now original)" play_original
    opt "The game's own video settings" video
    if hd_running; then opt "Stop making sharper pictures (goes on later)" hd_stop
    elif hd_possible; then opt_sharper pictures "up to half an hour"; opt_sharper films "takes much longer"; fi
}
graphics_menu() { menu build_graphics Graphics "b) Back"; }
play_hd()       { "$HERE/play.sh" --hd; }
play_window()   { "$HERE/play.sh" --window; }
play_original() { "$HERE/play.sh" --original; }
make_note()     { say "You can play meanwhile. Ctrl+C stops it; it goes on from there next time."; }
make_pictures() { make_note; "$HERE/play.sh" --sharper; }
make_films()    { make_note; "$HERE/play.sh" --sharper-films; }
remove_pictures() { hd_remove pictures; }
remove_films()    { hd_remove films; }

play()  { "$HERE/play.sh"; }
setup() { "$HERE/play.sh" --setup; }
video() { "$HERE/play.sh" --video; }
update() { "$HERE/play.sh" --update; }
check() { "$HERE/play.sh" --check; }
reset() {
    local a; read -rp "Remove the installed game and Wine from this folder? Saves stay. [y/N] " a
    case $a in [yY]*) "$HERE/play.sh" --reset ;; *) say "Nothing changed." ;; esac
}

menu() { # function that lists the options, title, last line
    local i n
    trap : INT      # Ctrl+C ends what runs, not the menu
    while :; do
        "$1"
        printf '\n  %s\n  %s\n' "$2" "${2//?/-}"
        for i in "${!LABELS[@]}"; do printf '  %d) %s\n' $((i + 1)) "${LABELS[i]}"; done
        printf '  %s\n\n' "$3"
        read -rp "  Choose: " n || { echo; return 0; }
        case $n in
            [qQbB]*) return 0 ;;
            [1-9]|[1-9][0-9]) if [ "$n" -le ${#LABELS[@]} ]; then echo; "${ACTIONS[n-1]}"; else say "  No such option."; fi ;;
            '') ;;
            *) say "  No such option." ;;
        esac
    done
}

# Everything this PC has, without questions; what is there already is left alone.
add_all() {
    if has_omarchy; then add_omarchy; elif has_launcher; then add_launcher; fi
    if has_steam && ! steam_added; then add_steam; fi
}
need() { "$1" || die "$2"; }
case ${1:-} in
    '') [ -t 0 ] || { say "Run this in a terminal, or see ./install.sh --help"; exit 2; }; menu build_menu "LEGO Chess" "q) Quit" ;;
    --setup) setup ;;
    --add-launcher) need has_launcher "No desktop found here."; add_launcher ;;
    --remove-launcher) remove_launcher ;;
    --add-omarchy) need has_omarchy "This is not Omarchy."; add_omarchy ;;
    --remove-omarchy) need has_omarchy "This is not Omarchy."; remove_omarchy ;;
    --add-all) add_all ;;
    --add-steam) need has_steam "Steam is not installed here (Flatpak Steam cannot reach this folder)."; add_steam ;;
    *)  say "./install.sh                 menu"
        say "./install.sh --setup         set up the game without the menu"
        say "./install.sh --add-all       add the game to the launcher, Omarchy and Steam, whichever this PC has"
        ! has_launcher || say "./install.sh --add-launcher | --remove-launcher"
        ! has_omarchy  || say "./install.sh --add-omarchy | --remove-omarchy"
        ! has_steam    || say "./install.sh --add-steam" ;;
esac
