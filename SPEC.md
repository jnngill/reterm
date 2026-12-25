# RETERM: DOS recreation of Terminate 5.00

RETERM is a new implementation written from the Terminate 5.00 manuals and
observed files. No original code or manual text is reused. The originals stay
in `C:\terminate\reference` as a local reference and are not part of RETERM.

## Target

- 8086 or later, MS-DOS 3.3 through 7.x, real mode, 640 KB conventional memory.
- Open Watcom C, large model, 8086 instructions only (`-ml -0`).
- 80x25 text mode, direct video (colour or mono adapter).
- Serial and Hayes modem only. DOS has no TCP stack, so no telnet.

## Build and test

    bash build.sh       (from Git Bash; output in build\)

| Test | Proves | How |
| --- | --- | --- |
| `tests/termtest.c` | Emulator, music and midnight, 36 checks | Run `TERMTEST.EXE` in DOS, read `TEST.LOG` |
| `tests/uarttest.c` + `uart_peer.py` | UART ISR, 2000 bytes each way | `tests/uart.conf` |
| `tests/modem_peer.py` | Dial, CONNECT, keys out, auto replies | `tests/dial.conf` |
| `/REPLAY /KEYS /DUMP` | UI in real video memory | `tests/dos33-8086.conf` |
| `tests/xfertest.c` | Hostile remote filenames, 14 checks | Run `XFERTEST.EXE`, read `XFER.LOG` |
| `tests/xfer_suite.py` | 22 transfer cases against lrzsz `sz`/`rz` | `python -I tests/xfer_suite.py` |
| `tests/sc/SEMANTIC.TSL` | Language semantics, 102 checks | `RETERM /SCRIPT:SEMANTIC`, read `SEM.LOG` |
| `tests/sc_suite.py` | 21 original 1997 scripts run unattended | `python -I tests/sc_suite.py` |
| `tests/login_suite.py` | Scripted BBS logins against a simulated board | `python -I tests/login_suite.py` |
| `tests/host_suite.py` | 31 host cases: a simulated modem and caller, real `sz`/`rz`, deliberate attacks | `python -I tests/host_suite.py` |
| `tests/mail_suite.py` | 14 mail cases: two RETERMs and a simulated phone network | `python -I tests/mail_suite.py` |
| `tests/snap.c`, `tests/orig.py` | Drives and photographs other DOS programs, such as the original | `orig.py DIR SECS PROG KEYS...` |
| `tests/loadcmp.c` | Compares how DOS loads two copies of a program, for a suspect drive | `LOADCMP good.exe suspect.exe` |
| `tests/config_suite.py` | 33 live cases: `Alt-O`, status line, AutoDialer, `Alt-M`, IEMSI, phonebook, played against a fake modem | `python tests/config_suite.py` |
| `tests/feature_suite.py` | Phonebook tools, costs, swapping, drivers, external protocols, screens, passwords, faxes | `python tests/feature_suite.py` |
| `tests/runall.sh` | Every suite, slow ones in parts | `bash tests/runall.sh DIR` |
| `tests/extra_suite.py` | 26 cases: extras on the original data files, the Alt-P, Alt-U and Alt-G screens, and saved settings | `python -I tests/extra_suite.py` |
| `tests/fm_suite.py` | 37 file manager cases, checked on real files and a full floppy image | `python -I tests/fm_suite.py` |

### The Windows program

    bash win/build.sh           (Zig 0.15 in PATH, or ZIG=path; output in win\build\)
    bash win/build.sh check     the same, but it stops at undefined behaviour

| Test | Proves | How |
| --- | --- | --- |
| `tests/net_suite.py` | Telnet, SSH and TCP calls, keys and host keys, Zmodem both ways, a modem that restarts, the telnet port, the keyboard | `python tests/net_suite.py`, with `tests/sshd` built to `build/sshd.exe` (`go build`) |
| `tests/winbox.py` | The DOS suites on the Windows program | `python tests/winbox.py tests/SUITE.py`, or `WIN=1 bash tests/runall.sh DIR` |
| `tests/winshot.py` | A picture of the window, dot by dot | `winshot.py DIR OUT.png 1000x660 KEYS` |

