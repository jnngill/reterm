"""Drives an original Terminate program in DOSBox-X and prints what it shows.

orig.py DIR SECONDS PROGRAM KEYS...     KEYS are groups, one per shot:
  text typed literally, or <enter> <esc> <space> <altx> and so on, joined freely.
Shows the screens that changed, skipping repeats.
"""
import glob
import os
import re
import subprocess
import sys

DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
NAMED = {'enter': 0x1C0D, 'esc': 0x011B, 'space': 0x3920, 'tab': 0x0F09, 'down': 0x5000, 'up': 0x4800,
         'right': 0x4D00, 'left': 0x4B00, 'pgdn': 0x5100, 'pgup': 0x4900, 'bs': 0x0E08, 'f1': 0x3B00,
         'f10': 0x4400, 'alto': 0x1800, 'altn': 0x3100, 'altx': 0x2D00, 'altf7': 0x6E00, 'altf8': 0x6F00,
         'hold_none': 0xFF00, 'hold_ctrl': 0xFF04, 'hold_alt': 0xFF08, 'hold_ctrlshift': 0xFF06, 'hold_shifts': 0xFF03}


def codes(group):
    out = []
    for m in re.finditer(r'<(\w+)>|(.)', group):
        out.append(NAMED[m.group(1)] if m.group(1) else 0x1E00 | ord(m.group(2)))
    return out


def run(work, seconds, program, groups, extra=(), shots=None, limit=None, before=None):
    for f in glob.glob(work + '/SNAP*.SCR'):
        os.remove(f)
    toks = []
    for g in groups:
        toks += ['%04X' % c for c in codes(g)] + ['0000']
    open(work + '/SNAP.KEY', 'w').write(' '.join(toks) + '\n')
    n = shots or len(groups) + 1
    box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', *extra, '-c', 'mount c ' + work,
                            '-c', 'c:', *(('-c', before) if before else ()), '-c', 'SNAP %d %d %s' % (seconds, n, program)],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        box.wait(limit or (seconds * n + 15))
    except subprocess.TimeoutExpired:
        box.kill()      # a program still at a prompt is normal here
        box.wait()


def show(work, full=False):
    last = None
    for f in sorted(glob.glob(work + '/SNAP*.SCR'), key=lambda p: int(re.findall(r'SNAP(\d+)', p)[0])):
        b = open(f, 'rb').read()
        t = bytes(b[::2]).decode('cp437')
        rows = [t[i:i + 80].rstrip() for i in range(0, 2000, 80)]
        if rows == last:
            continue
        last = rows
        print('=====', os.path.basename(f))
        print('\n'.join(r for r in rows if r.strip() and (full or 'Terminate Terminate' not in r)))


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    run(sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4:])
    show(sys.argv[1])
