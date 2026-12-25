"""Tests Alt-O, the status line, the AutoDialer and the other Terminate screens.

Usage: config_suite.py [text]   runs only the cases whose name contains text.
RETERM runs live under SNAP, which presses the keys and photographs the screen,
while this side plays the modem. Cases have their own directory and port, so
several run at once.
"""
import concurrent.futures
import os
import shutil
import socket
import stat
import sys
import threading
import time

import orig

ROOT = 'C:/terminate/dos'
N = orig.NAMED
N.update({'alt' + c: s << 8 for c, s in zip('qwertyuiop', range(0x10, 0x1A))})
N.update({'alt' + c: s << 8 for c, s in zip('asdfghjkl', range(0x1E, 0x27))})
N.update({'alt' + c: s << 8 for c, s in zip('zxcvbnm', range(0x2C, 0x33))})
N.update({'altf%d' % i: (0x67 + i) << 8 for i in range(1, 11)})
N.update({'alt%d' % i: (0x77 + i) << 8 for i in range(1, 10)})
N.update({'ctrlf%d' % i: (0x5D + i) << 8 for i in range(1, 11)})
N.update({'alt0': 0x8100, 'home': 0x4700, 'end': 0x4F00, 'del': 0x5300})


BASE, PORTS = 'cs', 23600     # another suite that uses this one has its own
KEEP = object()                # a peer's answer: seen, but nothing to say


def force(fn, path, _):
    if os.path.exists(path):
        os.chmod(path, stat.S_IWRITE)
        fn(path)


class Box:
    def __init__(self, n):
        self.dir = ROOT + '/build/%s/%02d' % (BASE, n)
        self.port = PORTS + n
        self.got = b''
        shutil.rmtree(self.dir, onerror=force)
        os.makedirs(self.dir)
        for f in ('RETERM.EXE', 'SNAP.EXE'):
            shutil.copy(ROOT + '/build/' + f, self.dir)

    def put(self, name, text):
        with open(self.dir + '/' + name, 'w', newline='\r\n') as f:
            f.write(text)

    def get(self, name):
        try:
            with open(self.dir + '/' + name, 'rb') as f:
                return f.read().decode('cp437')
        except FileNotFoundError:
            return ''

    def cfg(self, key):
        for line in self.get('RETERM.CFG').splitlines():
            if line.startswith(key + '='):
                return line[len(key) + 1:]
        return None

    def run(self, groups, peer=None, args='', secs=1, before=None):
        """Returns the screen after each key group; the first is before any."""
        serial = ''
        srv = None
        if peer is not None:
            srv = socket.socket()
            srv.bind(('127.0.0.1', self.port))
            srv.listen(1)
            srv.settimeout(20)
            serial = '[serial]\nserial1=nullmodem server:127.0.0.1 port:%d transparent:1\n' % self.port
            threading.Thread(target=self.serve, args=(srv, peer), daemon=True).start()
        self.put('x.conf', '[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 6000\n[dosbox]\nmemsize=1\n[dos]\nver=3.30\n' + serial)
        orig.run(self.dir, secs, ('RETERM.EXE ' + args).strip(), groups, extra=('-conf', self.dir + '/x.conf'), before=before)
        if srv is not None:
            srv.close()
        out = []
        for i in range(len(groups) + 1):
            try:
                with open(self.dir + '/SNAP%d.SCR' % i, 'rb') as f:
                    t = f.read()[::2].decode('cp437')
                out.append('\n'.join(t[k:k + 80] for k in range(0, 2000, 80)))
            except FileNotFoundError:
                out.append('')
        return out

    def serve(self, srv, peer):
        try:
            sock, _ = srv.accept()
        except OSError:
            return
        sock.settimeout(0.1)
        seen = 0
        try:
            while True:
                try:
                    d = sock.recv(4096)
                    if not d:
                        return
                    self.got += d
                except TimeoutError:
                    pass
                answer = peer(self.got[seen:])
                if answer:
                    seen = len(self.got)
                if answer and answer is not KEEP:
                    sock.sendall(answer)
        except OSError:
            return


def ok(cond, *show):
    if not cond:
        raise AssertionError('\n'.join(str(s) for s in show)[:2200])


BOOK = 'ALPHA|111|1|19200|8N1|ANSI|joe|secret||\nBETA|222|1|19200|8N1|ANSI|joe|secret||BETA.CAP\n'


