"""Calls RETERM's host mode as a modem and a caller, over an emulated serial line.

Usage: host_suite.py [text]   runs only the cases whose name contains text.
"""
import glob
import os
import shutil
import socket
import stat
import subprocess
import sys
import threading
import time

ROOT = 'C:/terminate/dos'
# PART=k/n runs every n-th case from the k-th, so that parts can run side by side.
PART, PARTS = [int(x) for x in os.environ.get('PART', '0/1').split('/')]
seen_cases = -1
WORK = ROOT + '/build/hs%d' % PART
HOST = WORK + '/HOST'
PORT = 24000 + PART
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
LRZSZ = os.path.expanduser('~/scoop/apps/lrzsz/current/')
SUPPORT = 'C:/terminate/reference/original/support/'

SYSOP, SYSOP_PW = 'Ada Sysop', 'lovelace'


def key(c):
    return '%04X' % (0x1E00 | ord(c))


def typed(s):
    return [key(c) for c in s] + ['1C0D']


def rd(p):
    with open(p, 'rb') as f:
        return f.read()


def force(fn, path, _):
    if os.path.exists(path):
        os.chmod(path, stat.S_IWRITE)
        for wait in range(50):      # a program that was stopped lets go of its files a little later
            try:
                return fn(path)
            except PermissionError:
                time.sleep(0.1)
        fn(path)


def setup(cfg=''):
    shutil.rmtree(WORK, onerror=force)
    for d in ('HOST', 'UPLOAD', 'DOWNLOAD', 'AREA1', 'SECRET', 'PRIVATE', 'PEER'):
        os.makedirs(WORK + '/' + d)
    shutil.copy(ROOT + '/build/RETERM.EXE', WORK)
    for f in ('NORMAL.ASC', 'SUPERVIS.ASC', 'COSYSOP.ASC', 'PRIV.ASC', 'WELCOME.ASC', 'GOODBYE.ASC', 'NEWUSER.ASC',
              'BULLETIN.ASC', 'BULLE001.TXT', 'T-TEXT.BBS', 'T-HOTKEY.BBS', 'NEWS.TXT', 'CLOSED.ASC', 'EXPIRE.ASC',
              'WELCOME.ANS'):
        shutil.copy(SUPPORT + f, HOST)
    open(HOST + '/T-FILES.BBS', 'w').write(
        '% areas\nN 1 AREA1\\ Public area\nS 2 SECRET\\ Supervisor only\nP 3 PRIVATE\\ Privileged\n'
        'N 4 HOST\\ Host directory by mistake\n')
    open(WORK + '/AREA1/HELLO.TXT', 'wb').write(b'hello from area one\r\n')
    open(WORK + '/AREA1/SECOND.BIN', 'wb').write(bytes(range(256)) * 40)
    open(WORK + '/AREA1/T-USERS.BBS', 'wb').write(b'decoy')
    open(WORK + '/SECRET/PLANS.TXT', 'wb').write(b'top secret plans')
    open(WORK + '/SECRET.TXT', 'wb').write(b'outside any area')
    open(HOST + '/RETERM.HST', 'w').write('USECARRIER 0\nSHUTDOWN stopnow\nIDLE 30\n' + cfg)


