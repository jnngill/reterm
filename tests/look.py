"""Shows what RETERM draws after each group of keys: look.py [-f FILE=TEXT]... KEYS..."""
import sys
import config_suite as cs

a = sys.argv[1:]
b = cs.Box(90)
while a and a[0] == '-f':
    name, text = a[1].split('=', 1)
    b.put(name, text.replace('\\n', '\n'))
    a = a[2:]
sys.stdout.reconfigure(encoding='utf-8')
last = ''
for i, s in enumerate(b.run(a)):
    rows = [r.rstrip() for r in s.split('\n')]
    print('=====', a[i - 1] if i else 'start')
    print('\n'.join(r for r in rows if r.strip(' ▒░')))
