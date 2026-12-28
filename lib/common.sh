# Shared by play.sh and install.sh. Sourced, not run.
# Everything this makes lives in data/ and saves/ inside this folder.

SETUP_VERSION=4          # raise when the Windows folder must be rebuilt
WINE_VER=11.0
WINE_FILE=wine-$WINE_VER-amd64-wow64.tar.xz
WINE_URL=https://github.com/Kron4ek/Wine-Builds/releases/download/$WINE_VER/$WINE_FILE
WINE_SHA=39574efa1132c3ca0d5c77dd2eddbe4a49cca0d6cc2c290ff4924493a1c40314

DATA=$HERE/data
SAVES=$HERE/saves
WINEDIR=$DATA/wine
CD=$DATA/cd
PREFIX=$DATA/prefix
GAME_REL='drive_c/LEGO Chess'
LOG=$DATA/log.txt
CHOICE=$DATA/graphics.txt   # hd, original or window; Windows reads the same file
HD=$DATA/hd                # sharper pictures and films; reset keeps them

REAL_HOME=$HOME
have() { command -v "$1" >/dev/null 2>&1; }
say()  { printf '%s\n' "$*"; }
warn() { printf '%s\n' "$*" >&2; }
# Started from an app menu there is no terminal, so show errors as a notice.
die()  {
    warn "LEGO Chess: $*"
    [ -t 2 ] || ! have notify-send || HOME=$DATA/home notify-send -a 'LEGO Chess' 'LEGO Chess' "$*" 2>/dev/null
    exit 1
}
step() {
    say "* $*"
    [ -t 1 ] || ! have notify-send || HOME=$DATA/home notify-send -a 'LEGO Chess' 'Setting up LEGO Chess' "$*" 2>/dev/null
    return 0
}

sha_ok() { [ -f "$1" ] && [ "$(sha256sum < "$1" | cut -d' ' -f1)" = "$2" ]; }

# --- the disc image ---------------------------------------------------------
find_image() {
    local f
    while IFS= read -r -d '' f; do printf '%s' "$f"; return 0; done < <(
        find "$HERE/disc" "$HERE" -maxdepth 1 -type f \
            \( -iname '*.img' -o -iname '*.iso' -o -iname '*.bin' -o -iname '*.zip' \) \
            -size +100M -print0 2>/dev/null)
    return 1
}

# --- checks -----------------------------------------------------------------
# Prints one line for each problem; returns 1 if any of them stops the game.
preflight() {
    local bad=0 t need free probe
    [ "$(uname -s)-$(uname -m)" = Linux-x86_64 ] || { warn "This needs a 64-bit Intel/AMD Linux PC."; bad=1; }
    [ "$(id -u)" != 0 ] || { warn "Run this as your normal user, not as root."; bad=1; }
    for t in tar xz sha256sum find flock stat; do
        have $t || { warn "Missing program: $t (install it with your package manager)."; bad=1; }
    done
    [ -f "$WINEDIR/.ok" ] || [ -f "$DATA/downloads/$WINE_FILE" ] || have curl || have wget || { warn "Missing program: curl or wget."; bad=1; }
    mkdir -p "$DATA" "$SAVES" 2>/dev/null || { warn "Cannot write in this folder: $HERE"; return 1; }
    probe=$DATA/.probe
    rm -f "$probe" "$probe.l"
    if ! printf '#!/bin/sh\nexit 0\n' > "$probe" || ! chmod +x "$probe" || ! "$probe" 2>/dev/null || ! ln -s .probe "$probe.l" 2>/dev/null; then
        warn "This drive cannot run programs or hold links (USB sticks in FAT/exFAT cannot). Copy the folder to your own disk."; bad=1
    fi
    rm -f "$probe" "$probe.l"
    if ! ready; then
        find_image >/dev/null || [ -f "$CD/.ok" ] || { warn "Put your LEGO Chess disc image (.zip, .img or .iso) in: $HERE/disc/"; bad=1; }
        need=3500; free=$(df -Pm "$HERE" | awk 'NR==2{print $4}')
        [ "${free:-0}" -ge $need ] || { warn "Needs about $need MB free here; there is ${free:-0} MB."; bad=1; }
    fi
    return $bad
}