class Dos:
    def __init__(self, command, keys=()):
        open(WORK + '/K.TXT', 'w').write(' '.join(keys) + '\n')
        open(WORK + '/x.conf', 'w').write(
            '[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 6000\n[dosbox]\nmemsize=1\n[dos]\nver=3.30\n'
            '[serial]\nserial1=nullmodem server:127.0.0.1 port:%d transparent:1\n' % PORT)
        open(WORK + '/GO.BAT', 'w').write(
            '@echo off\r\n' + command + '\r\nif errorlevel 248 echo shutdown>EL.TXT\r\n')
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', PORT))
        self.srv.listen(1)
        self.srv.settimeout(20)
        self.box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x.conf',
                                     '-c', 'mount c ' + WORK, '-c', 'c:', '-c', 'GO.BAT'],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.sock, _ = self.srv.accept()
        self.sock.settimeout(0.2)
        self.seen = b''
        self.all = b''

    def pump(self, limit):
        end = time.time() + limit
        while time.time() < end:
            try:
                d = self.sock.recv(4096)
            except TimeoutError:
                continue
            except OSError:
                return
            if not d:
                return
            self.seen += d
            self.all += d

    def expect(self, text, limit=15):
        if isinstance(text, str):
            text = text.encode('latin1')
        end = time.time() + limit
        while text not in self.seen and time.time() < end:
            self.pump(0.3)
        if text not in self.seen:
            raise AssertionError('never saw %r; got %r' % (text, self.seen[-120:]))
        self.seen = self.seen[self.seen.find(text) + len(text):]

    def send(self, text):
        if isinstance(text, str):
            text = text.encode('latin1')
        self.sock.sendall(text)

    def line(self, text):
        self.send(text + '\r')

    def absent(self, text):
        if isinstance(text, str):
            text = text.encode('latin1')
        return text not in self.all

    def call(self, ansi=False):
        self.expect('ATS0=0\r', 20)     # the host is listening once it inits the modem
        self.pump(0.5)
        self.send('RING\r\n')
        self.expect('ATA\r')
        self.send('CONNECT 9600\r\n')
        if ansi:
            self.expect('\x1b[6n')
            self.send('\x1b[5;1R')
        self.expect('Name    : ', 25)

    def login(self, name, pw):
        self.line(name)
        self.expect('Password: ')
        self.line(pw)

    def register(self, name, pw='sekret1'):
        self.line(name)
        self.expect('correctly')
        self.send('Y')
        self.expect('Password        : ')
        self.line(pw)
        self.expect('Retype password : ')
        self.line(pw)

    def menu(self):
        self.expect('Enter command', 15)

    def bye(self):
        self.send('G')
        self.expect('Say goodbye')
        self.send('Y')

    def done(self, limit=15):
        try:
            self.box.wait(limit)
        except subprocess.TimeoutExpired:
            self.box.kill()
            self.box.wait()
            self.srv.close()
            raise AssertionError('RETERM did not finish')
        self.srv.close()

    def stop(self):
        if self.box.poll() is None:
            self.box.kill()
            self.box.wait()
        self.srv.close()

    def bridge(self, args, cwd=None):
        """Runs sz or rz against the serial line until it exits."""
        p = subprocess.Popen([LRZSZ + args[0] + '.exe'] + args[1:], cwd=cwd or WORK + '/PEER',
                             stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=0)

        def out():
            while True:
                d = os.read(p.stdout.fileno(), 1024)
                if not d:
                    return
                self.sock.sendall(d)

        threading.Thread(target=out, daemon=True).start()
        end = time.time() + 40
        while p.poll() is None and time.time() < end:
            try:
                d = self.sock.recv(4096)
                if d:
                    p.stdin.write(d)
            except (TimeoutError, OSError):
                pass
        if p.poll() is None:
            p.kill()
            raise AssertionError('transfer stalled')
        self.seen = b''


def seed_sysop():
    """Creates the supervisor at the local keyboard, as a sysop would."""
    keys = [key('u'), '5200'] + typed(SYSOP) + [key(c) for c in SYSOP_PW] + ['4400', '011B', '011B']
    d = Dos('RETERM /OPEN /HOST1 /KEYS:K.TXT /DUMP:D.TXT', keys)
    d.done(25)


def session(keys=()):
    return Dos('RETERM /OPEN /BAUD:9600 /HOST1 /KEYS:K.TXT /DUMP:D.TXT', keys)


RESULTS = []


def case(fn, cfg='', sysop=True):
    name = fn.__name__.replace('_', ' ')
    global seen_cases
    seen_cases += 1
    if seen_cases % PARTS != PART:
        return
    if len(sys.argv) > 1 and sys.argv[1] not in name:
        return
    setup(cfg)
    d = None
    try:
        if sysop:
            seed_sysop()
        fn()
        RESULTS.append(True)
        print('PASS', name, flush=True)
    except (AssertionError, OSError) as e:
        RESULTS.append(False)
        print('FAIL', name, '-', str(e)[:210], flush=True)


CURRENT = []


def call(ansi=False, keys=()):
    d = session(keys)
    CURRENT.append(d)
    d.call(ansi)
    return d


