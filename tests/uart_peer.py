"""Far end of uarttest.c: listens for DOSBox-X's nullmodem client."""
import socket
import sys
import time

port = int(sys.argv[1])
total = 2000
deadline = time.time() + 40
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('127.0.0.1', port))
srv.listen(1)
srv.settimeout(25)
try:
    s, _ = srv.accept()
except TimeoutError:
    sys.exit('DOSBox-X never connected')
print('connected', flush=True)
s.settimeout(1)
buf = b''
while b'READY' not in buf and time.time() < deadline:
    try:
        buf += s.recv(64)
    except TimeoutError:
        pass
if b'READY' not in buf:
    sys.exit('no READY from DOS, got %r' % buf)
print('ready', flush=True)
data = bytes((i * 7) & 255 for i in range(total))
s.sendall(data)
back = b''
while len(back) < total + 5 and time.time() < deadline:
    try:
        d = s.recv(4096)
        if not d:
            break
        back += d
    except TimeoutError:
        pass
i = back.find(data[:8])
got = back[i:] if i >= 0 else back
print('echoed', len(got), 'match', got == data, flush=True)
print('0xFF sent', data.count(255), 'echoed', got.count(255), flush=True)
first = next((k for k in range(min(len(got), total)) if got[k] != data[k]), None)
print('first mismatch', first, 'prefix ok', data.startswith(got), flush=True)
if first is not None:
    print('got ', got[first:first + 12].hex(), flush=True)
    print('want', data[first:first + 12].hex(), flush=True)