`RETERM_HEADLESS` in the environment keeps the window hidden, takes keys and gives pictures
by messages, and keeps the program away from the serial ports of the computer and from the
SSH agent. `winbox.py` stands in for DOSBox-X: it gives each program a private drive R: for
the test's C:, which only that program can see.

Never let a test program write to C: or another real drive: `winbox.py` stops when its
letters R: and Q: are taken. These cases are for DOS only and fail there: in
`config_suite`, default device and external macros (UART addresses); in `extra_suite`,
system table and bad saved settings (COM9 is a good port); in `feature_suite`, swapping to
disk, both FOSSIL cases, IRQ, both long addresses (Windows calls those itself), memory, big
shell and external protocol (it sees R:); in `fm_suite`, the three with a floppy.

## Program map

| Original | Size | Purpose | Stage |
| --- | --- | --- | --- |
| TERMINAT.EXE (terminal) | 1.5 MB | ANSI, VT-52/100/220, Avatar, phonebook, scrollback, capture | 1 done |
| TERMINAT.EXE (protocols) | | Zmodem, Ymodem, Xmodem, Xmodem-1K, ASCII; PgUp/PgDn | 2 done |
| SCRIPT.EXE + TSL | 61 KB | PreScription compiler and interpreter | 3 done |
| Autologin, Alt-N, Alt-S, login script per phonebook entry | | Terminal extras | 3 done |
| Keyboard editor, translate tables, usage log, cost files, ANSI music | | Terminal extras | 3b done |
| TERMINAT.EXE (file manager), NC.BAT | | Alt-F two-pane manager | 4 done |
| HOST.EXE, TSUP files | 37 KB | BBS host mode: users, menus, doors, bulletins | 5 done |
| Mailer (EMSI, IEMSI, point system, events) | | FidoNet mail sessions | 6 done, no further work |
| TERMAIL.EXE, TMUTIL | 739 KB | Mail reader, JAM and QWK bases | 7 skipped |
| FAX.EXE | 200 KB | Class 1/2 fax send, receive, view | 8 skipped |
| MANUAL, PRINTDOC, TEXT_XLT, sample data | | Online manual and tools | 9 done |
| UTILS, PHONE, DOCS bundles | | Third-party programs, sample files, documents | Not recreated |

Left out: REGISTER.EXE, key files, prize-draw branding (shareware machinery);
CAPI/ISDN, Digiboard (need hardware to verify); OS2.EXE, WINDOWS.EXE (not DOS).

## The Windows program

`win/` holds what differs; everything else is `src/`, compiled for a flat 64-bit machine.

- `compat/`: the headers of Watcom's DOS library. `dosish.h` is included before every file
  of `src/` and defines `RETERM_WIN`. `char` is unsigned there as in Watcom, and `int` has
  32 bits, so code that counts on 16 must say so.
- `machine.c`: the machine. Text memory at B800, which the window draws; INT 16h keys; the
  clock at 40:6C; the parts of INT 10h, 21h and 33h that are called. RETERM runs on one
  thread, the window on another. The font is Consolas; lines and blocks are drawn.
- `files.c`: file calls. Names over 8.3 appear under their short name or, where the drive
  has none, under one made from a checksum, and all calls understand both.
- `line.c`: takes the place of `uart.c`. A line is a COM port, telnet, SSH or plain TCP, with
  threads of its own between it and two ring buffers. Telnet answers to negotiation but does
  not begin it, so a plain service works at the same address.
- `ssh.c`: the SSH call on libssh2 (`libssh2/`, see the README there). `netdial.c`: what a
  phone number means, and the questions on the screen.
- The telnet port is port 256 (`TELNET_PORT`), written `Telnet` in the phonebook. In
  `line.c` it is a line whose thread is a small AT modem. `uart_net()` is 0 for it, so
  dialing, scripts and carrier work as with a modem. It does not answer calls.
- `RETERM_COM1=host:port` in the environment makes COM1 a serial port on the network.

## Memory plan

