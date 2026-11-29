"""Dump a VLM-2 effect bank: effects, descriptor records, parameter programs.

usage: python -I vlmdump.py [bank] > effects.txt
  bank: extract/vlm_builtin.blob (default) or a NUON.VLM (32-byte 'VLMD' header).

Bank layout (offsets from the bank start):
  +0x04 effect count, +0x10 load table (overlay code/data pairs), +0x14 effect table:
  per effect {descriptor, parameter program, flags, 0}.

Descriptor: 64-byte records; the last long of each is its tag TTTT.VVOO
  TTTT bits 4-6 (= tag bits 20-22): audio-buffer blocks the renderer loads
       (1 = scaled spectrum +0x000, 2 = raw +0x200..+0x5ff, 4 = knobs +0x600)
  OO   renderer overlay (load-table pair) that runs the record
  0x800000ff ends the list.

Parameter program (run by the PE controller 805d94b8 every frame, before the
descriptor is sent to the renderer): 16-byte ops {w0, w1, w2, dest}, ended by
0xffffffff.  w0 = n<<16 | a<<8 | opcode.  Ops 10 read the analog stick
(PE params 1/2, set by 805d9f3a from the controller; deadzone +-19).  dest = mode<<16 | long index into the
effect's own descriptor; mode 0 = whole long, 1 = low 16 bits, 3 = high 16 bits.
Audio buffer (0x8062fe40): +0x000 AGC-scaled spectrum (128), +0x200 raw copy,
+0x400 slew-limited copy of +0x000, +0x600 band levels[7], +0x620 band
envelopes[7], +0x640 overall level envelope, +0x644/+0x648 beat channels A/B.
"""
import struct
import sys

OPS = {
    0:  'set   {d} = {w1} + avg(scaled[{a}..+{n}])>>7 * {w2} >>16',
    1:  'add   {d} += {w1} + avg(slew[{a}..+{n}])>>7 * {w2} >>16',
    2:  'cfg   analysis: slew {w1}, band preset {w2}, beat cfg {d0}',
    3:  'set   {d} = {w1} + avg(slew[{a}..+{n}])>>7 * {w2} >>16',
    4:  'set   {d} = {w1} + peak(slew[{a}..+{n}]) * {w2}',
    5:  'add   {d} += {w1}            (long)',
    6:  'add   {d} += {w1} + env[{a}] * {w2} >>14',
    7:  'set   {d} = {w1} + env[{a}] * {w2} >>14',
    8:  'set   {d} = {w1} + level[{a}] * {w2} >>14',
    9:  'step  {d} += {w1s}           (16-bit phase accumulator)',
    10: 'stick {d} {padop} stick{axis}{mods} * {w1}{padtail}',
    11: 'trig  if env[{a}]&0x30000: {d} = {w1} + (env[{a}]&0xffff) * {w2} >>14',
    12: 'trig  {d} = env[{a}]&0x30000 ? {w1} + (env[{a}]&0xffff) * {w2} >>14 : {w1}',
}
CATS = ['Fast', 'Overdriven', 'Ambient', 'MultiColor', 'RAQ1', 'RAQ1x', 'RAQ2', 'Classic']
# Record field names: (tag type, overlay) -> {word: name}.  From the overlay code
# (overlays 5-9) and single-field NUON.VLM edits (effects 26, 42, 52, 62).
KINDS = {
    (0x0031, 9): 'colour oscillators: 4 groups of 4 sine phases -> RGB -> YCrCb palette',
    (0x0030, 5): 'feedback: zoom / rotate / shift the previous frame, decay to a colour',
    (0x0031, 7): 'ray burst: radial rays from the centre',
    (0x0031, 8): 'figure: symmetric harmonograph / Lissajous plot of the audio',
    (0x0031, 10): 'figure + waveform injected into the feedback (effects 0-23)',
    (0x0071, 6): 'object: vector shape (polylines) from bank data; see "shapes" at the end',
    (0x0010, 1): 'layer: clear / fade / band fill',
    (0x0011, 2): 'shaded area: 4 animated corners with 4 colours (colour plasma area)',
    (0x0000, 3): 'fade / smear layer',
    (0x0001, 11): 'alpha (overlays/alpha.s, not built in): [10] mode 0 starfield / 2 wave surface / 9 ring / 10 ring + echoes',
    (0x0010, 12): 'sharp feedback (overlays/sharpfb.bin: overlay 5 with point sampling), fields as feedback',
    (0x0010, 13): 'subtractive sharp feedback (overlays/sharpsub.bin): as 12, decay.hi = subtract amount k',
}
_FIG = {0: 'origin x', 1: 'origin y', 2: 'symmetry', 4: 'stretchX', 5: 'size', 6: 'points', 7: 'dotlevel',
        9: 'freq A', 10: 'freq B', 11: 'freq C'}
