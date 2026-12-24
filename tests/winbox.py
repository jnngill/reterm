"""Runs a DOS test suite against the Windows program:  winbox.py SUITE.py [args]

The suites start DOSBox-X with commands. This stands in for it: it reads the same command
line, runs the commands in the same directory, and gives RETERM.EXE the network port that
was DOSBox-X's serial port. The window stays hidden; keys go in and pictures come out by
messages, at the pace SNAP has.
"""
import ctypes
import os
import re
import runpy
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__)).replace('\\', '/')
WIN_EXE = os.environ.get('RETERM_WIN_EXE', HERE + '/../win/build/RETERM.EXE')
user32 = ctypes.windll.user32
kernel32 = ctypes.windll.kernel32
kernel32.CreateJobObjectW.restype = ctypes.c_void_p


def window_of(pid):
    found = []
    kind = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

    def look(h, _):
        p = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(ctypes.c_void_p(h), ctypes.byref(p))
        name = ctypes.create_unicode_buffer(16)
        user32.GetClassNameW(ctypes.c_void_p(h), name, 16)
        if p.value == pid and name.value == 'RETERM':
            found.append(h)
        return True
    user32.EnumWindows(kind(look), None)
    return found[0] if found else None


def tie_children():
    """Whatever we start ends with us, also when a suite kills us."""
    class Basic(ctypes.Structure):
        _fields_ = [('a', ctypes.c_int64), ('b', ctypes.c_int64), ('flags', ctypes.c_uint32), ('c', ctypes.c_size_t),
                    ('d', ctypes.c_size_t), ('e', ctypes.c_uint32), ('f', ctypes.c_size_t), ('g', ctypes.c_uint32),
                    ('h', ctypes.c_uint32)]

    class Extended(ctypes.Structure):
        _fields_ = [('basic', Basic), ('io', ctypes.c_uint64 * 6), ('m', ctypes.c_size_t * 4)]
    job = kernel32.CreateJobObjectW(None, None)
    info = Extended()
    info.basic.flags = 0x2000       # kill on close
    kernel32.SetInformationJobObject(ctypes.c_void_p(job), 9, ctypes.byref(info), ctypes.sizeof(info))
    kernel32.AssignProcessToJobObject(ctypes.c_void_p(job), ctypes.c_void_p(-1))
    return job


class Text(ctypes.Structure):
    _fields_ = [('len', ctypes.c_ushort), ('max', ctypes.c_ushort), ('s', ctypes.c_wchar_p)]


class Attributes(ctypes.Structure):
    _fields_ = [('len', ctypes.c_ulong), ('root', ctypes.c_void_p), ('name', ctypes.POINTER(Text)),
                ('flags', ctypes.c_ulong), ('sd', ctypes.c_void_p), ('sq', ctypes.c_void_p)]


DRIVES = []


def private_drives(drives):
    """Drive letters that only this process and what it starts can see. DOS calls the tests'
    directory C:, but on Windows that must never be the real one: tests delete files."""
    nt = ctypes.windll.ntdll
    # a private letter does not reliably hide a drive that the computer has
    for letter in drives:
        if kernel32.GetLogicalDrives() >> (ord(letter) - 65) & 1:
            sys.exit('drive %s: exists here; winbox needs a free letter' % letter)

    def attributes(name, root):
        t = Text(len(name) * 2, len(name) * 2 + 2, name) if name else None
        return Attributes(ctypes.sizeof(Attributes), root, ctypes.pointer(t) if t else None, 0x42, None, None), t
    folder = ctypes.c_void_p()
    a, _ = attributes(None, None)
    rc = nt.NtCreateDirectoryObject(ctypes.byref(folder), 0xF000F, ctypes.byref(a))
    for letter, path in drives.items():
        link = ctypes.c_void_p()
        a, keep = attributes(letter + ':', folder)
        where = '\\??\\' + os.path.abspath(path)
        rc = rc or nt.NtCreateSymbolicLinkObject(ctypes.byref(link), 0xF0001, ctypes.byref(a),
                                                 ctypes.byref(Text(len(where) * 2, len(where) * 2 + 2, where)))
    if rc:
        sys.exit('no private drives: %08X' % (rc & 0xFFFFFFFF))
    DRIVES.append(folder)
    use_drives(-1)