def finish():
    while CURRENT:
        CURRENT.pop().stop()


def new_user(name='Bob Caller', pw='sekret1', ansi=False):
    d = call(ansi)
    d.register(name, pw)
    return d


# ---- ordinary use ----

def new_caller_registers_and_returns():
    d = new_user()
    d.menu()
    d.bye()
    d.expect('\r')
    d.done()
    finish()
    d = call()
    d.login('bob caller', 'sekret1')
    d.expect('Welcome you have access: Normal')
    d.menu()
    d.bye()
    d.done()
    finish()
    assert rd(HOST + '/T-USERS.BBS').count(b'Bob Caller') == 1, 'registered twice'
    assert b'sekret1' not in rd(HOST + '/T-USERS.BBS'), 'password stored in clear'


def menu_fills_in_macros():
    d = new_user()
    d.expect('Time left:')
    d.menu()
    assert d.absent('$T') and d.absent('$X0'), 'macros left unexpanded'
    d.bye()
    d.done()
    finish()


def ansi_caller_gets_ansi_screen():
    d = call(ansi=True)
    assert b'\x1b[' in d.all.split(b'6n', 1)[1], 'no ANSI colour sent'
    finish()


def files_and_type():
    d = new_user()
    d.menu()
    d.send('F')
    d.expect('Wildcard')
    d.line('')
    d.expect('HELLO.TXT')
    d.menu()
    d.send('T')
    d.expect('File to view')
    d.line('HELLO.TXT')
    d.expect('hello from area one')
    d.menu()
    d.bye()
    d.done()
    finish()


def download_batch_with_real_rz():
    d = new_user()
    d.menu()
    d.send('D')
    d.expect('Wildcard')
    d.line('*.*')
    d.expect('Choose protocol')
    d.expect('Enter command')
    d.send('Z')
    d.expect('RETURN to start')
    d.send('\r')
    d.expect('Start sending')
    d.bridge(['rz', '-b', '-y'])
    d.send('\r')
    d.menu()
    d.bye()
    d.done()
    finish()
    names = sorted(n.upper() for n in os.listdir(WORK + '/PEER'))
    assert names == ['HELLO.TXT', 'SECOND.BIN'], names
    assert rd(WORK + '/PEER/second.bin') == bytes(range(256)) * 40, 'corrupted'


def upload_with_real_sz_goes_to_receive_path():
    open(WORK + '/PEER/up.bin', 'wb').write(bytes(range(256)) * 12)
    d = new_user()
    d.menu()
    d.send('U')
    d.expect('Enter command')
    d.send('Z')
    d.expect('Start receiving')
    d.bridge(['sz', '-b', 'up.bin'])
    d.send('\r')
    d.menu()
    d.bye()
    d.done()
    finish()
    assert rd(WORK + '/DOWNLOAD/UP.BIN') == bytes(range(256)) * 12


def bulletin_shown():
    d = new_user()
    d.menu()
    d.send('B')
    d.expect('Enter bulletin number')
    d.line('1')
    d.expect('Download file')
    d.send('N')
    d.expect('Enter bulletin number')
    d.line('')
    d.menu()
    d.bye()
    d.done()
    finish()


def message_to_sysop_is_read_and_answered():
    d = new_user()
    d.menu()
    d.send('M')
    d.expect('(W)')
    d.send('W')
    d.expect('To      : ')
    d.line('SYSOP')
    d.expect('Subject : ')
    d.line('Hello there')
    d.expect('Ctrl-Z')
    d.line('First line of the note')
    d.line('#END')
    d.line('#MSG forged')
    d.line('/SAVE')
    d.expect('(S)ave')
    d.send('S')
    d.menu()
    d.bye()
    d.done()
    finish()
    d = call()
    d.login(SYSOP, SYSOP_PW)
    d.menu()
    d.send('R')
    d.expect('First line of the note')
    d.expect('#END')
    d.expect('#MSG forged')
    d.expect('(C)ontinue')
    d.send('R')
    d.expect('Subject : ')
    d.expect('Ctrl-Z')
    d.line('Reply text')
    d.line('/SAVE')
    d.expect('(S)ave')
    d.send('S')
    d.menu()
    d.bye()
    d.done()
    finish()
    d = call()
    d.login('Bob Caller', 'sekret1')
    d.menu()
    d.send('M')
    d.expect('(W)')
    d.send('C')
    d.expect('Also read')
    d.send('N')
    d.expect('Reply text')
    d.expect('(C)ontinue')
    d.send('C')
    d.menu()
    d.bye()
    d.done()
    finish()