FIELDS = {
    (0x0031, 9): {0: 'ph0|ph1', 1: 'ph2|ph3', 2: 'amp|base', 3: 'ph0|ph1', 4: 'ph2|ph3', 5: 'amp|base',
                  6: 'ph0|ph1', 7: 'ph2|ph3', 8: 'amp|base', 9: 'ph0|ph1', 10: 'ph2|ph3', 11: 'amp|base',
                  14: 'n|mode|dst'},
    (0x0030, 5): {0: 'area w,h', 1: 'buf w,h', 2: 'shiftX', 3: 'shiftY', 4: 'zoomX', 5: 'zoomY',
                  6: 'rotate', 7: 'decay.hi', 8: 'dmaflags', 9: 'colsrc', 10: 'edgecol', 11: 'fadecol'},
    (0x0031, 7): {3: 'width', 4: 'length', 6: 'raystep', 8: 'start r', 10: 'raycol', 12: 'intens'},
    (0x0031, 8): _FIG,
    (0x0031, 10): {**_FIG, 13: 'plotcfg'},
    (0x0071, 6): {0: 'centre', 2: 'colour1', 3: 'colour2', 4: 'size x|y', 5: 'style|pen',
                  6: 'rotation', 7: 'shape'},
    (0x0010, 1): {1: 'buf w,h', 2: 'mode/col', 3: 'clearcol', 8: 'dmaflags'},
    (0x0011, 2): {0: 'data', 1: 'colour', 4: 'v0 xy', 5: 'v0 col', 6: 'v1 xy', 7: 'v1 col',
                  8: 'v2 xy', 9: 'v2 col', 10: 'v3 xy', 11: 'v3 col'},
    (0x0000, 3): {1: 'buf w,h', 3: 'colour', 4: 'zoom x', 5: 'zoom y', 8: 'colsrc'},
    (0x0001, 11): {0: 'n/grid', 1: 'seed/amp/R', 2: 'px/vx/mul', 3: 'py/y0/colph', 4: 'pz/z/echo',
                   5: 'colour/colstep', 6: 'Sx|Sy/wobble', 7: 'cx|cy', 8: 'W|H', 9: 'near/vz/dot',
                   10: 'mode', 11: 'symmetry', 12: 'phase', 13: 'step/offs', 14: 'row step/wobph'},
}
FIELDS[(0x0010, 12)] = FIELDS[(0x0030, 5)]
FIELDS[(0x0010, 13)] = FIELDS[(0x0030, 5)]
ENV = {i: 'band%d' % i for i in range(7)}
ENV.update({8: 'overall', 9: 'beatA', 10: 'beatB'})


def u32(b, o):
    return struct.unpack('>I', b[o:o + 4])[0]


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


