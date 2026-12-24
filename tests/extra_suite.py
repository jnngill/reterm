"""Tests the terminal extras using the original .KBD, .XLT, .CST and .HLP files.

Usage: extra_suite.py [text]   runs only the cases whose name contains text.
"""
import glob
import os
import shutil
import socket
import stat
import subprocess
import sys
import time

ROOT = 'C:/terminate/dos'
WORK = ROOT + '/build/ex'
BUNDLE = 'C:/terminate/reference/original/bundles/'
LANG = 'C:/terminate/reference/original/lang/'
PORT = 23579
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
ENTER, ESC, UP, DOWN, F10 = '1C0D', '011B', '4800', '5000', '4400'


def key(c):
    return '%04X' % (0x1E00 | ord(c))


def typed(s):
    return [key(c) for c in s] + [ENTER]


def alt(scan):
    return '%02X00' % scan


def rd(p):
    with open(p, 'rb') as f:
        return f.read()


def force(fn, path, _):
    if os.path.exists(path):
        os.chmod(path, stat.S_IWRITE)
        fn(path)


def setup():
    shutil.rmtree(WORK, onerror=force)
    os.makedirs(WORK)
    shutil.copy(ROOT + '/build/RETERM.EXE', WORK)
    for f in ('PHONE/VT100.KBD', 'PHONE/ANSI.KBD', 'PHONE/DK-7BIT.XLT', 'PHONE/SMART.NOT'):
        shutil.copy(BUNDLE + f, WORK)
    open(WORK + '/x.conf', 'w').write('[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 6000\n[dosbox]\nmemsize=1\n[dos]\nver=3.30\n'
                                      '[serial]\nserial1=nullmodem server:127.0.0.1 port:%d transparent:1\n' % PORT)
    open(WORK + '/x2.conf', 'w').write('[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 6000\n[dosbox]\nmemsize=1\n[dos]\nver=3.30\n')


def local(args, keys):
    open(WORK + '/K.TXT', 'w').write(' '.join(keys) + '\n')
    box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x2.conf',
                            '-c', 'mount c ' + WORK, '-c', 'c:', '-c', 'RETERM %s /KEYS:K.TXT /DUMP:D.TXT' % args],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        box.wait(30)
    except subprocess.TimeoutExpired:
        box.kill()
        box.wait()
        raise AssertionError('RETERM did not finish')
    return rd(WORK + '/D.TXT').decode('cp437')


class Line:
    """RETERM on a serial port with this side at the far end."""

    def __init__(self, args, keys):
        open(WORK + '/K.TXT', 'w').write(' '.join(keys) + '\n')
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', PORT))
        self.srv.listen(1)
        self.srv.settimeout(20)
        self.box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x.conf',
                                     '-c', 'mount c ' + WORK, '-c', 'c:', '-c', 'RETERM /OPEN %s /KEYS:K.TXT /DUMP:D.TXT' % args],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.sock, _ = self.srv.accept()
        self.sock.settimeout(0.3)
        self.got = b''

    def read_for(self, secs):
        end = time.time() + secs
        while time.time() < end:
            try:
                d = self.sock.recv(4096)
                if d:
                    self.got += d
            except TimeoutError:
                pass
            except OSError:
                return

    def stop(self):
        if self.box.poll() is None:
            self.box.kill()
            self.box.wait()
        self.srv.close()
        self.sock.close()


RESULTS = []


def case(fn):
    name = fn.__name__.replace('_', ' ')
    if len(sys.argv) > 1 and sys.argv[1] not in name:
        return
    setup()
    try:
        fn()
        RESULTS.append(True)
        print('PASS', name, flush=True)
    except (AssertionError, OSError) as e:
        RESULTS.append(False)
        print('FAIL', name, '-', str(e)[:300], flush=True)


def xlat_tables_translate_incoming():
    raw = rd(WORK + '/DK-7BIT.XLT')
    table = raw[55:311]
    changed = [c for c in range(33, 127) if table[c] != c]
    assert changed, 'the sample table changes nothing'
    c = changed[0]
    open(WORK + '/IN.TXT', 'wb').write(b'x' + bytes([c]) + b'y')
    s = local('/XLT:DK-7BIT.XLT /REPLAY:IN.TXT', [])
    assert 'x' + bytes([table[c]]).decode('cp437') + 'y' in s, repr(s[:30])


def xlat_tables_translate_outgoing():
    raw = rd(WORK + '/DK-7BIT.XLT')
    out = raw[311:567]
    c = next(c for c in range(128, 255) if out[c] != c)
    k = Line('/XLT:DK-7BIT.XLT', ['%04X' % (0x1E00 | c)])
    try:
        k.read_for(4)
    finally:
        k.stop()
    assert bytes([out[c]]) in k.got, (c, out[c], k.got)


