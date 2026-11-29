"""Annotate vmdisasm output: BIOS vector names, rodata strings, function-start markers.

usage: python -I annotate.py in.s biosvec.txt rodata.bin rodata_base xref.json out.s
"""
import re, sys, json

src, vec, rodp, rbase, xrefp, out = sys.argv[1:7]
rbase = int(rbase, 16)
rod = open(rodp, 'rb').read()
names = {}
for ln in open(vec):
    p = ln.split()
    if len(p) == 3:
        names.setdefault(int(p[0], 16), p[2].lstrip('_'))
xref = json.load(open(xrefp))
funcs = {int(k, 16) for k in xref}

def rstr(a):
    o = a - rbase
    if not 0 <= o < len(rod):
        return None
    e = rod.find(b'\0', o)
    s = rod[o:e]
    if len(s) >= 2 and all(32 <= c < 127 or c in (9, 10) for c in s):
        return '"' + s.decode().replace('\n', '\\n') + '"'

with open(out, 'w') as fo:
    for ln in open(src, encoding='latin1'):
        ln = ln.rstrip('\n')
        m = re.match(r'([0-9a-f]{8})\t', ln)
        if m and int(m.group(1), 16) in funcs:
            a = m.group(1)
            fo.write(f'\n;------ sub_{a}  callers: {",".join(xref[a]["callers"][:6])}\n')
        notes = []
        for imm in re.findall(r'#\$([0-9a-f]{8})', ln):
            v = int(imm, 16)
            if v in names:
                notes.append(names[v])
            s = rstr(v)
            if s:
                notes.append(s)
        fo.write(ln + ('\t; ' + ' '.join(notes) if notes else '') + '\n')
