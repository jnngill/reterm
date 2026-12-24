"""Runs the original INSTALL.EXE from a copy of the floppy, with placeholder details."""
import runpy
import sys

g = runpy.run_path('C:/terminate/dos/tests/orig.py', run_name='lib')
WORK = sys.argv[1]
sys.stdout.reconfigure(encoding='utf-8')
groups = ['<enter>'] * 5 + ['YES<enter>', '<enter>', '<enter>', 'Test User<enter>', 'Test<enter>', 'Test<enter>',
                            'Test<enter>', '000<enter>', '<esc>', 'Y', '<enter>']
open(WORK + '/SNAP.NOX', 'w').write('x')
g['run'](WORK, 3, 'INSTALL.EXE', groups, shots=17, limit=250, extra=('-set', 'cpu cycles=max'))
g['show'](WORK)