# Libraries Wine takes from the system. Every desktop Linux has them.
missing_libs() {
    local l list; list=$( (ldconfig -p || /sbin/ldconfig -p) 2>/dev/null)
    [ -n "$list" ] || return 0
    for l in libX11.so.6 libXext.so.6 libfreetype.so.6 libGL.so.1 libXrandr.so.2 libXcursor.so.1 libXi.so.6; do
        grep -q "$l.*x86-64" <<<"$list" || printf '%s ' "$l"
    done
    grep -qE 'lib(pulse|asound)\.so.*x86-64' <<<"$list" || printf 'libpulse.so.0 '
}

# Updating works in a git clone, and only when nobody edited the scripts.
can_update() { have git && [ -d "$HERE/.git" ] && git -C "$HERE" remote get-url origin >/dev/null 2>&1; }
update_scripts() {
    git -C "$HERE" pull --ff-only || die "Could not update. Nothing was changed."
    say "Up to date. If the game needs setting up again, the next start does that and keeps your saves."
}

ready() {
    [ -f "$WINEDIR/.ok" ] && [ -x "$WINEDIR/bin/wine" ] && [ -f "$CD/.ok" ] && [ -f "$CD/western.res" ] &&
    [ "$(cat "$PREFIX/.ok" 2>/dev/null)" = "$SETUP_VERSION" ] && [ -f "$PREFIX/$GAME_REL/Lego Chess.exe" ]
}

# --- running Wine, with everything it writes kept in this folder ------------
wine_env() {
    if [ -z "${XAUTHORITY:-}" ] && [ -f "$REAL_HOME/.Xauthority" ]; then export XAUTHORITY=$REAL_HOME/.Xauthority; fi
    if [ -z "${PULSE_COOKIE:-}" ]; then
        local c; for c in "${XDG_CONFIG_HOME:-$REAL_HOME/.config}/pulse/cookie" "$REAL_HOME/.pulse-cookie"; do
            [ -f "$c" ] && { export PULSE_COOKIE=$c; break; }
        done
    fi
    unset WINEARCH WINELOADER WINESERVER WINEDLLPATH LD_LIBRARY_PATH GST_PLUGIN_SYSTEM_PATH_1_0
    mkdir -p "$DATA/home"
    export HOME=$DATA/home XDG_CACHE_HOME=$DATA/home/.cache XDG_CONFIG_HOME=$DATA/home/.config XDG_DATA_HOME=$DATA/home/.local
    export WINEDLLOVERRIDES='mscoree,mshtml,winemenubuilder.exe=;midimap,ir50_32,dplayx=n'
    export WINEDEBUG=${LEGOCHESS_WINEDEBUG:--all}
    export LEGOCHESS_SF2='C:\soundfont.sf2' LEGOCHESS_HD_DIR='C:\hd'
    case $(graphics) in
        original) export LEGOCHESS_HD=0 ;;
        window)   export LEGOCHESS_HD_WINDOW=${LEGOCHESS_HD_WINDOW:-1280x720} ;;
    esac
}
graphics() { local c; c=$(tr -cd a-z 2>/dev/null < "$CHOICE") ; case $c in original|window) echo "$c" ;; *) echo hd ;; esac; }
wine() { "$WINEDIR/bin/wine" "$@" 9>&-; }
# Ends Wine for one prefix and tidies the socket folder it keeps in /tmp.
wine_stop() {
    local d; [ -x "$WINEDIR/bin/wineserver" ] && [ -d "$1" ] || return 0
    WINEPREFIX=$1 timeout "${2:-10}" "$WINEDIR/bin/wineserver" -w 2>/dev/null 9>&- || {
        WINEPREFIX=$1 "$WINEDIR/bin/wineserver" -k 2>/dev/null 9>&-
        WINEPREFIX=$1 timeout 10 "$WINEDIR/bin/wineserver" -w 2>/dev/null 9>&-; }
    d=/tmp/.wine-$(id -u)/server-$(printf '%x-%x' "$(stat -c %d "$1")" "$(stat -c %i "$1")")
    [ -d "$d" ] && rm -f "$d/lock" "$d/socket" && rmdir "$d" 2>/dev/null
    rmdir "/tmp/.wine-$(id -u)" 2>/dev/null
    return 0
}

