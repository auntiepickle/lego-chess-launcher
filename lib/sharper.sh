# Sharper pictures and films (optional). Sourced after common.sh.
# Everything is made on this PC from the player's own disc and stays in data/hd.
UP_URL=https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesrgan-ncnn-vulkan-20220424-ubuntu.zip
UP_SHA=e5aa6eb131234b87c0c51f82b89390f5e3e642b7b70f2b9bbe95b6a285a40c96
UP=$HD/upscaler-linux

# The graphics driver keeps a cache; it stays in this folder too.
hdmake() { XDG_CACHE_HOME=$DATA/home/.cache "$HERE/bin/hdmake" "$@"; }

# Is there a graphics card that can do it? Takes well under a second.
hd_possible() { hdmake check >/dev/null 2>&1; }
# hd_state pictures|films: "done", "part" (can go on) or "no"
hd_state() { hdmake status "$HD" 2>/dev/null | sed -n "s/^$1 //p"; }
hd_running() { hdmake status "$HD" 2>/dev/null | grep -qx running; }
hd_stop() { hdmake stop "$HD"; }
hd_remove() { hdmake remove "$HD" "$1"; }

hd_upscaler() {
    [ -f "$UP/.ok" ] && return 0
    step "Downloading the picture enlarger Real-ESRGAN (47 MB, once)"
    mkdir -p "$HD"; fetch "$UP_URL" "$HD/upscaler.zip" "$UP_SHA"
    rm -rf "$UP" "$UP.new"; hdmake unzip "$HD/upscaler.zip" "$UP.new" || die "Could not unpack the enlarger."
    : > "$UP.new/.ok"; mv "$UP.new" "$UP"; rm -f "$HD/upscaler.zip"
}

hd_make() { # pictures|films; the game can be played meanwhile
    local why
    why=$(hdmake check 2>&1) || die "This PC cannot make sharper pictures: $why"
    ready || { take_lock; setup_all; exec 9>&-; }
    hd_upscaler
    if [ "$1" = pictures ]; then
        hdmake pictures "$PREFIX/$GAME_REL" "$UP" "$HD" --disc "$CD"
    else
        cp "$HERE/bin/filmdec.exe" "$PREFIX/drive_c/filmdec.exe"
        # The disc's own codec reads the films, in the game's Wine. No window opens.
        ( wine_env; export WINEPREFIX=$PREFIX; unset DISPLAY WAYLAND_DISPLAY; cd "$PREFIX/drive_c" || exit 1
          hdmake films "$CD" "$UP" "$HD" "$WINEDIR/bin/wine" 'C:\filmdec.exe' 'D:\{}' - )
    fi
}