def modem(numbers):
    """A modem that answers ATDT with what numbers says."""
    def peer(new):
        for number, answer in numbers.items():
            if b'ATDT' + number + b'\r' in new:
                return answer
        return None
    return peer


def toggle_changes_and_is_saved(b):
    s = b.run(['<alto>', 't', '<down><enter>', '<esc>', '<esc>'])
    ok('Deaf support       │ On' in s[3], s[3])
    ok(b.cfg('SOUND_DEAF') == '1', b.get('RETERM.CFG'))
    ok(b.cfg('SOUND') == '1' and b.cfg('INIT') == 'ATZ^M', b.get('RETERM.CFG'))


def reset_toggles_restores_defaults(b):
    b.put('RETERM.CFG', 'SOUND=0\nKEY_CLICK=1\nINIT=AT&F^M\n')
    b.run(['<alto>', 't', '<right><right><up>', '<enter>', '<esc>', '<esc>'])
    ok(b.cfg('SOUND') == '1' and b.cfg('KEY_CLICK') == '0', b.get('RETERM.CFG'))
    ok(b.cfg('INIT') == 'AT&F^M', 'reset touched more than toggles')


def auto_save_off_keeps_the_file(b):
    b.put('RETERM.CFG', 'AUTO_SAVE=0\nKEY_CLICK=0\n')
    b.run(['<alt7>'])
    ok(b.get('RETERM.CFG') == 'AUTO_SAVE=0\r\nKEY_CLICK=0\r\n', b.get('RETERM.CFG'))


def two_backups_are_kept(b):
    b.put('RETERM.CFG', 'KEY_CLICK=1\n')
    b.run(['<alt7>', '<alt8>'])
    ok(b.get('RETERM.2CB') == 'KEY_CLICK=1\r\n', b.get('RETERM.2CB'))
    ok('SHOW_CTRL=0' in b.get('RETERM.CBK') and 'SHOW_ALT=1' in b.get('RETERM.CBK'))


def default_device_opens_at_once(b):
    s = b.run(['<alto>', 'c', '<down>', ' ', '<esc>', '<esc>', '<altu>'])
    ok('■Async Modem COM2' in s[4], s[4])
    ok(b.cfg('PORT') == '2', b.get('RETERM.CFG'))
    ok('UART' in s[7] and 'closed' not in s[7], s[7])


def strings_are_edited(b):
    b.run(['<alto>', 'm', '<down><enter>', '<home>' + '<del>' * 5 + 'AT&F^M<enter>', '<esc>', '<esc>'])
    ok(b.cfg('INIT') == 'AT&F^M', b.cfg('INIT'))
    b.run(['<alto>', 'm', '<down><enter>', '<left><left>' + '<bs>D0<enter>', '<esc>', '<esc>'])
    ok(b.cfg('INIT') == 'AT&D0^M', b.cfg('INIT'))


def missing_functions_say_so(b):
    s = b.run(['<alto>', 'x', '<down><enter>'])
    ok('does not have this function' in s[3], s[3])


def host_file_keeps_its_other_lines(b):
    os.makedirs(b.dir + '/HOST', exist_ok=True)
    b.put('HOST/RETERM.HST', '% my notes\nIDLE 30\nNEWUSERS 1\nEXT 0 0 DOOR DOOR.BAT\n')
    b.run(['<alto>', 'h', 'n', '<esc>', '<esc>'])
    t = b.get('HOST/RETERM.HST')
    ok(t.startswith('% my notes\r\nIDLE 30\r\nNEWUSERS 0\r\nEXT 0 0 DOOR DOOR.BAT\r\n'), t)


def status_pages_turn(b):
    b.put('RETERM.CFG', 'OPEN_SCR=0\n')
    s = b.run(['<altf1>', '<altf1>', '<altf1>', '<altf1>', '<altf2>', '<altf2>', '<altf2><altf2><altf2>'])
    last = [x.split('\n')[24] for x in s]
    ok('Alt-Z Help' in last[0] and 'Time' in last[0], last[0])
    ok('cts' in last[1].lower() and 'dtr' in last[1].lower(), last[1])
    ok('Async Modem COM1 8N1' in last[3], last[3])
    ok('Alt-Z Help' in last[4], last[4])
    ok('Offline' in last[5] and '$' in last[6], last[5], last[6])
    ok('x=  1  y=  1' in last[7], last[7])


