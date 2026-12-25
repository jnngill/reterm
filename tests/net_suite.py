"""Calls by telnet, SSH and raw TCP with the Windows program, against tests/sshd.

    net_suite.py [WORDS]      only the cases with WORDS in their names

Needs win/build/RETERM.EXE and the server: SSHD names it (go build in tests/sshd).
All names, keys and passwords here are made for the test.
"""
import concurrent.futures
import ctypes
import os
import random
import re
import shutil
import socket
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import config_suite  # noqa: E402, F401  (its key names)
import orig  # noqa: E402
import winbox  # noqa: E402

ROOT = 'C:/terminate/dos'
WORK = ROOT + '/build/net'
SSHD = os.environ.get('SSHD', ROOT + '/build/sshd.exe')
LRZSZ = os.path.expanduser('~/scoop/apps/lrzsz/current/')
CASES = []


def case(f):
    CASES.append(f)
    return f


def free_ports(n):
    socks = [socket.socket() for _ in range(n)]
    for s in socks:
        s.bind(('127.0.0.1', 0))
    out = [s.getsockname()[1] for s in socks]
    for s in socks:
        s.close()
    return out


class Net:
    def __init__(self, name):
        self.dir = WORK + '/' + name
        shutil.rmtree(self.dir, ignore_errors=True)
        os.makedirs(self.dir + '/home/.ssh')
        os.makedirs(self.dir + '/shared')
        shutil.copy(winbox.WIN_EXE, self.dir)
        self.ssh, self.telnet = free_ports(2)
        self.p = self.srv = None
        self.serve('HOST.KEY')

    def serve(self, key):
        if self.srv:
            self.srv.kill()
            self.srv.wait()
        self.log = open(self.dir + '/server.txt', 'ab')
        self.srv = subprocess.Popen([SSHD, key, str(self.ssh), str(self.telnet), 'user.pub'], cwd=self.dir,
                                    stdout=self.log, stderr=self.log, env=dict(os.environ, LRZSZ=LRZSZ, SHARED=self.dir + '/shared'))
        for _ in range(100):
            try:
                socket.create_connection(('127.0.0.1', self.telnet), 1).close()
                return
            except OSError:
                time.sleep(0.05)
        raise AssertionError('the server does not start')

    def server(self):
        return open(self.dir + '/server.txt', 'rb').read().decode('latin1')

    def put(self, name, text):
        open(self.dir + '/' + name, 'w', newline='\r\n').write(text)

    def book(self, number, user='', password='', port='1'):
        self.put('RETERM.FON', 'TEST|%s|%s|19200|8N1|ANSI|%s|%s||\n' % (number, port, user, password))

    def start(self, *args, **more):
        env = dict(dict(os.environ, RETERM_HEADLESS='1'), **more, USERPROFILE=self.dir + '/home')
        self.p = subprocess.Popen([self.dir + '/RETERM.EXE'] + list(args), cwd=self.dir, env=env)
        end = time.time() + 10
        self.h = None
        while not self.h and time.time() < end:
            self.h = winbox.window_of(self.p.pid)
            time.sleep(0.02)
        self.h = ctypes.c_void_p(self.h)
        time.sleep(0.5)

    def keys(self, text, gap=0.03):
        for c in orig.codes(text):
            winbox.user32.PostMessageW(self.h, 0x8001, c, 0)
            time.sleep(gap)

    def cells(self):
        winbox.user32.SendMessageTimeoutW(self.h, 0x8002, 0, 0, 0, 5000, None)
        return open(self.dir + '/SNAP0.SCR', 'rb').read()

    def screen(self):
        t = self.cells()[::2].decode('cp437')
        return '\n'.join(t[k:k + 80].rstrip() for k in range(0, 2000, 80))

    def see(self, text, limit=12):
        end = time.time() + limit
        while time.time() < end:
            s = self.screen()
            if text in s:
                return s
            if self.p.poll() is not None:
                raise AssertionError('RETERM ended with %r' % self.p.returncode)
            time.sleep(0.05)
        raise AssertionError('never saw %r\n%s' % (text, s))

    def dial(self):
        self.keys('<altd><enter>')

    def stop(self):
        for p in (self.p, self.srv):
            if p and p.poll() is None:
                p.kill()
                p.wait()


