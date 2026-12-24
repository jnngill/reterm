"""Runs RETERM in DOSBox-X against lrzsz (sz/rz) over an emulated serial line.

Usage: xfer_suite.py [case ...]   Every case has a hard time limit.
"""
import glob
import hashlib
import os
import random
import shutil
import socket
import subprocess
import sys
import threading
import time

ROOT = 'C:/terminate/dos'
BUILD = ROOT + '/build'
# PART=k/n runs every n-th case from the k-th, so that parts can run side by side.
PART, PARTS = [int(x) for x in os.environ.get('PART', '0/1').split('/')]
WORK = BUILD + '/xf%d' % PART
PEER = WORK + '/peer'
PORT = 24200 + PART
SIZE = 30000
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
LRZSZ = os.path.expanduser('~/scoop/apps/lrzsz/current/')
CASE_LIMIT = 100


def key(c, scan=0x1E):
    return '%04X' % ((scan << 8) | ord(c))


def typed(s):
    return [key(c) for c in s] + ['1C0D']


PGUP, PGDN = '4900', '5100'
WAIT = 'FFFF'


class Case:
    def __init__(self, name, peer, keys, sw='', noise=0, cut=0, dir='down', pad=False, expect_name='IN.BIN', check=None):
        self.__dict__.update(locals())
        self.sent = 0


ASCII_SINK = "import os\nf=open('got.txt','wb',0)\nwhile 1:\n    f.write(os.read(0,1024))\n"
TEXT = b''.join(b'Line %d of the ASCII upload test\r\n' % i for i in range(60))

CASES = [
    Case('zmodem-auto-down', ['sz', '-b', 'in.bin'], [WAIT], dir='down'),
    Case('zmodem-menu-down', ['sz', '-b', 'in.bin'], [PGDN, key('Z')], sw='/NOAUTO'),
    Case('zmodem-up', ['rz', '-b', '-y'], [PGUP, key('Z')] + typed('OUT.BIN'), sw='/NOAUTO', dir='up'),
    Case('ymodem-down', ['sz', '--ymodem', '-b', 'in.bin'], [PGDN, key('Y')], sw='/NOAUTO'),
    Case('ymodem-up', ['rz', '--ymodem', '-b', '-y'], [PGUP, key('Y')] + typed('OUT.BIN'), sw='/NOAUTO', dir='up'),
    Case('xmodem-down', ['sz', '--xmodem', '-b', 'in.bin'], [PGDN, key('X')] + typed('XIN.BIN'),
         sw='/NOAUTO', pad=True, expect_name='XIN.BIN'),
    Case('xmodem1k-down', ['sz', '--xmodem', '-k', '-b', 'in.bin'], [PGDN, key('1')] + typed('XIN.BIN'),
         sw='/NOAUTO', pad=True, expect_name='XIN.BIN'),
    Case('xmodem-up', ['rz', '--xmodem', '-b', '-y', 'got.bin'], [PGUP, key('X')] + typed('OUT.BIN'),
         sw='/NOAUTO', dir='up', pad=True),
    Case('xmodem1k-up', ['rz', '--xmodem', '-b', '-y', 'got.bin'], [PGUP, key('1')] + typed('OUT.BIN'),
         sw='/NOAUTO', dir='up', pad=True),
    Case('zmodem-noise-down', ['sz', '-b', 'in.bin'], [WAIT], noise=4000),
    Case('zmodem-noise-up', ['rz', '-b', '-y'], [PGUP, key('Z')] + typed('OUT.BIN'), sw='/NOAUTO',
         dir='up', noise=9000),
    Case('ascii-up', ['python', '-u', '-I', '-c', ASCII_SINK], [PGUP, key('A')] + typed('TEXT.TXT'),
         sw='/NOAUTO', dir='up', check='ascii'),
    Case('pick-from-list-up', ['rz', '-b', '-y'], [PGUP, key('Z'), '1C0D', key('k')] + typed('OUT.BIN') + ['5000', '1C0D'],
         sw='/NOAUTO', dir='up'),
    Case('pick-opens-directory-up', ['rz', '-b', '-y'], [PGUP, key('Z'), '1C0D', '1C0D', '4B00', key('k')]
         + typed('OUT.BIN') + ['5000', '1C0D'], sw='/NOAUTO', dir='up'),
    Case('zmodem-batch-up', ['rz', '-b', '-y'], [PGUP, key('Z'), '1C0D', key('k')] + typed('*.BIN') + ['5000', '3920', '3920', '1C0D'],
         sw='/NOAUTO', dir='up', check='batch'),
    Case('ymodem-batch-up', ['rz', '--ymodem', '-b', '-y'], [PGUP, key('Y'), '1C0D', key('k')] + typed('*.BIN') + ['5000', '3920', '3920', '1C0D'],
         sw='/NOAUTO', dir='up', check='batch'),
    Case('zmodem-auto-up', ['rz', '-b', '-y'], [WAIT] + typed('OUT.BIN'), dir='up'),
    Case('no-overwrite', ['sz', '-b', 'in.bin'], [WAIT], expect_name='IN.BI1', check='keep'),
    Case('zcommand-refused', ['sz', '-c', 'del OUT.BIN'], [WAIT], check='zcommand'),
    Case('ymodem-noise-down', ['sz', '--ymodem', '-b', 'in.bin'], [PGDN, key('Y')], sw='/NOAUTO', noise=4000),
]


