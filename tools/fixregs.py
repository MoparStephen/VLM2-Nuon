"""Replace vmdisasm's '??register' with the real absolute address in renderer disassemblies.

vmdisasm prints absolute DTRAM/DTROM loads and stores (the MEM32 'label' forms) as
'??register'. This decodes them from the overlay image bytes, using the field layout
from Nuance's DecodeMEM.cpp (DecodeInstruction_MEM32), and rewrites the line.

usage: python -I fixregs.py extract/vlm_builtin.blob extract/dis/r_ovN.s N > out.s
       (N = overlay index; r_kernel.s is overlay 0)
"""
import re
import struct
import sys

BASE = {0: 0x20000000, 1: 0x20100000, 2: 0x20500000}


def mem32(w, imm):
    b0, b1, b2, b3 = (w >> 24) & 0xff, (w >> 16) & 0xff, (w >> 8) & 0xff, w & 0xff
    f3e = ((b0 & 3) << 3) | ((b1 & 0xe0) >> 5)
    f1f = b1 & 0x1f
    f1e0 = ((b2 & 1) << 3) | ((b3 & 0xe0) >> 5)
    f3f = b3 & 0x3f
    nib = b2 & 0x0f
    a = (f3f << 5) | f3e
    reg = b3 >> 6
    if nib in (0, 1, 2):
        return BASE.get(reg, 0) + (a << nib)
    if nib in (3, 0xB):
        return BASE.get(reg, 0) + (a << (3 if (f1f & 3) == 0 else 4))
    if 7 <= nib <= 0xA:
        return BASE.get(reg, 0) + (a << 2)
    if nib in (0xE, 0xF):
        if imm is None or imm == 0:
            return BASE[2] + (((f1e0 << 5) | f3e) << 4)
        to = (((imm & 4) << 9) | (f1e0 << 7) | (f3e << 2) | (imm & 3)) << 2
        return BASE.get((imm & 0x18) >> 3, 0) + to
    return None


def decode_at(img, off):
    imm = None
    for k in range(0, 12, 2):
        if off + k + 4 > len(img):
            break
        w = struct.unpack('>I', img[off + k:off + k + 4])[0]
        if (w >> 27) == 0x11:            # 0x88..0x8f: immediate extension
            imm = w & 0x07ffffff
            continue
        if (w >> 26) == 0x25:            # 0x94..0x97: MEM32
            return mem32(w, imm)
    return None


def main():
    blob = open(sys.argv[1], 'rb').read()
    lt, n = struct.unpack('>I', blob[0x10:0x14])[0], int(sys.argv[3])
    code, _, size = struct.unpack('>III', blob[lt + n * 32:lt + n * 32 + 12])
    img = blob[code:code + size]
    for line in open(sys.argv[2], encoding='latin-1'):
        m = re.match(r'([0-9a-f]{8})\t', line)
        if m and '??register' in line:
            a = decode_at(img, int(m.group(1), 16) - 0x20300000)
            if a is not None:
                line = line.replace('??register', '$%08x' % a, 1)
        sys.stdout.write(line)


if __name__ == '__main__':
    main()
