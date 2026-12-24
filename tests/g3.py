"""Group 3 fax lines, for making and checking faxes. The code tables were compared
with the TIFF decoder of Windows; src/fax.c holds the same ones."""
import struct

W="""00110101 000111 0111 1000 1011 1100 1110 1111 10011 10100 00111 01000 001000 000011 110100 110101 101010 101011 0100111 0001100 0001000 0010111 0000011 0000100 0101000 0101011 0010011 0100100 0011000 00000010 00000011 00011010 00011011 00010010 00010011 00010100 00010101 00010110 00010111 00101000 00101001 00101010 00101011 00101100 00101101 00000100 00000101 00001010 00001011 01010010 01010011 01010100 01010101 00100100 00100101 01011000 01011001 01011010 01011011 01001010 01001011 00110010 00110011 00110100
11011 10010 010111 0110111 00110110 00110111 01100100 01100101 01101000 01100111 011001100 011001101 011010010 011010011 011010100 011010101 011010110 011010111 011011000 011011001 011011010 011011011 010011000 010011001 010011010 011000 010011011""".split()
B="""0000110111 010 11 10 011 0011 0010 00011 000101 000100 0000100 0000101 0000111 00000100 00000111 000011000 0000010111 0000011000 0000001000 00001100111 00001101000 00001101100 00000110111 00000101000 00000010111 00000011000 000011001010 000011001011 000011001100 000011001101 000001101000 000001101001 000001101010 000001101011 000011010010 000011010011 000011010100 000011010101 000011010110 000011010111 000001101100 000001101101 000011011010 000011011011 000001010100 000001010101 000001010110 000001010111 000001100100 000001100101 000001010010 000001010011 000000100100 000000110111 000000111000 000000100111 000000101000 000001011000 000001011001 000000101011 000000101100 000001011010 000001100110 000001100111
0000001111 000011001000 000011001001 000001011011 000000110011 000000110100 000000110101 0000001101100 0000001101101 0000001001010 0000001001011 0000001001100 0000001001101 0000001110010 0000001110011 0000001110100 0000001110101 0000001110110 0000001110111 0000001010010 0000001010011 0000001010100 0000001010101 0000001011010 0000001011011 0000001100100 0000001100101""".split()
for t in (W,B):
    assert len(t)==91 and len(set(t))==91
    for a in t:
        for b in t: assert a==b or not b.startswith(a),(a,b)
def run(t,n):
    s=''
    if n>=64: s+=t[63+n//64]; n%=64
    return s+t[n]
def enc(rows,w):
    bits=''
    for r in rows:
        bits+='000000000001'
        c=0;i=0
        while i<w:
            j=i
            while j<w and r[j]==c: j+=1
            bits+=run(B if c else W,j-i); c^=1;i=j
    bits+='000000000001'*6
    bits+='0'*(-len(bits)%8)
    return bytes(int(bits[i:i+8][::-1],2) for i in range(0,len(bits),8))
def dec(data, w=1728, msb=False):
    """The rows of a page, as lists of run lengths starting with white."""
    bits = ''.join(format(b, '08b') if msb else format(b, '08b')[::-1] for b in data)
    look = [{c: (i if i < 64 else (i - 63) * 64) for i, c in enumerate(t)} for t in (W, B)]
    rows, at = [], 0
    while True:
        e = bits.find('000000000001', at)
        if e < 0:
            return rows
        at, runs, x, col = e + 12, [], 0, 0
        while x < w:
            n = 0
            while True:
                for k in range(2, 14):
                    v = look[col].get(bits[at:at + k])
                    if v is not None:
                        break
                else:
                    if not runs:
                        return rows         # six line ends in a row
                    raise ValueError('bad code in row %d' % len(rows))
                at += k
                n += v
                if v < 64:
                    break
            runs.append(n)
            x += n
            col ^= 1
        assert x == w, (len(rows), x)
        rows.append(runs)


def tiff(data):
    """Strips of a TIFF file: [(tags, rows)]"""
    at, out = struct.unpack_from('<I', data, 4)[0], []
    while at:
        n = struct.unpack_from('<H', data, at)[0]
        tags = {}
        for i in range(n):
            k, t, _, v = struct.unpack_from('<HHII', data, at + 2 + i * 12)
            tags[k] = v & 0xFFFF if t == 3 else v
        out.append((tags, dec(data[tags[273]:tags[273] + tags[279]], tags[256], tags[266] == 1)))
        at = struct.unpack_from('<I', data, at + 2 + n * 12)[0]
    return out
