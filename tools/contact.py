"""Tile NUON YCrCb frame dumps (render area cw x ch at top-left) into one PNG.
usage: python -I contact.py out.png cols cw ch file1.raw file2.raw ...
"""
import sys, struct, zlib
out, cols, cw, ch = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
files = sys.argv[5:]; W = 360; gap = 2
rows_n = (len(files) + cols - 1) // cols
OW, OH = cols * (cw + gap), rows_n * (ch + gap)
img = bytearray(b'\x40' * (OW * OH * 3))
def clamp(v): return 0 if v < 0 else 255 if v > 255 else int(v)
for n, f in enumerate(files):
    d = open(f, 'rb').read(); ox = (n % cols) * (cw + gap); oy = (n // cols) * (ch + gap)
    for y in range(ch):
        for x in range(cw):
            o = (y * W + x) * 4; Y, Cr, Cb = d[o], d[o + 1], d[o + 2]; yy = 1.164 * (Y - 16)
            p = ((oy + y) * OW + ox + x) * 3
            img[p:p + 3] = bytes((clamp(yy + 1.596 * (Cr - 128)), clamp(yy - 0.813 * (Cr - 128) - 0.391 * (Cb - 128)), clamp(yy + 2.018 * (Cb - 128))))
raw = b''.join(b'\0' + bytes(img[y * OW * 3:(y + 1) * OW * 3]) for y in range(OH))
def chunk(t, b): return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
open(out, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', OW, OH, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
print(out, OW, OH)
