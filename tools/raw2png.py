"""Convert a NUON 32bpp YCrCb framebuffer dump (Y,Cr,Cb,A bytes) to PNG.
usage: python -I raw2png.py frame.raw [width] [height] [out.png] [cropW cropH scale]
"""
import sys, struct, zlib
src = sys.argv[1]
w = int(sys.argv[2]) if len(sys.argv) > 2 else 360
h = int(sys.argv[3]) if len(sys.argv) > 3 else 240
out = sys.argv[4] if len(sys.argv) > 4 else src.rsplit('.', 1)[0] + '.png'
d = open(src, 'rb').read()
cw = int(sys.argv[5]) if len(sys.argv) > 5 else w
ch = int(sys.argv[6]) if len(sys.argv) > 6 else h
sc = int(sys.argv[7]) if len(sys.argv) > 7 else 1
def clamp(v): return 0 if v < 0 else 255 if v > 255 else int(v)
rows = bytearray()
for yy0 in range(ch * sc):
    y = yy0 // sc
    rows.append(0)
    for xx0 in range(cw * sc):
        x = xx0 // sc
        o = (y * w + x) * 4
        Y, Cr, Cb = d[o], d[o + 1], d[o + 2]
        yy = 1.164 * (Y - 16)
        rows += bytes((clamp(yy + 1.596 * (Cr - 128)),
                       clamp(yy - 0.813 * (Cr - 128) - 0.391 * (Cb - 128)),
                       clamp(yy + 2.018 * (Cb - 128))))
def chunk(t, b): return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', cw * sc, ch * sc, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(bytes(rows), 9)) + chunk(b'IEND', b'')
open(out, 'wb').write(png)
print(out)