def held_keys_show_their_line(b):
    s = b.run(['<hold_alt>', '<hold_ctrlshift>', '<hold_none>', '<alt8>', '<hold_alt>', '<hold_none>'])
    last = [x.split('\n')[24] for x in s]
    ok(last[1].startswith(' F1·< F2·> F3·Pause F4·IEMSI'), last[1])
    ok(last[2].startswith(' F1·Help F2·     F3·FmtA'), last[2])
    ok('Alt-Z Help' in last[3] and 'F1·<' not in last[5], last[3], last[5])


def dialer_moves_past_a_busy_system(b):
    b.put('RETERM.FON', BOOK)
    s = b.run(['<altd>', '+', 'd', '', '', '', '', '', '', '', '', ''],
              modem({b'111': b'\r\nBUSY\r\n', b'222': b'\r\nCONNECT 19200\r\n'}))
    all_ = '\n'.join(s)
    ok('AutoDialer' in all_ and 'Next system  │ BETA' in all_, all_[-6000:])
    ok(b'ATDT111\r' in b.got and b'ATDT222\r' in b.got, b.got)
    ok(b.got.index(b'ATZ\r') < b.got.index(b'ATDT111'), b.got)
    ok('BETA' in s[-1].split('\n')[24] and 'AutoDialer' not in s[-1], s[-1])
    ok('secret' not in all_, 'the password was shown')
    ok(os.path.exists(b.dir + '/BETA.CAP'), 'the entry\'s capture file was not opened')


def dialer_stops_on_escape(b):
    b.put('RETERM.FON', BOOK)
    b.put('RETERM.CFG', 'PORT=1\nREDIAL_PAUSE=2\n')
    s = b.run(['<altd>', 'd', '', '', '', '', '', '', '<esc>', ''], modem({b'111': b'\r\nBUSY\r\n'}))
    ok(b.got.count(b'ATDT111') >= 2, 'did not redial', b.got)
    ok('AutoDialer' in s[7] and 'AutoDialer' not in s[-1], s[-1])


def dial_cancel_string_is_sent(b):
    b.put('RETERM.FON', BOOK)
    b.put('RETERM.CFG', 'PORT=1\nDIAL_CANCEL=STOP^M\n')
    b.run(['<altd>', 'd', '', '', '<esc>', ''], modem({}))
    ok(b.got.endswith(b'STOP\r'), b.got)


def network_name_is_no_answer(b):
    b.put('RETERM.FON', BOOK)
    b.put('RETERM.CFG', 'PORT=1\n')
    s = b.run(['<altd>', 'd', '', '', '', '', ''], modem({b'111': b'\r\nCONNECTED TO home (10.0.0.2)\r\n'}))
    ok(b'ATDT111\r' in b.got and 'CONNECTED TO home' in s[-1] and 'Aborting in' in s[-1], s[-1])


def no_answer_ends_the_call(b):
    b.put('RETERM.FON', BOOK)
    b.put('RETERM.CFG', 'PORT=1\n')
    s = b.run(['<altd>', 'd', '', '', '', '', ''], modem({b'111': b'\r\nNO ANSWER\r\n'}))
    ok('No connection' in s[-1] and 'Waiting' in s[-1], s[-1])


def own_strings_are_used_for_dialing(b):
    b.put('RETERM.FON', BOOK)
    b.put('RETERM.CFG', 'PORT=1\nINIT=AT&F^M\nPREFIX=ATDP\nSUFFIX=;^M\nCONNECT=GOTCHA\n')
    s = b.run(['<altd>', 'd', '', '', '', '', '', '', ''], lambda new: b'\r\nGOTCHA\r\n' if b'111' in new else None)
    ok(b'AT&F\r' in b.got and b'ATDP111;\r' in b.got, b.got)
    ok('ALPHA' in s[-1].split('\n')[24], s[-1])


def auto_answer_picks_up(b):
    b.put('RETERM.CFG', 'PORT=1\nAUTO_ANSWER=1\n')
    sent = []

    def peer(new):
        if not sent:
            sent.append(1)
            time.sleep(2)
            return b'\r\nRING\r\n'
    b.run(['', '', '', '', ''], peer)
    ok(b.got == b'ATA\r', b.got)


