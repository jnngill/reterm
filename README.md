# RETERM

A new DOS recreation of Terminate 5.00: terminal, file transfers, PreScription
scripts, file manager, BBS host and FidoNet mailer. It runs on an 8086 or later,
MS-DOS 3.3 through 7.x. TerMail, the mail editor,
is not part of it; `Alt-F11` starts one of your own.

## Running it

Download `RETERM.ZIP` from the [releases](https://github.com/jnngill/reterm/releases) (or build it, see
below), copy `RETERM.EXE` to a DOS machine and run `RETERM`. `Alt-Z` lists the keys.

On a MiSTer it can also run from the shared `E:` drive, if `SHARE` is not loaded. With
`SHARE`, the driver of that drive (MISTERFS) makes DOS mix up files that are open at the
same time, in any program, so RETERM checks for it and will not start from there. Take
the `SHARE` line out of `AUTOEXEC.BAT`, or run RETERM from `C:`.

The MiSTer's modem (MidiLink) keeps carrier detect on when the other side hangs up, and
ignores DTR by default: press `Alt-H` when `NO CARRIER` appears, and before leaving with
`Alt-X`.

    RETERM /PORT:2 /BAUD:19200     choose a serial port
    RETERM /HOST                   answer calls as a BBS
    RETERM /NC                     start in the file manager
    RETERM /SCRIPT:LOGIN           run a script
    RETERM /POINT                  open the mail window

`RETERM ?` lists every switch. For the online manual, copy the original `*.HLP`
files beside it or into `HELP\`.

## Settings

| File | Holds |
| --- | --- |
| `RETERM.CFG` | Everything set in `Alt-O` and `Alt-P`, including passwords in plain text unless `Crypt cfg/fon` is on |
| `RETERM.FON` | Phonebook. A number can be an address such as `bbs.example.com:6400`, up to 55 characters. Passwords are plain text |
| `HOST\RETERM.HST` | Host mode settings |
| `RETERM.MLR` | Mailer settings |
| `RETERM.PRO` | External protocols |
| `RETERM.MON` | Call costs by month |
| `T-EVENT.BBS` | Timed events |

Faxes go to `FAX\IN` and `FAX\OUT` as TIFF files. `Alt-F12` needs a Class 2 fax modem.

`RETERM.EXE` is read again while it runs, so leave its disk in place.

`Alt-O` opens the configuration. Rows in dark grey are Terminate functions that
RETERM does not have. The two previous copies of the configuration and phonebook are
kept as `.CBK`/`.2CB` and `.PBK`/`.2BK`.

## Building and testing

`bash build.sh` from Git Bash needs Open Watcom in `C:\terminate\tools\watcom`.
The test suites in `tests\` need DOSBox-X, Python and lrzsz. See `SPEC.md`, which
also lists what is unfinished and what has never been tried on real hardware.

## Licence

RETERM is free software under the MIT licence; see `LICENSE`. Keep that file with every
copy, including a copy of the program alone.

RETERM is a new program, written from the manuals, the file formats and the screens of
Terminate 5.00. It follows that program's layout, menu labels and keys, and contains none
of its code, manual or help text. It has no connection with Terminate's authors or owners.

The licence covers RETERM only. Terminate is "Copyright (c) 1992,97 Strathrory Systems
Limited"; being abandoned does not end that copyright. None of its files are in this
repository, and none should be added: no disk image, no `reference\` or `build\` (tests
unpack original files there), no original `.HLP`, `.KBD`, `.XLT`, `.CST` or `.TSL` files.

Several test suites read original files from `C:\terminate\reference` and cannot run
without them. The scripts expect this repository in `C:\terminate\dos`.
