"""Simulated Hayes modem and BBS, for testing scripted logins in RETERM."""
import glob
import os
import shutil
import socket
import subprocess
import sys
import threading
import time

ROOT = 'C:/terminate/dos'
WORK = ROOT + '/build/lg'
PORT = 23575
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
LRZSZ = os.path.expanduser('~/scoop/apps/lrzsz/current/')
LIMIT = 75


class Board:
    """Answers the modem, then walks a list of (prompt, expected reply)."""

    def __init__(self, sock, steps, then_sz=False):
        self.s = sock
        self.steps = steps
        self.then_sz = then_sz
        self.seen = b''
        self.log = []
        self.s.settimeout(0.3)

    def wait_for(self, text, limit=20):
        end = time.time() + limit
        while text not in self.seen and time.time() < end:
            try:
                d = self.s.recv(256)
                if not d:
                    return False
                self.seen += d
            except TimeoutError:
                pass
        ok = text in self.seen
        self.seen = self.seen[self.seen.find(text) + len(text):] if ok else self.seen
        self.log.append((text, ok))
        return ok

    def run(self):
        if self.wait_for(b'ATZ\r'):
            self.s.sendall(b'OK\r\n')
        if self.wait_for(b'ATDT'):
            self.wait_for(b'\r')
            self.s.sendall(b'CONNECT 19200\r\n')
        for prompt, reply in self.steps:
            self.s.sendall(prompt)
            if reply is not None and not self.wait_for(reply):
                return
        if self.then_sz:
            self.send_file()

    def send_file(self):
        open(WORK + '/peer/mail.pkt', 'wb').write(bytes(range(256)) * 20)
        sz = subprocess.Popen([LRZSZ + 'sz.exe', '-b', 'mail.pkt'], cwd=WORK + '/peer',
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, bufsize=0)

        def out():
            while True:
                d = os.read(sz.stdout.fileno(), 1024)
                if not d:
                    return
                self.s.sendall(d)

        threading.Thread(target=out, daemon=True).start()
        end = time.time() + 30
        while sz.poll() is None and time.time() < end:
            try:
                d = self.s.recv(1024)
                if d:
                    sz.stdin.write(d)
            except (TimeoutError, OSError):
                pass
        if sz.poll() is None:
            sz.kill()


def run_case(name, command, keys, steps, then_sz=False):
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK + '/peer')
    for f in ('LOGIN.TSL',):
        shutil.copy('C:/terminate/reference/original/scripts/' + f, WORK)
    shutil.copy(ROOT + '/tests/sc/AUTO.TSL', WORK)
    shutil.copy(ROOT + '/build/RETERM.EXE', WORK)
    open(WORK + '/RETERM.FON', 'w').write('TEST BOARD|5551234|1|19200|8N1|ANSI|Jan User|s3cret|AUTO\n')
    open(WORK + '/K.TXT', 'w').write(keys + '\n')
    open(WORK + '/x.conf', 'w').write('[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 3000\n[dosbox]\nmemsize=1\n'
                                      '[dos]\nver=3.30\n[serial]\nserial1=nullmodem server:127.0.0.1 port:%d transparent:1\n' % PORT)
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', PORT))
    srv.listen(1)
    srv.settimeout(25)
    box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x.conf',
                            '-c', 'mount c ' + WORK, '-c', 'c:', '-c', command],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    board = None
    try:
        sock, _ = srv.accept()
        board = Board(sock, steps, then_sz)
        t = threading.Thread(target=board.run, daemon=True)
        t.start()
        t.join(LIMIT - 10)
        try:
            box.wait(10)
        except subprocess.TimeoutExpired:
            box.kill()
            box.wait()
    finally:
        if box.poll() is None:
            box.kill()
        srv.close()
    ok = bool(board and board.log) and all(o for _, o in board.log) and len(board.log) >= 2 + sum(
        1 for _, r in steps if r is not None)
    print('%-4s %s' % ('PASS' if ok else 'FAIL', name), flush=True)
    for text, seen in (board.log if board else []):
        print('      %-5s %r' % (seen, text), flush=True)
    err = WORK + '/SCRIPT.ERR'
    if os.path.exists(err):
        print('      script error:', open(err).read().strip())
    return ok


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    login = [(b'Name    : ', b'bo bendtsen\r'), (b'Password: ', b'secret\r'),
             (b'More (Y/n/=)', b'n'), (b'Press ENTER to continue.', b'\r'),
             (b'Enter command (Return to exit) : ', b'g'), (b'Say goodbye (y/N): ', b'y')]
    auto = [(b'Name    : ', b'Jan User\r'), (b'Password: ', b's3cret\r'),
            (b'Welcome\r\n', b'LOGGED-IN\r')]
    fails = 0
    fails += not run_case('original LOGIN.TSL, /SCRIPT', 'RETERM /KEYS:K.TXT /DUMP:D.TXT /SCRIPT:LOGIN', '', login)
    fails += not run_case('phonebook autologin with Zmodem download', 'RETERM /KEYS:K.TXT /DUMP:D.TXT',
                          '2000 1C0D', auto, then_sz=True)
    got = WORK + '/MAIL.PKT'
    want = bytes(range(256)) * 20
    same = os.path.exists(got) and open(got, 'rb').read() == want
    print('%-4s scripted download arrived intact' % ('PASS' if same else 'FAIL'))
    fails += not same
    log = open(WORK + '/AUTO.LOG').read().strip() if os.path.exists(WORK + '/AUTO.LOG') else 'no AUTO.LOG'
    good = log == 'download result 0 user Jan User'
    print('%-4s script saw: %s' % ('PASS' if good else 'FAIL', log))
    fails += not good
    print('failures:', fails)


main()