def held_file_is_offered_once():
    open(HOST + '/T-HOLD.BBS', 'w').write('Bob Caller|AREA1\\HELLO.TXT|0\nSomeone Else|AREA1\\SECOND.BIN|0\n')
    d = call()
    d.register('Bob Caller')
    d.expect('Waiting file: ')
    d.expect('download the waiting file')
    d.send('N')
    d.menu()
    d.bye()
    d.done()
    finish()
    assert b'Bob Caller' in rd(HOST + '/T-HOLD.BBS'), 'declined file was forgotten'
    assert b'Someone Else' in rd(HOST + '/T-HOLD.BBS')


def door_gets_files_and_line_survives():
    open(HOST + '/RETERM.HST', 'a').write('EXT 0 0 TESTDOOR DOOR.BAT !P !B\n')
    open(WORK + '/DOOR.BAT', 'w').write('@echo off\r\necho port %1 baud %2>DOORRAN.TXT\r\ncopy DOOR.SYS DOORCOPY.SYS\r\n')
    d = new_user()
    d.expect('TESTDOOR')
    d.menu()
    d.send('0')
    d.menu()
    d.bye()
    d.done()
    finish()
    assert b'port 1 baud 9600' in rd(WORK + '/DOORRAN.TXT'), rd(WORK + '/DOORRAN.TXT')
    lines = rd(WORK + '/DOORCOPY.SYS').decode('latin1').split('\r\n')
    assert lines[0] == 'COM1:' and lines[9] == 'Bob Caller' and lines[14] == '1', lines[:15]
    assert b'Bob Caller' in rd(WORK + '/DORINFO1.DEF') or b'Bob' in rd(WORK + '/DORINFO1.DEF')


def script_as_external_utility():
    open(HOST + '/RETERM.HST', 'a').write('EXT 1 0 HELLOSCR @SCRIPT HI\n')
    open(WORK + '/HI.TSL', 'w').write('OpenText 1,"SCRRAN.TXT",1\nWriteLnText 1,"ran"\nCloseText 1\n')
    d = new_user()
    d.menu()
    d.send('1')
    d.menu()
    d.bye()
    d.done()
    finish()
    assert rd(WORK + '/SCRRAN.TXT').startswith(b'ran')


def supervisor_shutdown_gives_errorlevel():
    d = call()
    d.login(SYSOP, SYSOP_PW)
    d.expect('Supervisor')
    d.menu()
    d.send('K')
    d.expect('Shutdown password')
    d.line('wrongone')
    d.menu()
    d.send('K')
    d.expect('Shutdown password')
    d.line('stopnow')
    d.done()
    finish()
    assert rd(WORK + '/EL.TXT').startswith(b'shutdown')


def local_logon_at_the_keyboard():
    keys = [key('l')] + typed(SYSOP) + typed(SYSOP_PW) + [key('g'), key('y')]
    d = Dos('RETERM /OPEN /HOST1 /KEYS:K.TXT /DUMP:D.TXT', keys)
    CURRENT.append(d)
    d.done(25)
    finish()
    assert b'Login Ada Sysop' in rd(HOST + '/HOST.LOG')


# ---- things a hostile caller might try ----

def three_bad_passwords_hang_up():
    d = call()
    d.line(SYSOP)
    for _ in range(3):
        d.expect('Password: ')
        d.line('wrong')
    d.expect('Disconnecting')
    d.done()
    finish()
    assert b'Three bad passwords' in rd(HOST + '/HOST.LOG')


def caller_cannot_claim_sysop_names():
    d = call()
    d.line('SYSOP')
    d.expect('Name    : ')
    d.line('all')
    d.expect('Name    : ')
    d.line('ab')
    d.done()    # three refused names use up the call
    finish()
    assert b'SYSOP' not in rd(HOST + '/T-USERS.BBS').upper().replace(b'ADA SYSOP', b'')


