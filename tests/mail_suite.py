"""Two RETERMs, one calling and one answering, joined by a simulated phone network.

Usage: mail_suite.py [text]   runs only the cases whose name contains text.
"""
import glob
import os
import shutil
import socket
import stat
import struct
import subprocess
import sys
import threading
import time

ROOT = 'C:/terminate/dos'
# PART=k/n runs every n-th case from the k-th, so that parts can run side by side.
PART, PARTS = [int(x) for x in os.environ.get('PART', '0/1').split('/')]
seen_cases = -1
A = ROOT + '/build/ma%d' % PART          # the point, which calls
B = ROOT + '/build/mb%d' % PART          # the boss, which answers
PORT_A, PORT_B = 24100 + 2 * PART, 24101 + 2 * PART
DOSBOX = glob.glob(os.path.expanduser('~/scoop/apps/dosbox-x/current/**/dosbox-x.exe'), recursive=True)[0]
PW = 'hello'


def rd(p):
    with open(p, 'rb') as f:
        return f.read()


def wr(p, data):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'wb') as f:
        f.write(data if isinstance(data, bytes) else data.encode('latin1'))


def force(fn, path, _):
    if os.path.exists(path):
        os.chmod(path, stat.S_IWRITE)
        fn(path)


def setup(a_password=PW, b_password=PW, boss_password=PW, a_lines='', b_lines=''):
    for d in (A, B):
        shutil.rmtree(d, onerror=force)
        os.makedirs(d + '/HOST')
        shutil.copy(ROOT + '/build/RETERM.EXE', d)
        wr(d + '/HOST/RETERM.HST', 'USECARRIER 0\nIDLE 20\n')
    wr(A + '/RETERM.MLR', 'SYSTEM Point Nine\nSYSOP Pat Point\nADDRESS 2:254/261.9\n'
       'BOSS My boss|5551234|%s|1\nREDIAL 1\n%s' % (boss_password, a_lines))
    wr(B + '/RETERM.MLR', 'SYSTEM The Boss\nSYSOP Bea Boss\nADDRESS 2:254/261\nREDIAL 1\n' + b_lines)
    if a_password:
        wr(A + '/PASSWORD.TXT', '2:254/261 %s\n' % a_password)
    if b_password:
        wr(B + '/PASSWORD.TXT', '2:254/261.9 %s\n' % b_password)


class Side:
    def __init__(self, work, port, command):
        wr(work + '/x.conf', '[cpu]\ncputype=8086\ncore=normal\ncycles=fixed 12000\n[dosbox]\nmemsize=1\n'
           '[dos]\nver=3.30\n[serial]\nserial1=nullmodem server:127.0.0.1 port:%d transparent:1\n' % port)
        wr(work + '/K.TXT', '\n')
        wr(work + '/GO.BAT', '@echo off\r\n' + command + '\r\nif errorlevel 200 echo level200>EL.TXT\r\n')
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', port))
        self.srv.listen(1)
        self.srv.settimeout(20)
        self.box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-conf', work + '/x.conf',
                                     '-c', 'mount c ' + work, '-c', 'c:', '-c', 'GO.BAT'],
                                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.sock = None

    def accept(self):
        self.sock, _ = self.srv.accept()
        self.sock.settimeout(0.2)

    def stop(self):
        if self.box.poll() is None:
            self.box.kill()
            self.box.wait()
        self.srv.close()
        if self.sock:
            self.sock.close()


def wait_for(sock, text, limit):
    buf = b''
    end = time.time() + limit
    while time.time() < end:
        try:
            d = sock.recv(512)
            if d:
                buf += d
        except TimeoutError:
            pass
        except OSError:
            break
        if text in buf:
            return True
    return False


def relay(a, b, limit):
    """Passes bytes both ways until both programs have finished."""
    end = time.time() + limit

    def pump(src, dst):
        while time.time() < end:
            try:
                d = src.recv(4096)
                if d:
                    dst.sendall(d)
            except TimeoutError:
                continue
            except OSError:
                return

    ts = [threading.Thread(target=pump, args=(a.sock, b.sock), daemon=True),
          threading.Thread(target=pump, args=(b.sock, a.sock), daemon=True)]
    for t in ts:
        t.start()
    while time.time() < end and (a.box.poll() is None or b.box.poll() is None):
        time.sleep(0.3)


