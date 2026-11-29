"""Build a function / call-graph / reference index from vmdisasm -a output.

usage: python -I xref.py text.s rodata.bin rodata_base out.json
Calls on Aries are usually `mv_s #$addr,rN` ... `jsr (rN)`, so we track the
last immediate loaded into each register (reset at control-flow joins is not
attempted; this is a heuristic index, not a decompiler).
"""
import re, sys, json, bisect

src, rodata_path, rodata_base, out = sys.argv[1], sys.argv[2], int(sys.argv[3], 16), sys.argv[4]
rod = open(rodata_path, 'rb').read()

def rstr(addr):
    o = addr - rodata_base
    if not (0 <= o < len(rod)):
        return None
    e = rod.find(b'\0', o)
    s = rod[o:e]
    if len(s) >= 3 and all(32 <= c < 127 or c in (9, 10) for c in s):
        return s.decode().replace('\n', '\\n')
    return None

lines = []
for ln in open(src, encoding='latin1'):
    m = re.match(r'([0-9a-f]{8})?\t(.*)', ln.rstrip('\n'))
    if not m:
        continue
    lines.append((int(m.group(1), 16) if m.group(1) else None, m.group(2)))

regimm = {}
calls = []      # (site, target)
refs = []       # (site, imm)
lastaddr = 0
for addr, ins in lines:
    if addr is not None:
        lastaddr = addr
    for imm, reg in re.findall(r'mv_s #\$([0-9a-f]{8}),(r\d+)', ins):
        regimm[reg] = int(imm, 16)
    for imm in re.findall(r'#\$([0-9a-f]{8})', ins):
        v = int(imm, 16)
        if 0x80000000 <= v < 0x80900000 or 0x20000000 <= v < 0x20400000:
            refs.append((lastaddr, v))
    m = re.match(r'jsr \((r\d+)\)', ins)
    if m and m.group(1) in regimm:
        calls.append((lastaddr, regimm[m.group(1)]))
    m = re.match(r'jsr #\$([0-9a-f]{8})', ins)
    if m:
        calls.append((lastaddr, int(m.group(1), 16)))

funcs = sorted({t for _, t in calls if 0x805a0000 <= t < 0x80610000})
def owner(a):
    i = bisect.bisect_right(funcs, a) - 1
    return funcs[i] if i >= 0 else None

idx = {}
for f in funcs:
    idx[f] = {'callees': set(), 'callers': set(), 'strings': [], 'data': set()}
for site, t in calls:
    o = owner(site)
    if o is not None:
        idx[o]['callees'].add(t)
        if t in idx:
            idx[t]['callers'].add(o)
for site, v in refs:
    o = owner(site)
    if o is None:
        continue
    s = rstr(v)
    if s:
        idx[o]['strings'].append(s)
    elif not (0x805a0000 <= v < 0x80610000):
        idx[o]['data'].add(v)

res = {f'{f:08x}': {'callees': [f'{x:08x}' for x in sorted(v['callees'])],
                     'callers': [f'{x:08x}' for x in sorted(v['callers'])],
                     'strings': v['strings'],
                     'data': [f'{x:08x}' for x in sorted(v['data'])]} for f, v in idx.items()}
json.dump(res, open(out, 'w'), indent=1)
print(len(funcs), 'functions,', len(calls), 'calls')