RETERM.EXE is a large model program with overlays: the parts after `begin` in `build.sh`
are read from the EXE when they are needed, into an area of 40 KB. Interrupt handlers stay
in memory. The program, overlay area included, takes about 370 KB; scrollback takes up to
64 KB more but always leaves 90 KB free. `-zt20` keeps texts and arrays out of the 64 KB
default data segment. The C runtime's `_TEXT` is limited to 64 KB too, so time zone and
`strftime` routines are not linked. `swap.asm` must come first in memory: when RETERM swaps
itself out, that part and nothing else stays behind.

`fixreloc.py` reorders the relocation table after linking. MISTERFS copies a DOS buffer up
to a zero byte on every request, and while DOS loads a program that buffer holds the
table; without an early zero in each block of 99 entries DOS's own data is overwritten.

## Transfer rules

- Remote filenames become safe 8.3 names; paths and DOS device names are removed.
- Existing files are never overwritten; the name is incremented (.BIN, .BI1).
- Zmodem resumes only when `RETERM.RES` matches name, size and date.
- Zmodem ZCOMMAND is always refused. `/NOAUTO` turns off automatic Zmodem.

## PreScription notes

- `.TSL` source is compatible. `.TSC` files use RETERM's own bytecode, so `.TSC`
  files compiled by the original cannot be run.
- Learned from the 1997 scripts, not the manual: a stray comma or `=` after a
  command name is legal; `WriteLnText` joins several values; `WriteText` with one
  argument uses the last text file; surplus function arguments are dropped; a
  function may assign to its own name; `Print` and `GotoXY` always work inside
  the current window, whatever `InWindow` says.
- Guessed: `SetTerminal` slots are 1 ANSI, 2 VT-100, 3 VT-220, 4 VT-52, 5 Avatar.
- `For` tests before the body, so a loop already past its end never runs.
- The script `Upload` command runs one session per file; the file picker and
  host mode send a whole batch in one Zmodem or Ymodem session.
- `SendFax` always sets IOResult to 1, as RETERM has no fax. Protocols 6, 8, 9 and 10 (Xmodem-1K-G, Ymodem-G,
  Kermit, CompuServe B+) and external protocols set IOResult to 1.
- Without a window, `Print` cannot reach row 25; the commands taking coordinates can.

## File manager notes

- Started with `Alt-F`, with `/NC` from DOS, or by leaving the upload name blank
  after `PgUp`, when Space tags files and Return sends them.
- Copying a file onto itself is refused by comparing DOS TRUENAME paths. A failed
  copy leaves no partial file; a move deletes the source only after a full copy.
- Any answer but Y declines a delete. Read-only files and non-empty directories
  ask a second time.
- DOS critical errors fail the call; "Abort, Retry, Fail" never appears.
- `V` is an internal viewer, because no external lister is configured, limited to
  8000 lines. `E` runs the program in the EDITOR variable, or EDIT.
- `TERMINAT.EXT` is read in the original format, `txt:  command`, with `?` wildcards,
  !F and !D. `@LIST` and `@PKTVIEW` entries are not understood.

## Host mode notes

- Started with `Alt-F8`, or `/HOST` from DOS. `/HOST1` ends after one call.
- Reads the original HOST files: `T-TEXT.BBS`, `T-HOTKEY.BBS`, `T-FILES.BBS`,
  `T-PUBLIC.BBS`, the `.ANS`/`.ASC` screens, `BULLE???.TXT` and `NEWS.TXT`, with
  built-in English text when they are absent. Menus expand `$T`, `$P` and `$Xn`.
- Own formats: `HOST\RETERM.HST` (settings, as `KEY value` lines), `T-USERS.BBS`,
  `T-MSG.BBS`, `T-LAST.BBS`, `T-HOLD.BBS` (`user|path|delete` lines).
- Shutdown exits with errorlevel 248, which TE.BAT calls HostShutDown.
- A caller can only name a plain 8.3 file or wildcard in an area open to them.
  Paths, `..`, devices and the host's own data files are refused, and those files
  never appear in listings. Supervisors alone may use full paths.
- Sessions end on carrier loss, idle timeout or time limit. Three bad passwords
  or three refused names end the call. An unknown menu key does nothing, so line
  noise cannot fill the line with redrawn menus.
