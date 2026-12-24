"""Runs the installed original with a country set, showing each new screen."""
import runpy
import sys

g = runpy.run_path('C:/terminate/dos/tests/orig.py', run_name='lib')
sys.stdout.reconfigure(encoding='utf-8')
WORK = 'C:/terminate/dos/build/inst/TER500'
open(WORK + '/x.conf', 'w').write('[config]\ncountry=1\n[dos]\nver=6.22\n')
g['run'](WORK, int(sys.argv[1]), 'TERMINAT.EXE', sys.argv[2:], extra=('-conf', WORK + '/x.conf'))
g['show'](WORK, True)
