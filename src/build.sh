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
rm -f ../bin/*.pdb ../bin/*.lib