def dest_name(d):
    mode, idx = d >> 16, d & 0xffff
    part = {0: '', 1: '.lo', 3: '.hi'}.get(mode, '.m%x' % mode)
    return 'R%d[%d]%s' % (idx // 16, idx % 16, part)


def decode_op(w):
    op, a, n = w[0] & 0xff, (w[0] >> 8) & 0xff, (w[0] >> 16) & 0xff
    f = dict(a=a, n=n, w1='%d' % s32(w[1]), w2='%d' % s32(w[2]), d=dest_name(w[3]), d0='%08x' % w[3])
    h = w[1] & 0xffff
    f['w1s'] = '%d' % (h - 0x10000 if (w[3] >> 16) and h & 0x8000 else (h if (w[3] >> 16) else s32(w[1])))
    if op in (6, 7, 11, 12):
        f['a'] = ENV.get(a, str(a))
    if op == 10:
        f['axis'] = 'Y' if w[0] & 0x10000 else 'X'
        f['mods'] = ('|abs|' if w[0] & 0x40000 else '') + (' neg' if w[0] & 0x80000 else '')
        if w[0] & 0x20000:
            f['padop'], f['padtail'] = '=', ' >>6 + %d' % s32(w[2])
        else:
            f['padop'], f['padtail'] = '+=', ''
    return OPS.get(op, 'op%d  {d0}' % op).format(**f) if op in OPS else 'op%d ?? %08x %08x %08x %08x' % ((op,) + tuple(w))


SHAPE_CMDS = {0: 'style', 1: 'end', 2: 'pen up', 3: 'colour1', 4: 'colours', 5: 'style',
              6: 'palette', 7: 'palette colours', 8: 'acc +=', 9: 'acc ='}
SHAPE_ARGS = {0: 1, 3: 1, 4: 2, 5: 1, 6: 1, 9: 1}


def dump_shape(b, off):
    """Object shape stream (overlay 6): words read in order.
    (x, y) int16 pair: a point; after the start or a pen-up it is a move, then each
    point draws a line from the previous one (colour1 -> colour2 along the line).
    0x8000xxxx: command xxxx & 15 (args follow):
      0/5 style   next word -> object [5] high half      1 end
      2 pen up    next point starts a new polyline       3 colour1 = next word
      4 colours   colour2, colour1 = next two words      6 palette = 16 longs at next word (bank address)
      7 colours from palette: colour1 = pal[(w >> 8) & 15], colour2 = pal[(w >> 12) & 15]
      8/9 add bits 4-15 to / set (next word) a counter at 0x20100d70 (unused by overlay 6)
    Units: object [4] size 0x100 = 1 unit per half pixel; [6] rotation 0x10000 = 360."""
    out, o, pts = [], off, []
    for _ in range(4096):
        w = u32(b, o)
        o += 4
        if w >> 16 == 0x8000:
            c = w & 15
            if pts:
                out.append('    ' + ' '.join('(%d,%d)' % p for p in pts))
                pts = []
            args = [u32(b, o + 4 * i) for i in range(SHAPE_ARGS.get(c, 0))]
            o += 4 * len(args)
            out.append('    cmd %x %-15s %s' % (c, SHAPE_CMDS.get(c, '?'), ' '.join('%08x' % x for x in args)))
            if c == 1:
                break
        else:
            x, y = w >> 16, w & 0xffff
            pts.append((x - 0x10000 if x & 0x8000 else x, y - 0x10000 if y & 0x8000 else y))
            if len(pts) == 8:
                out.append('    ' + ' '.join('(%d,%d)' % p for p in pts))
                pts = []
    return out


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else 'extract/vlm_builtin.blob'
    b = open(path, 'rb').read()
    if b[:4] == b'VLMD':
        b = b[32:]
    count, et = u32(b, 4), u32(b, 0x14)
    lt = u32(b, 0x10)
    print('VLM-2 bank %s: %d effects, effect table +0x%x, load table +0x%x' % (path, count, et, lt))
    print('overlays (code -> IRAM, data -> DTRAM):')
    i = 0
    while u32(b, lt + i * 32 + 4) == 0x20300000:
        c = [u32(b, lt + i * 32 + k) for k in range(0, 32, 4)]
        print('  ov%-2d code +%05x %4x -> %08x   data +%05x %4x -> %08x' % (i, c[0], c[2], c[1], c[4], c[6], c[5]))
        i += 1
    print()
    shapes = {}
    for e in range(count):
        d, p, flags = u32(b, et + e * 16), u32(b, et + e * 16 + 4), u32(b, et + e * 16 + 8)
        ops, o = [], p
        while u32(b, o) != 0xffffffff:
            ops.append([u32(b, o + k) for k in range(0, 16, 4)])
            o += 16
        touched = {}
        for w in ops:
            if (w[0] & 0xff) != 2:
                touched.setdefault(w[3] & 0xffff, []).append(w[0] & 0xff)
        cats = ' '.join(c for k, c in enumerate(CATS) if flags & (1 << k))
        print('=== effect %d  flags %02x (%s)  descriptor +%05x  program +%05x (%d ops)' % (e, flags & 0xff, cats, d, p, len(ops)))
        r = 0
        while True:
            rec = [u32(b, d + r * 64 + k) for k in range(0, 64, 4)]
            tag = rec[15]
            if tag == 0x800000ff:
                break
            typ, var, ov = tag >> 16, (tag >> 8) & 0xff, tag & 0xff
            if (typ, ov) == (0x0071, 6):
                shapes.setdefault(rec[7], []).append(e)
            print('  R%d tag %04x.%02x%02x  type %03x  loads %s  overlay %d' % (
                r, typ, var, ov, typ & 0xf0f, ''.join(c for bit, c in ((1, 'S'), (2, 'R'), (4, 'K')) if (typ >> 4) & bit) or '-', ov))
            names = FIELDS.get((typ, ov), {})
            if names:
                kind = KINDS.get((typ, ov), '')
                if kind:
                    print('     (%s)' % kind)
            for row in range(0, 15, 5):
                cells = []
                for k in range(row, min(row + 5, 15)):
                    mark = '*' if (r * 16 + k) in touched else ' '
                    cells.append('[%2d]%s%08x %-9s' % (k, mark, rec[k], names.get(k, '')[:9]))
                print('     ' + ' '.join(cells).rstrip())
            r += 1
        print('  program:')
        for w in ops:
            print('    %-60s ; %08x %08x %08x %08x' % (decode_op(w), w[0], w[1], w[2], w[3]))
        print()
    print('=== object shapes (record 0071 word 7), format: see dump_shape()')
    for off in sorted(shapes):
        es = shapes[off]
        print('  shape +%05x, used by %d object records (effects %d..%d):' % (off, len(es), min(es), max(es)))
        print('\n'.join(dump_shape(b, off)))


if __name__ == '__main__':
    main()