def login(n, extra=''):
    """A first call as joe: the question about the host, then the password from the phonebook."""
    n.book('ssh://127.0.0.1:%d%s' % (n.ssh, extra), 'joe', 'secret')
    n.start()
    n.dial()
    n.see('have not called this host')
    n.keys('y')
    return n.see('Welcome joe')


@case
def ssh_first_call_and_second(n):
    n.book('ssh://joe@127.0.0.1:%d' % n.ssh)
    n.start()
    n.dial()
    s = n.see('have not called this host')
    print_ = re.search(r'fingerprint (SHA256:\S+)', n.server()).group(1)
    assert print_ in s, 'the fingerprint is another one\n' + s
    assert 'login' not in n.server() and 'password' not in n.server(), 'something was sent before the answer'
    n.keys('y')
    n.see('Password for joe')
    n.keys('secret')
    time.sleep(0.3)
    assert 'secret' not in n.screen(), 'the password can be read'
    n.keys('<enter>')
    n.see('Welcome joe, term xterm 80x24' if 'x24' in n.screen() else 'Welcome joe, term xterm 80x')
    n.keys('hello there<enter>')
    n.see('you said "hello there"')
    n.keys('exit<enter>')
    n.see('bye')
    time.sleep(1)
    n.dial()
    s = n.see('Password for joe')
    assert 'have not called' not in s
    assert 'secret' not in open(n.dir + '/RETERM.KNW').read()


@case
def ssh_changed_key_is_refused(n):
    login(n)
    n.keys('exit<enter>')
    n.see('bye')
    time.sleep(1)
    before = n.server().count('password tried')
    n.serve('OTHER.KEY')
    n.dial()
    n.see('KEY OF THIS HOST HAS CHANGED')
    n.keys('y')         # no way around it
    time.sleep(0.5)
    n.keys('<esc>')
    n.see('host key has changed')
    assert n.server().count('password tried') == before, 'the password went to the wrong host'


@case
def ssh_unknown_host_can_be_declined(n):
    n.book('ssh://127.0.0.1:%d' % n.ssh, 'joe', 'secret')
    n.start()
    n.dial()
    n.see('have not called this host')
    n.keys('n')
    time.sleep(1)
    assert 'Welcome' not in n.screen() and 'password tried' not in n.server()
    assert not os.path.exists(n.dir + '/RETERM.KNW')


@case
def ssh_damaged_list_of_hosts_is_not_ignored(n):
    n.put('RETERM.KNW', 'rubbish\n')
    n.book('ssh://127.0.0.1:%d' % n.ssh, 'joe', 'secret')
    n.start()
    n.dial()
    n.see('RETERM.KNW is damaged')
    assert 'password tried' not in n.server()


@case
def ssh_wrong_passwords(n):
    n.book('ssh://127.0.0.1:%d' % n.ssh, 'joe', 'wrong')
    n.start()
    n.dial()
    n.see('have not called this host')
    n.keys('y')
    n.see('Password for joe')
    n.keys('bad<enter>')
    time.sleep(0.7)
    n.see('Password for joe')
    n.keys('worse<enter>')
    n.see('did not accept this login')
    assert n.server().count('password tried') == 3, n.server()


@case
def ssh_asks_the_user_name_and_a_code(n):
    n.book('ssh://127.0.0.1:%d' % n.ssh)
    n.start()
    n.dial()
    n.see('have not called this host')
    n.keys('y')
    n.see('User name')
    n.keys('kim<enter>')
    n.see('Password for kim')
    n.keys('x<enter>')
    time.sleep(0.5)
    n.see('Password for kim')
    n.keys('<esc>')
    n.see('Not connected')


