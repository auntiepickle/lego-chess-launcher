# LEGO Chess (1998) on Linux and Windows

If you still have the *LEGO Chess* CD, these scripts will install the game and run it on 64-bit Linux or on Windows 10 and 11. It fills a widescreen monitor, and two people can play each other over a home network.

You need your own copy. The game is not included here, and the scripts never download it.

I have played it on a Linux laptop. The Windows version is still being tested.

## Play

1. Download this project (the green **Code** button, then **Download ZIP**) and unpack it on your own disk, not on a USB stick.
2. Make an image of your CD: one file that holds the whole disc. Any CD program that can save an `.iso` should do. Put it in the `disc` folder. An `.img`, a `.bin` or a `.zip` with the image inside works too.
3. On Windows, double-click `play.cmd`. On Linux, open a terminal in the folder and run `./play.sh`.

The first start takes about a minute. On Linux it also downloads 70 MB. After that the game starts at once and works offline. You don't need an administrator password.

Setup needs 3.5 GB free on Linux and 1.5 GB on Windows.

The first film, about 20 seconds, can't be skipped: leave the keys alone until it ends. The space bar skips the others.

For a desktop icon or a menu entry, run `install.cmd` or `./install.sh`. If something goes wrong, run `play.cmd --check` or `./play.sh --check`; it says what it finds and changes nothing.

Players and saved games are in the `saves` folder. Take it with you if you change computers.

## Play each other

Both computers must be on the same home network, and each needs the game installed this way. One can run Linux and the other Windows.

One player clicks the castle window in the hall and picks *New game for someone else to join*. The other clicks the same window, picks *Join a game started by someone else*, and clicks the first player's name when it appears.

If the name doesn't appear, check that neither computer is on the guest Wi-Fi. If Windows asks about the network, allow it for private networks. The game uses UDP port 26198. You can't play over the internet.

## The picture

The original drew at 640 by 480. This version draws at the full size of your screen. If you miss the old look, start with `--original`; `--hd` brings the new one back.

The flat pictures and the films are as small as they were in 1998. If your graphics card supports Vulkan, your PC can enlarge its own copies: run the install menu and choose *Graphics*. On a laptop the pictures took 25 minutes and the films two hours. You can play while it works.

## What it does to your computer

The game's program files stay as they came. The wider view and the bug repairs are made in memory each time it starts. The game still checks for its CD; it gets your image as a CD drive.

Everything stays in this folder, with these exceptions:

- On Windows, the game keeps its screen settings in the registry, under `HKEY_CURRENT_USER\Software\LEGO Chess`. `--reset` removes them.
- On Linux, Wine puts a few temporary files in `/tmp`.
- The install menu adds shortcuts if you ask it to: desktop, app launcher, Omarchy or Steam.

It downloads two things, and checks the sha256 of both: [Wine 11.0](https://github.com/Kron4ek/Wine-Builds) on Linux, which runs Windows programs, and [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) if you ask for larger pictures.

[docs/details.md](docs/details.md) has the other options, the bugs we found in the game and how they are repaired, and how to build the programs in `bin` yourself.

## Licences

Our code is under the MIT licence, in `LICENSE`. Other people's work is listed in `THIRD-PARTY.md`. LEGO is a trademark of the LEGO Group, which has nothing to do with this project.
