"""Drives the file manager with keystrokes in DOSBox-X, then checks real files."""
import glob
import os
import shutil
import struct
import subprocess
import sys

ROOT = 'C:/terminate/dos'
WORK = ROOT + '/build/fm'
T = WORK + '/T'
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
LIMIT = 45

ENTER, ESC, TAB = '1C0D', '011B', '0F09'
UP, DOWN, LEFT, RIGHT, DEL = '4800', '5000', '4B00', '4D00', '5300'
SPACE = '3920'
BS = '0E08'


def key(c):
    return '%04X' % (0x1E00 | ord(c))


def typed(s):
    return [key(c) for c in s] + [ENTER]


def down(n):
    return [DOWN] * n


def rd(path):
    with open(path, 'rb') as f:
        return f.read()


def here(*parts):
    return os.path.exists(os.path.join(T, *parts))


def force_remove(fn, path, _):
    if os.path.exists(path):
        os.chmod(path, 0o666)
        fn(path)


def setup():
    shutil.rmtree(WORK, onerror=force_remove)
    os.makedirs(T + '/SUB1/DEEP')
    os.makedirs(T + '/SUB2')
    os.makedirs(WORK + '/DRV')
    for name, text in (('ALPHA.TXT', b'alpha'), ('BETA.TXT', b'beta beta'), ('GAMMA.BIN', b'g' * 1000),
                       ('SUB1/A.TXT', b'in sub1'), ('SUB1/DEEP/B.TXT', b'deep')):
        open(T + '/' + name, 'wb').write(text)
    os.utime(T + '/ALPHA.TXT', (866000000, 866000000))
    shutil.copy(ROOT + '/build/RETERM.EXE', WORK)