# --- setup, in parts that each finish completely or start over --------------
fetch() { # url file sha
    local try
    sha_ok "$2" "$3" && return 0
    rm -f "$2"
    for try in 1 2 3; do
        if have curl; then
            curl -fL --retry 2 --connect-timeout 20 $([ -t 2 ] && echo --progress-bar || echo -sS) -C - -o "$2.part" "$1" || true
        else
            wget -c -nv -O "$2.part" "$1" || true
        fi
        if sha_ok "$2.part" "$3"; then mv -f "$2.part" "$2"; return 0; fi
        # A cut-off file is continued once; anything else is fetched afresh.
        [ $try = 1 ] || rm -f "$2.part"
    done
    rm -f "$2.part"
    die "Could not download $1 correctly. Check the internet connection and run this again."
}

setup_wine() {
    [ -f "$WINEDIR/.ok" ] && [ -x "$WINEDIR/bin/wine" ] && return 0
    sha_ok "$DATA/downloads/$WINE_FILE" "$WINE_SHA" || step "Downloading Wine $WINE_VER (70 MB, once)"
    mkdir -p "$DATA/downloads"
    fetch "$WINE_URL" "$DATA/downloads/$WINE_FILE" "$WINE_SHA"
    step "Unpacking Wine"
    rm -rf "$WINEDIR.new" "$WINEDIR"; mkdir -p "$WINEDIR.new"
    tar -xf "$DATA/downloads/$WINE_FILE" -C "$WINEDIR.new" --strip-components=1 || die "Could not unpack Wine (disk full?)."
    rm -rf "$WINEDIR.new/include" "$WINEDIR.new/share/man"
    : > "$WINEDIR.new/.ok"; mv "$WINEDIR.new" "$WINEDIR"
    rm -rf "$DATA/downloads"
}

setup_cd() {
    local img
    [ -f "$CD/.ok" ] && [ -f "$CD/western.res" ] && [ -f "$DATA/game/.ok" ] && return 0
    img=$(find_image) || die "Put your LEGO Chess disc image (.zip, .img or .iso) in $HERE/disc/ and run this again."
    step "Reading the disc image: ${img##*/}"
    rm -rf "$CD.new" "$CD" "$DATA/game.new" "$DATA/game" "$DATA"/*.unzip.tmp
    # A zip is unpacked once and used for both steps.
    case $img in *.[zZ][iI][pP]) "$HERE/bin/legodisc" iso "$img" "$DATA/disc.iso" >/dev/null || die "Could not read ${img##*/}."; img=$DATA/disc.iso ;; esac
    "$HERE/bin/legodisc" disc "$img" "$CD.new" >/dev/null &&
    "$HERE/bin/legodisc" game "$img" "$DATA/game.new" >/dev/null || { rm -rf "$DATA/disc.iso"; die "Could not read ${img##*/}."; }
    rm -f "$DATA/disc.iso"
    # The disc's own label and serial number, where Wine looks for them.
    printf LEGOCHESS > "$CD.new/.windows-label"; printf 4C87E9BF > "$CD.new/.windows-serial"
    : > "$DATA/game.new/.ok"; mv "$DATA/game.new" "$DATA/game"
    : > "$CD.new/.ok"; mv "$CD.new" "$CD"
}

# Our helpers go beside the game; checked at every start, so an update needs no new setup.
put_helpers() {
    local f; for f in midimap.dll vidfix.dll dplayx.dll KLIB_OpenGL_PlugIn.dll hdmode.exe; do
        cmp -s "$HERE/bin/$f" "$1/$f" 2>/dev/null || cp "$HERE/bin/$f" "$1/$f" || die "Could not copy $f (disk full?)."
    done
}