def with_key(n, path, *kind):
    path = n.dir + '/' + path
    subprocess.run(['ssh-keygen', '-q', *kind, '-N', '', '-C', 'test', '-f', path], check=True)
    shutil.move(path + '.pub', n.dir + '/user.pub')
    n.book('ssh://key@127.0.0.1:%d' % n.ssh)
    n.start()
    n.dial()
    n.see('have not called this host')
    n.keys('y')


@case
def ssh_key_beside_the_program(n):
    with_key(n, 'RETERM.KEY', '-t', 'ecdsa')
    n.see('Welcome key')


@case
def ssh_key_of_the_user(n):
    with_key(n, 'home/.ssh/id_rsa', '-t', 'rsa', '-b', '3072')
    n.see('Welcome key')


@case
def ssh_key_ecdsa_521(n):
    with_key(n, 'home/.ssh/id_ecdsa', '-t', 'ecdsa', '-b', '521')
    n.see('Welcome key')


@case
def ssh_key_in_the_old_format(n):
    with_key(n, 'RETERM.KEY', '-t', 'rsa', '-b', '2048', '-m', 'PEM')
    n.see('Welcome key')


@case
def ssh_key_of_another_kind_says_so(n):
    with_key(n, 'RETERM.KEY', '-t', 'ed25519')
    n.see('Password for key')
    assert 'cannot use' in n.screen(), n.screen()


@case
def ssh_without_any_login(n):
    n.book('ssh://open@127.0.0.1:%d' % n.ssh)
    n.start()
    n.dial()
    n.see('have not called this host')
    n.keys('y')
    n.see('Welcome open')


@case
def ssh_letters_and_much_text(n):
    login(n)
    n.keys('utf8<enter>')
    n.see('╔═╗ éü │')
    began = time.time()
    n.keys('flood<enter>')
    n.see('FLOOD DONE', 25)
    print('    760 KB in %.1f s' % (time.time() - began))
    n.keys('<altu>')
    s = n.see('Bytes lost')
    assert re.search(r'Bytes lost +0\b', s), s


@case
def ssh_window_size_is_told(n):
    n.put('RETERM.CFG', 'STARTUP=0\n')
    login(n)
    assert re.search(r'xterm 80x\d\d', n.screen()), n.screen()


def zmodem(n, number, user, port='1'):
    data = random.Random(1).randbytes(300000) + bytes(range(256)) * 40 + b'\xff\r\xff\r\n\xff\xff\r' * 500
    open(n.dir + '/shared/DOWN.BIN', 'wb').write(data)
    os.makedirs(n.dir + '/DOWNLOAD', exist_ok=True)
    if user:
        login(n)
    else:
        n.book(number, port=port)
        n.start()
        n.dial()
        n.see('Telnet here')
    n.keys('sz DOWN.BIN<enter>')

    def arrived():
        for d, _, files in os.walk(n.dir):
            if 'shared' not in d and 'DOWN.BIN' in files:
                return open(d + '/DOWN.BIN', 'rb').read()
    end = time.time() + 40
    while time.time() < end and (arrived() or b'') != data:
        time.sleep(0.2)
    got = arrived()
    assert got == data, 'download: %s bytes\n%s' % (got and len(got), n.screen())
    time.sleep(2)
    n.keys('<enter>')
    time.sleep(1)
    n.keys('rz<enter>')
    time.sleep(1.5)
    up = bytes(reversed(data))
    open(n.dir + '/UP.BIN', 'wb').write(up)
    n.keys('<pgup>')
    time.sleep(1)
    if 'File to upload' not in n.screen():
        n.keys('z')
    n.see('File to upload')
    n.keys('UP.BIN<enter>')
    end = time.time() + 40
    there = n.dir + '/shared/UP.BIN'
    while time.time() < end and not (os.path.exists(there) and os.path.getsize(there) == len(up)):
        time.sleep(0.2)
    time.sleep(1)
    assert os.path.exists(there) and open(there, 'rb').read() == up, 'upload\n' + n.screen()


@case
def ssh_zmodem_both_ways(n):
    zmodem(n, None, 'joe')


@case
def telnet_zmodem_both_ways(n):
    zmodem(n, '127.0.0.1:%d' % n.telnet, None)