def phone_call(a_cmd='RETERM /OPEN /BAUD:9600 /BOSS:1 /DUMP:D.TXT',
               b_cmd='RETERM /OPEN /BAUD:9600 /HOST1 /KEYS:K.TXT /DUMP:D.TXT', limit=75):
    b = Side(B, PORT_B, b_cmd)
    b.accept()
    assert wait_for(b.sock, b'ATS0=0', 20), 'host never initialised its modem'
    time.sleep(1)
    a = Side(A, PORT_A, a_cmd)
    a.accept()
    try:
        assert wait_for(a.sock, b'ATZ', 20), 'caller never reset its modem'
        a.sock.sendall(b'OK\r\n')
        assert wait_for(a.sock, b'ATDT', 10), 'caller never dialled'
        b.sock.sendall(b'RING\r\n')
        assert wait_for(b.sock, b'ATA', 10), 'host never answered'
        b.sock.sendall(b'CONNECT 9600\r\n')
        time.sleep(0.3)
        a.sock.sendall(b'CONNECT 9600\r\n')
        relay(a, b, limit)
    finally:
        a.stop()
        b.stop()


def log(side):
    p = side + '/MAIL.LOG'
    return rd(p).decode('latin1') if os.path.exists(p) else ''


def parse_packets(data):
    """Reads a Type 2+ packet, checking its structure, and returns its messages."""
    assert len(data) > 60, 'packet too short'
    orig_node, dest_node = struct.unpack('<HH', data[0:4])
    assert struct.unpack('<H', data[18:20])[0] == 2, 'not a Type 2 packet'
    orig_net, dest_net = struct.unpack('<HH', data[20:24])
    cw_swapped = struct.unpack('>H', data[40:42])[0]
    cw = struct.unpack('<H', data[44:46])[0]
    assert cw == cw_swapped and cw & 1, 'capability word does not validate'
    orig_zone, dest_zone = struct.unpack('<HH', data[46:50])
    orig_point, dest_point = struct.unpack('<HH', data[50:54])
    at = 58
    msgs = []
    while struct.unpack('<H', data[at:at + 2])[0] == 2:
        at += 14
        date = data[at:at + 20]
        at += 20
        fields = []
        for _ in range(4):
            e = data.index(b'\0', at)
            fields.append(data[at:e])
            at = e + 1
        msgs.append({'date': date, 'to': fields[0], 'from': fields[1], 'subject': fields[2], 'text': fields[3]})
    assert data[at:at + 2] == b'\0\0', 'no packet terminator'
    return {'orig': (orig_zone, orig_net, orig_node, orig_point), 'dest': (dest_zone, dest_net, dest_node, dest_point),
            'msgs': msgs}


RESULTS = []


def case(fn):
    name = fn.__name__.replace('_', ' ')
    global seen_cases
    seen_cases += 1
    if seen_cases % PARTS != PART:
        return
    if len(sys.argv) > 1 and sys.argv[1] not in name:
        return
    try:
        fn()
        RESULTS.append(True)
        print('PASS', name, flush=True)
    except (AssertionError, OSError, ValueError) as e:
        RESULTS.append(False)
        print('FAIL', name, '-', str(e)[:230], flush=True)
        print('     caller:', log(A)[-300:].replace('\n', ' | '), flush=True)
        print('     answer:', log(B)[-300:].replace('\n', ' | '), flush=True)


# hex names: 254 = 00FE, 261 = 0105, point 9 under the boss
BOSS_BASE = 'OUTBOUND/00FE0105'
POINT_BASE = 'OUTBOUND/00FE0105.PNT/00000009'


def empty_session_succeeds():
    setup()
    phone_call()
    assert 'Session ended: Transfer complete' in log(A), 'caller'
    assert 'Session ended: Transfer complete' in log(B), 'answerer'
    assert '(password protected)' in log(B)


def files_flow_both_ways():
    setup()
    wr(A + '/UP.BIN', bytes(range(256)) * 30)
    wr(A + '/' + BOSS_BASE + '.CLO', 'C:\\UP.BIN\n')
    wr(B + '/DOWN.BIN', b'for the point' * 200)
    wr(B + '/KEEP.BIN', b'keep me')
    wr(B + '/' + POINT_BASE + '.CLO', '^C:\\DOWN.BIN\nC:\\KEEP.BIN\n')
    phone_call()
    assert rd(B + '/INBOUND/UP.BIN') == bytes(range(256)) * 30, 'upload wrong'
    assert rd(A + '/INBOUND/DOWN.BIN') == b'for the point' * 200, 'download wrong'
    assert not os.path.exists(B + '/DOWN.BIN'), '^ file was not deleted after sending'
    assert os.path.exists(B + '/KEEP.BIN'), 'plain file was deleted'
    assert not os.path.exists(B + '/' + POINT_BASE + '.CLO'), 'flow file left behind'
    assert not os.path.exists(A + '/' + BOSS_BASE + '.CLO'), 'flow file left behind'