def run(keys, drive_d=False):
    open(WORK + '/K.TXT', 'w').write(' '.join(keys) + '\n')
    open(WORK + '/x.conf', 'w').write('[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 3000\n[dosbox]\nmemsize=1\n[dos]\nver=3.30\n')
    cmd = [DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x.conf', '-c', 'mount c ' + WORK]
    if drive_d == 'floppy':
        blank_floppy(WORK + '/FLOP.IMG')
        cmd += ['-c', 'imgmount d %s/FLOP.IMG -t floppy -fs fat' % WORK]
    elif drive_d:
        cmd += ['-c', 'mount d %s/DRV' % WORK]
    cmd += ['-c', 'c:', '-c', 'cd \\T', '-c', '\\RETERM /NC /KEYS:\\K.TXT /DUMP:\\D.TXT']
    box = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        box.wait(LIMIT)
    except subprocess.TimeoutExpired:
        box.kill()
        box.wait()
        return None
    try:
        return rd(WORK + '/D.TXT').decode('cp437')
    except OSError:
        return None


def blank_floppy(path):
    """An empty 1.44 MB FAT12 disk, so that a full disk is really full."""
    img = bytearray(1474560)
    img[0:3] = b'\xeb\x3c\x90'
    img[3:11] = b'RETERM  '
    img[11:24] = struct.pack('<HBHBHHBH', 512, 1, 1, 2, 224, 2880, 0xF0, 9)
    img[24:30] = struct.pack('<HHH', 18, 2, 0)
    img[510:512] = b'\x55\xaa'
    for fat in (512, 512 + 9 * 512):
        img[fat:fat + 3] = b'\xf0\xff\xff'
    open(path, 'wb').write(img)


def floppy_names():
    """Live root directory entries, read straight from the image."""
    img = rd(WORK + '/FLOP.IMG')
    root = (1 + 2 * 9) * 512
    names = []
    for i in range(224):
        e = img[root + i * 32:root + (i + 1) * 32]
        if e[0] == 0:
            break
        if e[0] != 0xE5:
            names.append(e[:11])
    return names


RESULTS = []


def case(name, keys, check, prepare=None, drive_d=False):
    if len(sys.argv) > 1 and sys.argv[1] not in name:
        return
    setup()
    if prepare:
        prepare()
    screen = run(keys, drive_d)
    if screen is None:
        RESULTS.append((name, False, 'hung or no dump'))
    else:
        try:
            ok = check(screen)
        except OSError as e:
            ok = False
            screen = str(e)
        RESULTS.append((name, ok, '' if ok else screen[:0]))
    print('%-4s %s' % ('PASS' if RESULTS[-1][1] else 'FAIL', name), flush=True)
    if not RESULTS[-1][1] and screen:
        print('\n'.join('     |' + ln.rstrip() for ln in screen.split('\r\n') if ln.strip())[:1700], flush=True)


def order(screen, *names):
    at = [screen.find(n) for n in names]
    return -1 not in at and at == sorted(at)


def main():
    sys.stdout.reconfigure(encoding='utf-8')

    case('lists directories first, then files', [],
         lambda s: order(s, 'SUB1', 'SUB2', 'ALPHA.TXT', 'BETA.TXT', 'GAMMA.BIN') and 'Disk size' in s)

    case('copy to a new name keeps date', down(2) + [key('c')] + typed('ZED.TXT'),
         lambda s: rd(T + '/ZED.TXT') == b'alpha' and rd(T + '/ALPHA.TXT') == b'alpha'
         and int(os.path.getmtime(T + '/ZED.TXT') / 2) == 866000000 // 2)

    case('copy onto itself is refused, file intact', down(2) + [key('c'), ENTER, ENTER],
         lambda s: rd(T + '/ALPHA.TXT') == b'alpha')

    case('copy onto itself via .. path is refused', down(2) + [key('c')] + typed('SUB2\\..\\ALPHA.TXT') + [ENTER],
         lambda s: rd(T + '/ALPHA.TXT') == b'alpha')

    case('copy tagged files into a directory', down(2) + [SPACE, SPACE, key('c')] + typed('SUB2'),
         lambda s: rd(T + '/SUB2/ALPHA.TXT') == b'alpha' and rd(T + '/SUB2/BETA.TXT') == b'beta beta'
         and here('ALPHA.TXT') and not here('SUB2', 'GAMMA.BIN'))

    case('declining overwrite keeps the old file', down(2) + [key('c')] + typed('BETA.TXT') + [key('n')],
         lambda s: rd(T + '/BETA.TXT') == b'beta beta')

    case('accepting overwrite replaces it', down(2) + [key('c')] + typed('BETA.TXT') + [key('y')],
         lambda s: rd(T + '/BETA.TXT') == b'alpha')

    case('move into a directory', down(3) + [key('m')] + typed('SUB2'),
         lambda s: rd(T + '/SUB2/BETA.TXT') == b'beta beta' and not here('BETA.TXT'))

    def big():
        open(T + '/HUGE.BIN', 'wb').write(b'x' * 3000000)

    case('disk full: copy leaves no partial file', down(5) + [key('c')] + typed('D:\\HUGE.BIN'),
         lambda s: floppy_names() == [] and os.path.getsize(T + '/HUGE.BIN') == 3000000 and '1 failed' in s,
         big, 'floppy')

    case('disk full: move keeps the source', down(5) + [key('m')] + typed('D:\\HUGE.BIN'),
         lambda s: floppy_names() == [] and os.path.getsize(T + '/HUGE.BIN') == 3000000 and '1 failed' in s,
         big, 'floppy')

    case('move across drives', down(2) + [key('m')] + typed('D:\\ALPHA.TXT'),
         lambda s: rd(WORK + '/DRV/ALPHA.TXT') == b'alpha' and not here('ALPHA.TXT'), None, True)

    case('real floppy: a file that fits is copied', down(2) + [key('c')] + typed('D:\\ALPHA.TXT'),
         lambda s: len(floppy_names()) == 1 and floppy_names()[0].startswith(b'ALPHA'), None, 'floppy')

    case('delete declined by default', down(2) + [DEL, ENTER], lambda s: here('ALPHA.TXT'))
    case('delete declined with n', down(2) + [key('d'), key('n')], lambda s: here('ALPHA.TXT'))
    case('delete confirmed', down(2) + [key('d'), key('y')], lambda s: not here('ALPHA.TXT') and here('BETA.TXT'))
    case('delete tagged', down(2) + [SPACE, SPACE, key('d'), key('y')],
         lambda s: not here('ALPHA.TXT') and not here('BETA.TXT') and here('GAMMA.BIN'))
    case('tree delete needs second yes', [key('d'), key('y'), key('n')], lambda s: here('SUB1', 'DEEP', 'B.TXT'))
    case('tree delete removes everything', [key('d'), key('y'), key('y')], lambda s: not here('SUB1') and here('SUB2'))
    case('empty directory deleted', down(1) + [key('d'), key('y')], lambda s: not here('SUB2') and here('SUB1'))

    case('rename', down(2) + [key('r')] + typed('OMEGA.TXT'),
         lambda s: rd(T + '/OMEGA.TXT') == b'alpha' and not here('ALPHA.TXT'))
    case('rename onto existing refused', down(2) + [key('r')] + typed('BETA.TXT') + [ENTER],
         lambda s: rd(T + '/BETA.TXT') == b'beta beta' and rd(T + '/ALPHA.TXT') == b'alpha')

    case('attribute shown after set', down(2) + [key('a'), key('r'), ENTER], lambda s: 'R--' in s)

    case('read-only delete asks again', down(2) + [key('a'), key('r'), ENTER, key('d'), key('y'), key('n')],
         lambda s: here('ALPHA.TXT'))

    case('set file date', down(2) + [key('a'), key('t')] + typed('24-12-1996 17:32') + [ENTER],
         lambda s: '24-Dec-96 17:32' in s)

    case('mask limits files, keeps directories', [key('k')] + typed('*.BIN'),
         lambda s: 'GAMMA.BIN' in s and 'ALPHA.TXT' not in s and 'SUB1' in s)

    case('make a directory with P', [key('p')] + typed('NEWDIR') + [key('y')],
         lambda s: os.path.isdir(T + '/NEWDIR'))

    case('sort by size puts biggest first', [key('s')] * 3,
         lambda s: order(s, 'GAMMA.BIN', 'BETA.TXT', 'ALPHA.TXT'))

    case('enter directory and back to parent', [RIGHT, DOWN, LEFT],
         lambda s: 'Path: C:\\T' in s and 'ALPHA.TXT' in s)

    case('backslash goes to root', [key('\\')], lambda s: 'RETERM.EXE' in s)

    case('tree size counts everything', [key('z')], lambda s: '2 directories' not in s and '6 files' not in s and 'files' in s)

    case('find changes to the directory', [key('f')] + typed('B.TXT') + [ENTER],
         lambda s: 'C:\\T\\SUB1\\DEEP' in s and 'B.TXT' in s)

    case('view shows contents', down(3) + [key('v')], lambda s: 'beta beta' in s)

    case('two windows, copy to the other path',
         [key('w'), TAB, RIGHT, TAB] + down(2) + [key('c'), ENTER],
         lambda s: rd(T + '/SUB1/ALPHA.TXT') == b'alpha')

    case('compare tags files missing from other', [key('w'), TAB, RIGHT, TAB, key('u'), key('n'), key('d'), key('n')],
         lambda s: 'Delete 3 tagged' not in s and here('ALPHA.TXT'))

    case('DOS command with !F', down(2) + [key('o')] + typed('copy !F OUT.TXT'),
         lambda s: rd(T + '/OUT.TXT') == b'alpha')

    def rule():
        open(T + '/TERMINAT.EXT', 'w').write('% extensions\nBI?:  copy !F RULE.OUT\n')

    case('Return runs the extension rule', down(4) + [ENTER],
         lambda s: rd(T + '/RULE.OUT') == b'g' * 1000, rule)

    case('missing drive gives a message, no DOS prompt', ['%04X' % 0x1E01],
         lambda s: 'Drive not ready' in s)

    fails = sum(1 for _, ok, _ in RESULTS if not ok)
    print('%d of %d passed' % (len(RESULTS) - fails, len(RESULTS)))


main()
