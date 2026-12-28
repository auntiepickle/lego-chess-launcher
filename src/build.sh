#!/usr/bin/env bash
# Rebuilds the small helpers for Linux and Windows. Needs only Zig 0.17.1
# (https://ziglang.org/download/) as "zig" on PATH or in $ZIG.
set -euo pipefail
cd "$(dirname "$0")"; ZIG=${ZIG:-zig}; mkdir -p ../bin
S="legodisc.c third_party/blast.c third_party/miniz.c"
"$ZIG" cc -target x86_64-linux-musl   -static -O2 -s -o ../bin/legodisc     $S
"$ZIG" cc -target x86_64-windows-gnu          -O2 -s -o ../bin/legodisc.exe $S
"$ZIG" cc -target x86-windows-gnu -shared -O2 -s -o ../bin/midimap.dll midimap.c midimap.def -lwinmm
"$ZIG" cc -target x86-windows-gnu -shared -O2 -s -o ../bin/vidfix.dll vidfix.c vidfix.def
"$ZIG" cc -target x86-windows-gnu -shared -O2 -s -o ../bin/dplayx.dll lanplay.c lanplay.def -lws2_32 -liphlpapi -lole32
"$ZIG" cc -target x86-windows-gnu         -O2 -s -o ../bin/lantest.exe lantest.c -lole32
# The high-definition renderer, and the program that picks the screen mode.
"$ZIG" cc -target x86-windows-gnu -mcpu=pentium4 -shared -O2 -s -o ../bin/KLIB_OpenGL_PlugIn.dll klib_hd.c \
    -DWIDE_NO_CONSTRUCTOR -DCLICK_NO_CONSTRUCTOR wide.c click.c hdfiles.c klib_hd.def -lgdi32 -luser32 -ladvapi32
"$ZIG" cc -target x86-windows-gnu -O2 -s -o ../bin/hdmode.exe hdmode.c -ladvapi32 -luser32
# The maker of the sharper pictures and films.
H="hdmake.c third_party/miniz.c -DMINIZ_NO_STDIO"
"$ZIG" cc -target x86_64-linux-gnu.2.28          -O2 -s -o ../bin/hdmake     $H -ldl -lm
"$ZIG" cc -target x86_64-windows-gnu -municode   -O2 -s -o ../bin/hdmake.exe $H
"$ZIG" cc -target x86-windows-gnu -municode      -O2 -s -o ../bin/filmdec.exe filmdec.c -lavifil32 -lmsvfw32 -lwinmm
# shaders.h is made from sharp.hlsl: build fxc.c, then on Windows or Wine: fxc.exe sharp.hlsl shaders.h
rm -f ../bin/*.pdb ../bin/*.lib
