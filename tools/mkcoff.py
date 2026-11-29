"""Wrap raw Aries code bytes into a minimal VM Labs COFF so vmdisasm can read it.

usage: python -I mkcoff.py in.bin load_addr_hex out.cof [offset_hex size_hex]
Disassemble with:  vmdisasm -a out.cof text
"""
import sys, struct

src, addr, dst = sys.argv[1], int(sys.argv[2], 16), sys.argv[3]
d = open(src, 'rb').read()
if len(sys.argv) > 5:
    o, n = int(sys.argv[4], 16), int(sys.argv[5], 16)
    d = d[o:o + n]
oh = 8
hdr = 20 + oh + 44
total = hdr + len(d)
out = struct.pack('>HHIIIHH', 0x0120, 1, 0, total, 0, oh, 0x4006)
out += struct.pack('>II', addr, 0)
out += b'text\0\0\0\0' + struct.pack('>IIIIIIIII', addr, addr, len(d), hdr, total, total, 0, 0, 0x00000020)
open(dst, 'wb').write(out + d)
print('wrote', dst, hex(len(d)), 'bytes @', hex(addr))
