"""Scripted Hayes modem for testing RETERM's dialer through DOSBox-X nullmodem."""
import socket
import sys
import time

srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(('127.0.0.1', int(sys.argv[1])))
srv.listen(1)
srv.settimeout(25)
s, _ = srv.accept()
s.settimeout(0.5)
deadline = time.time() + 35
seen = b''
state = 0
while time.time() < deadline:
    try:
        d = s.recv(256)
        if not d:
            break
        seen += d
    except TimeoutError:
        pass
    if state == 0 and b'ATZ\r' in seen:
        s.sendall(b'OK\r\n')
        state = 1
    if state == 1 and b'ATDT5551234\r' in seen:
        s.sendall(b'CONNECT 19200\r\nWelcome to the test board\r\n\x1b[6n')
        state = 2
    if state == 2 and b'zzzz' in seen:
        break
print('ATZ', b'ATZ\r' in seen)
print('ATDT', b'ATDT5551234\r' in seen)
print('cursor report', b'\x1b[' in seen and b'R' in seen)
print('typed', b'hi\r' in seen)
print(repr(seen))
