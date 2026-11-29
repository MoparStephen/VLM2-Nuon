"""Build the sharp feedback overlay: a copy of overlay 5 (feedback) with point sampling.

Overlay 5's pixel loop (0x20300a8a-0x20300b1e) reads each output pixel's four source
neighbours, stepping between them with `addr #+-$10000` on ru/rv (and rx/ry for the second
pipeline), and blends them by the coordinates' fractions (bilinear). Done every frame, that
blend is a low-pass filter: VLM-2's smoke. Here the ten neighbour steps become +0, so all
four reads hit the same pixel, every difference is zero and the output is the nearest
(floor) source pixel, as the Jaguar's blitter copied it. Decay and fade are unchanged.

The steps are 16-bit `addr #n,reg` with a 5-bit signed n in bits 5-9 (+1: 0x7434 for ru,
-1: 0x77f4); clearing those bits gives +0 and keeps every length.

A second image, sharpsub.bin, also replaces the multiplying fade with a Jaguar-like
subtraction (see SUB below).

usage: python -I overlays/build_sharp.py
       (writes overlays/sharpfb.bin, sharpsub.bin and sharpfb.dat, used by both)
"""
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
blob = open(os.path.join(HERE, '..', 'extract', 'vlm_builtin.blob'), 'rb').read()
lt = struct.unpack('>I', blob[0x10:0x14])[0]
coff, cdest, csize, _, doff, ddest, dsize, _ = struct.unpack('>8I', blob[lt + 32 * 5:lt + 32 * 6])
assert cdest == 0x20300000 and ddest == 0x20100e30, (hex(cdest), hex(ddest))
code = bytearray(blob[coff:coff + csize + 4])   # the kernel copies (size >> 2) + 1 longs
data = blob[doff:doff + dsize + 4]

# (address, original word): the neighbour steps of both pipelines
STEPS = [
    (0x20300a8e, 0x7434),   # addr #$10000,ru
    (0x20300a96, 0xf43c),   # addr #$10000,rv
    (0x20300a9c, 0x77f4),   # addr #-$10000,ru
    (0x20300aa4, 0x77fc),   # addr #-$10000,rv
    (0x20300adc, 0x742e),   # addr #$10000,ry
    (0x20300ae8, 0x77ec),   # addr #-$10000,ry
    (0x20300af4, 0x7424),   # addr #$10000,rx
    (0x20300afc, 0x742c),   # addr #$10000,ry
    (0x20300b04, 0x77e4),   # addr #-$10000,rx
    (0x20300b1e, 0x77ec),   # addr #-$10000,ry
]
for addr, orig in STEPS:
    o = addr - 0x20300000
    w = struct.unpack('>H', code[o:o + 2])[0]
    assert w == orig, '%#x: %#06x, expected %#06x' % (addr, w, orig)
    code[o:o + 2] = struct.pack('>H', w & ~0x03e0)

# Half-pixel bias. Floor sampling needs the source coordinates at pixel centres: at zoom 1
# they sit on whole pixels give or take an LSB of rounding, so floor would flip to the
# neighbour wherever the error is negative (content floods outward), and on average it
# drifts the picture half a pixel per frame. The band setup computes the start
# coordinate (r25, r26; 16.16) and calls the raster routine with `jsr $20300822` at
# 0x20300810; that call goes to a stub in the image's spare tail instead:
#     jsr  $20300f14, nop          (was jsr $20300822, nop: same length)
#   $20300f14:
#     add  #$8000, r25
#     add  #$8000, r26
#     jmp  $20300822, nop          (its rts returns to the original caller)
# (bytes from llama -fbinary)
JSR_OLD, JSR_NEW = bytes.fromhex('9231bd20'), bytes.fromhex('922abd3c')
STUB_AT, STUB = 0xf14, bytes.fromhex('9a19b0759a1ab0759231bb20')
assert code[0x810:0x814] == JSR_OLD, code[0x810:0x814].hex()
code[0x810:0x814] = JSR_NEW
assert len(code) == STUB_AT
code += STUB
code += bytes(-len(code) % 4)
assert len(code) <= 0x1000

open(os.path.join(HERE, 'sharpfb.bin'), 'wb').write(bytes(code))
open(os.path.join(HERE, 'sharpfb.dat'), 'wb').write(bytes(data))

# Subtractive fade (sharpsub.bin). Overlay 5 ends each pixel with
#   sub_sv v6,v4 ... mul_p r23,v4,>>#14,v4 ... add_p v6,v4,v4    (fade + (c - fade) * decay)
# with v6 the fade colour and r23 the decay [0x2010009c]. The Jaguar subtracts a fixed
# intensity instead, so a dot ends after a few frames with no dim tail. Here
#   r24 = |Y - k|  (k = the decay field's high half, in Y * 64 units)
#   v4  = v4 * r24 >> 14      (Y' = Y (Y - k) / 256; Cr, Cb scaled alike)
# Bright pixels fade slowly at first and dim ones drop out at once (Y 235 with k 20:
# 197, 136, 62, 10, gone), and the colour goes with the brightness, so nothing coloured
# is left at Y = 0. The abs matters: a negative Y saturates to 0xff (white) on the store
# (Nuance's SaturateColorComponentsOrg: "was X,FF,0,0 before"), whereas below k the
# scale |Y - k| keeps Y' under k*k/1024 (k 20: 0.4), which stores as 0.
# With point sampling every bilinear term is zero, so the adds they used are free ALU
# slots, and an `addr #0` (one of the zeroed steps) gives way to the 32-bit sub. Same
# lengths throughout; v6 (r24-r26) is free in the loop once the fade colour is unused,
# and restored after it.
SUB = [
    (0xafc, '740c0f11', '9af0b118'),    # addr #0,ry; sub_sv v6,v4 -> sub r23,r16,r24
    (0xb0a, '0d90', '0f03'),            # add_sv v3,v4       -> abs r24
    (0xb0c, '9ef0a8f0', '9f10a8f0'),    # mul_p r23,v4,>>#14,v4 -> mul_p r24,v4,>>#14,v4
    (0xb16, '9b10b0f0', '9b18b1f8'),    # add_p v6,v4,v4     -> sub_p v6,v6,v6 (dead)
]
sub = bytearray(code)
for o, old_, new_ in SUB:
    old_, new_ = bytes.fromhex(old_), bytes.fromhex(new_)
    assert sub[o:o + len(old_)] == old_, '%#x: %s' % (o, sub[o:o + len(old_)].hex())
    sub[o:o + len(old_)] = new_
open(os.path.join(HERE, 'sharpsub.bin'), 'wb').write(bytes(sub))
print('sharpfb.bin / sharpsub.bin %#x bytes (%d steps zeroed), sharpfb.dat %#x bytes -> %#x'
      % (len(code), len(STEPS), len(data), ddest))