def use_drives(process):
    f = DRIVES[0]
    if ctypes.windll.ntdll.NtSetInformationProcess(ctypes.c_void_p(process), 23, ctypes.byref(f), ctypes.sizeof(f)):
        sys.exit('the private drives were refused')


def launch(command, env):
    """Starts a program that has the private drives from its first instruction on."""
    p = subprocess.Popen(command, env=dict(env, RETERM_DRIVES=str(DRIVES[0].value)), close_fds=False,
                         creationflags=0x08000004)
    use_drives(int(p._handle))
    ctypes.windll.ntdll.NtResumeProcess(ctypes.c_void_p(int(p._handle)))
    return p


def program(line):
    """RETERM's command line with the whole path of the program, or None."""
    m = re.match(r'(?i)\\?reterm(\.exe)?(\s.*)?$', line.strip())
    return 'R:\\RETERM.EXE' + (m.group(2) or '') if m else None


def batch(path, env):
    """The few commands that the suites' batch files have."""
    rc = 0
    for line in open(path).read().splitlines():
        m = re.match(r'(?i)if errorlevel (\d+) echo (.*?)>(\S+)$', line.strip())
        if program(line):
            rc = launch(program(line), env).wait()
        elif m:
            if rc >= int(m.group(1)):
                open(m.group(3), 'w').write(m.group(2) + '\n')
        elif line.strip() and line.strip().lower() != '@echo off':
            sys.exit('winbox does not know: ' + line)


OTHER = 'Q'      # what the tests call D:


def retell(folder, names, a, b):
    """The tests say C: where the private drive is R:, in keys, files and pictures."""
    for d, _, files in os.walk(folder):
        retell_in(d, files, names, a, b)


def retell_in(folder, files, names, a, b):
    for f in files:
        p = folder + '/' + f
        if not os.path.isfile(p) or not re.search(names, f, re.I):
            continue
        old = open(p, 'rb').read()
        if f.upper() == 'K.TXT' or f.upper() == 'SNAP.KEY':
            new = re.sub(rb'(?i)(\b[0-9a-f]{2})%02x(?=\s+[0-9a-f]{2}3a\s+[0-9a-f]{2}5c)' % ord(a), rb'\g<1>%02X' % ord(b), old)
        elif f.upper().endswith('.SCR'):
            new = re.sub(re.escape(a.encode()) + rb'(?=.:.[\\/])', b.encode(), old, flags=re.S)
        else:
            new = re.sub(rb'\b' + a.encode() + rb'(?=:\\)', b.encode(), old)
        if new != old:
            open(p, 'wb').write(new)


def snap(args, env):
    secs, count, prog = int(args[0]), int(args[1]), args[2:]
    keys = []
    if os.path.exists('SNAP.KEY'):
        keys = [int(k, 16) for k in open('SNAP.KEY').read().split()]
    p = launch(program(' '.join(prog)), env)
    h = None
    end = time.time() + 10
    while h is None and p.poll() is None and time.time() < end:
        h = window_of(p.pid)
        time.sleep(0.02)
    h = ctypes.c_void_p(h)
    at = 0
    for i in range(count):
        time.sleep(secs * float(os.environ.get('SNAP_PACE', '1')))
        if p.poll() is not None:
            break
        user32.SendMessageTimeoutW(h, 0x8002, i, 0, 0, 5000, None)
        while at < len(keys):
            k = keys[at]
            at += 1
            if k == 0:
                break
            if k >> 8 == 0xFF:
                user32.PostMessageW(h, 0x8003, k & 255, 0)
            else:
                user32.PostMessageW(h, 0x8001, k, 0)
    if os.path.exists('SNAP.NOX'):
        p.wait()
    end = time.time() + 40
    while p.poll() is None and time.time() < end:
        for k in (0x2D00, 0x011B, 0x1579):
            user32.PostMessageW(h, 0x8001, k, 0)
        time.sleep(0.5)
    if p.poll() is None:
        p.kill()
    return p.returncode


