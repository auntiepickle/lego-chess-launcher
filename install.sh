#!/usr/bin/env bash
# LEGO Chess: setup menu. It only offers what works on this PC.
set -u
HERE=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")" && pwd -P)
. "$HERE/lib/common.sh"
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
    if ready; then opt "Video settings" video; fi
    if can_update; then opt "Update the scripts" update; fi
    opt "Check for problems" check
    if [ -e "$WINEDIR" ] || [ -e "$PREFIX" ]; then opt "Reset (keeps your saves)" reset; fi
}
play()  { "$HERE/play.sh"; }
setup() { "$HERE/play.sh" --setup; }
video() { "$HERE/play.sh" --video; }
update() { "$HERE/play.sh" --update; }
check() { "$HERE/play.sh" --check; }
reset() {
    local a; read -rp "Remove the installed game and Wine from this folder? Saves stay. [y/N] " a
    case $a in [yY]*) "$HERE/play.sh" --reset ;; *) say "Nothing changed." ;; esac
}

menu() {
    local i n
    while :; do
        build_menu
        printf '\n  LEGO Chess\n  ----------\n'
        for i in "${!LABELS[@]}"; do printf '  %d) %s\n' $((i + 1)) "${LABELS[i]}"; done
        printf '  q) Quit\n\n'
        read -rp "  Choose: " n || { echo; return 0; }
        case $n in
            [qQ]*) return 0 ;;
            [1-9]) [ "$n" -le ${#LABELS[@]} ] && { echo; "${ACTIONS[n-1]}"; } || say "  No such option." ;;
            '') ;;
            *) say "  No such option." ;;
        esac
    done
}

need() { "$1" || die "$2"; }
case ${1:-} in
    '') [ -t 0 ] || { say "Run this in a terminal, or see ./install.sh --help"; exit 2; }; menu ;;
    --setup) setup ;;
    --add-launcher) need has_launcher "No desktop found here."; add_launcher ;;
    --remove-launcher) remove_launcher ;;
    --add-omarchy) need has_omarchy "This is not Omarchy."; add_omarchy ;;
    --remove-omarchy) need has_omarchy "This is not Omarchy."; remove_omarchy ;;
    --add-steam) need has_steam "Steam is not installed here (Flatpak Steam cannot reach this folder)."; add_steam ;;
    *)  say "./install.sh                 menu"
        say "./install.sh --setup         set up the game without the menu"
        ! has_launcher || say "./install.sh --add-launcher | --remove-launcher"
        ! has_omarchy  || say "./install.sh --add-omarchy | --remove-omarchy"
        ! has_steam    || say "./install.sh --add-steam" ;;
esac
