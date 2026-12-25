# abc80sim for macOS

An emulator of the Swedish Luxor **ABC80** and **ABC802** computers from
around 1980. This is a fork of
[sasq64/abc80sim](https://github.com/sasq64/abc80sim) that builds and runs
on the Mac. That project is in turn a light fork of H. Peter Anvin's
[abc80sim](https://git.zytor.com/abc80/abc80sim/)
([GitHub](https://github.com/hpax/abc80sim)), which he has maintained for
many years and still develops.

<img src="docs/screenshot.png" width="640"
     alt="The game Pinball running in the emulator in 40-column mode">

**[Try it in your browser](https://kjepo.github.io/abc80sim/)**, with nothing
to install (the page is in Swedish). You can open your own `.bas` and `.bac` files
there, and save your programs as `.bas` files. On a phone or tablet you type on a
picture of the ABC80 keyboard.

## Build it on a Mac

You need Apple's command line tools (`xcode-select --install`) and
[Homebrew](https://brew.sh). Then:

```sh
brew install cmake sdl2 sdl2_image
git clone https://github.com/kjepo/abc80sim.git
cd abc80sim
mkdir build
cd build
cmake ..
make
./emu
```

Start `emu` from inside `build`, because it looks for its files in the
current directory. `./emu --abc802` starts an ABC802 instead. See
[Options](#options) for more.

## Try a program

Start with `./emu --40` to get the ABC80's usual 40-column screen, as in the
picture above, and type:

```
LOAD CAS:PINBALL
RUN
```

The emulator runs at the original 3 MHz, so this takes almost two minutes to
load. To speed it up, press Ctrl-Option-3 while loading (unlimited speed) and
Ctrl-Option-1 afterwards (back to 3 MHz).

In [Pinball](https://github.com/kjepo/pinball), hold and release Space to
launch the ball. `Z` is the left flipper, `M` or `-` the right one, and Space
moves both.

There are more programs in `build/abcdir`, such as `MUZAK`, which plays music.

`SAVE "CAS:name"` and `LIST "CAS:name"` write a program back to the same
folder (ABC80 only), as `name.bac` (tokenized) and `name.bas` (text).

Text programs must use the ABC80's own 7-bit characters, where `}{|` are åäö
and `][\` are ÅÄÖ. Files with UTF-8 letters in them do not load, but text
pasted with Cmd-V is converted.

## Options

Give options when you start the emulator, for example `./emu --40 -s 6`.
These are the ones you are most likely to need:

| Option                    | What it does                                          |
|---------------------------|-------------------------------------------------------|
| `--abc80`, `--abc802`     | Which computer to emulate (default ABC80)             |
| `-4`/`--40`, `-8`/`--80`  | Start with 40 or 80 columns (default 80)              |
| `-s`, `--speed` *MHz*     | CPU speed, or `max` for no limit (default 3.0)        |
| `-k`, `--kb` *n*          | Memory size in K, 1-32 or 64 (ABC80, default 64)      |
| `--old-basic`             | Use BASIC 1.0 instead of 1.2 (ABC80)                  |
| `--faketype`, `--realtype`| How key presses are sent, see below (ABC80)           |
| `-h`, `--help`            | List all options                                      |

**Key presses:** with `--realtype` a key is down for as long as you hold it,
which games need. With `--faketype` every key press is very short, so that
keys do not repeat wildly at high speed. The emulator uses `--faketype` above
12.5 MHz and `--realtype` otherwise, also when you change the speed while it is
running, unless you choose one of them yourself. Option-F switches between
them.

### Files and folders

| Option                    | What it does                                          |
|---------------------------|-------------------------------------------------------|
| `-Df`, `--filedir` *dir*  | Folder shared with the emulator (default `abcdir`)    |
| `-Dc`, `--casdir` *dir*   | Folder for `CAS:` files, if not the same as above     |
| `-Fc`, `--casfile` *file* | File to load with a plain `LOAD CAS:`                 |
| `-Dd`, `--diskdir` *dir*  | Folder with disk images (default `abcdisk`)           |
| `-Ds`, `--scrndir` *dir*  | Folder for screenshots (default: current folder)      |
| `-Dm`, `--dumpdir` *dir*  | Folder for memory dumps (default: current folder)     |
| `-Fw`, `--tape` *file.wav*| Decode a cassette recording at start                  |
| `-Dt`, `--taperecdir` *dir*| Also save what Option-T hears as WAV files           |
| `-Cp`, `--printcmd` *cmd* | Command that prints a file, with `*` for its name (default `lpr '*'`) |

### For developers

| Option                    | What it does                                          |
|---------------------------|-------------------------------------------------------|
| `-t`, `--trace` *events*  | Trace events such as `cpu`, `io`, `disk` or `cas`; `--trace help` lists them |
| `-Ft`, `--tracefile` *file*| Write the trace to a file instead of the terminal    |
| `-e`, `--console`         | Turn on the `PRC:` device, which prints to the terminal |
| `-Fe`, `--consolefile` *file* | Turn on `PRC:` and write its output to a file     |
| `-b`, `--no-basic`        | Start without the BASIC ROM                           |
| `-d`, `--no-device`       | Start without the device driver ROMs                  |

Any other file names on the command line are read as Intel hex files and
loaded into memory at start, which is handy for trying out Z80 code.

## Keys

| Key                | Action                                              |
|--------------------|-----------------------------------------------------|
| Cmd-V              | Type the clipboard into the emulator                |
| Ctrl-C             | Stop a running BASIC program                        |
| Option-Q           | Quit                                                |
| Option-R           | Reset                                               |
| Option-S           | Save a screenshot                                   |
| Option-F           | Switch between short and real key presses           |
| Option-T           | Listen to a cassette (press again to stop)          |
| Ctrl-Option-1/2/3  | 3 MHz / 30 MHz / unlimited speed                    |

## Load a real cassette

Connect a cassette player to the audio input, or hold it near the
microphone, press Option-T and play the tape. macOS may ask for microphone
access for the terminal. The programs end up in `build/abcdir`. To decode a
recording instead, use `./emu --tape recording.wav`, or
`./wav2cas -o outdir recording.wav` without starting the emulator.

## Build the web version

This needs [Emscripten](https://emscripten.org) (`brew install emscripten`):

```sh
emcmake cmake -S . -B build_web
cmake --build build_web
python3 -m http.server 8123 --directory build_web/site
```

Then open <http://localhost:8123/>. The folder `build_web/site` can be put on
any web server that uses HTTPS. The live version is in the `gh-pages` branch.

## What is new in this fork

 - Display and keyboard fixes for macOS, and clipboard paste
 - Loading of real cassettes from audio or WAV files
 - `SAVE` and `LIST` to `CAS:` on the ABC80
 - A model of the SN76477 sound chip, with correct timing
 - 3 MHz as the default speed
 - A web page that loads and runs the programs for you

## Credits and licence

The emulator was written by Jonas Yngvesson around a Z80 emulator by David
Gingold and Alec Wolman. H. Peter Anvin has maintained
[abc80sim](https://git.zytor.com/abc80/abc80sim/) for many years and rewritten
large parts of it; this fork descends from his version 3.4. The SDL2 port and
WebAssembly support come from the project this was forked from. The sound
timing builds on ideas from
[abc80-pico](https://github.com/andersrcarlsson-stack/abc80-pico-public)
(MIT).

There is no single licence for the whole project. Some files carry their own
notices, such as `src/z80.c` and `src/print.c` (GPL v2 or later).

---------------------

# Earlier README

Version 3.5 changes:
 - ported to SDL2
 - Added a sound driver based of info from Mikrodatorns-ABC
 - add emscripten as a possible build target (webassembly)

Files in abcdir is accessed by load cas: [filename]

Building linux:
```sh
mkdir build
cd build
cmake ../
make
```

Building webassembly requires emscripten (tested with 4.0.22)
```sh
mkdir build_emscripten
cd build_emscripten
emcmake cmake ../
make

# test with localhost
cd ..
python3 coop-coep-server.py 8080

#navigate to http://localhost:8080/build_emscripten/emu.html

```

---------------------

This version has been substantially modified by H. Peter Anvin
<hpa@zytor.com> from the original version.  The original README is
included but may not apply anymore.

Version 2.1 includes support for undocumented Z80 instructions, and
uses SDL for output.  It supports ABC80 display in 40- or 80-character
modes.

It also includes the PR:/PRA:/PRB: "special" printer device from the
ABC80-in-an-FPGA project from www.abc80.org instead of the magic
UNX:/LIB: device.  This allows abc80sim to be used as a development
platform.

I would like to move both display and printing to Qt rather than SDL
and lpr, but I have no idea when I will have time for that.

Files to be accessed with PRA: (text) or PRB: (binary) should live in
the "abcdir" subdirectory; the "abcdisk" subdirectory can contain disk
images in UFD-DOS format.


---------------------


This directory contains the source for an ABC80 emulator under X-windows. The
program is built around a Z80 emulator by David Gingold <gingold@think.com>
and Alec Wolman <wolman@crl.dec.com> who wrote it to use in an emulator for
TRS-80. I have corrected a few bugs in the emulator and also modified it
slightly to fit in the ABC80 model.

Beware that the program runs at maximum CPU at all times, it never
blocks for IO except when reading and writing files.

The program emulates most of the functionality in the ABC80 including
the real time clock. The sound chip, and most of the PIO functions
(like the casette-tape inteface) are not emulated though. There is
however a new device called UNX: which get installed as the default
device. This allows reading and writing of files to the UNIX
filesystem. The list of error code explanations is now emulated :-)

If the program crashes your X-server will probably be left with auto-repeat
turned off. This is fixed with the command: "xset r". It might be a good idea
to define a shell alias as "abc80; xset r".


Have fun!

--Jonas Yngvesson (jonas-y@isy.liu.se)


Building and installation
-------------------------

1. Edit the Makefile. You might need to change the compiler and its
   options. You need an ANSI-C compiler.
   You will probably also like to change the following macros: 
   ABCDIR, BINDIR, MANDIR and MANEXT.

   `ABCDIR` should point to a directory where some
   program specific files are stored, the PROM contents for example. The font
   used in the window are also stored in a directory in ABCDIR.

   `BINDIR` should point to the directory where the executable
   program should be installed. 

   `MANDIR` should point to the directory where the manual page should
   be installed with extension indicated by MANEXT

   The variable `DEFINES` should be used for any other configuration options,
   read the Makefile to see what options are available.

2. Type "make install". Hopefully that will be enough.


Acknowledgments
---------------
    David Gingold <gingold@think.com>
    Alec Wolman <wolman@crl.dec.com>
      Wrote the excellent z80-emulator on which the whole program is based.

    Anders Andersson <andersa@Mizar.DoCS.UU.SE>
      Corrected several important bugs, contributed to the screen handling
      and generally provided a lot of good comments and suggestions.

    Peter Johansson <d89-pjo@nada.kth.se>
      Corrected the file IO functions.

    Niclas Wiberg <nicwi@isy.liu.se>
      Fixed the OpenWindows fonts. Provided several ideas and a lot
      of support in the beginning of the development.

    Jan Danielsson <jan@isy.liu.se>
      Helped me read the PROMs in their DATA IO equipment.

    Bo Kullmar <bk@kullmar.kullmar.se>
      Helped me get in touch with DIAB.

    DIAB
      Gave me permission to distribute the PROM-contents.

    Kjell Enblom <kjell-e@lysator.liu.se>
      Lent me his copy of "Avancerad programmering p� ABC80"


Revision history
----------------
1.0:   First public (well) release.

1.1:   File IO handling fixed (Peter Johansson)
       Made sure the X-window was mapped before drawing in it.
       Added fonts for OpenWindows.

1.1.1: Fixed bug in font handling which caused SIGSEGV under OpenWindows.
       Fixed fonts so that DEL (chr$(127)) worked under OpenWindows.

1.1.2: Use od setitimer() instead of ualarm() for portability.
       Cleaned up code, added checks for failing malloc()s, removed
       private declarations of system functions, changed bzero() to memset().

1.1.3: Support in the Makefile for small endian machines.
       Support for systems without SIGIO.

1.2    Fix of frustrating bug which caused loss of typed characters on slow
       X-servers (read: OpenWindows).

       The UNX: device seem to be working properly at last.

       New device LIB: to read contents of current directory.

       The much asked for list of error explanations is now available as
       a window wich can be pulled out from under the "main" window. It
       doesn't behave quite right when bringing windows back and front in the
       stack yet, and the text is *very* small, but it's there.

       You don't exit the emulator bye hitting "F1" anymore (it wasn't very
       portable), instead, give the command "BYE" and you will exit to the
       (D)OS :-).

       The "device driver" is now stored in Intel-hex format and the file
       z80asm.tar contains an assembler and disassembler which can be used for
       hacking that and other things to be read into the emulator.

       There is a man-page.

       Various minor bugfixes and portability changes.

       A couple of stupid BASIC example files (*.BAC) is shipped in the
       realese. You might find LIB.BAC entertaining :-)