def zedzap_carries_big_blocks():
    setup(a_lines='ZEDZAP 1\nZONEMATCH 1\nADDRESS 21:100/5.9\n', b_lines='ZEDZAP 1\nZONEMATCH 1\nADDRESS 21:100/5\n')
    data = os.urandom(30000)
    wr(A + '/UP.BIN', data)
    wr(A + '/' + BOSS_BASE + '.CLO', 'C:\\UP.BIN\n')
    phone_call()
    assert rd(B + '/INBOUND/UP.BIN') == data, 'upload wrong'
    assert 'Session ended: Transfer complete' in log(A) and 'Session ended: Transfer complete' in log(B)
    assert '21:100' not in log(B), 'the other zone was offered'


def held_mail_stays_put():
    setup()
    wr(A + '/HOLD.BIN', b'held')
    wr(A + '/' + BOSS_BASE + '.HLO', 'C:\\HOLD.BIN\n')
    phone_call()
    assert not os.path.exists(B + '/INBOUND/HOLD.BIN'), 'held file was sent'
    assert os.path.exists(A + '/' + BOSS_BASE + '.HLO'), 'hold flow file removed'


def netmail_arrives_as_valid_packet():
    setup()
    keys = ['6E00', '%04X' % (0x1E00 | ord('n'))]
    for text in ('2:254/261',):
        keys += ['%04X' % (0x1E00 | ord(c)) for c in text] + ['1C0D']
    keys += ['1C0D']     # keep the default name
    for text in ('Status report', 'Hello boss', 'All is well'):
        keys += ['%04X' % (0x1E00 | ord(c)) for c in text] + ['1C0D']
    keys += ['1C0D', '011B', '%04X' % (0x2D00), '%04X' % (0x1E00 | ord('y'))]
    wr(A + '/K.TXT', ' '.join(keys) + '\n')
    box = subprocess.Popen([DOSBOX, '-silent', '-fastlaunch', '-nomenu', '-exit', '-c', 'mount c ' + A, '-c', 'c:',
                            '-c', 'RETERM /KEYS:K.TXT /DUMP:D.TXT'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    box.wait(30)
    made = A + '/' + BOSS_BASE + '.CUT'
    assert os.path.exists(made), 'the message was not written'
    packet = parse_packets(rd(made))
    assert packet['orig'] == (2, 254, 261, 9) and packet['dest'] == (2, 254, 261, 0), packet
    m = packet['msgs'][0]
    assert m['subject'] == b'Status report' and m['from'] == b'Pat Point' and m['to'] == b'Sysop', m
    assert b'Hello boss\rAll is well\r' in m['text'] and b'\x01INTL 2:254/261 2:254/261' in m['text']
    assert b'\x01FMPT 9\r' in m['text'] and b'\x01MSGID: 2:254/261.9' in m['text'], m['text']
    assert len(m['date']) == 20 and m['date'][19] == 0, 'date field'
    wr(B + '/x', b'')
    os.remove(B + '/x')
    keep = rd(made)
    setup()
    wr(A + '/' + BOSS_BASE + '.CUT', keep)
    phone_call()
    got = glob.glob(B + '/INBOUND/*.PKT')
    assert len(got) == 1, 'no packet delivered: %r' % os.listdir(B + '/INBOUND')
    assert parse_packets(rd(got[0]))['msgs'][0]['subject'] == b'Status report'
    assert not glob.glob(A + '/OUTBOUND/*.CUT') and not glob.glob(A + '/OUTBOUND/*.PKT'), 'sent mail left behind'


def file_request_is_served():
    setup()
    wr(B + '/FILES/ABOUT.TXT', b'about this board')
    wr(B + '/SECRET/PLANS.TXT', b'never send this')
    wr(B + '/OKFILE.TXT', '% what may be requested\nFILES\n@ABOUT FILES\\ABOUT.TXT\n')
    wr(A + '/' + BOSS_BASE + '.REQ', 'ABOUT.TXT\nABOUT\n')
    phone_call()
    assert rd(A + '/INBOUND/ABOUT.TXT') == b'about this board'
    assert not glob.glob(B + '/INBOUND/*.REQ') and not glob.glob(B + '/UNSECURE/*.REQ'), 'request not removed'


def file_request_cannot_escape():
    setup()
    wr(B + '/FILES/ABOUT.TXT', b'about this board')
    wr(B + '/SECRET/PLANS.TXT', b'never send this')
    wr(B + '/RETERM.MLRX', b'')
    wr(B + '/OKFILE.TXT', 'FILES\n')
    wr(A + '/' + BOSS_BASE + '.REQ',
       '..\\SECRET\\PLANS.TXT\nC:\\SECRET\\PLANS.TXT\nPLANS.TXT\nCON\n*.*\n..\\RETERM.MLR\nPASSWORD.TXT\n')
    phone_call()
    assert not os.path.exists(A + '/INBOUND/PLANS.TXT') and os.listdir(A + '/INBOUND') == [], os.listdir(A + '/INBOUND')
    assert log(B).count('refused') == 7, log(B)


def spoofed_address_collects_nothing():
    # the caller claims the point's address but has no password
    setup(boss_password='')
    wr(B + '/SECRET.BIN', b'mail for the real point')
    wr(B + '/' + POINT_BASE + '.CLO', 'C:\\SECRET.BIN\n')
    phone_call()
    assert not os.path.exists(A + '/INBOUND/SECRET.BIN'), 'mail went to an impostor'
    assert os.path.exists(B + '/' + POINT_BASE + '.CLO'), 'flow file consumed'
    assert 'Bad password' in log(B), log(B)


def wrong_password_is_refused():
    setup(boss_password='wrong')
    wr(B + '/SECRET.BIN', b'mail for the real point')
    wr(B + '/' + POINT_BASE + '.CLO', 'C:\\SECRET.BIN\n')
    wr(A + '/UP.BIN', b'x' * 500)
    wr(A + '/' + BOSS_BASE + '.CLO', 'C:\\UP.BIN\n')
    phone_call()
    assert 'Bad password' in log(B), log(B)
    assert not os.path.exists(A + '/INBOUND/SECRET.BIN')
    assert not os.path.exists(B + '/INBOUND/UP.BIN') and not os.path.exists(B + '/UNSECURE/UP.BIN')


def unknown_system_goes_to_unsecure():
    setup(b_password='', boss_password='')
    wr(A + '/UP.BIN', b'unknown caller')
    wr(A + '/' + BOSS_BASE + '.CLO', 'C:\\UP.BIN\n')
    wr(B + '/HOLD.BIN', b'x')
    phone_call()
    assert rd(B + '/UNSECURE/UP.BIN') == b'unknown caller'
    assert not os.path.exists(B + '/INBOUND/UP.BIN')
    assert '(unprotected)' in log(B)


def nodelist_and_call_by_address():
    setup(a_lines='NODELIST NODELIST.*\n')
    wr(A + '/NODELIST.092', ';A comment\nZone,2,Europe,Somewhere,Coord,1-555-0000,9600,CM\nHost,254,London,UK,NC,1-555-0001,9600,CM\n'
       ',100,Other,UK,Someone,1-555-0002,9600,CM\n,261,The_Boss,UK,Bea,5551234,9600,CM,XA\n')
    wr(A + '/NODELIST.085', 'Zone,2,Old,Old,Old,0,300,\nHost,254,Old,Old,Old,0,300,\n,261,Stale,Old,Old,9999999,300,\n')
    wr(A + '/UP.BIN', b'by address')
    wr(A + '/' + BOSS_BASE + '.CLO', 'C:\\UP.BIN\n')
    phone_call(a_cmd='RETERM /OPEN /BAUD:9600 /CALL:2:254/261 /DUMP:D.TXT')
    assert rd(B + '/INBOUND/UP.BIN') == b'by address'


def human_caller_still_gets_the_bbs():
    setup()
    b = Side(B, PORT_B, 'RETERM /OPEN /BAUD:9600 /HOST1 /KEYS:K.TXT /DUMP:D.TXT')
    try:
        b.accept()
        assert wait_for(b.sock, b'ATS0=0', 20)
        time.sleep(1)
        b.sock.sendall(b'RING\r\n')
        assert wait_for(b.sock, b'ATA', 10)
        b.sock.sendall(b'CONNECT 9600\r\n')
        assert wait_for(b.sock, b'**EMSI_REQA77E', 10), 'no EMSI banner'
        b.sock.sendall(b'\x1b')
        assert wait_for(b.sock, b'Name    : ', 15), 'no login prompt'
    finally:
        b.stop()


def iemsi_logs_in_without_prompts():
    setup()
    # create the user with a first call
    b = Side(B, PORT_B, 'RETERM /OPEN /BAUD:9600 /HOST1 /KEYS:K.TXT /DUMP:D.TXT')
    try:
        b.accept()
        assert wait_for(b.sock, b'ATS0=0', 20)
        time.sleep(1)
        b.sock.sendall(b'RING\r\n')
        assert wait_for(b.sock, b'ATA', 10)
        b.sock.sendall(b'CONNECT 9600\r\n')
        assert wait_for(b.sock, b'**EMSI_IRQ8E08', 10), 'no IEMSI request'
        b.sock.sendall(b'\r')
        assert wait_for(b.sock, b'Name    : ', 15)
        b.sock.sendall(b'Ivy Client\r')
        assert wait_for(b.sock, b'correctly', 8)
        b.sock.sendall(b'Y')
        assert wait_for(b.sock, b'Password        : ', 8)
        b.sock.sendall(b'ivysecret\r')
        assert wait_for(b.sock, b'Retype', 8)
        b.sock.sendall(b'ivysecret\r')
        assert wait_for(b.sock, b'Enter command', 12)
        b.sock.sendall(b'GY')
        b.box.wait(20)
    finally:
        b.stop()
    wr(A + '/RETERM.FON', 'TEST BOARD|5551234|1|9600|8N1|ANSI|Ivy Client|ivysecret|\n')
    b = Side(B, PORT_B, 'RETERM /OPEN /BAUD:9600 /HOST1 /KEYS:K.TXT /DUMP:D.TXT')
    wr(A + '/KD.TXT', '2000 1C0D 0000 FFFF\n')
    try:
        b.accept()
        assert wait_for(b.sock, b'ATS0=0', 20)
        time.sleep(1)
        a = Side(A, PORT_A, 'RETERM /OPEN /BAUD:9600 /KEYS:KD.TXT /DUMP:D.TXT')
        try:
            a.accept()
            assert wait_for(a.sock, b'ATZ', 20)
            a.sock.sendall(b'OK\r\n')
            assert wait_for(a.sock, b'ATDT', 10)
            b.sock.sendall(b'RING\r\n')
            assert wait_for(b.sock, b'ATA', 10)
            b.sock.sendall(b'CONNECT 9600\r\n')
            a.sock.sendall(b'CONNECT 9600\r\n')
            relay(a, b, 28)
        finally:
            a.stop()
    finally:
        b.stop()
    # the caller typed nothing on this call, so only IEMSI can have logged it in
    assert rd(B + '/HOST/HOST.LOG').count(b'Login Ivy Client') == 2, rd(B + '/HOST/HOST.LOG')


def events_run_at_their_time():
    setup()
    t = time.localtime(time.time() + 70)
    days = ''.join('1' for _ in range(7))
    wr(B + '/T-EVENT.BBS', '%% test\n%s %02d:%02d RUN echo ran>EVENT.TXT\n%s %02d:%02d ERRORLEVEL 200\n'
       % (days, t.tm_hour, t.tm_min, days, t.tm_hour, t.tm_min))
    b = Side(B, PORT_B, 'RETERM /OPEN /BAUD:9600 /HOST1 /KEYS:K.TXT /DUMP:D.TXT')
    try:
        b.accept()
        b.box.wait(100)
    finally:
        b.stop()
    assert rd(B + '/EVENT.TXT').startswith(b'ran'), 'RUN event'
    assert rd(B + '/EL.TXT').startswith(b'level200'), 'ERRORLEVEL event'


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    for fn in (empty_session_succeeds, files_flow_both_ways, zedzap_carries_big_blocks, held_mail_stays_put, netmail_arrives_as_valid_packet,
               file_request_is_served, file_request_cannot_escape, spoofed_address_collects_nothing,
               wrong_password_is_refused, unknown_system_goes_to_unsecure, nodelist_and_call_by_address,
               human_caller_still_gets_the_bbs, iemsi_logs_in_without_prompts, events_run_at_their_time):
        case(fn)
    print('%d of %d passed' % (sum(RESULTS), len(RESULTS)))


if __name__ == '__main__':
    main()
