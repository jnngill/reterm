"""Pictures of the Windows program, dot by dot, without showing its window.
winshot.py DIR OUT.png WIDTHxHEIGHT 'KEYS' [RETERM switches]   (KEYS as in orig.py)"""
import ctypes, os, subprocess, sys, time
import config_suite  # its key names
import orig, winbox

work, out, size, keys, args = sys.argv[1], os.path.abspath(sys.argv[2]), sys.argv[3], sys.argv[4], sys.argv[5:]
os.chdir(work)
p = subprocess.Popen([os.path.abspath('RETERM.EXE')] + args, env=dict(os.environ, RETERM_HEADLESS='1'))
time.sleep(1.5)
h = ctypes.c_void_p(winbox.window_of(p.pid))
w, t = map(int, size.split('x'))
winbox.user32.SetWindowPos(h, None, 0, 0, w, t, 0x16)
for c in orig.codes(keys):
    winbox.user32.PostMessageW(h, 0x8001, c, 0)
    time.sleep(0.15)
time.sleep(1)
winbox.user32.SendMessageTimeoutW(h, 0x8004, 0, 0, 0, 8000, None)
p.kill()
subprocess.run(['powershell', '-NoProfile', '-Command', "Add-Type -A System.Drawing; $b=[Drawing.Bitmap]::FromFile('%s'); $b.Save('%s')" % (os.path.abspath('SCREEN.BMP'), out)])
