#!/bin/bash
# Build the alpha renderer overlay (starfield / wave surface / ring) for a NUON.VLM bank.
#   overlays/alpha.bin   code image: shared 0x4dc-byte kernel + alpha.s (<= 0x1000)
#   overlays/alpha.dat   data block for 0x201005c0: 512 x 16-bit round(16384 / z),
#                        a 257-byte sine table (0x80 centre, padded to 0x104), then the
#                        256-entry CRY colour table (c<<4 | r -> Y Cr Cb A, BT.601)
#   overlays/sharpfb.*   the sharp feedback overlays (build_sharp.py): sharpfb.bin
#                        (overlay 12) and sharpsub.bin (13, subtractive fade)
set -e
cd "$(dirname "$0")"
# llama (the NUON SDK assembler) from $VMLABS/bin. Run tools/extract_pe.py first: this reads extract/vlm_builtin.blob.
export PATH="$(cygpath -u "${VMLABS:-C:/vmlabs}")/bin:$PATH"
llama -fbinary -o alpha.code alpha.s
python - <<'EOF'
import math
import struct
blob = open('../extract/vlm_builtin.blob', 'rb').read()
lt = struct.unpack('>I', blob[0x10:0x14])[0]
off = struct.unpack('>I', blob[lt:lt + 4])[0]          # overlay 0 = kernel image
kernel = blob[off:off + 0x4dc]
code = open('alpha.code', 'rb').read()
img = kernel + code
img += b'\0' * (-len(img) % 4)
assert len(img) <= 0x1000, hex(len(img))
open('alpha.bin', 'wb').write(img)
recip = [0] + [min(0x7fff, round(16384 / z)) for z in range(1, 512)]
wave = [0x80 + round(127 * math.sin(2 * math.pi * i / 256)) for i in range(257)]
dat = struct.pack('>512H', *recip) + bytes(wave)
dat += b'\0' * (-len(dat) % 4)
assert len(dat) == 0x504
import cry_rgb                                          # (python without -I: finds ./cry_rgb.py)
for i in range(256):
    c, r = i >> 4, i & 15
    R, G, B = (cry_rgb.RED[c][r] / 255, cry_rgb.GREEN[c][r] / 255, cry_rgb.BLUE[c][r] / 255)
    y = 16 + 65.481 * R + 128.553 * G + 24.966 * B
    cb = 128 - 37.797 * R - 74.203 * G + 112.0 * B
    cr = 128 + 112.0 * R - 93.786 * G - 18.214 * B
    dat += bytes([round(y), round(cr), round(cb), 0xff])
assert len(dat) == 0x904
open('alpha.dat', 'wb').write(dat)
print('alpha.bin %#x bytes (code %#x), alpha.dat %#x bytes' % (len(img), len(code), len(dat)))
EOF
python -I build_sharp.py
