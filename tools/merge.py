"""Merge a linked NUON app COFF with the unpacked PE image into one loadable COFF.

usage: python -I merge.py app.cof pe_unpacked.cof out.cof

- Keeps the app's entry point and all of its sections.
- Adds every PE section that has file data and whose physical address lies in
  the PE region (>= 0x80500000).  Skips `pejmp` (0x80008000, the PE API jump
  table: Nuance owns that area) and all no-data (bss) sections; the app zeroes
  the PE bss it needs at runtime.
- Refuses to write if any app section overlaps a PE section.
- Drops symbols / relocations / line numbers (Nuance ignores them).
"""
import struct, sys

def read_coff(path):
    d = open(path, 'rb').read()
    mg, ns, ts, sp, nsym, oh, fl = struct.unpack('>HHIIIHH', d[:20])
    assert mg == 0x0120, path + ': not a VM Labs COFF'
    opt = d[20:20 + oh]
    secs, o = [], 20 + oh
    for _ in range(ns):
        h = d[o:o + 44]; o += 44
        name = h[:8]
        pa, va, sz, ptr, rel, ln, nr, nl, f = struct.unpack('>9I', h[8:])
        data = d[ptr:ptr + sz] if ptr and sz else None
        secs.append(dict(name=name, pa=pa, va=va, sz=sz, data=data, flags=f))
    return dict(flags=fl, ts=ts, opt=opt, secs=secs)

app_path, pe_path, out_path = sys.argv[1:4]
app, pe = read_coff(app_path), read_coff(pe_path)

pe_secs = [s for s in pe['secs']
           if s['data'] is not None and s['pa'] >= 0x80500000 and s['name'].rstrip(b'\0') != b'pejmp']

def span(s):
    return s['pa'], s['pa'] + s['sz']
for a in app['secs']:
    if a['sz'] == 0:
        continue
    a0, a1 = span(a)
    for p in pe['secs']:
        if p['sz'] == 0 or p['pa'] < 0x80500000:
            continue
        p0, p1 = span(p)
        if a0 < p1 and p0 < a1:
            sys.exit(f"overlap: app {a['name']!r} {a0:08x}-{a1:08x} vs PE {p['name']!r} {p0:08x}-{p1:08x}")

secs = app['secs'] + pe_secs
oh = len(app['opt'])
hdr = 20 + oh + 44 * len(secs)
pos, body, hdrs = hdr, b'', b''
total = hdr + sum(len(s['data']) for s in secs if s['data'] is not None)
for s in secs:
    if s['data'] is not None:
        hdrs += s['name'] + struct.pack('>9I', s['pa'], s['va'], len(s['data']), pos, total, total, 0, 0, s['flags'])
        body += s['data']; pos += len(s['data'])
    else:
        hdrs += s['name'] + struct.pack('>9I', s['pa'], s['va'], s['sz'], 0, total, total, 0, 0, s['flags'])
out = struct.pack('>HHIIIHH', 0x0120, len(secs), app['ts'], total, 0, oh, app['flags']) + app['opt'] + hdrs + body
open(out_path, 'wb').write(out)
print(f'wrote {out_path}: {len(app["secs"])} app + {len(pe_secs)} PE sections, {len(out)} bytes')