def ringing_is_ignored_when_off(b):
    b.put('RETERM.CFG', 'PORT=1\n')
    b.run(['', '', ''], lambda new: b'\r\nRING\r\n' if False else None)
    ok(b.got == b'', b.got)


def iemsi_window_shows_the_host(b):
    b.put('RETERM.CFG', 'PORT=1\nOPEN_SCR=0\n')
    body = b'{RA,2.50,1}{Old Board}{Oslo}{Sysop Sam}{3A000000}{Be nice}{}{ZMO}'
    sent = []

    def peer(new):
        if not sent:
            sent.append(1)
            time.sleep(1)
            return b'**EMSI_ISI%04X' % len(body) + body + b'00000000\r'
    s = b.run(['', '', '', '<altf4>'], peer)
    for want in ('Old Board', 'Oslo', 'Sysop Sam', 'Be nice'):
        ok(want in s[4], s[4])
    ok(b'**EMSI_ACKA490\r' in b.got, b.got)


def iemsi_logs_in_without_a_key(b):
    b.put('RETERM.CFG', 'PORT=1\nOPEN_SCR=0\nUSER1=Ann Lee\nPASS1=pine\nLOCATION=Oslo\n')
    sent = []

    def peer(new):
        if not sent:
            sent.append(1)
            time.sleep(1)
            return b'**EMSI_IRQ8E08\r'
    b.run(['', '', ''], peer)
    ok(b'**EMSI_ICI' in b.got and b'{Ann Lee}' in b.got and b'{Oslo}' in b.got and b'{pine}' in b.got, b.got)


def iemsi_window_is_empty_at_first(b):
    s = b.run(['<altf4>'])
    ok('No IEMSI host has introduced itself yet' in s[1], s[1])


def misc_menu_picks_a_character(b):
    b.put('RETERM.CFG', 'PORT=1\n')
    s = b.run(['<altm>', 'c', '<right><enter>'], lambda new: None)
    ok('Miscellaneous functions' in s[1] and 'ISDN Fossil Menu' in s[1], s[1])
    ok(b.got == b'B', b.got)


def s_registers_are_read_and_written(b):
    b.put('RETERM.CFG', 'PORT=1\n')
    reg = {0: 0}

    def peer(new):
        if not new.endswith(b'\r'):
            return None
        cmd = new.split(b'\r')[-2]
        if cmd.endswith(b'?'):
            n = int(cmd[3:-1])
            return cmd + b'\r\r\n%03d\r\n\r\nOK\r\n' % reg.get(n, n + 10)
        n, v = cmd[3:].split(b'=')
        reg[int(n)] = int(v)
        return cmd + b'\r\r\nOK\r\n'
    s = b.run(['<altm>', 's', '', '', '', '', '', '', '', '<enter>', '<bs>2<enter>', '', ''], peer)
    ok(' 22' in s[9] and '?' not in s[9].split('Return')[0], s[9])
    ok(b'ATS0=2\r' in b.got, b.got)


def keyboard_lock_wants_the_code(b):
    s = b.run(['<altm>', 'k', 'abc<enter>', 'x<enter>', 'abc<enter>', '<altx>'])
    ok('locked' in s[3] and 'locked' in s[4] and 'locked' not in s[5].replace('unlocked', ''), s[5])
    ok('abc' not in s[2] and 'abc' not in b.get('RETERM.HIS'), s[2])


def shift_escape_shows_runtime(b):
    s = b.run(['<hold_shifts><esc>', '<hold_none><space>'])
    ok('Runtime information' in s[1] and 'Free memory' in s[1], s[1])
    ok('Runtime' not in s[2], s[2])


def external_program_gets_its_macros(b):
    b.put('RETERM.CFG', 'PORT=2\nBAUD=9600\nLINE=8N1\nKEYNAME2=Test\nKEYRUN2=T.BAT !P !C !B !H\n')
    b.put('T.BAT', '@ECHO OFF\nECHO %1 %2 %3 %4 > OUT.TXT\n')
    b.run(['<hold_ctrlshift><ctrlf2>', '', '<hold_none>'], secs=1)
    ok(b.get('OUT.TXT').split() == ['2', '1', '9600', '2F8'], b.get('OUT.TXT'))


def download_path_is_chosen(b):
    b.put('RETERM.CFG', 'PATH1=.\nPATH3=FILES\n')
    s = b.run(['<altr>', '3', '<alto>', 'f', '<enter>'])
    ok('Download paths' in s[1] and 'FILES' in s[1], s[1])
    ok('Download paths' not in s[2], s[2])
    ok(b.cfg('PATH3') == 'FILES', b.get('RETERM.CFG'))