def new_user_never_gets_rights():
    open(HOST + '/RETERM.HST', 'a').write('NEWSECURITY 3\n')
    d = call()
    d.register('Eve Sneaky')
    d.expect('Welcome you have access: Normal')
    finish()


def type_cannot_leave_the_area():
    d = new_user()
    for name in ('..\\SECRET.TXT', '..\\SECRET\\PLANS.TXT', 'C:\\SECRET.TXT', '\\SECRET.TXT', 'CON', 'NUL',
                 'AUX', 'PRN', 'CON.TXT', 'T-USERS.BBS', '..', 'A:B'):
        d.menu()
        d.send('T')
        d.expect('File to view')
        d.line(name)
        d.expect('Not enough access', 8)
    d.menu()
    assert d.absent('top secret') and d.absent('outside any area') and d.absent('decoy')
    d.bye()
    d.done()
    finish()


def download_cannot_leave_the_area():
    d = new_user()
    for name in ('..\\*.*', 'C:\\*.*', '\\SECRET.TXT', 'CON'):
        d.menu()
        d.send('D')
        d.expect('Wildcard')
        d.line(name)
        d.expect('Not enough access', 8)
    d.menu()
    d.bye()
    d.done()
    finish()


def wildcards_never_reveal_protected_files():
    d = new_user()
    d.menu()
    d.send('F')
    d.expect('Wildcard')
    d.line('*.*')
    d.expect('HELLO.TXT')
    d.menu()
    assert d.absent('T-USERS'), 'listing showed the user file'
    d.send('A')
    d.expect('Select area')
    d.line('4')
    d.menu()
    d.send('F')
    d.expect('Wildcard')
    d.line('T-*.*')
    d.expect('T-TEXT.BBS')
    d.menu()
    assert d.absent('T-USERS.BBS'), 'listing showed the user file in the host area'
    d.bye()
    d.done()
    finish()


def areas_above_your_level_are_refused():
    d = new_user()
    d.menu()
    d.send('A')
    d.expect('Public area')
    d.expect('Select area')
    assert d.absent('Supervisor only') and d.absent('Privileged')
    d.line('2')
    d.expect('Not enough access')
    d.menu()
    d.send('T')
    d.expect('File to view')
    d.line('PLANS.TXT')
    d.expect('File(s) was not found')
    d.menu()
    d.bye()
    d.done()
    finish()


def sysop_commands_are_refused():
    d = new_user()
    for k in 'KNLERHI':
        d.menu()
        d.send(k)
        d.expect('Not enough access', 8)
    d.menu()
    d.bye()
    d.done()
    finish()


def oversized_input_is_harmless():
    d = call()
    d.send('N' * 700 + '\r')
    d.expect('correctly')
    d.send('N')
    d.expect('Name    : ')
    d.register('Bob Caller')
    d.menu()
    d.send('T')
    d.expect('File to view')
    d.send('X' * 500 + '\r')
    d.expect('Enter command')
    d.send('M')
    d.expect('(W)')
    d.send('W')
    d.expect('To      : ')
    d.send('Y' * 400 + '\r')
    d.expect('File(s) was not found')
    d.menu()
    d.bye()
    d.done()
    finish()


def control_characters_are_stripped():
    d = call()
    d.send('Bob\x1b[2J\x07\x00 Caller\r')
    d.expect('correctly')
    d.send('Y')
    d.expect('Password        : ')
    d.line('sekret1')
    d.expect('Retype password : ')
    d.line('sekret1')
    d.menu()
    finish()
    assert b'\x1b' not in rd(HOST + '/T-USERS.BBS')[:400]


def binary_noise_does_not_crash_it():
    d = new_user()
    d.menu()
    d.send(bytes(range(1, 255)) * 8)
    d.pump(4)
    # wherever the noise left things, silence must end the call in good order
    d.done(150)
    finish()
    assert 'Logoff Bob Caller' in rd(HOST + '/HOST.LOG').decode('latin1'), 'session did not close'


