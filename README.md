# LEGO Chess (1998) on today's Linux and Windows

Scripts and small helpers that install and run the 1998 PC game *LEGO Chess* from
**your own disc image**. The game is not included and is never downloaded.

## Start

1. Put the image of your CD (`.zip`, `.img`, `.iso` or `.bin`) in the `disc` folder.
2. Linux: run `./play.sh`. Windows 10 or 11: double-click `play.cmd`.

The first start sets everything up and takes about a minute. After that it starts
straight away and works offline. No administrator rights, no questions. You can copy,
move or rename the whole folder.

The space bar skips a film.

For a menu with extras, run `./install.sh` (Linux) or `install.cmd` (Windows). It only
shows what your PC has: app launcher, Omarchy, Steam, or a Windows desktop shortcut.

| | Linux | Windows |
|---|---|---|
| Start | `./play.sh` | `play.cmd` |
| Only set up | `./play.sh --setup` | `play.cmd --setup` |
| Look for problems | `./play.sh --check` | `play.cmd --check` |
| Remove the installed game, keep saves | `./play.sh --reset` | `play.cmd --reset` |
| Get newer scripts (in a `git clone`) | `./play.sh --update` | `play.cmd --update` |
| Graphics: sharp full screen, original, window | `--hd`, `--original`, `--window` | the same |
| Make sharper pictures, films (optional) | `--sharper`, `--sharper-films` | the same |
| The game's video settings | `./play.sh --video` | `play.cmd --video` |

Players and saved games are in `saves/`. The same folder works on both systems.

## Graphics

The game fills the whole screen at its full resolution, widescreen too, with smooth edges.
The original drew 640x480. The story map keeps its old shape, with bars at the sides.
To go back to the 1998 look, choose *Graphics* in the menu or start with `--original`; the
choice is remembered, and `--hd` brings the sharp picture back.

Two faults of the original game are repaired while it runs: a random crash when a match
starts or ends, and quick mouse clicks that did nothing.

**Sharper pictures and films (optional).** The flat pictures and the films are still small
from 1998. Your PC can enlarge its own copy of them with
[Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) (a 45 to 47 MB download). This needs a graphics
card with Vulkan; the menu shows it only if yours can do it. On a laptop the pictures took about
25 minutes and 180 MB, the films about 2 hours and 610 MB. You can play meanwhile, and stop and go on later.
To go easier on the graphics card, set `LEGOCHESS_HD_PAUSE=100` first: it then rests after each batch
for as long as it worked (50 = half as long).

On Windows the game keeps its screen settings in the registry, under
`HKEY_CURRENT_USER\Software\LEGO Chess`; `--reset` removes them. Apart from that and a desktop shortcut, the scripts write only in the folder.

## Two players on a home network

One player clicks the **castle window** in the hall and picks *New game for someone else
to join*. The other clicks the same window, picks *Join a game started by someone else*,
and clicks the first player's name when it appears. Nobody types an address.
Linux and Windows can play each other.

It works only between computers on the same home network: nothing passes a router. The two
players can send each other text messages in the game; nobody outside the network can.

If the game does not appear: both computers must be on the same network (not a guest
Wi-Fi, which keeps devices apart). If Windows asks, click **Allow** for private networks;
between two Windows PCs, at least one has to allow it. The port is UDP 26198.
This does not connect to an original, unmodified copy of the game.

## What is downloaded

- Linux: [Wine 11.0](https://github.com/Kron4ek/Wine-Builds) (about 70 MB, checked by
  sha256), into `data/`. It needs a 64-bit PC with the usual desktop libraries and
  3.5 GB free during setup.
- Windows: nothing. It needs 1.5 GB free on an NTFS drive.
- Only if you ask for sharper pictures: Real-ESRGAN, checked by sha256, into `data/hd/`.

## How it works

The game's program files are not changed; widescreen and the two repairs are made in memory
while it runs. The game still checks for its CD, and gets your image as a CD drive. One data file in the installed copy, `Text.txt`, is edited so
that the network menu says "Home network" and shows no address line (English version).

| File in `bin/` | What it is for |
|---|---|
| `legodisc`, `legodisc.exe` | reads the disc image and unpacks the game from it |
| `dplayx.dll` | home-network play, in place of Microsoft DirectPlay; on Windows also loads the disc's own film codec, for the game only |
| `midimap.dll` | plays the MIDI music (Linux) |
| `vidfix.dll` | right colours and see-through parts in the small portraits (Linux) |
| `KLIB_OpenGL_PlugIn.dll` | the renderer (Direct3D 9), widescreen and the two repairs; the game loads it as one of its own plug-ins |
| `hdmode.exe` | picks the screen mode before each start |
| `hdmake`, `hdmake.exe`, `filmdec.exe` | make the sharper pictures and films |
| `lantest.exe` | tests the network without the game: `lantest host` on one PC, `lantest join` on the other (Linux: `tests/lantest.sh`) |

All are built from `src/` by `src/build.sh` with [Zig](https://ziglang.org) 0.17.1.

## Licences

Our own code is under the MIT licence, see `LICENSE`. Others' work is listed in
`THIRD-PARTY.md`. LEGO is a trademark of the LEGO Group, which has nothing to do with
this project.