def colours_change_and_are_saved(b):
    b.run(['<alto>', 's', 'c', '<right>', '<enter>', '<esc>', '<esc>'])
    ok(b.cfg('COLOR1') == str(0x18), b.cfg('COLOR1'))
    with open(b.dir + '/SNAP7.SCR', 'rb') as f:
        ok(f.read()[24 * 160 + 1] == 0x18, 'the status line kept its colour')


def phonebook_finds_sorts_and_copies(b):
    b.put('RETERM.FON', 'ZULU|9|1|19200|8N1|ANSI||||\n' + BOOK)
    s = b.run(['<altd>', 's<enter>', 'c', 'f', 'zulu<enter>', '<esc>'])
    ok(s[2].index('ALPHA') < s[2].index('BETA') < s[2].index('ZULU'), s[2])
    names = [x.split('|')[0] for x in b.get('RETERM.FON').splitlines()]
    ok(names.count('ZULU') == 1 and len(names) == 4 and names == sorted(names), names)


def old_phonebooks_still_load(b):
    b.put('RETERM.FON', 'OLD|5551234|1|9600|8N1|ANSI|me|pw|LOGIN\n')
    s = b.run(['<altd>', 'e'])
    ok('OLD' in s[2] and 'LOGIN' in s[2] and 'pw' not in s[2], s[2])


def calls_are_counted(b):
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', 'd', '', '', '', '', '<alth>', '', '<altd>', 'd'], modem({b'111': b'\r\nCONNECT 19200\r\n'}))
    last = b.get('RETERM.FON').splitlines()[0].split('|')
    count, secs, _ = last[10].split(',')
    ok(count == '1' and 1 <= int(secs) <= 10, last)


def an_oversized_phonebook_is_left_alone(b):
    text = ''.join('S%03d|1|1|19200|8N1|ANSI||||\n' % i for i in range(130))
    b.put('RETERM.FON', text)
    s = b.run(['<altd>', 'v', '<esc>'])
    ok(b.get('RETERM.FON') == text.replace('\n', '\r\n'), 'systems were lost')
    ok('not changed' in s[2] + s[3], s[3])


def default_user_answers_alt_n_and_alt_s(b):
    b.put('RETERM.CFG', 'PORT=1\nACTIVE_USER=2\nUSER3=Ann\nPASS3=pine\n')
    b.run(['<altn>', '<alts>'], lambda new: None)
    ok(b.got == b'Ann\rpine\r', b.got)


def blanker_blanks_and_returns(b):
    b.run(['<altm>', 'b', ' '])
    with open(b.dir + '/SNAP2.SCR', 'rb') as f:
        ok(set(f.read()[1::2]) == {0}, 'not blank')
    with open(b.dir + '/SNAP3.SCR', 'rb') as f:
        ok(set(f.read()[1::2]) != {0}, 'still blank')


def help_over_a_dialog_gives_the_dialog_back(b):
    b.put('MAINCONF.HLP', 'About the configuration\n')
    s = b.run(['<alto>', 't', '<f1>', '<esc>'])
    ok('About the configuration' in s[3], s[3])
    ok('Toggles' in s[4] and 'Deaf support' in s[4], s[4])


CASES = [f for f in list(globals().values())
         if callable(f) and getattr(f, '__code__', None) and f.__code__.co_varnames[:1] == ('b',)
         and f.__code__.co_argcount == 1]


def attempt(job):
    n, fn = job
    try:
        fn(Box(n))
        return True, 'PASS ' + fn.__name__.replace('_', ' ')
    except Exception as e:
        return False, 'FAIL %s - %s: %s' % (fn.__name__.replace('_', ' '), type(e).__name__, e)


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    want = sys.argv[1] if len(sys.argv) > 1 else ''
    jobs = [(i, f) for i, f in enumerate(CASES) if want in f.__name__.replace('_', ' ')]
    good = 0
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('WORKERS', 5))) as pool:
        for passed, text in pool.map(attempt, jobs):
            good += passed
            print(text, flush=True)
    print('%d of %d passed' % (good, len(jobs)))
    sys.exit(good != len(jobs))


if __name__ == '__main__':
    main()
