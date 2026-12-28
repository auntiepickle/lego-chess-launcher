# Details

## Five bugs

The repairs to the running game are made only where it holds exactly the bytes they expect. They were written for version 2.05.

**The film that never starts.** The film player counts the milliseconds since the computer was switched on, in a signed 32-bit number. That number runs out after 24.8 days. On a PC left on longer, the clock stands still and the first film waits forever. The player has a second clock, meant for older computers, that doesn't have the fault. We tell it to use that one. (`film_clock` in `src/klib_hd.c`)

**The lost clicks.** The game doesn't listen for mouse clicks. Now and then it asks whether the button is down, and misses any click that falls between two questions. In the hall and in matches it also ignores clicks shorter than an eighth of a second. We note every press as it happens and show it to the game for long enough to be seen. (`src/click.c`)

**The random crash.** When the game builds a scene, it asks for a small block of memory and doesn't clear it. When the scene closes, it frees whatever address it finds in there. If that is old data, the game crashes. We clear the block first. (`src/wide.c`)

**The film that won't listen.** During some films, the first among them, the game doesn't look at its messages. Press a key and Windows decides that the game has hung, and offers to close it. Now it looks during every film, and the space bar skips them all. (`film_keys` in `src/klib_hd.c`)

**The films on Windows.** They need a 1990s Intel codec that comes on the CD. Windows asks the codec to describe itself before opening it, which crashes it, and never tells it to load, so it decodes nothing. We answer the first question ourselves and send the missing message. (`src/codec.h`)

## Options

Use these with `./play.sh` or `play.cmd`.

| Option | What it does |
|---|---|
| `--setup` | installs the game without starting it |
| `--check` | looks for problems |
| `--hd`, `--window`, `--original` | starts full screen, in a window, or with the 1998 graphics, and remembers the choice |
| `--video` | opens the game's own video settings |
| `--sharper`, `--sharper-films` | enlarges the pictures or the films |
| `--update` | gets the newest scripts, if you used `git clone` |
| `--reset` | removes the installed game, and Wine on Linux; keeps saves and enlarged pictures |
| `--debug` | Linux only: starts the game and writes Wine's messages to `data/log.txt` |

If you move the folder, the game still works, but shortcuts point to the old place. Make them again with the install menu.

## Larger pictures and films

The pictures take 180 MB and the films 610 MB, in `data/hd`. Real-ESRGAN itself is a 45 to 47 MB download. You can stop and continue another day.

If this works your graphics card too hard, set the environment variable `LEGOCHESS_HD_PAUSE` to 100. The card then rests after each batch for as long as it worked; 50 is half as long. On Linux: `LEGOCHESS_HD_PAUSE=100 ./play.sh --sharper`.

## Other changes

The story map keeps its old shape, with bars at the sides.

In the installed copy, setup edits one data file, `Text.txt`, so that the English network menu says "Home network" and doesn't ask for an address.

The game looks for its CD only on a PC that has a floppy drive. While you play, Windows shows your image as a CD drive and, if there is no drive A:, gets an empty one. On Linux only the game sees these drives.

## The network

`dplayx.dll` takes the place of Microsoft DirectPlay. It finds the other computer with a broadcast and an mDNS question (UDP port 5353), and then plays over UDP port 26198, or one of the next seven if that is taken. It ignores packets from outside the local network, and routers don't pass its packets on. Nothing is encrypted, and anyone on your network can join an open game. The two players can send each other text messages.

To test a network without the game, run `bin\lantest.exe host` on one PC and `bin\lantest.exe join` on the other. On Linux it is `tests/lantest.sh`.

## The programs in `bin`

| File | What it does |
|---|---|
| `legodisc` | unpacks the game from the disc image |
| `KLIB_OpenGL_PlugIn.dll` | draws the game with Direct3D 9 and makes the repairs; the game loads it as one of its own plug-ins |
| `dplayx.dll` | plays over the network; on Windows it also loads the film codec, for the game only |
| `hdmode.exe` | picks the screen mode before each start |
| `midimap.dll` | plays the MIDI music on Linux |
| `vidfix.dll` | corrects the colours of the small portraits on Linux |
| `hdmake`, `filmdec.exe` | enlarge the pictures and films |
| `lantest.exe` | tests the network |

To build them, install [Zig](https://ziglang.org) 0.17.1 and run `src/build.sh`.
