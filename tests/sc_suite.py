"""Runs the original 1997 scripts in RETERM under DOSBox-X and reports how each ended."""
import glob
import os
import shutil
import subprocess
import sys

ROOT = 'C:/terminate/dos'
WORK = ROOT + '/build/sc3'
SRC = 'C:/terminate/reference/original/scripts'
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
LIMIT = 12
ENTER = '1C0D'
ESC = '011B'
ANY = '1E61'

# Each script ends when its keys run out, or by itself. Scripts that block on
# hardware (MINITERM, MOUSE loops) get Esc to leave.
SCRIPTS = {
    'ARRAY': [ENTER] * 2, 'ATTR': [ENTER] * 2, 'BLINK': [ENTER] * 3, 'BOXES': [ENTER] * 12,
    'CRC32': [], 'DATAFILE': [ENTER] * 2, 'DEMO': [ENTER] * 3, 'DUMPFILE': [ESC], 'ERRORMSG': [ESC],
    'FUNC': [ENTER] * 2, 'IF-TEST': [ENTER] * 3, 'KEYSCAN': [ESC], 'PRINT': [ENTER, ESC],
    'SHOWANSI': [ENTER] * 2, 'SHOWDIR': [ENTER] * 2, 'SHOWKEY': [ESC], 'SHOWTEXT': [ENTER] * 2,
    'SOUND': [ENTER], 'TEXTATTR': [ESC], 'TIMER': [ENTER] * 2, 'MOUSE': [ESC],
}


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    names = sys.argv[1:] or list(SCRIPTS)
    shutil.rmtree(WORK, ignore_errors=True)
    shutil.copytree(SRC, WORK)
    shutil.copy(ROOT + '/build/RETERM.EXE', WORK)
    shutil.copy(ROOT + '/tests/dos33-8086.conf', WORK + '/x.conf')
    shutil.copy('C:/terminate/reference/original/support/BULLETIN.ANS', WORK)
    open(WORK + '/SAMPLE.TXT', 'w').write('one\ntwo\n')
    hung = set()
    for n in names:
        tag = n.replace('-', '')[:6]
        open(WORK + '/%s.KEY' % tag, 'w').write(' '.join(SCRIPTS[n]) + '\n')
        box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', WORK + '/x.conf',
                                '-c', 'mount c ' + WORK, '-c', 'c:',
                                '-c', 'RETERM /KEYS:%s.KEY /DUMP:%s.DMP /SCRIPT:%s' % (tag, tag, n),
                                '-c', 'if exist SCRIPT.ERR copy SCRIPT.ERR %s.ERR' % tag,
                                '-c', 'if exist SCRIPT.ERR del SCRIPT.ERR'],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            box.wait(LIMIT)
        except subprocess.TimeoutExpired:
            box.kill()
            box.wait()
            hung.add(n)
    bad = 0
    for n in names:
        tag = n.replace('-', '')[:6]
        err = WORK + '/%s.ERR' % tag
        dump = WORK + '/%s.DMP' % tag
        if n in hung:
            bad += 1
            print('HUNG  %-9s' % n)
        elif os.path.exists(err):
            bad += 1
            print('ERROR %-9s %s' % (n, open(err).read().strip()))
        elif not os.path.exists(dump):
            bad += 1
            print('NODMP %-9s' % n)
        else:
            lines = open(dump, 'rb').read().decode('cp437').split('\r\n')
            shown = [ln.strip() for ln in lines if ln.strip()]
            print('ok    %-9s %2d rows: %s' % (n, len(shown), (shown[0] if shown else '')[:50]))
    print('problems:', bad)


main()