def keyboard_file_drives_the_keys():
    k = Line('/EMU:VT-100 /KBD:VT100.KBD', ['3B00', '4800', '5E00'])
    try:
        k.read_for(4)
    finally:
        k.stop()
    assert b'\x1bOP' in k.got, k.got        # F1
    assert b'\x1b[A' in k.got, k.got        # cursor up
    assert b'Put your name here\r' in k.got, k.got      # Ctrl-F1, with ^M expanded


def blank_keys_keep_their_normal_job():
    s = local('/KBD:ANSI.KBD', ['5100'])
    assert 'Port is closed' in s, s[:200]


def history_recalls_with_cursor_up():
    s = local('', [alt(0x22), key('r')] + typed('FIRST') + [alt(0x22), key('r'), UP])
    assert 'FIRST' in s, s[:400]


def smartnote_keeps_the_header_and_adds_lines():
    local('', [alt(0x1E), '5200'] + typed('Remember the milk') + [ESC])
    text = rd(WORK + '/SMART.NOT').decode('latin1')
    assert text.startswith('SMARTNOTE:') and 'Remember the milk' in text
    assert 'default file called SMART.NOT' in text, 'old notes were lost'
    assert not os.path.exists(WORK + '/SMART.BAK')


def screen_image_goes_to_capture():
    open(WORK + '/IN.TXT', 'wb').write(b'Shown on screen\r\n')
    local('/REPLAY:IN.TXT', [alt(0x17)])
    assert b'Shown on screen' in rd(WORK + '/CAPTURE.TXT')


def grabber_feeds_history():
    open(WORK + '/IN.TXT', 'wb').write(b'555-1234 is the number\r\n')
    s = local('/REPLAY:IN.TXT', [alt(0x25), UP, '4700'] + ['4B00'] * 3 + ['1E2D', '1E2D', ENTER, alt(0x70)])
    assert '555-1234' in s, s[:500]


def file_tagger_finds_names_and_sends_them():
    open(WORK + '/IN.TXT', 'wb').write(b'Files: GAME.ZIP and README.TXT here, www not.a.file\r\n')
    k = Line('/REPLAY:IN.TXT', [alt(0x6C), key(' '), DOWN, key(' '), ENTER, alt(0x6D), ENTER])
    try:
        k.read_for(5)
    finally:
        k.stop()
    assert b'GAME.ZIP README.TXT \r' in k.got, k.got


def chat_strings_match_the_original():
    k = Line('', [alt(0x15), alt(0x15)])
    try:
        k.read_for(4)
    finally:
        k.stop()
    assert b'**EMSI_CHTF5D4\r' in k.got and b'**EMSI_TCH3C60\r' in k.got, k.got


def cost_lookup_uses_real_cost_file():
    shutil.copy(BUNDLE + 'UTILS/COST-045.CST', WORK + '/TERMINAT.CST')
    open(WORK + '/RETERM.FON', 'w').write('TEST|43621234|1|19200|8N1|ANSI|||\n')
    k = Line('', [alt(0x20), ENTER, alt(0x23)])
    try:
        k.read_for(3)
        k.sock.sendall(b'OK\r\n')
        k.read_for(2)
        k.sock.sendall(b'CONNECT 9600\r\n')
        k.read_for(6)
        for _ in range(40):
            if k.box.poll() is not None:
                break
            time.sleep(0.25)
    finally:
        k.stop()
    log = rd(WORK + '/USAGE.LOG').decode('latin1')
    assert 'Call to TEST ended:' in log, log
    # 4362 charges 190 or 370 a period; with @START 125 any call costs above 1.25
    line = [l for l in log.split('\n') if 'ended' in l][0]
    assert ', ' in line.split('ended:')[1], line


def online_manual_shows_a_chapter():
    for f in ('TERMINAT.HLP', 'PROTOCOL.HLP'):
        shutil.copy(LANG + f, WORK)
    s = local('', [alt(0x2C), '3B00'])
    assert "Terminate's On-Line Manual" in s, s[:300]
    assert '^h' not in s, 'colour codes shown'


def manual_index_opens_and_finds():
    for f in ('TERMINAT.HLP', 'PROTOCOL.HLP'):
        shutil.copy(LANG + f, WORK)
    s = local('', ['5400', DOWN] + [DOWN] * 4 + [ENTER, key('f')] + typed('Zmodem signature'))
    assert 'Zmodem signature' in s, s[:400]