def uploaded_name_cannot_escape():
    open(WORK + '/PEER/autoexec.bat', 'wb').write(b'evil')
    d = new_user()
    d.menu()
    d.send('U')
    d.expect('Enter command')
    d.send('Y')
    d.expect('Start receiving')
    d.bridge(['sz', '--ymodem', '-b', 'autoexec.bat'])
    d.send('\r')
    d.menu()
    d.bye()
    d.done()
    finish()
    assert rd(WORK + '/DOWNLOAD/AUTOEXEC.BAT') == b'evil'
    assert not os.path.exists(WORK + '/AUTOEXEC.BAT')


def idle_caller_is_dropped():
    d = new_user()
    d.menu()
    d.expect('Disconnecting', 20)
    d.done()
    finish()


def time_limit_is_enforced():
    d = new_user()
    d.menu()
    d.expect('your time is up', 75)
    d.done()
    finish()


def carrier_loss_ends_the_session():
    d = new_user()
    d.menu()
    d.sock.close()
    d.done(25)
    finish()
    assert b'Logoff Bob Caller' in rd(HOST + '/HOST.LOG'), 'session not closed'


def carrier_loss_stops_a_download():
    open(WORK + '/AREA1/LARGE.BIN', 'wb').write(bytes(range(256)) * 2000)
    d = new_user()
    d.menu()
    d.send('D')
    d.expect('Wildcard')
    d.line('LARGE.BIN')
    d.expect('Choose protocol')
    d.expect('Enter command')
    d.send('Y')
    d.expect('RETURN to start')
    d.send('\r')
    d.expect('Start sending')
    d.pump(1)
    d.sock.close()
    d.done(40)
    finish()
    assert b'Logoff Bob Caller' in rd(HOST + '/HOST.LOG'), 'session not closed'


def expired_account_loses_rights():
    d = new_user()
    d.menu()
    d.bye()
    d.done()
    finish()
    raw = bytearray(rd(HOST + '/T-USERS.BBS'))
    size = len(raw) // 2
    # field offsets follow struct huser in host.h
    offset = size + 36 + 4 + 2 + 5 + 40 + 120 + 40 + 24 + 24 + 40
    raw[offset:offset + 2] = (((1990 - 1980) << 9) | (1 << 5) | 1).to_bytes(2, 'little')
    raw[size + 36 + 4 + 2 + 1] = 2      # a co-sysop whose time has run out
    open(HOST + '/T-USERS.BBS', 'wb').write(raw)
    d = call()
    d.login('Bob Caller', 'sekret1')
    d.expect('Welcome you have access: Normal')
    d.menu()
    d.bye()
    d.done()
    finish()


def closed_system_refuses_strangers():
    d = call()
    d.line('Stranger Danger')
    d.expect('closed system')
    d.done()
    finish()
    assert b'Stranger' not in rd(HOST + '/T-USERS.BBS')


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    for fn in (new_caller_registers_and_returns, menu_fills_in_macros, ansi_caller_gets_ansi_screen, files_and_type,
               download_batch_with_real_rz, upload_with_real_sz_goes_to_receive_path, bulletin_shown,
               message_to_sysop_is_read_and_answered, held_file_is_offered_once, door_gets_files_and_line_survives,
               script_as_external_utility, supervisor_shutdown_gives_errorlevel, local_logon_at_the_keyboard,
               three_bad_passwords_hang_up, caller_cannot_claim_sysop_names, new_user_never_gets_rights,
               type_cannot_leave_the_area, download_cannot_leave_the_area, wildcards_never_reveal_protected_files,
               areas_above_your_level_are_refused, sysop_commands_are_refused, oversized_input_is_harmless,
               control_characters_are_stripped, binary_noise_does_not_crash_it, uploaded_name_cannot_escape):
        case(fn)
        finish()
    case(idle_caller_is_dropped, 'IDLE 6\n')
    finish()
    case(time_limit_is_enforced, 'NEWTIME 1\nIDLE 0\n')
    finish()
    case(closed_system_refuses_strangers, 'NEWUSERS 0\n')
    finish()
    case(carrier_loss_ends_the_session, 'USECARRIER 1\n')
    finish()
    case(carrier_loss_stops_a_download, 'USECARRIER 1\n')
    finish()
    case(expired_account_loses_rights)
    finish()
    print('%d of %d passed' % (sum(RESULTS), len(RESULTS)))


if __name__ == '__main__':
    main()