def trace(tag, d):
    if os.environ.get('XF_TRACE'):
        with open(BUILD + '/trace.log', 'ab') as f:
            f.write(tag + repr(d[:200]).encode() + bytes([10]))


def bridge(sock, proc, case, stop):
    def to_dos():
        while not stop.is_set():
            d = os.read(proc.stdout.fileno(), 1024)
            if not d:
                break
            trace(b'P>', d)
            case.sent += len(d)
            if case.cut and case.sent > case.cut:
                sock.sendall(bytes([24]) * 8)
                break
            sock.sendall(d)

    def to_peer():
        seen = 0
        next_hit = case.noise
        sock.settimeout(0.2)
        while not stop.is_set():
            try:
                d = sock.recv(1024)
            except TimeoutError:
                continue
            except OSError:
                break
            if not d:
                break
            trace(b'D>', d)
            if case.noise and case.dir == 'up':
                d = bytearray(d)
                while next_hit < seen + len(d):
                    d[next_hit - seen] ^= 0x55
                    next_hit += case.noise
                d = bytes(d)
            seen += len(d)
            try:
                proc.stdin.write(d)
                proc.stdin.flush()
            except OSError:
                break

    def to_dos_noisy():
        total = 0
        next_hit = case.noise
        while not stop.is_set():
            d = bytearray(os.read(proc.stdout.fileno(), 1024))
            if not d:
                break
            while next_hit < total + len(d):
                d[next_hit - total] ^= 0x55
                next_hit += case.noise
            total += len(d)
            sock.sendall(bytes(d))

    ts = [threading.Thread(target=to_dos_noisy if case.noise and case.dir == 'down' else to_dos, daemon=True),
          threading.Thread(target=to_peer, daemon=True)]
    for t in ts:
        t.start()
    return ts


