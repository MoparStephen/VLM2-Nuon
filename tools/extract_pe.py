"""Extract the PE (and VLM-2's built-in effect bank) from your own DVD-N501 BIOS dump.

usage: python -I tools/extract_pe.py dvd-n501_xaa_ver1.2.nic11 [outdir]   (outdir: extract)

Writes, into outdir:
  c60000.cof        the packed PE COFF carved from flash offset 0x60000
  pe_unpacked.cof   the same with every section inflated (as tools/repack.py), which
                    shim/Makefile merges into vlm2run.cof and vmdisasm can read
  vlm_builtin.blob  the built-in effect bank + renderer (PE address 0x80637a1c,
                    0x2bb70 bytes), read by tools/vlmdump.py and the overlay builds

Only the Samsung DVD-N501 BIOS v1.2 (PE v1.3.45) is accepted: every address in this
project is for that version.
"""
import hashlib
import os
import struct
import sys
import zlib

PE_OFFSET = 0x60000
PE_MD5 = '480df60409eafdae1fb8c5140703c619'      # pe_unpacked.cof of PE v1.3.45
BLOB_ADDR, BLOB_SIZE = 0x80637a1c, 0x2bb70

src = sys.argv[1]
out = sys.argv[2] if len(sys.argv) > 2 else 'extract'
f = open(src, 'rb').read()
d = f[PE_OFFSET:]
mg, ns, ts, total, nsym, oh, fl = struct.unpack('>HHIIIHH', d[:20])
if len(f) != 0x200000 or mg != 0x0120:
    sys.exit(src + ': not a 2 MB DVD-N501 flash dump with the PE at 0x60000')
carved = d[:total]

# inflate (as repack.py)
opt = d[20:20 + oh]
o = 20 + oh
secs = []
for i in range(ns):
    h = d[o:o + 44]; o += 44
    name = h[:8]
    pa, va, sz, ptr, rel, ln, nr, nl, flags = struct.unpack('>9I', h[8:])
    data = None
    if ptr:
        if sz:
            try:
                data = zlib.decompressobj(-15).decompress(d[ptr:ptr + sz])
            except zlib.error:
                data = d[ptr:ptr + sz]
        else:
            data = b''
    secs.append((name, pa, va, sz, data, flags))
hdr = 20 + oh + 44 * ns
total = hdr + sum(len(s[4]) for s in secs if s[4] is not None)
pos, hdrs, body = hdr, b'', b''
for name, pa, va, sz, data, flags in secs:
    if data is not None:
        hdrs += name + struct.pack('>9I', pa, va, len(data), pos, total, total, 0, 0, flags)
        body += data; pos += len(data)
    else:
        hdrs += name + struct.pack('>9I', pa, va, sz, 0, total, total, 0, 0, flags)
img = struct.pack('>HHIIIHH', mg, ns, ts, total, 0, oh, fl) + opt + hdrs + body
if hashlib.md5(img).hexdigest() != PE_MD5:
    sys.exit(src + ': not the DVD-N501 BIOS v1.2 (PE v1.3.45); MD5 ' + hashlib.md5(img).hexdigest())

blob = None
for name, pa, va, sz, data, flags in secs:
    if data and pa <= BLOB_ADDR and BLOB_ADDR + BLOB_SIZE <= pa + len(data):
        blob = data[BLOB_ADDR - pa:BLOB_ADDR - pa + BLOB_SIZE]
assert blob, 'effect bank not found'

os.makedirs(out, exist_ok=True)
for fn, b in (('c60000.cof', carved), ('pe_unpacked.cof', img), ('vlm_builtin.blob', blob)):
    open(os.path.join(out, fn), 'wb').write(b)
    print('wrote %s (%d bytes)' % (os.path.join(out, fn), len(b)))
