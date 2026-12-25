# RETERM

A new DOS recreation of Terminate 5.00: terminal, file transfers, PreScription
scripts, file manager, BBS host and FidoNet mailer. It runs on an 8086 or later,
MS-DOS 3.3 through 7.x. TerMail, the mail editor,
is not part of it; `Alt-F11` starts one of your own.

There is also a version for 64-bit Windows 10 and 11, with the same screens in a window
of its own, for serial ports, telnet and SSH. See [RETERM for Windows](#reterm-for-windows).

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

## RETERM for Windows

Download `RETERM-WIN.ZIP` from the [releases](https://github.com/jnngill/reterm/releases).
The program is one file, `RETERM.EXE`; nothing to install. Its settings go beside it, so put it in a
folder where you may write. It is built from the same source as the DOS version, and the
keys, screens and files are the same. It is not signed, so Windows may warn when you first
start it.

**Serial.** `Alt-P` lists the COM ports of the computer, USB adapters too, up to
921600 baud. While a program that you start with the `!P` code runs, it has the port and
RETERM does not; most modems hang up when a port changes hands, unless they are set to
ignore DTR (`AT&D0`).

Many a modem on USB or Wi-Fi restarts when the port is opened or a call is hung up, and
hears nothing for some seconds. Before a call RETERM waits up to 20 seconds for its `OK`,
and it leaves the port open between calls. In the terminal, wait for it yourself.

**Telnet and SSH.** Write the address in the phone number of a phonebook entry, or in
`Alt-D`, `M`, or after `/DIAL:`

| Number | Calls |
| --- | --- |
| `bbs.example.com` or `bbs.example.com:6400` | telnet, port 23 if none is given |
| `ssh://name@example.com` or `ssh://example.com:2222` | SSH, port 22 if none is given |
| `tcp://example.com:4000` | a plain connection |
| `modem:bbs.example.com:6400` | leaves the address to a modem on the serial port |
| `555-1234` | the modem, as ever |

Add `/utf8` or `/cp437` to the end when letters or boxes come out wrong. Telnet starts
with CP437, as boards use; SSH works it out from what arrives.

**Telnet as a port.** Choose `Telnet` in `Alt-P` (press `T`), in the COM port field of a
phonebook entry, or with `/PORT:Telnet`. It works like a COM port with a modem in it: type
`ATDT bbs.example.com:6400` in the terminal and it answers `CONNECT` or `NO CARRIER`.
`+++`, `ATH`, `ATO`, `ATZ` and hanging up with `Alt-H` do what they do on a modem. Port 23
is used if you give none. It makes calls only; nobody can call it, so it is of no use to
host mode.

On the first SSH call to a host you see the fingerprint of its key and decide. It is then
kept in `RETERM.KNW`, and a host whose key has changed is refused. To log in, RETERM takes
the user name and password of the phonebook entry if there is a password; if not, it tries
the SSH agent of Windows, then `RETERM.KEY` beside the program, then `id_ecdsa` and
`id_rsa` in your `.ssh` folder, and then asks. A key file that has a passphrase, or of the
kind Ed25519, works through the agent only.

**The window** can have any size. Drag to copy, and paste with the right button,
`Shift-Ins` or `Ctrl-Shift-V`. `Alt-F4` belongs to RETERM; the window closes with its
X button.

**What differs from DOS.** Names longer than 8.3 show in a short form, though they keep
their real name on the disk. Host mode answers a modem, not calls by telnet or SSH. There
is no FOSSIL driver, no memory swapping, and no interrupt or address to set up for a port.
Scripts cannot set the clock. Passwords in the phonebook are plain text here too, unless
`Crypt cfg/fon` is on.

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
| `RETERM.KNW` | Windows: the keys of the SSH hosts you accepted |
| `RETERM.KEY` | Windows: your private SSH key, if you put one here. Give it to nobody |

Faxes go to `FAX\IN` and `FAX\OUT` as TIFF files. `Alt-F12` needs a Class 2 fax modem.

`RETERM.EXE` is read again while it runs, so leave its disk in place.

`Alt-O` opens the configuration. Rows in dark grey are Terminate functions that
RETERM does not have. The two previous copies of the configuration and phonebook are
kept as `.CBK`/`.2CB` and `.PBK`/`.2BK`.

## Building and testing

`bash build.sh` from Git Bash needs Open Watcom in `C:\terminate\tools\watcom`.
`bash win/build.sh` makes the Windows program, `win\build\RETERM.EXE`, and needs
[Zig](https://ziglang.org) 0.15 as its C compiler.
The test suites in `tests\` need DOSBox-X, Python and lrzsz. See `SPEC.md`, which
also lists what is unfinished and what has never been tried on real hardware.

## Licence

RETERM is free software under the MIT licence; see `LICENSE`. Keep that file with every
copy, including a copy of the program alone.

RETERM is a new program, written from the manuals, the file formats and the screens of
Terminate 5.00. It follows that program's layout, menu labels and keys, and contains none
of its code, manual or help text. It has no connection with Terminate's authors or owners.

The Windows program contains [libssh2](https://libssh2.org), which has a licence of its
own: keep `win\libssh2\COPYING` with copies of that program as well.

The licence covers RETERM only. Terminate is "Copyright (c) 1992,97 Strathrory Systems
Limited"; being abandoned does not end that copyright. None of its files are in this
repository, and none should be added: no disk image, no `reference\` or `build\` (tests
unpack original files there), no original `.HLP`, `.KBD`, `.XLT`, `.CST` or `.TSL` files.

Several test suites read original files from `C:\terminate\reference` and cannot run
without them. The scripts expect this repository in `C:\terminate\dos`.