@case
def telnet_says_type_and_size(n):
    n.book('127.0.0.1:%d' % n.telnet)
    n.start()
    n.dial()
    s = n.see('Telnet here')
    time.sleep(0.5)
    s = n.screen()
    assert re.search(r'type (ansi|ANSI)', s) and re.search(r'size 80x2\d', s), s
    n.keys('hi<enter>')
    n.see('you said "hi"')
    n.keys('bytes<enter>')
    time.sleep(0.5)
    n.keys('exit<enter>')
    end = time.time() + 5
    while 'telnet over' not in n.server().split('sub')[-1] and time.time() < end:
        time.sleep(0.1)
    time.sleep(1)
    assert 'NO CARRIER' in n.screen().upper() or 'over' in n.server(), n.screen()


@case
def hang_up_ends_the_call(n):
    login(n)
    n.keys('<alth>')
    time.sleep(1.5)
    n.keys('y')
    time.sleep(1.5)
    c = socket.create_connection(('127.0.0.1', n.telnet))
    c.close()
    assert '127.0.0.1' not in n.screen().split('\n')[24], n.screen()


class RestartingModem(threading.Thread):
    """A modem on Wi-Fi: deaf for some seconds after DTR moves (here: a new connection),
    then it says CONNECTED TO and its network, which is no answer to a call."""
    BOOT = 5

    def __init__(self, answer):
        super().__init__(daemon=True)
        self.srv = socket.socket()
        self.srv.bind(('127.0.0.1', 0))
        self.srv.listen(1)
        self.port = self.srv.getsockname()[1]
        self.answer, self.heard, self.starts = answer, [], 0
        self.start()

    def run(self):
        while True:
            c, _ = self.srv.accept()
            self.starts += 1
            c.sendall(b'\x02r\x9c~\x0c')
            end, line = time.time() + self.BOOT, b''
            c.settimeout(0.05)
            banner = False
            while True:
                if not banner and time.time() > end:
                    banner = True
                    c.sendall(b'\r\nModem v4\r\nCONNECTED TO home (10.0.0.2)\r\nREADY.\r\n')
                try:
                    got = c.recv(500)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not got:
                    break
                if not banner:
                    continue                # nobody is listening yet
                line += got
                while b'\r' in line:
                    cmd, line = line.split(b'\r', 1)
                    self.heard.append(cmd)
                    c.sendall(cmd + b'\r\n' + (self.answer if cmd.startswith(b'ATDT') else b'OK') + b'\r\n')


def modem_call(n, answer):
    m = RestartingModem(answer)
    n.put('RETERM.FON', 'TEST|modem:bbs.example.com:6400|1|19200|8N1|ANSI||||\n')
    n.start(RETERM_HEADLESS='2', RETERM_COM1='127.0.0.1:%d' % m.port)
    n.dial()
    return m


@case
def restarting_modem_gets_the_call(n):
    m = modem_call(n, b'CONNECT 19200\r\nWelcome to the board')
    n.see('Waiting for the modem', 3)
    n.see('Welcome to the board', 20)
    assert m.heard[-1] == b'ATDTbbs.example.com:6400', m.heard
    n.see('Connected', 5)


@case
def restarting_modem_is_not_taken_for_an_answer(n):
    m = modem_call(n, b'NO ANSWER')
    s = n.see('NO ANSWER', 20)
    n.see('No connection', 3)
    assert 'Connected' not in n.screen(), s
    assert any(h.startswith(b'ATDT') for h in m.heard), m.heard


def telnet_port(n, *args):
    """The program with the telnet port open, and its modem awake."""
    n.start('/PORT:Telnet', '/OPEN', *args)
    n.keys('ati<enter>')
    n.see('RETERM telnet modem')
    n.see('OK')