- Supervisors are created only at the local keyboard (`U`). `NEWSECURITY` cannot
  grant more than Privileged.
- Passwords are salted and hashed with a CRC-based function. That stops casual
  reading of T-USERS.BBS but is not strong by modern standards.
- Doors get DOOR.SYS and DORINFO1.DEF; the port is released with DTR left up.

## Mailer notes

- Set up in `RETERM.MLR`; `Alt-F7`, `/POINT`, `/BOSS[:n]` and `/CALL:addr` use it.
  `T-EVENT.BBS` holds events as `SMTWTFS HH:MM TYPE parameters` lines, with TYPE
  being RUN, CALL, ERRORLEVEL or SYSTEM. These formats are RETERM's own.
- Outbound is BinkleyTerm style, as the manual describes: `NNNNnnnn.?LO`, `.?UT`,
  `.REQ`, a `.PNT` folder for points, and `OUTBOUND.zzz` for other zones.
- Netmail is written as a Type 2+ packet. EMSI uses plain Zmodem (`ZMO`): ZedZap's
  8K blocks and YooHoo/2U2 are not implemented.
- A claimed address proves nothing. Waiting mail goes only to a caller whose
  password matches, a wrong password ends the call, and unknown systems get
  nothing and deliver into `UNSECURE\`.
- A file request must be a plain name found in `OKFILE.TXT`, as a listed directory
  or an `@MAGIC path` alias. At most 16 files are served per session.
- EMSI constants and field names come from the original program's binary, and the
  CRC reproduces all eight constants found there.
- The original runs fully in DOSBox-X with `country=45` set: `tests/orig.py` drives it past
  first-run setup. It has still never been a transfer or mail test partner.

## Extras notes

- Translation tables (`.XLT`, `/XLT:file`, Alt-W) and keyboard maps (`.KBD`,
  `/KBD:file`, Alt-=) read and write the original 600 and 2000 byte formats.
- `TERMINAT.CST` is read in the original format and the cost goes in `USAGE.LOG`.
  Costs show as units/100, ignoring the file's own decimal point, currency strings
  and pay-by-period settings.
- Online manual: Shift-F1, or F1 in a dialog with a chapter. It reads the original
  `.HLP` files from this directory, `TLAN_001\` or `HELP\`; they are not part of
  RETERM. `/MANUAL:file` writes them as one document; DOS `COPY` then prints it.
- `/XLTFILE:table,file` replaces TEXT_XLT.

## Known gaps so far

- Windows: no Ed25519 or passphrase key files (the agent can sign with them, which has not
  been tried), no SSH certificates, port forwarding or SFTP, no proxy. Host mode does not
  take telnet or SSH calls. Serial ports were compiled and read through, but nothing was sent
  through a real one. The drawing was looked at on one computer.
- Still grey, because RETERM has nothing behind them: network lock, second host device,
  callback wait, mail device control, handshake choice (EMSI only), fax class and error
  correction (Class 2 only), 100 and 132 column screens with Find textmodes, and phonebook
  import from Telix, Qmodem, TeleMate, FrontDoor, Procomm, PCPLUS, Communique and RenCom
  Pro, whose file formats were not at hand. The definable BBS list and commafile imports
  can take exports from those.
- Fax: tested only against a simulated Class 2 modem. No Class 1, no CAS board, no
  polling, no error correction. Files are Group 3 TIFF. The code tables were checked with
  the TIFF decoder of Windows. Printing (PCL and Epson 9 pin) was compared with no printer.
- FOSSIL was tested with the small driver in `tests/fossil.c` and the BIOS port with
  DOSBox-X, both at COM1. No X00, BNU or cFos, and no ISDN hardware, has been tried.
- External protocols were tested with a batch file standing in for the program. The DSZ
  and HS/Link entries offered at first are written from memory.
- Swapping was tested to disk; EMS and XMS were not.
- File lists can be searched and tagged from, not packed or unpacked.
- The phonebook holds 100 systems; a longer file is shown in part and never written.
- The file manager lists 1,000 files in each window, or fewer when memory is short, and says
  so when a directory has more.
- A phone number or address holds 55 characters. Over 24, it covers the speed in the directory;
  over 43, the directory shows the start of it and three dots.
- Scrambling the settings and phonebook keeps casual eyes out and no more. Files encrypted
  from the fax menu use XTEA with a key made from the password.
- Country codes and time zones are winter time and written from memory.
- Zmodem's Always overwrite is left out on purpose: RETERM never overwrites a download.
- ANSI music, Doorway mode, BREAK and CD audio have little or no test: DOSBox-X was
  given no CD, the speaker's output was not checked, and Doorway needs Scroll Lock.

- Mail: every session test is RETERM against RETERM. No other mailer has been
  tried, and the IEMSI packet layout and its CRC-32 rest on memory of FSC-0056.
  No BBSnext, YooHoo, auto request, device control,
  time sync with the boss, or request passwords. ZedZap is RETERM to RETERM only.

- Host mode: no
  callback, second device, file attach or `Mark files`; news is listed in full
  rather than compiled to NEWS.ANS; most host settings are edited as a text file.

- File manager: no directory copy or move across tagged items, no F1-F10 utility
  bar, no CD-ROM detection, no GIF information, no FidoNet addresses on mail
  files. `I` shows sizes only, with no warning monitor. Holding Shift for recent
  paths, `E`, `J`, and the Esc copy abort have no automated test.

- MINITERM and AUTOCALL compile but were not run; KEYSCAN reads INT 16h directly,
  so scripted keys cannot drive it. Most scripts were checked for clean
  completion, not screen by screen; DEMO, TIMER and BULLETIN.ANS were inspected.
- Mouse commands, `Interrupt`, port and memory access, `Exec`, `SetDate` and
  `SetTime` have little or no test coverage.
- Phonebook passwords are plain text in RETERM.FON unless Crypt cfg/fon is on.

- Esc abort, disk-full handling and multi-file batches have no automated test.
- Ymodem-G and Kermit are not built in; an external protocol can supply them.
- lrzsz is the only outside implementation tested; the original's Zmodem was not.

- ANSI music is off until Alt-2, because `ESC[M` also means delete-line. With it on,
  `ESC[M` opens a tune only when a music letter follows.
- CGA snow is not suppressed on real IBM CGA cards.
- Verified in DOSBox-X and on the MiSTer's ao486 and Z486 cores with their network modem,
  never on an original PC or a real telephone modem.

## Screens

Screens and default colours follow captures of the running original (attributes read
from video memory). Shared colours are in `src/ui.h`.

- Copied: status line, Alt-Z page, dialing directory, window frames and shadows, input
  fields, Alt-T and transfer protocol menus, file manager frame. Keys RETERM lacks stay
  on the Alt-Z page in dark grey.
- Alt-X asks only during a call; the original left at once when offline. Whether it asks
  during a call was not observed.
- Alt-P is the Communication panel: rows step a value on Return, A to L and 1 to 4 apply
  at once, Esc changes nothing. Only UART ports 1 to 4 exist, so Device and COM5-8 are grey.
  Applied settings are written to `RETERM.CFG` in the current directory; at startup that
  file is read and the port opened. `/PORT:`, `/BAUD:` and `/LINE:` override it for that run. Dialling a phonebook entry
  uses its own settings and does not change the file.
- Alt-U is the system table (`src/sysinfo.c`). Lines the original filled from checks RETERM
  does not make (TaskView, Adlib, cache, CPU speed, Stacker) are left out rather than faked.
  The 8088 and V20/V30 are reported as 8086 and 80186.
- Alt-G is the Script Manager. The original keeps its list in its configuration; RETERM
  lists `*.TSL` from the current directory, with the first useful comment as description.
- Alt-O is `src/config.c`: one table of settings drives `RETERM.CFG` and every menu. Window
  frames match the original cell for cell, except Fax and Registration info. Host and
  point settings rewrite only their own lines in `RETERM.HST` and `RETERM.MLR`.
- Alt-M, Alt-F4, Alt-V, Shift-Esc and the blanker are in `src/misc.c`.
- The AutoDialer runs only from the phonebook. Scripts dial once, without the window.
- An early modem reply used to be missed, because the match buffer began with zero bytes.
  It is now filled with spaces and must never hold a zero.