def manual_compiles_to_plain_text():
    for f in ('TERMINAT.HLP', 'PROTOCOL.HLP'):
        shutil.copy(LANG + f, WORK)
    box = subprocess.run([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x2.conf',
                          '-c', 'mount c ' + WORK, '-c', 'c:', '-c', 'RETERM /MANUAL:MANUAL.DOC'],
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    text = rd(WORK + '/MANUAL.DOC')
    assert b'On-Line Manual' in text and b'Zmodem signature' in text
    assert b'^h' not in text and b'^n' not in text


def text_translate_rewrites_a_file():
    raw = rd(WORK + '/DK-7BIT.XLT')
    table = raw[55:311]
    open(WORK + '/T.TXT', 'wb').write(bytes(range(32, 200)))
    subprocess.run([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x2.conf',
                    '-c', 'mount c ' + WORK, '-c', 'c:', '-c', 'RETERM /XLTFILE:DK-7BIT.XLT,T.TXT'],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=30)
    assert rd(WORK + '/T.TXT') == bytes(table[c] for c in range(32, 200))


def comm_panel_preset_changes_the_line():
    s = local('', [alt(0x19), key('b'), alt(0x19)])
    assert 'Communication' in s and 'COM1, 38400,8N1' in s, s[:600]


def comm_panel_esc_changes_nothing():
    s = local('', [alt(0x19), DOWN, ENTER, ESC, alt(0x19)])
    assert 'COM1, 19200,8N1' in s, s[:600]


def comm_panel_rows_step_values():
    s = local('', [alt(0x19), DOWN, DOWN, ENTER, UP, ENTER])
    assert 'COM1, 19200,5E1' in s, s[:600]      # parity, then data bits wrapping 8 to 5


def system_table_finds_this_machine():
    s = local('', [alt(0x16)])
    assert 'System information' in s and 'Operating system' in s and 'XMS Free' in s, s[:600]


def script_manager_lists_with_descriptions():
    open(WORK + '/ZED.TSL', 'w').write('% ------\n%  ZED.TSL\n% My test script       *TERMINATE*\n')
    s = local('', [alt(0x22)])
    assert 'Script Manager' in s and 'ZED' in s and 'My test script' in s, s[:600]
    assert 'TERMINATE' not in s, 'tag kept'


def script_manager_runs_the_choice():
    open(WORK + '/ZED.TSL', 'w').write('nonsense here\n')
    s = local('', [alt(0x22), ENTER])
    assert 'Script Manager' not in s, s[:300]


def comm_panel_saves_for_the_next_run():
    local('', [alt(0x19), key('b')])
    assert os.path.exists(WORK + '/RETERM.CFG'), 'no file'
    s = local('', [alt(0x19)])
    assert 'COM1, 38400,8N1' in s, s[:600]


def comm_panel_esc_writes_no_file():
    local('', [alt(0x19), DOWN, ENTER, ESC])
    assert not os.path.exists(WORK + '/RETERM.CFG'), 'file written'


def options_override_saved_settings():
    open(WORK + '/RETERM.CFG', 'w').write('PORT=2\nBAUD=38400\nLINE=7E1\n')
    s = local('/BAUD:9600', [alt(0x19)])
    assert 'COM2' in s and '9600,7E1' in s, s[:600]


def bad_saved_settings_keep_the_defaults():
    open(WORK + '/RETERM.CFG', 'w').write('PORT=9\nBAUD=abc\nLINE=zzz\nnonsense\n')
    s = local('', [alt(0x19)])
    assert 'COM1, 19200,8N1' in s, s[:600]


def saved_settings_open_the_port_at_startup():
    s = local('', [alt(0x16)])
    assert 'closed' in s, s[:600]
    open(WORK + '/RETERM.CFG', 'w').write('PORT=1\nBAUD=38400\nLINE=8N1\n')
    s = local('', [alt(0x16)])
    assert 'closed' not in s, s[:600]


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    for fn in (xlat_tables_translate_incoming, xlat_tables_translate_outgoing, keyboard_file_drives_the_keys,
               blank_keys_keep_their_normal_job, history_recalls_with_cursor_up,
               smartnote_keeps_the_header_and_adds_lines, screen_image_goes_to_capture, grabber_feeds_history,
               file_tagger_finds_names_and_sends_them, chat_strings_match_the_original, cost_lookup_uses_real_cost_file,
               online_manual_shows_a_chapter, manual_index_opens_and_finds, manual_compiles_to_plain_text,
               text_translate_rewrites_a_file, comm_panel_preset_changes_the_line,
               comm_panel_esc_changes_nothing, comm_panel_rows_step_values,
               system_table_finds_this_machine, script_manager_lists_with_descriptions,
               script_manager_runs_the_choice, comm_panel_saves_for_the_next_run,
               comm_panel_esc_writes_no_file, options_override_saved_settings,
               bad_saved_settings_keep_the_defaults, saved_settings_open_the_port_at_startup):
        case(fn)
    print('%d of %d passed' % (sum(RESULTS), len(RESULTS)))


main()
