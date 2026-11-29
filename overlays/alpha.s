; alpha.s - VLM-2 renderer overlay: the Jaguar VLM "alpha" module (point objects)
;
; Linked at 0x203004dc, the overlay entry the renderer kernel calls once per record.
; build.sh prepends the shared 0x4dc-byte kernel (identical in every overlay image,
; since loading an overlay DMAs the whole image over the running kernel).
;
; Ports of VLM_PC src/core/alpha.c, chosen by [10] (the Jaguar's sub-mode numbers):
;   0  3D starfield   three LFSRs (taps 0x3500) give x, y, z, offset by px/py/pz
;   2  wave surface   a grid of points: rows recede in z, heights from the wave table
;   9  ring of pixels a Lissajous ring: x and y from the wave table at two frequencies
;  10  ring + echoes  mode 9 drawn with up to 9 older copies of itself (the Jaguar's delay
;                    line, dbeast), each aged k frames: radius + k*growth, colour + k*step
; and the Jaguar's planar symmetry for every point ([11], see plot below).
;
; Record (copied by the kernel to 0x20100080), tag 0001.000b (no audio blocks).
; Common:  [5] colour Y Cr Cb A (Y scaled by intensity)   [6] Sx<<16 | Sy (projection)
;          [7] cx<<16 | cy (centre)   [8] W<<16 | H (clip)   [10] mode   [11] symmetry
; Mode 0:  [0] count-1  [1] seed  [2] px [3] py [4] pz (16.16)  [9] z below this: 2x2
; Mode 2:  [0] cols-1 <<16 | rows-1   [1] height amplitude   [2] x spacing (16.16)
;          [3] y offset (16.16)  [4] first row z (16.16)  [9] z step per row (16.16)
;          [12] phase   [13] phase step per point   [14] phase step per row
;          (phase: 16.16 index into the 256-entry wave table)
; Mode 9:  [0] points-1   [1] Rx<<16 | Ry (pixels)   [2] mul1<<16 | mul2 (y / x
;          frequency, 1..16)   [9] dot size (1, 2, ...)   [12] phase   [13] x phase offset
; Mode 10: as mode 9, plus
;          [3] colour phases c<<16 | r (16-bit; the Jaguar's CRY fold |((v>>11)&0x1e)-15|
;              of each gives the colour byte c<<4 | r, looked up in the CRY table)
;          [4] copies<<24 | spacing<<20 | buffer<<16 | radius growth per copy (signed 8.8 px)
;          [5] colour step per copy dc<<16 | dr   [6] wobble amplitude Ax<<16 | Ay (pixels)
;          [14] wobble phases px<<16 | py (the ring centre = [7] + A * wave(p); the
;               symmetry centre stays at [7], as the Jaguar mirrors about its screen centre)
;          History: buffer n (0, 1) at HIST + n * 0x100: a header, the live entry and
;          NMAX stored entries of 6 words {wx<<16 | wy, Rx<<16 | Ry, phase, offset, colour
;          phases, size}.  Every 'spacing' frames the live entry is stored; the newest
;          'copies' stored entries are drawn oldest first, each at its real age in frames,
;          then the live ring.  HIST is the raw-audio block
;          (0x201003b0..), which no record of such an effect may load (bits 21/22 clear),
;          so it persists between frames.  The header keeps the comm packet's
;          frame<<16 | effect (0x20100188); another effect, or a gap of more than 3
;          frames, clears it.
;
; Projection (modes 0, 2): screen = xi * S / z + centre, xi in the Jaguar starfield's
; units (= 16.16 >> 14), z 1..511, intensity (511 - z) << 7, as on the Jaguar.
;
; Data block (0x904 bytes at 0x201005c0, over the raw-audio and knob blocks; the
; handler marks both stale so later records reload them):
;   +0x000 512 x 16-bit round(16384 / z)      +0x400 257-byte wave table (sine, 0x80 centre)
;   +0x504 256 x 32-bit CRY colour (c<<4 | r) as Y Cr Cb A at full intensity
;
; Pixels go out as direct-mode main-bus DMA (as the kernel's own fill does): command
; block at 0x201000c0 = {flags | direct, framebuffer, len<<16 | x, len<<16 | y, value}.

	.segment text
	.origin	0x203004dc

	REC	= 0x20100080
	RECIP	= 0x201005c0
	WAVE	= 0x201009c0
	CRY	= 0x20100ac4
	HIST	= 0x201003c0		; mode 10 history: 2 x 0x100 (past block 0's load)
	NMAX	= 9			; stored entries per history buffer
	MAGIC	= 0x45434800		; + buffer number
	EFFECT	= 0x20100188		; comm packet word 3: frame << 16 | effect
	CMD	= 0x201000c0
	FBADDR	= 0x20100184
	CACHE	= 0x20100190
	FLAGS	= 0x082dc040		; direct | 360 wide | 32bpp
	; scratch words in DTRAM, past the data block (absolute ld_s/st_s can't reach IRAM);
	; below 0x20100f54, where overlay 5's own data ends, so clear of the stack
	XSAVE	= 0x20100ed0
	CSAVE	= 0x20100ed4
	PCOUNT	= 0x20100ed8
	RSAVE	= 0x20100edc
	HBASE	= 0x20100ee0
	SSAVE	= 0x20100ee4
	DSAVE	= 0x20100ee8
	JSAVE	= 0x20100eec

	; common registers (kept for the whole record)
	colour	= r15
	sx	= r16
	sy	= r17
	cx	= r18
	cy	= r19
	wid	= r20
	hgt	= r21
	tab	= r24
	cmd	= r31
	retz	= r23
	; plot inputs: xx, yy screen position, size (pixels), inten (16-bit)
	xx	= r25
	yy	= r26
	size	= r29
	inten	= r28
	; plot / wave scratch: r0-r7, r30

entry:
	ld_s	rz, retz
	; the data block overwrote the raw-audio and knob blocks: clear their bits (1, 2)
	ld_s	CACHE, r0
	nop
	and	#$fffffff9, r0, r0
	st_s	r0, CACHE

	ld_s	REC+0x14, colour
	ld_s	REC+0x18, sy
	ld_s	REC+0x1c, cy
	ld_s	REC+0x20, hgt
	ld_s	REC+0x28, r0
	nop
	lsr	#16, sy, sx
	and	#$ffff, sy, sy
	lsr	#16, cy, cx
	and	#$ffff, cy, cy
	lsr	#16, hgt, wid
	and	#$ffff, hgt, hgt
	mv_s	#RECIP, tab
	mv_s	#CMD, cmd
	cmp	#2, r0
	bra	eq, surface, nop
	cmp	#9, r0
	bra	eq, ring, nop
	cmp	#10, r0
	bra	eq, ring10, nop

;---------------------------------------------------------------- mode 0: starfield
	lfa	= r8
	lfb	= r9
	lfc	= r10
	count	= r11
	ox	= r12
	oy	= r13
	oz	= r14
	near	= r22
	zz	= r27

	ld_s	REC+0x00, count
	ld_s	REC+0x04, lfb
	ld_s	REC+0x08, ox
	ld_s	REC+0x0c, oy
	ld_s	REC+0x10, oz
	ld_s	REC+0x24, near
	nop
	asr	#16, ox
	asr	#16, oy
	asr	#16, oz
	mv_s	#8, lfa
	mv_s	#$f, lfc
	and	#$ffff, count, count

star:
	; step the three LFSRs: r = (r >> 1) ^ (r & 1 ? 0x3500 : 0)
	and	#1, lfa, r30
	lsr	#1, lfa
	neg	r30
	and	#$3500, r30, r30
	eor	r30, lfa
	and	#1, lfb, r30
	lsr	#1, lfb
	neg	r30
	and	#$3500, r30, r30
	eor	r30, lfb
	and	#1, lfc, r30
	lsr	#1, lfc
	neg	r30
	and	#$3500, r30, r30
	eor	r30, lfc

	; z = (lfc + oz) & 0x1ff; x, y = ((lf + o) & 0x1ff) - 0xff
	add	lfc, oz, zz
	and	#$1ff, zz, zz
	add	lfa, ox, xx
	and	#$1ff, xx, xx
	sub	#$ff, xx
	add	lfb, oy, yy
	and	#$1ff, yy, yy
	sub	#$ff, yy
	mv_s	#1, size
	cmp	near, zz
	bra	ge, sfar, nop
	mv_s	#2, size
sfar:
	jsr	project, nop
	sub	#1, count
	bra	ge, star, nop
	bra	done, nop

;---------------------------------------------------------------- mode 2: wave surface
	cols	= r8
	rows	= r9
	amp	= r10
	vx	= r11
	y0	= r12
	zpos	= r13
	vz	= r14
	phase	= r22

surface:
	ld_s	REC+0x00, rows
	ld_s	REC+0x04, amp
	ld_s	REC+0x08, vx
	ld_s	REC+0x0c, y0
	ld_s	REC+0x10, zpos
	ld_s	REC+0x24, vz
	ld_s	REC+0x30, phase
	nop
	lsr	#16, rows, cols
	and	#$ffff, rows, rows
srow:
	ld_s	REC+0x38, r0		; phase += step per row
	nop
	add	r0, phase
	st_s	phase, RSAVE
	; x0 = -(vx * (points - 1)) / 2, so the row is centred
	copy	cols, r0
	mul	vx, r0, >>#1, r0
	nop
	neg	r0
	st_s	r0, XSAVE
	st_s	cols, CSAVE
spoint:
	; height = (amp * ((t << 8) + frac * (t1 - t))) >> 8   (the Jaguar's uncentred read)
	copy	phase, r0
	jsr	wave, nop
	add	#$8000, r1
	mul	amp, r1, >>#8, r1
	nop
	add	y0, r1, yy
	asr	#14, yy
	ld_s	XSAVE, xx
	nop
	asr	#14, xx
	lsr	#16, zpos, zz
	and	#$1ff, zz, zz
	mv_s	#1, size
	jsr	project, nop
	ld_s	XSAVE, r0
	ld_s	REC+0x34, r1		; phase += step per point
	ld_s	CSAVE, r2
	add	vx, r0
	st_s	r0, XSAVE
	add	r1, phase
	sub	#1, r2
	st_s	r2, CSAVE
	bra	ge, spoint, nop
	; next row: back to the row's phase, nearer by vz
	ld_s	RSAVE, phase
	nop
	sub	vz, zpos
	bra	lt, done, nop
	sub	#1, rows
	bra	ge, srow, nop
	bra	done, nop

;---------------------------------------------------------------- mode 9: ring of pixels
	npts	= r8
	radx	= r9
	rady	= r10
	mul1	= r11
	mul2	= r12
	step	= r13
	offs	= r14
	wx	= r16			; ring centre offset (mode 10 wobble; 0 in mode 9)
	wy	= r17
	age	= r27			; mode 10: the copy's age k; mode 9: -1

ring:
	ld_s	REC+0x00, npts
	ld_s	REC+0x04, rady
	ld_s	REC+0x08, mul2
	ld_s	REC+0x24, size
	ld_s	REC+0x30, phase
	ld_s	REC+0x34, offs
	nop
	lsr	#16, rady, radx
	and	#$ffff, rady, rady
	lsr	#16, mul2, mul1
	and	#$ffff, mul2, mul2
	and	#$ffff, npts, npts
	mv_s	#0, wx
	mv_s	#0, wy
	mv_s	#-1, age
	and	#$ff, size, size
	cmp	#0, size
	bra	ne, rsetup, nop
	mv_s	#1, size
rsetup:
	; step = 2^24 / points: (16384 / n) << 10, from the reciprocal table
	add	#1, npts, r0
	and	#$1ff, r0, r0
	add	r0, r0
	add	tab, r0
	ld_w	(r0), step
	nop
	lsr	#6, step		; (16384 / n) << 16 >> 6 = << 10
rpoint:
	; y = cy + wy + wave(mul1 * phase) * rady >> 15
	copy	phase, r0
	mul	mul1, r0, >>#0, r0
	jsr	wave, nop
	mul	rady, r1, >>#15, r1
	nop
	add	cy, r1, yy
	add	wy, yy
	; x = cx + wx + wave(mul2 * (phase + offset)) * radx >> 15
	add	phase, offs, r0
	mul	mul2, r0, >>#0, r0
	jsr	wave, nop
	mul	radx, r1, >>#15, r1
	nop
	add	cx, r1, xx
	add	wx, xx
	mv_s	#$ffff, inten
	jsr	plot, nop
	add	step, phase
	sub	#1, npts
	bra	ge, rpoint, nop
	cmp	#0, age
	bra	lt, done, nop
	bra	cnext, nop

;---------------------------------------------------------------- mode 10: ring + echoes
; History buffer (HBASE): +0 magic, +4 effect, +8 write index w, +12 frames since the
; last store d, +16 the live entry, +40 NMAX stored entries (6 words each, see the top).
ring10:
	; the history buffer: check its header, clear it if it isn't ours
	ld_s	REC+0x10, r0
	nop
	lsr	#16, r0, r1
	and	#$f, r1, r1		; buffer number
	asl	#8, r1, r2
	add	#HIST, r2		; its base
	st_s	r2, HBASE
	add	#MAGIC, r1, r3
	ld_s	(r2), r4		; stored magic
	add	#4, r2, r5
	ld_s	(r5), r6		; stored frame<<16 | effect
	ld_s	EFFECT, r7		; this frame's
	nop
	st_s	r7, (r5)
	cmp	r3, r4
	bra	ne, hclear, nop
	; ours if the same effect, 1 to 3 frames on (else stale: another effect's or an
	; earlier visit's)
	eor	r7, r6, r0
	and	#$ffff, r0, r0
	cmp	#0, r0
	bra	ne, hclear, nop
	sub	r6, r7, r0
	lsr	#16, r0
	sub	#1, r0
	cmp	#3, r0
	bra	lt, hok, nop		; (unsigned enough: 0..2 after the -1)
hclear:
	st_s	r3, (r2)
	mv_s	#0, r4
	add	#8, r2, r5
	st_s	r4, (r5)		; w = 0
	add	#12, r2, r5
	st_s	r4, (r5)		; d = 0
	add	#60, r2, r5		; entry 0's size word (+40 + 20)
	mv_s	#NMAX-1, r6
hclr:
	st_s	r4, (r5)		; size 0 = empty
	add	#24, r5
	sub	#1, r6
	bra	ge, hclr, nop
hok:
	; the live entry (+16)
	ld_s	HBASE, r4
	nop
	add	#16, r4
	; wobble: wx = wave(px) * Ax >> 15, wy = wave(py) * Ay >> 15
	ld_s	REC+0x38, r0
	nop
	lsr	#8, r0			; px as a 16.16 table index
	jsr	wave, nop
	ld_s	REC+0x18, r7
	nop
	lsr	#16, r7, r0
	mul	r0, r1, >>#15, r1
	nop
	copy	r1, wx
	ld_s	REC+0x38, r0
	nop
	asl	#8, r0			; py as a 16.16 table index
	jsr	wave, nop
	ld_s	REC+0x18, r7
	nop
	and	#$ffff, r7, r0
	mul	r0, r1, >>#15, r1
	nop
	asl	#16, wx, r0
	and	#$ffff, r1, r1
	or	r1, r0
	st_s	r0, (r4)		; wx | wy
	ld_s	REC+0x04, r0		; Rx | Ry
	add	#4, r4
	st_s	r0, (r4)
	ld_s	REC+0x30, r0		; phase
	add	#4, r4
	st_s	r0, (r4)
	ld_s	REC+0x34, r0		; x phase offset
	add	#4, r4
	st_s	r0, (r4)
	ld_s	REC+0x0c, r0		; colour phases
	add	#4, r4
	st_s	r0, (r4)
	ld_s	REC+0x24, r0		; dot size (0 -> 1; 0 marks an empty entry)
	nop
	and	#$ff, r0, r0
	cmp	#0, r0
	bra	ne, hsz, nop
	mv_s	#1, r0
hsz:
	add	#4, r4
	st_s	r0, (r4)
	; every 'spacing' frames (d = 0) the live entry goes into the history
	ld_s	REC+0x10, r0
	nop
	lsr	#20, r0, r1
	and	#$f, r1, r1		; spacing
	cmp	#0, r1
	bra	ne, hsp, nop
	mv_s	#1, r1
hsp:
	st_s	r1, SSAVE
	ld_s	HBASE, r2
	nop
	add	#12, r2, r5
	ld_s	(r5), r6		; d
	nop
	st_s	r6, DSAVE
	add	#1, r6, r0		; d = (d + 1) mod spacing
	cmp	r1, r0
	bra	lt, hd, nop
	mv_s	#0, r0
hd:
	st_s	r0, (r5)
	cmp	#0, r6
	bra	ne, hdraw, nop
	add	#8, r2, r5
	ld_s	(r5), r6		; w
	nop
	asl	#3, r6, r1
	asl	#4, r6, r0
	add	r0, r1
	add	r1, r2, r3
	add	#40, r3			; entry w
	add	#16, r2, r1		; the live entry
	mv_s	#5, r7
hcp:
	ld_s	(r1), r0
	add	#4, r1
	nop
	st_s	r0, (r3)
	add	#4, r3
	sub	#1, r7
	bra	ge, hcp, nop
	add	#1, r6			; w = (w + 1) mod NMAX
	cmp	#NMAX, r6
	bra	lt, hw, nop
	mv_s	#0, r6
hw:
	st_s	r6, (r5)
hdraw:
	; stored entries j = copies-1 .. 0 (oldest first), age j * spacing + d, then the live
	; ring (age 0) on top
	ld_s	REC+0x10, r0
	nop
	lsr	#24, r0, r1		; copies
	cmp	#NMAX, r1
	bra	le, hj, nop
	mv_s	#NMAX, r1
hj:
	sub	#1, r1
	st_s	r1, JSAVE
copy:
	ld_s	JSAVE, r1
	nop
	cmp	#0, r1
	bra	lt, clive, nop
	ld_s	SSAVE, r0
	ld_s	DSAVE, r2
	nop
	mul	r1, r0, >>#0, r0
	nop
	add	r2, r0
	copy	r0, age
	cmp	#0, age
	bra	eq, cnext, nop		; stored this frame: the live ring draws it
	; entry (w - 1 - j) mod NMAX
	ld_s	HBASE, r2
	nop
	add	#8, r2, r5
	ld_s	(r5), r6
	nop
	sub	#1, r6
	sub	r1, r6
	cmp	#0, r6
	bra	ge, cidx, nop
	add	#NMAX, r6
cidx:
	asl	#3, r6, r1
	asl	#4, r6, r0
	add	r0, r1
	add	r1, r2, r4
	add	#40, r4
	bra	cdraw, nop
clive:
	mv_s	#-100, r0		; marks the live ring: done after it
	st_s	r0, JSAVE
	ld_s	HBASE, r4
	nop
	add	#16, r4
	mv_s	#0, age
cdraw:
	add	#20, r4, r0
	ld_s	(r0), size
	nop
	cmp	#0, size
	bra	eq, cnext, nop		; empty
	ld_s	(r4), wx
	nop
	asl	#16, wx, wy
	asr	#16, wy
	asr	#16, wx
	; radii, aged: R + age * growth >> 8
	add	#4, r4, r0
	ld_s	(r0), rady
	ld_s	REC+0x10, r1
	nop
	asl	#16, r1
	asr	#16, r1
	mul	age, r1, >>#8, r1
	nop
	lsr	#16, rady, radx
	and	#$ffff, rady, rady
	add	r1, radx
	add	r1, rady
	cmp	#1, radx
	bra	lt, cnext, nop
	cmp	#1, rady
	bra	lt, cnext, nop
	add	#8, r4, r0
	ld_s	(r0), phase
	add	#12, r4, r0
	ld_s	(r0), offs
	; colour: phases + age * step, folded, looked up
	add	#16, r4, r0
	ld_s	(r0), r1		; c << 16 | r
	ld_s	REC+0x14, r2		; dc << 16 | dr
	nop
	lsr	#16, r2, r3
	mul	age, r3, >>#0, r3
	lsr	#16, r1, r0
	add	r3, r0
	lsr	#11, r0
	and	#$1e, r0, r0
	sub	#15, r0
	abs	r0
	asl	#4, r0, r5
	and	#$ffff, r2, r3
	mul	age, r3, >>#0, r3
	nop
	add	r3, r1
	lsr	#11, r1
	and	#$1e, r1, r1
	sub	#15, r1
	abs	r1
	or	r1, r5
	asl	#2, r5
	add	#CRY, r5
	ld_s	(r5), colour
	; the ring's own fields
	ld_s	REC+0x00, npts
	ld_s	REC+0x08, mul2
	nop
	lsr	#16, mul2, mul1
	and	#$ffff, mul2, mul2
	and	#$ffff, npts, npts
	bra	rsetup, nop
cnext:
	ld_s	JSAVE, r0
	nop
	cmp	#-1, r0
	bra	lt, done, nop		; the live ring was the last
	sub	#1, r0
	st_s	r0, JSAVE
	bra	copy, nop

done:
	st_s	retz, rz
	nop
	rts	nop

;---------------------------------------------------------------- wave
; r0 = phase (16.16 index): r1 = (t[i] - 0x80) << 8 + frac * (t[i+1] - t[i])
; clobbers r2, r3
wave:
	lsr	#16, r0, r2
	and	#$ff, r2, r2
	add	#WAVE, r2
	ld_b	(r2), r1
	add	#1, r2
	ld_b	(r2), r3
	lsr	#24, r1
	lsr	#24, r3
	sub	r1, r3
	lsr	#8, r0, r2
	and	#$ff, r2, r2
	mul	r2, r3, >>#0, r3
	sub	#$80, r1
	asl	#8, r1
	add	r3, r1
	rts	nop

;---------------------------------------------------------------- project
; xx, yy (Jaguar starfield units), zz (0..511), size -> screen point, then plot
; (falls into plot; z = 0 is not drawn)
project:
	cmp	#0, zz
	bra	eq, pret, nop
	mv_s	#$1ff, inten
	sub	zz, inten
	asl	#7, inten
	add	zz, zz, r0
	add	tab, r0
	ld_w	(r0), r1
	mul	sx, xx, >>#0, xx
	mul	sy, yy, >>#0, yy
	nop
	; screen = x * S * 16384 / z * 65536 >> 30 + centre
	mul	r1, xx, >>#30, xx
	mul	r1, yy, >>#30, yy
	nop
	add	cx, xx
	add	cy, yy
	; fall through

;---------------------------------------------------------------- plot
; Plot (xx, yy) with the Jaguar's planar symmetry ([11], default 1): copies of the
; point mirrored about the centre (cx, cy):
;   bit 0 (x, y)  bit 1 (-x, y)  bit 2 (-x, -y)  bit 3 (x, -y)
;   bits 4-7: the same four of the transposed point (y, x)
; (positions relative to the centre; the Jaguar mirrors about 382 and transposes
; on its square screen).  Each copy is a size x size block of the pixel colour.
plot:
	; pixel = colour with Y * inten >> 16
	lsr	#24, colour, r30
	mul	inten, r30, >>#16, r30
	nop
	asl	#24, r30
	and	#$00ffffff, colour, r4
	or	r30, r4
	st_s	#0, PCOUNT
	ld_s	REC+0x2c, r6
	sub	cx, xx, r5		; dx
	sub	cy, yy, r7		; dy
	and	#$1ff, r6, r6
	cmp	#0, r6
	bra	ne, pcopy, nop
	mv_s	#1, r6
pcopy:
	btst	#0, r6
	bra	eq, pnext, nop
	; one copy at (cx + dx, cy + dy), clipped
	add	cx, r5, r2
	add	cy, r7, r3
	cmp	#0, r2
	bra	lt, pnext, nop
	cmp	#0, r3
	bra	lt, pnext, nop
	add	size, r2, r30
	cmp	wid, r30
	bra	gt, pnext, nop
	add	size, r3, r30
	cmp	hgt, r30
	bra	gt, pnext, nop
	asl	#16, size, r30
	or	r30, r2
	or	r30, r3
	mv_s	#FLAGS, r0
	ld_s	FBADDR, r1
	nop
	st_v	v0, (cmd)
	add	#16, cmd, r30
	st_s	r4, (r30)
	st_s	cmd, mdmacptr
pwait:
	ld_s	mdmactl, r30
	nop
	bits	#4, >>#0, r30
	bra	ne, pwait, nop
pnext:
	; next copy: negate dx / dy in the order 1-2-3, then transpose for bits 4-7
	lsr	#1, r6
	cmp	#0, r6
	bra	eq, pret, nop
	; position of the next copy within its group of 4 = (copies done) & 3
	ld_s	PCOUNT, r30
	nop
	add	#1, r30
	st_s	r30, PCOUNT
	and	#3, r30, r30
	cmp	#2, r30
	bra	eq, pneg_y, nop
	cmp	#0, r30
	bra	eq, ptrans, nop
	neg	r5			; copies 1, 3 (and 5, 7): negate dx
	bra	pcopy, nop
pneg_y:
	neg	r7			; copy 2 (6): negate dy
	bra	pcopy, nop
ptrans:
	; copy 4: from (dx, -dy) to the transposed (dy, dx)
	sub	r7, #0, r30
	copy	r5, r7
	copy	r30, r5
	bra	pcopy, nop
pret:
	rts	nop