def box(argv):
    job = tie_children()
    env = dict(os.environ, RETERM_HEADLESS='1')
    kernel32.SetErrorMode(0x8003)        # no error boxes, here or in what we start
    env.pop('NODEFAULTCURRENTDIRECTORYINEXEPATH', None)        # DOS always looks there
    cmds, i, home, drives = [], 0, None, {}
    while i < len(argv):
        if argv[i] == '-conf':
            m = re.search(r'serial1=nullmodem server:(\S+) port:(\d+)', open(argv[i + 1]).read())
            if m:
                env['RETERM_COM1'] = '%s:%s' % m.groups()
            i += 1
        elif argv[i] == '-c':
            cmds.append(argv[i + 1])
            i += 1
        i += 1
    if any(c.lower().startswith('imgmount') for c in cmds):
        sys.exit('winbox has no floppy: this case is only for DOS')
    for c in cmds:
        m = re.match(r'(?i)mount (\w) (.*)', c)
        if m and m.group(1).lower() == 'c':
            home = drives['R'] = m.group(2).strip()
        elif m:
            drives[OTHER] = m.group(2).strip()
    private_drives(drives)
    use_drives(-1)
    if sorted(os.listdir('R:\\')) != sorted(os.listdir(home)):
        sys.exit('R: is not the directory of the test')
    os.chdir('R:\\')
    texts = r'^(K|SNAP)\.(TXT|KEY)$|\.(BAT|CFG|FON|PRO|[CH]LO)$'
    retell(home, texts, 'C', 'R')
    retell(home, texts, 'D', OTHER)
    while cmds:
        c = cmds.pop(0)
        if c.lower().startswith('mount c '):
            pass
        elif c.lower().startswith('cd '):
            os.chdir(c[3:])
        elif c.upper().startswith('SET '):
            k, v = c[4:].split('=', 1)
            env[k] = v.replace('C:\\', 'R:\\')
        elif c.lower() in ('c:', 'exit') or c.lower().startswith('mount d '):
            pass
        elif c.upper().startswith('SNAP '):
            snap(c.split()[1:], env)
        elif c.upper().endswith('.BAT'):
            batch(c, env)
        elif program(c):
            launch(program(c), env).wait()
        else:
            print('winbox leaves out: ' + c)        # a DOS program
    retell(home, r'^D\.TXT$|\.SCR$|\.CFG$|\.FON$', 'R', 'C')
    retell(home, r'^D\.TXT$|\.SCR$', OTHER, 'D')
    del job
    sys.exit(0)


def suite(argv):
    real_popen, real_copy = subprocess.Popen, shutil.copy

    class Popen(real_popen):
        def __init__(self, args, *a, **k):
            if isinstance(args, (list, tuple)) and str(args[0]).lower().endswith('dosbox-x.exe'):
                args = [sys.executable, HERE + '/winbox.py', '--box'] + [str(x) for x in args[1:]]
            super().__init__(args, *a, **k)

        def kill(self):
            super().kill()
            time.sleep(0.5)     # what it started ends a moment after it, and has files open

    def copy(src, dst, **k):
        if os.path.basename(str(src)).upper() == 'RETERM.EXE':
            src = WIN_EXE
        return real_copy(src, dst, **k)
    subprocess.Popen, shutil.copy = Popen, copy
    sys.argv = argv
    sys.path.insert(0, HERE)
    runpy.run_path(argv[0], run_name='__main__')


if __name__ == '__main__':
    if sys.argv[1] == '--box':
        box(sys.argv[2:])
    else:
        suite(sys.argv[1:])
