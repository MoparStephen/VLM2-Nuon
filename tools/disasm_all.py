"""Disassemble a whole address range with vmdisasm, resyncing past undecodable words.

vmdisasm stops at the first word it cannot decode (data embedded in .text).
This drives it with addr:size ranges, and on failure emits a `.dc.w` line and
resumes 2 bytes later.

usage: python -I disasm_all.py file.cof start_hex end_hex out.s
"""
import os, subprocess, sys, re

# vmdisasm from the NUON SDK: %VMLABS%\bin\vmdisasm.exe
VMD = os.path.join(os.environ.get('VMLABS', r'C:\vmlabs'), 'bin', 'vmdisasm.exe')
cof, start, end, out = sys.argv[1], int(sys.argv[2], 16), int(sys.argv[3], 16), sys.argv[4]
raw = open(cof, 'rb').read()

# map address -> file offset via section table (VM Labs COFF, 44-byte headers)
import struct
ns, oh = struct.unpack('>H', raw[2:4])[0], struct.unpack('>H', raw[16:18])[0]
secs = []
o = 20 + oh
for i in range(ns):
    pa, va, sz, ptr = struct.unpack('>IIII', raw[o + 8:o + 24]); o += 44
    if ptr:
        secs.append((va, sz, ptr))
def word(a):
    for va, sz, ptr in secs:
        if va <= a < va + sz:
            return raw[ptr + a - va:ptr + a - va + 2].hex()
    return '????'

pos = start
CH = 0x4000
with open(out, 'w') as fo:
    while pos < end:
        n = min(CH, end - pos)
        r = subprocess.run([VMD, '-a', cof, f'0x{pos:08x}:0x{n:x}'], capture_output=True, text=True, errors='replace')
        txt = r.stdout
        m = re.search(r'unable to decode instruction at 0x([0-9a-f]+)', r.stdout + r.stderr)
        if m:
            bad = int(m.group(1), 16)
            # keep only complete lines for addresses below the bad one
            keep = []
            for ln in txt.splitlines():
                a = re.match(r'([0-9a-f]{8})\t', ln)
                if a and int(a.group(1), 16) >= bad:
                    break
                if a or ln.startswith('\t'):
                    keep.append(ln)
            fo.write('\n'.join(keep) + '\n')
            fo.write(f'{bad:08x}\t.dc.w $' + word(bad) + '\t; undecodable\n')
            pos = bad + 2
        else:
            fo.write(txt)
            pos += n
print('done', out)
