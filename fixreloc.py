"""Orders the relocation table of an EXE so that it can be started from a MiSTer
shared folder.

MISTERFS works out a file name from a DOS buffer (SDA+9Eh) on every request, reads
too. While it loads a program, DOS keeps the relocation table in that very buffer, 99
entries at a time, so the driver copies table data as if it were a name until it finds
a zero byte, over DOS's own variables. The order of the entries means nothing to DOS:
here each group of 99 starts with an entry that has a zero byte, and the name is short.
"""
import struct
import sys

GROUP = 99

path = sys.argv[1]
data = bytearray(open(path, 'rb').read())
head = struct.unpack_from('<14H', data)
count, at = head[3], head[12]
assert head[0] == 0x5A4D and at + 4 * count <= head[4] * 16
table = [bytes(data[at + 4 * i:at + 4 * i + 4]) for i in range(count)]
groups = (count + GROUP - 1) // GROUP
# the earlier the zero the better; a backslash in front of it would only start the name again
short = sorted((e for e in table if 0 in e), key=lambda e: e.index(0))[:groups]
if len(short) < groups:
    sys.exit('fixreloc: %d groups, but only %d entries with a zero byte' % (groups, len(short)))
rest = list(table)
for e in short:
    rest.remove(e)
out = []
for e in short:
    out.append(e)
    out += rest[:GROUP - 1]
    del rest[:GROUP - 1]
assert sorted(out) == sorted(table) and len(out) == count
data[at:at + 4 * count] = b''.join(out)
open(path, 'wb').write(data)