setup_prefix() {
    local new=$PREFIX.new g l t u
    step "Installing the game"
    # Older saves inside a broken install are never thrown away.
    wine_stop "$PREFIX" 2; wine_stop "$new" 2; rm -rf "$new"; mkdir -p "$new"
    export WINEPREFIX=$new
    # Without a display Wine still sets itself up; the game itself needs one.
    wine wineboot -i >> "$LOG" 2>&1
    wine_stop "$new" 60
    [ -f "$new/drive_c/windows/syswow64/ddraw.dll" ] || die "Wine could not start. See $LOG, and run ./play.sh --check"

    # Cut Wine's links to your home folder and the rest of the disk.
    for u in "$new"/drive_c/users/*/; do
        for l in "$u"* "$u"*/* "$u"AppData/Roaming/Microsoft/Windows/*; do
            [ -L "$l" ] && { rm "$l"; mkdir "$l"; }
        done
    done
    rm -f "$new/dosdevices/z:" "$new"/dosdevices/com* "$new"/dosdevices/lpt* "$new"/dosdevices/[d-y]:*
    ln -s ../../cd "$new/dosdevices/d:"
    # The game only looks for its CD on a PC that has a floppy drive A:.
    mkdir "$new/floppy"; ln -s ../floppy "$new/dosdevices/a:"

    g="$new/$GAME_REL"
    cp -a "$DATA/game" "$g" || die "Could not copy the game (disk full?)."
    mkdir -p "$SAVES"; [ -n "$(ls -A "$SAVES")" ] || cp -a "$g/profiles/." "$SAVES/"
    mkdir -p "$SAVES/saves"
    rm -rf "$g/profiles" "$g/.ok"; ln -s ../../../../saves "$g/profiles"
    put_helpers "$g"
    # Network play finds the other computer by itself (bin/dplayx.dll), so the
    # menu says "Home network" and does not offer to type an address.
    sed -i -E 's/^(TCP\/IP|IPX|Modem)(\r?)$/Home network\2/; s/^Enter name or IP address of other computer(\r?)$/ \1/' "$g/Text.txt"
    ln -s ../../../lib/GeneralUser-GS.sf2 "$new/drive_c/soundfont.sf2"
    ln -s ../../hd "$new/drive_c/hd"

    cat > "$new/drive_c/setup.reg" <<'REG'
REGEDIT4

[HKEY_LOCAL_MACHINE\Software\Wine\Drives]
"a:"="floppy"
"d:"="cdrom"

[HKEY_LOCAL_MACHINE\Software\Wow6432Node\LEGO Media\LEGO Chess\1.00]
"Path"="C:\\LEGO Chess\\"

[HKEY_LOCAL_MACHINE\Software\Wow6432Node\Microsoft\Windows NT\CurrentVersion\Drivers32]
"vidc.cram"="vidfix.dll"
"vidc.msvc"="vidfix.dll"

[HKEY_CURRENT_USER\Software\Wine\X11 Driver]
"EmulateModeset"="Y"

; The game switches its network play off on Windows NT, 2000 and later.
[HKEY_CURRENT_USER\Software\Wine\AppDefaults\Lego Chess.exe]
"Version"="win98"

[HKEY_CURRENT_USER\Software\Wine\WineDbg]
"ShowCrashDialog"=dword:00000000
REG
    ( cd "$new/drive_c" && wine regedit /S 'C:\setup.reg' ) >> "$LOG" 2>&1
    # The videos need the Indeo codec that is on the disc.
    t=$new/drive_c/codec; mkdir "$t"; mv "$g/indeo5.cab" "$t/"
    ( cd "$new/drive_c" && wine extrac32 /Y /E /L 'C:\codec' 'C:\codec\indeo5.cab' ) >> "$LOG" 2>&1
    wine_stop "$new" 30
    sha_ok "$t/IR50_32.DLL" 56760e0ea8c8709f4a0c34bee7289a87188aedd8bddfd05f8f62bee2f3f91238 || die "Could not unpack the video codec. See $LOG"
    grep -q 'EmulateModeset' "$new/user.reg" || die "Wine could not save its settings. See $LOG"
    cp "$t/IR50_32.DLL" "$new/drive_c/windows/syswow64/ir50_32.dll"; rm -rf "$t" "$new/drive_c/setup.reg"
    echo disable > "$new/.update-timestamp"     # no "updating" after the folder is copied
    echo $SETUP_VERSION > "$new/.ok"
    rm -rf "$PREFIX"; mv "$new" "$PREFIX"
}

setup_all() {
    ready && return 0
    preflight || die "Setup cannot start; see the lines above."
    : > "$LOG"
    setup_wine
    wine_env
    setup_cd
    setup_prefix
    ready || die "Setup did not finish. See $LOG"
    rm -rf "$DATA/game"       # the installed copy is in place now
    say "* Ready"
}

take_lock() {
    mkdir -p "$DATA" 2>/dev/null || die "Cannot write in this folder: $HERE"
    have flock || die "Missing program: flock (package util-linux)."
    # Wine refuses a folder that belongs to someone else.
    [ -O "$DATA" ] || die "This copy belongs to $(stat -c %U "$DATA"), and only that user can play it. Install or copy LEGO Chess for yourself: $HERE"
    exec 9> "$DATA/lock" || die "Cannot write in this folder: $DATA"
    flock -w 8 9 || die "LEGO Chess is already running or being set up from this folder."
}