@case
def telnet_port_takes_modem_commands(n):
    telnet_port(n)
    n.see('Telnet: 19200')
    n.keys('ats7=45s7?<enter>')
    n.see('045')
    n.keys('at+nonsense<enter>')
    n.see('ERROR')
    n.keys('atdt555-1234<enter>')
    n.see('This port calls addresses')
    n.see('NO CARRIER')
    n.keys('atdt no.such.host.invalid<enter>')
    n.see('No such address')
    n.keys('atdt 127.0.0.1:%d<enter>' % n.telnet)
    n.see('CONNECT 19200')
    s = n.see('Telnet here')
    n.keys('hi<enter>')
    n.see('you said "hi"')
    time.sleep(1.3)                 # the modem comes back, and the call with ATO
    n.keys('+++')
    time.sleep(1.5)
    n.keys('at<enter>')
    time.sleep(0.5)
    assert n.screen().rstrip().count('OK') >= 3, n.screen()
    n.keys('ato<enter>')
    time.sleep(0.5)
    n.keys('again<enter>')
    n.see('you said "', 5)
    n.keys('exit<enter>')
    end = time.time() + 6
    while n.screen().count('NO CARRIER') < 3 and time.time() < end:
        time.sleep(0.1)
    assert n.screen().count('NO CARRIER') >= 2, n.screen()


@case
def telnet_port_from_the_phonebook(n):
    n.put('RETERM.FON', 'TEST|modem:127.0.0.1:%d|Telnet|19200|8N1|ANSI||||\n' % n.telnet)
    n.start()
    n.dial()
    n.see('Telnet here')
    s = n.screen()
    assert 'CONNECT 19200' in s and 'Connected' in s, s
    assert re.search(r'size 80x2\d', s), s
    n.keys('<alth>')
    n.see('NO CARRIER')
    time.sleep(1.5)
    n.keys('ati<enter>')            # the port is still there
    n.see('RETERM telnet modem')


@case
def telnet_port_stays_after_a_direct_call(n):
    n.put('RETERM.FON', 'TEST|127.0.0.1:%d|Telnet|19200|8N1|ANSI||||\n' % n.telnet)
    n.start()
    n.dial()
    n.see('Telnet here')
    n.keys('exit<enter>')
    time.sleep(3)
    n.keys('ati<enter>')
    n.see('RETERM telnet modem')


@case
def telnet_port_is_chosen_and_kept(n):
    n.start()
    n.keys('<altp>')
    n.see('elnet')
    n.keys('t')
    n.see('Telnet port open')
    n.keys('ati<enter>')
    n.see('RETERM telnet modem')
    assert re.search(r'(?m)^PORT\W+256', open(n.dir + '/RETERM.CFG', encoding='latin1').read())
    n.p.kill()
    n.p.wait()
    n.start()
    n.keys('ati<enter>')
    n.see('RETERM telnet modem')


@case
def telnet_port_zmodem_both_ways(n):
    zmodem(n, 'modem:127.0.0.1:%d' % n.telnet, None, 'Telnet')


@case
def network_name_while_dialing_is_no_answer(n):
    modem_call(n, b'CONNECTED TO home (10.0.0.2)')
    n.see('ATDT', 20)
    n.see('CONNECTED TO home')
    time.sleep(3)
    assert 'Aborting in' in n.screen(), n.screen()


@case
def raw_tcp_is_not_changed(n):
    srv = socket.socket()
    srv.bind(('127.0.0.1', 0))
    srv.listen(1)
    srv.settimeout(10)
    n.book('tcp://127.0.0.1:%d' % srv.getsockname()[1])
    n.start()
    n.dial()
    c, _ = srv.accept()
    c.settimeout(5)
    c.sendall(b'raw line \xff\xfb\x01 here')
    n.see('here')
    n.keys('abc<enter>')
    time.sleep(0.5)
    assert c.recv(100) == b'abc\r'
    c.close()


