# MAGI

The MAGI screen from Evangelion as a three-way random picker. Tap the center
and the cores flicker while the selector beeps, then lock on BALTHASAR, CASPER
or MELCHIOR (or your own words). The chosen name is printed to stdout. A virus
can corrupt the pick.

Plain C with SDL2 and SDL2_ttf. Built for OpenBSD. The code is portable, but
it has not been tested on Linux yet.

## Screenshot

![MAGI screenshot](media/magi.png)

![MAGI virus](media/virus.png)

## Video

[media/magi.mp4](media/magi.mp4)

## Build

    make          build ./magi
    make strip    strip the binary
    make clean    remove the binary

The Makefile works with BSD make and GNU make.

## Dependencies

OpenBSD:

    doas pkg_add sdl2 sdl2-ttf

Debian, Ubuntu:

    sudo apt install build-essential pkg-config libsdl2-dev libsdl2-ttf-dev \
        fonts-noto-cjk fonts-dejavu-core

Arch:

    sudo pacman -S base-devel pkgconf sdl2 sdl2_ttf noto-fonts-cjk ttf-dejavu

Fonts: Noto Sans, Noto Sans CJK and Noto Serif CJK (Japanese titles and words).
The usual install paths for OpenBSD, Debian and Arch are built in. To use
other files, set MAGI_FONT (Latin text and names) and MAGI_KANJI (titles).

## Run

    ./magi [-w] [-k] [-s speed] [word1 [word2 [word3]]]

    -w   windowed, default is fullscreen
    -k   hide the cursor
    -s   pick speed, 1 is the timing of the original video (about 2.9 s),
         default 1.5 (about 1.9 s). Flicker and beeps scale together.

Words replace the panel names: 1 is MELCHIOR (bottom right), 2 is BALTHASAR
(top), 3 is CASPER (bottom left). Words with kanji or kana use the CJK font,
and long words shrink to fit.

## Controls

- Tap or click the center (MAGI): start a pick.
- i: force the virus.
- ESC: quit.
- MAGI_DEBUG=1 in the environment prints click coordinates to stderr.

## Notes

- Each pick has a 35 % chance of a virus. It also appears on its own every
  25 to 75 s while idle. It covers the three panels, leaves two squares free,
  then clears. A corrupted pick is discarded and repeated.
- Random numbers come from arc4random_uniform on OpenBSD and glibc 2.36 or
  newer, and from rand() elsewhere.

## License

MIT, see [LICENSE](LICENSE).