def run_case(case, payload, keep_work=False):
    if not keep_work:
        for _ in range(50):     # a program just ended may still hold a file for a moment
            shutil.rmtree(WORK, ignore_errors=True)
            if not os.path.exists(WORK):
                break
            time.sleep(0.1)
        os.makedirs(PEER)
    open(PEER + '/in.bin', 'wb').write(payload)
    os.utime(PEER + '/in.bin', (866000000, 866000000))
    open(WORK + '/OUT.BIN', 'wb').write(payload)
    open(WORK + '/TEXT.TXT', 'wb').write(TEXT)
    open(WORK + '/SECOND.BIN', 'wb').write(b'second file' * 100)
    if case.check == 'keep':
        open(WORK + '/IN.BIN', 'wb').write(b'precious')
    open(WORK + '/KEYS.TXT', 'w').write(' '.join(case.keys) + '\n')
    conf = WORK + '/x.conf'
    open(conf, 'w').write('[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 3000\n[dosbox]\nmemsize=1\n'
                          '[dos]\nver=3.30\n[serial]\nserial1=nullmodem server:127.0.0.1 port:%d transparent:1\n' % PORT)
    shutil.copy(BUILD + '/RETERM.EXE', WORK)

    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', PORT))
    srv.listen(1)
    srv.settimeout(25)

    cmd = 'RETERM /OPEN /PORT:1 /BAUD:38400 %s /KEYS:KEYS.TXT /DUMP:D.TXT' % case.sw
    box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', conf,
                            '-c', 'mount c ' + WORK, '-c', 'c:', '-c', cmd,
                            '-c', 'dir *.* > DIR.TXT'],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    stop = threading.Event()
    proc = None
    started = time.time()
    try:
        sock, _ = srv.accept()
        time.sleep(1.5)     # let RETERM reach its key loop
        exe = sys.executable if case.peer[0] == 'python' else LRZSZ + case.peer[0] + '.exe'
        proc = subprocess.Popen([exe] + case.peer[1:], cwd=PEER, stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=open(BUILD + '/peer.err', 'wb'), bufsize=0)
        bridge(sock, proc, case, stop)
        try:
            box.wait(CASE_LIMIT)
        except subprocess.TimeoutExpired:
            return False, 'timed out'
    finally:
        stop.set()
        if proc is not None and proc.poll() is None:
            proc.kill()
            proc.wait()
        if box.poll() is None:
            box.kill()
            box.wait()
        srv.close()

    if case.check == 'zcommand':
        ok = os.path.exists(WORK + '/OUT.BIN') and os.path.exists(WORK + '/D.TXT')
        return ok, 'file intact, RETERM exited cleanly [%s]' % status_line()
    if case.cut:
        size = os.path.getsize(WORK + '/IN.BIN') if os.path.exists(WORK + '/IN.BIN') else 0
        return 0 < size < SIZE, 'partial file %d bytes [%s]' % (size, status_line())
    if case.check == 'batch':
        names = sorted(n.lower() for n in os.listdir(PEER) if n != 'in.bin')
        ok = names == ['out.bin', 'second.bin'] and open(PEER + '/' + os.listdir(PEER)[0], 'rb').read() != b''
        ok = ok and all(open(os.path.join(PEER, n), 'rb').read() == (payload if n.lower() == 'out.bin' else b'second file' * 100)
                        for n in os.listdir(PEER) if n != 'in.bin')
        return ok, 'files %s [%s]' % (names, status_line())
    if case.dir == 'down':
        path = WORK + '/' + case.expect_name
    else:
        names = [n for n in os.listdir(PEER) if n != 'in.bin']
        path = PEER + '/' + names[0] if names else ''
    took = time.time() - started
    if not path or not os.path.exists(path):
        return False, 'no output file (%.0fs) screen: %s' % (took, status_line())
    got = open(path, 'rb').read()
    if case.check == 'ascii':
        want = TEXT.replace(b'\r\n', b'\r')
        ok = want.startswith(got) and len(got) >= len(want) - 16    # link loses its tail at exit
        return ok, '%d of %d bytes, %.0fs [%s]' % (len(got), len(want), took, status_line())
    if case.pad:
        ok = got[:SIZE] == payload and set(got[SIZE:]) <= {0x1A}
    else:
        ok = got == payload
    if case.check == 'keep':
        ok = ok and open(WORK + '/IN.BIN', 'rb').read() == b'precious'
    if case.check == 'resume':
        ok = ok and case.sent < SIZE - 5000
    detail = '%d bytes, peer sent %d, %.0fs [%s]' % (len(got), case.sent, took, status_line())
    return ok, detail


def status_line():
    try:
        lines = open(WORK + '/D.TXT', 'rb').read().decode('cp437').split('\r\n')
        return lines[24].strip()[:60]
    except OSError:
        return 'no dump'


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    random.seed(1997)
    payload = bytes(range(256)) * 4 + bytes(random.getrandbits(8) for _ in range(SIZE - 1024))
    names = sys.argv[1:]
    fails = 0
    for i, c in enumerate(CASES):
        if i % PARTS != PART or names and c.name not in names:
            continue
        ok, detail = run_case(c, payload)
        fails += not ok
        print('%-4s %-20s %s' % ('PASS' if ok else 'FAIL', c.name, detail), flush=True)
    if PART == 0 and (not names or 'zmodem-resume' in names):
        first = Case('resume-1', ['sz', '-b', 'in.bin'], [WAIT], cut=12000)
        ok, detail = run_case(first, payload)
        print('%-4s %-20s %s' % ('PASS' if ok else 'FAIL', first.name, detail), flush=True)
        fails += not ok
        second = Case('resume-2', ['sz', '-b', 'in.bin'], [WAIT], check='resume')
        ok, detail = run_case(second, payload, keep_work=True)
        print('%-4s %-20s %s' % ('PASS' if ok else 'FAIL', second.name, detail), flush=True)
        fails += not ok
    print('failures:', fails, flush=True)


main()