class Fingers:
    """Presses keys as Windows reports them, in the hidden window only: the state of the
    keys is set for the two threads and not for the desktop."""
    def __init__(self, n):
        self.n, u = n, winbox.user32
        self.other = u.GetWindowThreadProcessId(n.h, None)
        self.me = winbox.kernel32.GetCurrentThreadId()
        u.PeekMessageW(ctypes.create_string_buffer(64), None, 0, 0, 0)
        assert u.AttachThreadInput(self.me, self.other, True)

    def press(self, vk, *held):
        u = winbox.user32
        state = (ctypes.c_ubyte * 256)()
        for h in held:
            state[h] = 0x80
            state[{0xA0: 0x10, 0xA1: 0x10, 0xA2: 0x11, 0xA4: 0x12, 0xA5: 0x12}[h]] = 0x80
        u.SetKeyboardState(state)
        alt = 0xA4 in held and 0xA2 not in held
        scan = u.MapVirtualKeyW(vk, 0) & 255
        u.SendMessageTimeoutW(self.n.h, 0x104 if alt else 0x100, vk, 1 | scan << 16 | (alt << 29), 0, 2000, None)
        time.sleep(0.06)        # the character follows as a message of its own
        u.SetKeyboardState((ctypes.c_ubyte * 256)())

    def done(self):
        winbox.user32.AttachThreadInput(self.me, self.other, False)


SHIFT, CTRL, ALT = 0xA0, 0xA2, 0xA4


@case
def keyboard_as_windows_reports_it(n):
    srv = socket.socket()
    srv.bind(('127.0.0.1', 0))
    srv.listen(1)
    srv.settimeout(10)
    n.start('/DIAL:tcp://127.0.0.1:%d' % srv.getsockname()[1])
    c, _ = srv.accept()
    c.settimeout(1)
    c.sendall(b'ready')
    n.see('ready')
    f = Fingers(n)

    def types(vk, *held):
        f.press(vk, *held)
        try:
            return c.recv(100)
        except TimeoutError:
            return b''
    try:
        for keys, want in (((0x41,), b'a'), ((0x41, SHIFT), b'A'), ((0x35,), b'5'), ((0x20,), b' '), ((0x0D,), b'\r'), ((0x08,), b'\x08'),
                           ((0x09,), b'\t'), ((0x1B,), b'\x1b'), ((0x43, CTRL), b'\x03'), ((0x5A, CTRL), b'\x1a'), ((0x48, CTRL), b'\x08'),
                           ((0x4D, CTRL), b'\r'), ((0x26,), b'\x1b[A'), ((0x25,), b'\x1b[D'), ((0x70, ALT), b'')):
            got = types(*keys)
            assert got == want, '%s gave %r, not %r' % ([hex(k) for k in keys], got, want)
        f.press(0x44, ALT)
        n.see('Phone Number', 4)
        f.press(0x1B)
        time.sleep(0.4)
        assert 'Phone Number' not in n.screen()
        f.press(0x5A, ALT)
        n.see('Alt-', 4)
        assert 'ready' not in n.screen(), n.screen()
    finally:
        f.done()


@case
def nobody_answers(n):
    port = free_ports(1)[0]
    n.book('127.0.0.1:%d' % port)
    n.start()
    n.dial()
    time.sleep(4)
    s = n.screen()
    assert 'refused' in s.lower() or 'No connection' in s or 'connect' in s.lower(), s
    n.book('no.such.host.invalid:23')


@case
def dial_switch(n):
    n.start('/DIAL:127.0.0.1:%d' % n.telnet)
    n.see('Telnet here')


def one(f):
    n = Net(f.__name__)
    try:
        f(n)
        return f, None
    except Exception as e:
        s = ''
        try:
            s = '\n' + n.screen()
        except Exception:
            pass
        return f, '%s: %s%s\n  server: %s' % (type(e).__name__, e, s if str(e).count('\n') < 5 else '', n.server()[-500:])
    finally:
        n.stop()


if __name__ == '__main__':
    winbox.kernel32.SetErrorMode(0x8003)
    todo = [f for f in CASES if all(w in f.__name__ for w in sys.argv[1:])]
    good = 0
    with concurrent.futures.ThreadPoolExecutor(6) as pool:
        for f, bad in pool.map(one, todo):
            good += bad is None
            print(('FAIL ' if bad else 'PASS ') + f.__name__.replace('_', ' ') + (' - ' + bad if bad else ''))
    print('%d of %d passed' % (good, len(todo)))
