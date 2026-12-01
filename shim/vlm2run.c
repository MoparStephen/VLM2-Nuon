/*
 * vlm2run - run Jeff Minter's VLM-2 (from the Samsung DVD-N501 BIOS, PE v1.3.45)
 * as a standalone NUON app.
 *
 * The VM Labs Presentation Engine (PE) image is merged into this COFF at its
 * original link addresses (0x805a0000..0x806ed8b0) by tools/merge.py.  We never
 * run the PE itself; we call its VLM manager functions directly and supply the
 * environment the PE's media/audio code would normally provide:
 *
 *   - an env object (framebuffers, scratch, VLM blob, audio window, timer)
 *   - a 2 x 512-byte audio sample window, refreshed every field
 *   - beat-detector input levels (what the audio DSP sent as "CD Beat" packets)
 *   - comm-bus plumbing to the MPE2 renderer (0xBABE frame-done replies)
 *
 * Audio source: vlm2.wav (16-bit PCM) next to the .cof, looped; otherwise a
 * built-in test signal.  It is played through the NUON audio DMA buffer and
 * the visualiser follows the playback position (see aout_*).
 *
 * Four PE call targets are redirected at runtime (see patch_pe()):
 *   0x80006160  HAL write (Nuance's HAL slot is a no-op stub)    -> hal_write()
 *   0x203009c8  PE's MPE3-IRAM comm-send routine                 -> pe_comm_send()
 *   0x805abfe0  PE housekeeping poll (HAL/I2C), from controller  -> pe_nop()
 *   0x805fb600  PE printf (debug output)                         -> rts
 *
 * Controls: A / B next / previous effect, START PE random mode, NUON hold
 * (stop auto-advance), L / R sample shift -/+ and C-left / C-right level shift
 * -/+ for the current effect, C-up save vlm2scale.txt, C-down OSD timed/on/off,
 * D-pad up window mode (1 spectrum+waveform / 0 L/R waveform), D-pad left/right
 * spectrum shift -/+.  Analog stick -> PE parameters 1/2 (as the N501 does); L+R
 * held + stick up/down = beat click on/off.  Without an analog controller,
 * L+R together toggles "D-pad = stick".  OSD line 4: J x y (D = D-pad stick,
 * C = beat click).
 * Each effect change / scale change is shown on screen (E effect, F flags,
 * A AGC gain, S sample shift, V level shift) and sent to kprintf (Nuance's
 * Console panel, F5) and vlm2log.txt.  vlm2scale.txt is reloaded at start.
 *
 * Render mode (make DEFAULTS="..."; default -DFULL_RES -DDUAL_MPE, DEFAULTS= for
 * the N501's own 176x120 on one MPE):
 *   FULL_RES (352x240 instead of 176x120)  NO_FB_MARGIN (no black rows around the buffers)
 *   DUAL_MPE (render on MPE1 + MPE2)  HELPER=n (the second renderer MPE, default 1)
 *
 * Build switches (make EXTRA="-D..."):
 *   START_EFFECT=n  HOLD (no auto-advance)  NO_AGC  SURVEY (3 s/effect + dumps)
 *   DUMP_FRAMES (+ disp*.raw with OSD)  DUMP_EVERY=n (20 frames n apart)  TRACE_BEAT  DEBUG_BUF  DEBUG_KNOBS
 *   LEVEL_SHIFT=n  SAMPLE_SHIFT=n (defaults for the per-effect table)  FIXED_GAIN=n
 *   NO_AUDIO_OUT (silent, video-paced)  AV_LATENCY_MS=n (visual delay vs pushes)
 *   TEST_KEYS (scripted button presses for headless tests)  NO_CTRL (ignore the controller)
 *   BEAT_MODE=n (PE parameter 5 at start)  BEAT_CLICK_ON  TRACE_LOCK (VLMBeat lock / posting trace)
 *   TRACE_VB=f (VLMBeat channel state for 600 frames from frame f)  BEAT_SHIFT=n  BEAT_FULLBAND
 *   PE_CLOCK_US (old microsecond PE clock instead of 90 kHz)
 *   WIN_MODE=0|1  SPEC_SHIFT=n  LOAD_VLM (NUON.VLM via the PE validator)
 *   NO_LIVE (don't request live audio from a patched Nuance)
 *   COPY_VIDEO (force the packed-copy display even on a patched Nuance)
 *   TEST_STICK=n / TEST_STICK_Y=n (fixed stick X / Y, for headless tests)
 */

#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <fcntl.h>
#include <nuon/bios.h>
#include <nuon/comm.h>
#include <nuon/video.h>
#include <nuon/time.h>
#include <nuon/joystick.h>
#include <nuon/audio.h>
#include <nuon/mutil.h>
#include <nuon/mpe.h>

extern void kprintf(const char *fmt, ...);      /* BIOS vector 0x80000488 (librombios) */

/* ---- PE (v1.3.45) VLM manager entry points ---------------------------- */
typedef long (*fn0)(void);
typedef long (*fn1)(long);
typedef long (*fn2)(long, long);
typedef long (*fn3)(long, long, long);

#define PE_VLM_INIT       ((fn1)0x805d8140)  /* VLMInit(VLMEnv *)                    */
#define PE_VLM_TICK       ((fn2)0x805d8b1c)  /* VLMTick(long *pkt, field) -> fb|0|-1 */
#define PE_VLM_BEAT       ((fn3)0x805d84bc)  /* VLMBeat(levelA, levelB, total)       */
#define PE_VLM_CHGEFFECT  ((fn1)0x805d8350)  /* VLMChangeEffect(n | -1 | -2)         */
#define PE_VLM_SETCAT     ((fn2)0x805d8a02)  /* VLMSetCategory(mask, value)          */
#define PE_VLM_CHGPARAM   ((fn2)0x805d89ae)  /* VLMChangeParameter(idx, value)       */
#define PE_VLM_GETPARAM   ((fn1)0x805d8aea)  /* VLMGetParameter(idx)                 */
#define PE_VLM_ISRUNNING  ((fn0)0x805d8330)
#define PE_VLM_VALIDATE   ((fn3)0x805da232)  /* (mgr, data, len): NUON.VLM check; mgr+0x2c = bank */

#define VLM_BLOB_BUILTIN  0x80637a1c         /* built-in effect bank + renderer      */
#define PE_CUR_EFFECT     (*(volatile long *)0x8062fd98)
#define PE_NUM_EFFECTS    (*(volatile long *)0x8062fd94)
#define PE_GAIN           (*(volatile long *)0x806650fc)   /* VLM param 0 */
#define PE_PARAM(i)       (((volatile long *)0x806650fc)[i]) /* 6 = automatic gain */

/* PE bss ranges the VLM manager relies on being zero */
#define PE_BSS_START      0x806635a0
#define PE_BSS_SIZE       0x1e20
#define PE_COMM_START     0x806654c0
#define PE_COMM_SIZE      0xc0

/* ---- env object, layout as built by VLMMgr::StartUp (0x805da462) ------ */
typedef struct {
    long  fbBase;      /* +00 first framebuffer (main bus)            */
    long  fbSize;      /* +04 bytes per framebuffer                   */
    long  fbCount;     /* +08 number of framebuffers                  */
    long  scratch;     /* +0c MPE3-local DMA bounce buffer (>=128 B)  */
    long  blob;        /* +10 VLM bank (header + renderer + effects)  */
    long  unused14;    /* +14                                         */
    long  audio;       /* +18 2 x 512 byte sample window              */
    fn0   timeUs;      /* +1c the PE's clock: 90 kHz ticks (see pe_clock) */
} VLMEnv;

#define SCREEN_W     360
#define SCREEN_H     240
#define FB_DMAFLAGS  0x002dc040          /* 360 wide, 32bpp YCrCb (same as PE) */
#if defined(FULL_RES) && !defined(NO_FB_MARGIN)
/* Black margin rows around each framebuffer at FULL_RES.  Some layers read outside
 * the drawn area: overlay 1's smear (effects 24-31, source offset y + 2 pixels,
 * unscaled) reads 2 rows below the frame.  At 176x120 that is the never-drawn black
 * lower half of the 360x240 buffer, so the trails only climb upward from the bars.
 * At 352x240 the frame fills the buffer, the buffers are back to back, and "below"
 * was the next buffer's top: old frames leaked in at the bottom (effect 29 with
 * the stick up).  16 rows below each buffer (one of which is also
 * the next buffer's "above") and 16 before the first; 1440 x 256 bytes and the base
 * stay 512-byte aligned, like the PE's 0x54600.  -DNO_FB_MARGIN for the old look. */
#define FB_MARGIN    16
#else
#define FB_MARGIN    0
#endif
#define FB_ROWS      (SCREEN_H + FB_MARGIN)
#define FB_SIZE      (SCREEN_W * FB_ROWS * 4)
#define FB_COUNT     3
#define FB_AREA      0x40100000          /* main bus DRAM                      */
#define FB_BASE      (FB_AREA + SCREEN_W * FB_MARGIN * 4)

/* VLM-2 renders 176x120 into the top-left of each 360-wide buffer; the PE had
 * the VDG scale that area up.  Nuance uploads the main channel as a packed
 * src_width x src_height texture (it ignores the DMA-flags stride), so each
 * finished frame is copied into a packed 176-wide buffer that is displayed
 * scaled to full screen.  Two display buffers alternate to avoid tearing. */
#ifdef FULL_RES
/* -DFULL_RES: the PE's geometry routine 805d7f20 derives the render area as
 * 352x240 / zoom; VLMInit and VLMTick pass zoom 0x20001 (2.0 -> 176x120).
 * patch_pe() changes both to 0x10001 (1.0 -> 352x240).  The buffers are 360x240
 * already and the overlays take all geometry from the bank header. */
#define VLM_W        352
#define VLM_H        240
#define DISP_DMAFLAGS 0x002cc040         /* 352 wide (44 x 8), 32bpp YCrCb    */
#define VLM_ZOOM     0x00010001
#else
#define VLM_W        176
#define VLM_H        120
#define DISP_DMAFLAGS 0x0016c040         /* 176 wide (22 x 8), 32bpp YCrCb    */
#endif
#define DISP_SIZE    (VLM_W * VLM_H * 4)
#define DISP_BASE    (FB_BASE + FB_COUNT * FB_SIZE)
#define LOCAL_SCRATCH 0x20100d30         /* same MPE3 dtram spot the PE used   */
#define BLACK        0x10808000

#ifndef START_EFFECT
#define START_EFFECT 26     /* effects 0-3 render black here (see NOTES.md) */
#endif
#ifndef SAMPLE_SHIFT
#define SAMPLE_SHIFT 10     /* left shift applied to 16-bit samples in the window.
                               Renderer overlay 10 (effects 0-23) plots the raw,
                               un-AGC'd samples and is blank below ~8; above 10
                               the PE's scaled copy (raw*gain/8) overflows.   */
#endif
#ifndef LEVEL_SHIFT
#define LEVEL_SHIFT 16      /* per-field sum|x| >> this = VLMBeat's total level (AGC);
                               16 keeps the PE's AGC near its nominal gain 0x100   */
#endif
#ifndef BEAT_SHIFT
#define BEAT_SHIFT 8        /* per-field sum|x| >> this = VLMBeat's channel A/B levels.
                               The detector works in integers per call (avg 999:1/1000,
                               peak *998/1000); at >> 16 the levels (~60) were too small:
                               avg stayed 0, the peak fell 1 unit a call, noise counted
                               as beats and the tempo lock never held */
#endif
#ifdef SURVEY
#define AUTO_US 3000000L
#else
#define AUTO_US 15000000L
#endif

static VLMEnv env;
static long audioWin[256] __attribute__((aligned(16)));   /* 2 x 128 longs */

/* ---- host-file diagnostics (Nuance maps paths to the .cof's folder) --- */
#ifndef LOG_NAME
#define LOG_NAME "vlm2log.txt"
#endif
#ifdef TEST_LOG                                 /* test runs must not touch the user's log */
#undef LOG_NAME
#define LOG_NAME "testlog.txt"
#endif
static int logfd = -1;
static void logf(const char *fmt, ...)
{
    char buf[256];
    int err, n;
    va_list ap;
    if (logfd < 0) {
        logfd = _FileOpen(LOG_NAME, O_WRONLY | O_CREAT | O_TRUNC, 0666, &err);
        if (logfd < 0) return;
    }
    va_start(ap, fmt);
    n = vsprintf(buf, fmt, ap);
    va_end(ap);
    _FileWrite(logfd, buf, n, &err);
}

#if defined(SURVEY) || defined(DUMP_FRAMES) || defined(DUMP_EVERY)
static void dump_frame(long fb, long n)
{
    char name[32];
    int err, fd;
    sprintf(name, "frame%04ld.raw", n);
    fd = _FileOpen(name, O_WRONLY | O_CREAT | O_TRUNC, 0666, &err);
    if (fd < 0) { logf("dump %s failed err=%d\n", name, err); return; }
    _FileWrite(fd, (char *)fb, FB_SIZE, &err);
    _FileClose(fd, &err);
    logf("dumped %s from %08lx (effect %ld)\n", name, fb, PE_CUR_EFFECT);
}
#endif

/* ---- runtime patching of PE call targets ------------------------------ */
/* Aries `mv_s #imm32,rN` = 32-bit prefix + 16-bit op.
 *   prefix = 0x88000000 | imm[31:20] << 15 | imm[19:5];   op[4:0] = imm[4:0]
 * `addr` is the address of the prefix word (as printed by vmdisasm). */
static void patch_mvs_imm(unsigned long addr, unsigned long imm)
{
    volatile unsigned short *p = (volatile unsigned short *)addr;
    unsigned long prefix = 0x88000000UL | (((imm >> 20) & 0xfff) << 15) | ((imm >> 5) & 0x7fff);
    p[0] = (unsigned short)(prefix >> 16);
    p[1] = (unsigned short)prefix;
    p[2] = (unsigned short)((p[2] & ~0x1f) | (imm & 0x1f));
}

/* replacement for HAL slot 0x80006160: copy n bytes MPE3-local -> system RAM */
static void hal_write(long src, long dst, long n)
{
    memcpy((void *)dst, (void *)src, n);
}

#ifdef DUAL_MPE
#ifndef HELPER
#define HELPER 1                         /* second renderer MPE (see below: not 0 in Nuance) */
#endif
static long dualPending;                 /* a renderer replied; frame done once both idle */
/* an idle renderer kernel polls its packet flag at 203000a6..203000ae (in every
 * overlay image: the kernel is the same 0x4dc bytes at the start of each) */
static int renderer_idle(int mpe)
{
    unsigned long pc = (unsigned long)_MPEReadRegister(mpe, (void *)0x20500070);   /* pcexec */
    return pc >= 0x203000a6UL && pc < 0x203000b2UL;
}
#endif

/* replacement for PE IRAM routine 0x203009c8(target, packet, comminfo) */
static void pe_comm_send(long target, long *packet, long info)
{
#ifdef DUAL_MPE
    if (target == 2)                     /* the frame packet goes to both renderers */
        _CommSendInfo(HELPER, (int)info, packet);
#endif
    _CommSendInfo((int)target, (int)info, packet);
}

#ifdef DUAL_MPE
/* -DDUAL_MPE: render on two MPEs, HELPER (default MPE1) and MPE2.
 * The kernel splits the frame into 32-row bands when header +0x24 (number of MPEs,
 * the third argument of the geometry routine 805d7f20) is 2: the band set is
 * configa >> 9, i.e. 0 for MPE0/1 and 1 for MPE2/3.  Overlays 4, 6 and 10 clip
 * to their bands.  The renderer was written for MPE0 + MPE2: overlays 2, 7, 8 and 9
 * (gradient table, ray and figure lists, colour oscillators) return at once on MPE0
 * (common routine 203005e6) and MPE0 replies 0xBAAA0000 instead of 0x0000BABE.
 * MPE0 isn't free, though: on the N501 it runs the audio DSP (presumably why the PE
 * passes 1), and in Nuance it is the media MPE running the mini-BIOS, which does the
 * file I/O; MPERun on it sends the mini-BIOS a start packet (mpe_alloc.cpp).  Loading
 * the kernel over it stopped the log and the renderer never started.  With MPE1,
 * overlays 2, 7, 8 and 9 run on both renderers; both compute the same values.
 * Three renderer bugs that a single band hides must be fixed for two MPEs:
 * dual_patch_feedback (overlay 5), dual_patch_layers (overlay 1) and
 * dual_patch_bandheight (overlays 4 and 10).
 * VLMInit's MPEStop / MPELoad / MPERun calls on MPE2 are repeated for HELPER. */
typedef long (*fn4)(long, long, long, long);
static long dual_mpe_stop(long mpe)
{
    if (mpe == 2) ((fn1)0x80000340)(HELPER);
    return ((fn1)0x80000340)(mpe);
}
static long dual_mpe_load(long mpe, long dest, long src, long size)
{
    if (mpe == 2) ((fn4)0x80000388)(HELPER, dest, src, size);
    return ((fn4)0x80000388)(mpe, dest, src, size);
}
static long dual_mpe_run(long mpe, long entry)
{
    if (mpe == 2) ((fn2)0x80000348)(HELPER, entry);
    return ((fn2)0x80000348)(mpe, entry);
}

/* The kernel's band loop hands each band to the overlays as (end << 16 | start)
 * with an inclusive end row (start + height - 1, at 203001da), and the layer
 * overlays clip that way (e.g. overlay 1 at 20300bc0), but the feedback overlay 5
 * clips to an exclusive end: height = yend - y0 (20300792..203007aa), with
 * yend = end << 16 (20300748).  With one MPE the only band is the whole frame, so
 * the feedback never draws the bottom row (row 119 is black in the stock renderer
 * too); with two every 32-row band loses its last row, which the feedback then
 * smears into stripes.  The fix makes yend (end + 1) << 16, in the same space:
 *   20300748  asl #-16,r31 (33f0)  ->  add #1,r31   (043f)
 *   2030074e  nop          (8100)  ->  asl #-16,r31 (33f0)   (the ld_s's delay slot)
 * applied to every overlay image that has overlay 5's code there (overlay 5 itself,
 * and the sharp feedback copy, overlay 12, if the bank has it).  The load table at
 * bank header +0x10 lists the images, 32 bytes each, code first, until an entry not
 * loaded to 0x20300000.  Returns the number of images patched. */
static int dual_patch_feedback(long blob)
{
    static const unsigned short sig[5] = { 0x33b0, 0x33f0, 0x95e1, 0xb240, 0x0000 };
    unsigned char *b = (unsigned char *)blob;
    unsigned long *lt = (unsigned long *)(b + *(unsigned long *)(b + 0x10));
    int n = 0, i;
    for (; lt[1] == 0x20300000UL; lt += 8) {
        volatile unsigned short *op = (volatile unsigned short *)(b + lt[0] + 0x746);
        if (lt[2] < 0x750) continue;
        for (i = 0; i < 4 && op[i] == sig[i]; i++) ;
        if (i < 4 || op[4] != 0x8100) continue;
        op[1] = 0x043f;                  /* 20300748: add #1,r31 */
        op[4] = 0x33f0;                  /* 2030074e: asl #-16,r31 */
        n++;
    }
    return n;
}

/* Overlay 1's variant 3 (layer with a border, tag 0010.03xx, 22 effects) draws the
 * border's four edges by rewriting record words 0 and 1 (the area, at 0x20100080/84)
 * for each edge (203006a2..203006f8, via 20300704), and leaves the last edge there.
 * The record is loaded once per frame and the handler runs once per band: harmless
 * with one band, but with two MPEs bands 2-4 of each drew from the wrong area
 * (alternating scanlines at the bottom of effects 7, 8, 24-30).  At 203006fc the
 * original area is back in r4-r7 (pop v1), so the epilogue (pop v0,rz / nop /
 * rts,nop at 203006fe) becomes a branch to a stub that writes words 0 and 1 back
 * (the same instructions as 20300706..20300716) and then runs that epilogue.  The
 * stub sits at 2030072a, in dead code after the unconditional lbra at 20300726
 * (nothing branches into 2030072a..2030074f).  Returns the number patched. */
static int dual_patch_layers(long blob)
{
    static const unsigned char epi[8]  = { 0xe1,0x40, 0x81,0x00, 0xf2,0x31, 0xe1,0x20 };
    static const unsigned char dead[4] = { 0x08,0x81, 0x92,0x3f };
    static const unsigned char bra[4]  = { 0x92,0x36, 0xb8,0x00 };  /* bra $2030072a,nop */
    unsigned char *b = (unsigned char *)blob;
    unsigned long *lt = (unsigned long *)(b + *(unsigned long *)(b + 0x10));
    int n = 0;
    for (; lt[1] == 0x20300000UL; lt += 8) {
        unsigned char *img = b + lt[0];
        if (lt[2] < 0x750 || memcmp(img + 0x6fe, epi, 8) || memcmp(img + 0x72a, dead, 4)
            || img[0x706] != 0x98 || img[0x707] != 0xa0)
            continue;
        memcpy(img + 0x72a, img + 0x706, 0x14);     /* store words 0 and 1 */
        memcpy(img + 0x73e, img + 0x6fe, 6);        /* pop v0,rz / nop / rts,nop */
        memcpy(img + 0x6fe, bra, 4);
        n++;
    }
    return n;
}

/* Overlays 4 and 10 (31.xx04: effects 100, 101, 112-121, 131, 139, 140; 31.xx0a:
 * effects 0-23) clip their plots to the bands themselves, comparing 16.16 y
 * coordinates with band start / end / stride computed from the band height at header
 * +0x20 (203004ec in overlay 4, 203005f2 in overlay 10; plot test at 20300d82..).
 * They take that height as 16.16, but the kernel's band loop and overlay 6 take it as
 * whole rows.  The geometry routine writes 0x00770000 with one MPE (119.0 in 16.16;
 * to the kernel just "more than the frame"), but plain 0x20 with two: 32 rows for the
 * kernel, 1/2048 of a row for overlays 4 and 10, which then drew nothing (flat frames).
 * The fix: their ld_s $20100020,r1 (9501 b240) becomes ld_w $20100022,r1 (9621 b140),
 * which loads the low half 0x0020 into the high half: 0x00200000 = 32.0 in 16.16.
 * Matched by the three loads that start the sequence (the kernel's third loads r3,
 * these r27).  Returns the number of images patched. */
static int dual_patch_bandheight(long blob)
{
    static const unsigned char seq[12] = { 0x95,0x01,0xb2,0x40, 0x94,0x62,0xb2,0x43, 0x95,0x3b,0xb2,0x40 };
    static const unsigned char ldw[4]  = { 0x96,0x21,0xb1,0x40 };
    unsigned char *b = (unsigned char *)blob;
    unsigned long *lt = (unsigned long *)(b + *(unsigned long *)(b + 0x10));
    unsigned long o;
    int n = 0;
    for (; lt[1] == 0x20300000UL; lt += 8) {
        unsigned char *img = b + lt[0];
        for (o = 0x4dc; o + 12 <= lt[2]; o += 2)
            if (!memcmp(img + o, seq, 12)) { memcpy(img + o, ldw, 4); n++; break; }
    }
    return n;
}
#endif

/* replacement for PE background housekeeping poll 0x805abfe0 (HAL/I2C/front
 * panel; never returns under Nuance's stub HAL) called from the VLM controller */
static void pe_nop(void)
{
}

static long time_us(void)
{
    long s = 0, us = 0;
    _TimeElapsed(&s, &us);
    return s * 1000000L + us;
}

/* The PE's clock (env +0x1c) ticks at 90 kHz, not 1 MHz: on the N501 it reads a
 * counter at 0x20100800 that an MPE3 timer interrupt (20300ad4) adds 1 to, with the
 * timer period set to 600 counts (0x257 + 1) of the 54 MHz clock -- the MPEG 90 kHz
 * system clock.  The PE's constants are in these ticks: VLMBeat's tempo is
 * 5400000 / interval = BPM, its refractory 27000 = 0.3 s, the AGC runs every
 * 90000 = 1 s, the renderer timeout is 450000 = 5 s.  Fed microseconds (as before),
 * the tempo came out as BPM / 11, its integer smoothing stuck far below it and the
 * beat lock never held.  -DPE_CLOCK_US restores the old microsecond clock.
 * Wraps after 2^31 / 90000 s, about 6.6 hours. */
static long pe_clock(void)
{
#ifdef PE_CLOCK_US
    return time_us();
#else
    long s = 0, us = 0;
    _TimeElapsed(&s, &us);
    return s * 90000L + us * 9 / 100;
#endif
}

static void patch_pe(void)
{
    /* sub_805d800a: mv_s #$80006160,r11 */
    patch_mvs_imm(0x805d8060, (unsigned long)hal_write);
    /* sub_805d8b1c (VLMTick): mv_s #$203009c8,r4 (packet to renderer) */
    patch_mvs_imm(0x805d8d3a, (unsigned long)pe_comm_send);
    /* sub_805aa9b6 sends a beat "click" sample to the audio DSP when param 7
     * (beat detect) is on; there is no audio DSP here, so drop it */
    patch_mvs_imm(0x805aa9ea, (unsigned long)pe_nop);
    /* sub_805d94b8 (VLM controller): mv_s #$805abfe0,r5 (PE housekeeping) */
    patch_mvs_imm(0x805d99fa, (unsigned long)pe_nop);
    /* PE printf -> rts,nop */
    *(volatile unsigned short *)0x805fb600 = 0xf231;
#ifdef VLM_ZOOM
    /* render zoom passed to the geometry routine 805d7f20 (see FULL_RES) */
    patch_mvs_imm(0x805d8164, VLM_ZOOM);      /* VLMInit: mv_s #$00020001,r0 */
    patch_mvs_imm(0x805d8c4e, VLM_ZOOM);      /* VLMTick: mv_s #$00020001,r0 */
#endif
#ifdef DUAL_MPE
    /* number of rendering MPEs for 805d7f20: mv_s #1,r2 (dc41) -> mv_s #2,r2 (dc42) */
    *(volatile unsigned short *)0x805d8182 = 0xdc42;   /* VLMInit */
    *(volatile unsigned short *)0x805d8c62 = 0xdc42;   /* VLMTick */
    patch_mvs_imm(0x805d8204, (unsigned long)dual_mpe_stop);   /* VLMInit: MPEStop */
    patch_mvs_imm(0x805d8230, (unsigned long)dual_mpe_load);   /* VLMInit: MPELoad (x2) */
    patch_mvs_imm(0x805d826c, (unsigned long)dual_mpe_run);    /* VLMInit: MPERun */
#endif
}

/* ---- display ------------------------------------------------------------
 * Direct mode (patched Nuance, host feature bit 0): the main channel shows the
 * VLM framebuffer itself, 176x120 of each 360-wide buffer (no copy); the
 * OSD is a separate overlay channel (OSD_W wide, 32bpp YCrCbA: alpha byte =
 * transparency, all-zero pixels transparent), double-buffered.
 * Copy mode (stock Nuance, which ignores the DMA-flags stride): each finished
 * 176x120 area is packed into DISP_BASE and the OSD is drawn into the copy. */
#ifndef VLM_SRC_W
#define VLM_SRC_W    VLM_W                /* VLM draws 176x120; the PE showed 180 (4 black
                                             columns, in TV overscan). -DVLM_SRC_W=180 for that
                                             (360 with FULL_RES) */
#endif
#define OSD_W        184                  /* multiple of 8 for the DMA flags */
#define OSD_H        120                  /* the OSD channel stays 176x120 at any render size */
#define OSD_SRC_W    176
#define OSD_DMAFLAGS 0x0017c040           /* 184 wide, 32bpp */
#define OSD_SIZE     (OSD_W * OSD_H * 4)
#define OSD_BASE     DISP_BASE            /* the copy buffers are unused in direct mode */
static int directVideo;
/* ---- on-screen display (OSD) ------------------------------------------- */
#define OSD_LINES 4                       /* line 3: analog stick, once it moves */
#define OSD_TIMED 0                       /* shown for OSD_US after a change */
#define OSD_ON    1
#define OSD_OFF   2
#define OSD_US    4000000L
#define AB_DELAY_US 900000L    /* A/B held: delay before the effect starts stepping */
#define AB_RATE_US  250000L    /* A/B held: time between steps */
static char osdText[OSD_LINES][40];
static int  osdMode = OSD_TIMED;
static long osdUntil;
static long time_us(void);
static void osd_draw(long dst);

static int dispCur;
static void show_frame(long fb)
{
    long dst = DISP_BASE + dispCur * DISP_SIZE;
    int y;
    if (directVideo) {
        _VidChangeBase(VID_CHANNEL_MAIN, FB_DMAFLAGS, (void *)fb);
        return;
    }
    for (y = 0; y < VLM_H; y++)
        memcpy((void *)(dst + y * VLM_W * 4), (void *)(fb + y * SCREEN_W * 4), VLM_W * 4);
    if (osdMode == OSD_ON || (osdMode == OSD_TIMED && time_us() < osdUntil))
        osd_draw(dst);
    _VidChangeBase(VID_CHANNEL_MAIN, DISP_DMAFLAGS, (void *)dst);
    dispCur ^= 1;
}

/* ---- status bars (visible until VLM draws its first frame) ------------ */
static void fill_fb(long base, unsigned long color, int y0, int y1)
{
    volatile unsigned long *p = (volatile unsigned long *)base + y0 * SCREEN_W;
    int n = (y1 - y0) * SCREEN_W;
    while (n--) *p++ = color;
}
static void status(int stage, unsigned long color)
{
    int y = 8 + stage * 12;
    fill_fb(FB_BASE, color, y, y + 8);
}
#define C_RED    0x51f05a00
#define C_GREEN  0x91223600
#define C_BLUE   0x296ef000
#define C_WHITE  0xeb808000

/* ---- built-in test signal: 120 BPM kick + bass + hats ------------------ */
static short sinetab[256];
static unsigned long noise = 0x12345678;
static long sampleClock;

static void init_sine(void)
{
    /* integer sine via rotation recurrence (no FPU on the MPEs) */
    long c = 32767, s = 0, i;
    for (i = 0; i < 256; i++) {
        long nc, ns;
        sinetab[i] = (short)s;
        nc = (c * 32758 - s * 804) >> 15;
        ns = (s * 32758 + c * 804) >> 15;
        c = nc; s = ns;
    }
}

static long synth_sample(void)
{
    long t = sampleClock++;
    long beatPos = t % 22050;                       /* 2 beats/sec at 44.1k */
    long env1 = beatPos < 4000 ? (4000 - beatPos) : 0;
    long kick = (sinetab[((beatPos * (60 + env1 / 50)) >> 8) & 255] * env1) / 4000;
    long bass = sinetab[(t * 55 * 256 / 44100) & 255] / 4;
    long hp = (t + 11025) % 22050, hat = 0;
    noise = noise * 1103515245UL + 12345;
    if (hp < 1500) hat = ((long)((noise >> 16) & 0x3fff) - 0x2000) * (1500 - hp) / 1500;
    return (kick + bass + hat) / 2;
}

/* ---- WAV source (vlm2.wav next to the .cof; 16-bit PCM, mono or stereo) */
static int wavfd = -1, wavCh = 2;
static long wavData, wavLen, wavPos, wavRate = 44100;
static unsigned char wavBuf[1600 * 4];

static unsigned long le32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned long)p[3] << 24); }
static int le16s(const unsigned char *p) { return (short)(p[0] | (p[1] << 8)); }

static void wav_open(void)
{
    unsigned char h[12], ck[8], fmt[16];
    int err;
    long off = 12;
    wavfd = _FileOpen("vlm2.wav", O_RDONLY, 0, &err);
    if (wavfd < 0) { logf("no vlm2.wav (err %d): using built-in test signal\n", err); return; }
    _FileRead(wavfd, (char *)h, 12, &err);
    if (memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) goto bad;
    for (;;) {                                   /* walk chunks to fmt / data */
        if (_FileRead(wavfd, (char *)ck, 8, &err) != 8) goto bad;
        off += 8;
        if (!memcmp(ck, "fmt ", 4)) {
            _FileRead(wavfd, (char *)fmt, 16, &err);
            if (le16s(fmt) != 1 || le16s(fmt + 14) != 16) goto bad;
            wavCh = le16s(fmt + 2);
            wavRate = le32(fmt + 4);
            _FileLseek(wavfd, off + ((le32(ck + 4) + 1) & ~1), 0, &err);
        } else if (!memcmp(ck, "data", 4)) {
            wavData = off; wavLen = le32(ck + 4); wavPos = 0;
            logf("vlm2.wav: %ld Hz, %d ch, %ld bytes of PCM\n", wavRate, wavCh, wavLen);
            return;
        } else {
            _FileLseek(wavfd, off + ((le32(ck + 4) + 1) & ~1), 0, &err);
        }
        off += (le32(ck + 4) + 1) & ~1;
    }
bad:
    logf("vlm2.wav: not 16-bit PCM WAV, using test signal\n");
    _FileClose(wavfd, &err);
    wavfd = -1;
}

/* read n frames into L/R arrays, looping at end of file */
static void wav_read(short *L, short *R, long n)
{
    int err, bpf = wavCh * 2;
    long got = 0;
    while (got < n) {
        long want = n - got, bytes, i;
        if (want * bpf > (long)sizeof(wavBuf)) want = sizeof(wavBuf) / bpf;
        if (wavPos + want * bpf > wavLen) want = (wavLen - wavPos) / bpf;
        if (want <= 0) { wavPos = 0; _FileLseek(wavfd, wavData, 0, &err); continue; }
        bytes = _FileRead(wavfd, (char *)wavBuf, want * bpf, &err);
        if (bytes <= 0) { wavPos = 0; _FileLseek(wavfd, wavData, 0, &err); continue; }
        want = bytes / bpf;
        for (i = 0; i < want; i++) {
            L[got + i] = le16s(wavBuf + i * bpf);
            R[got + i] = wavCh > 1 ? le16s(wavBuf + i * bpf + 2) : L[got + i];
        }
        wavPos += want * bpf;
        got += want;
    }
}

/* ---- sample history: everything decoded so far, for the visualiser ----- */
#define HIST_FRAMES 16384                        /* power of two, ~370 ms at 44.1k */
#define HIST_MASK   (HIST_FRAMES - 1)
static short histL[HIST_FRAMES], histR[HIST_FRAMES];
static long  histW;                              /* total frames produced */

static void produce(long n)
{
    while (n > 0) {
        long i = histW & HIST_MASK, k = n;
        if (k > HIST_FRAMES - i) k = HIST_FRAMES - i;
        if (wavfd >= 0) wav_read(histL + i, histR + i, k);
        else { long j; for (j = 0; j < k; j++) histL[i + j] = histR[i + j] = (short)synth_sample(); }
#ifdef ATTEN
        { long j; for (j = 0; j < k; j++) { histL[i + j] >>= ATTEN; histR[i + j] >>= ATTEN; } }
#endif
        histW += k;
        n -= k;
    }
}

/* ---- audio output through the NUON audio DMA buffer ---------------------
 * Nuance's model (src/NuanceMain.cpp, NuonEnvironment::TryPushAudioPeriod):
 * whenever the HALF/WRAP enable bits in the channel mode differ from those at
 * the previous push, and the host ring has room, it copies one half of the
 * DMA buffer (first half if ENABLE_HALF_INT is set, else second) to the host
 * and raises kIntrAudio (intsrc bit 27).  We poll that bit instead of using
 * an ISR, refill the half that was just taken and arm the other one.
 * Buffer format: big-endian 16-bit L,R interleaved.                      */
#define AOUT_HALF   1024                         /* frames per half (4 KB)  */
#define AOUT_MODE   (0x0000 /*STREAM_TWO_16_BIT*/ | 0x0080 /*BUFFER_SIZE_8K*/ | 0x0001 /*ENABLE_AUDIO_DMA*/)
#define AOUT_HALF_INT 0x0200
#define AOUT_WRAP_INT 0x0100
#define INTR_AUDIO_BIT (1UL << 27)               /* kIntrAudio */
#ifndef AV_LATENCY_MS
#define AV_LATENCY_MS 120                        /* host ring (4 periods) + device buffer */
#endif

static short aoutBuf[2 * AOUT_HALF * 2] __attribute__((aligned(16)));
static int   aoutOn, aoutArmed;                  /* armed half: 0 first, 1 second */
static long  aoutPushes, aoutPushedFrames, aoutPushTime, aoutStartTime;

static unsigned long rd_intsrc(void) { unsigned long x; __asm__ volatile("ld_s intsrc,%0" : "=r"(x)); return x; }
static void clr_intsrc(unsigned long m) { __asm__ volatile("st_s %0,intclr" : : "r"(m)); }

static long rate_flag(long hz)
{
    switch (hz) {
    case 44100: return 1 << 0;  case 88200: return 1 << 1;  case 22050: return 1 << 2;
    case 48000: return 1 << 4;  case 96000: return 1 << 5;  case 24000: return 1 << 6;
    case 32000: return 1 << 8;  case 64000: return 1 << 9;  case 16000: return 1 << 10;
    }
    return 0;
}

/* copy the next AOUT_HALF produced frames into half h of the DMA buffer */
static void aout_fill(int h)
{
    short *d = aoutBuf + h * AOUT_HALF * 2;
    long i, s = histW;
    produce(AOUT_HALF);
    for (i = 0; i < AOUT_HALF; i++) {
        long k = (s + i) & HIST_MASK;
        d[2 * i]     = histL[k];
        d[2 * i + 1] = histR[k];
    }
}

static void aout_init(void)
{
#ifndef NO_AUDIO_OUT
    long rate = wavfd >= 0 ? wavRate : 44100, flag = rate_flag(rate);
    if (!flag) { logf("audio out: %ld Hz not a NUON rate, visuals only\n", rate); return; }
    if (!(_AudioQuerySampleRates() & flag)) { logf("audio out: %ld Hz not offered\n", rate); return; }
    clr_intsrc(INTR_AUDIO_BIT);
    aout_fill(0);
    aout_fill(1);
    aoutArmed = 0;
    _AudioSetSampleRate(flag);
    _AudioSetDMABuffer(aoutBuf);
    _AudioSetChannelMode(AOUT_MODE | AOUT_HALF_INT);   /* first push takes half 0 */
    aoutOn = 1;
    aoutStartTime = aoutPushTime = time_us();
    logf("audio out: %ld Hz, %d-frame halves, mode %04x\n", rate, AOUT_HALF, AOUT_MODE | AOUT_HALF_INT);
#endif
}

/* call often: services one push if the host took a half since last time */
static void aout_service(void)
{
    if (!aoutOn) return;
    if (!(rd_intsrc() & INTR_AUDIO_BIT)) {
        if (aoutPushes == 0 && time_us() - aoutStartTime > 1500000L) {
            aoutOn = 0;                          /* no host audio: video-paced fallback */
            logf("audio out: no pushes from Nuance after 1.5 s, visuals only\n");
        }
        return;
    }
    clr_intsrc(INTR_AUDIO_BIT);
    aoutPushTime = time_us();
    aoutPushes++;
    aoutPushedFrames += AOUT_HALF;
    aout_fill(aoutArmed);                        /* the half the host just took */
    aoutArmed ^= 1;
    _AudioSetChannelMode(AOUT_MODE | (aoutArmed ? AOUT_WRAP_INT : AOUT_HALF_INT));
}

/* ---- per-effect scale table (tuned live with L/R and C-left/C-right) ----- */
#define MAX_EFFECTS 256
static signed char sampleShiftTab[MAX_EFFECTS], levelShiftTab[MAX_EFFECTS];
static int curSampleShift = SAMPLE_SHIFT, curLevelShift = LEVEL_SHIFT;

static void scale_defaults(void)
{
    int i;
    for (i = 0; i < MAX_EFFECTS; i++) { sampleShiftTab[i] = SAMPLE_SHIFT; levelShiftTab[i] = LEVEL_SHIFT; }
}

/* vlm2scale.txt: lines "effect sampleShift levelShift"; '#' starts a comment */
static void scale_load(void)
{
    static char buf[4096];
    int err, fd, n, i = 0, cnt = 0;
    fd = _FileOpen("vlm2scale.txt", O_RDONLY, 0, &err);
    if (fd < 0) return;
    n = _FileRead(fd, buf, sizeof(buf) - 1, &err);
    _FileClose(fd, &err);
    if (n <= 0) return;
    buf[n] = 0;
    while (i < n) {
        long v[3]; int k = 0;
        if (buf[i] == '#') { while (i < n && buf[i] != '\n') i++; continue; }
        while (i < n && buf[i] != '\n' && k < 3) {
            if (buf[i] >= '0' && buf[i] <= '9') {
                long x = 0;
                while (i < n && buf[i] >= '0' && buf[i] <= '9') x = x * 10 + (buf[i++] - '0');
                v[k++] = x;
            } else i++;
        }
        while (i < n && buf[i] != '\n') i++;
        i++;
        if (k == 3 && v[0] < MAX_EFFECTS && v[1] <= 16 && v[2] >= 8 && v[2] <= 20) {
            sampleShiftTab[v[0]] = (signed char)v[1];
            levelShiftTab[v[0]]  = (signed char)v[2];
            cnt++;
        }
    }
    logf("vlm2scale.txt: %d per-effect entries loaded\n", cnt);
}

static int scale_save(void)
{
    static char buf[4096];
    int err, fd, i, n, cnt = 0;
    n = sprintf(buf, "# vlm2run per-effect scale: effect sampleShift levelShift\n"
                     "# defaults: sampleShift %d levelShift %d (entries equal to both are omitted)\n",
                SAMPLE_SHIFT, LEVEL_SHIFT);
    for (i = 0; i < MAX_EFFECTS && n < (int)sizeof(buf) - 32; i++)
        if (sampleShiftTab[i] != SAMPLE_SHIFT || levelShiftTab[i] != LEVEL_SHIFT) {
            n += sprintf(buf + n, "%d %d %d\n", i, sampleShiftTab[i], levelShiftTab[i]);
            cnt++;
        }
    fd = _FileOpen("vlm2scale.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666, &err);
    if (fd < 0) return -1;
    _FileWrite(fd, buf, n, &err);
    _FileClose(fd, &err);
    return cnt;
}

/* ---- Jaguar VLM spectrum (ib2's DSP FFT, iandsp.das) ---------------------
 * Port of VLM_PC src/core/ianfft.c: every 7th sample, mono 12-bit, 256-point
 * fixed-point FFT, 128 magnitudes |re|+|im|.  VLM-2's band analysis
 * (805d90ee: bands [0,3,12,18,25,30,40,56] with rising weights) reads the
 * first half of the window like FFT bins, so window mode 1 puts this spectrum
 * there and the mono waveform in the second half. */
#ifndef WIN_MODE
#define WIN_MODE 1          /* 1 = spectrum + mono waveform (default), 0 = L/R waveform */
#endif
#ifndef SPEC_SHIFT
#define SPEC_SHIFT 0
#endif
#define FFT_DECIM 7
static int winMode = WIN_MODE, specShift = SPEC_SHIFT;
static long imul16(long a, long b) { return (long)(short)a * (long)(short)b; }
static long wmul(long x, long w) { return (imul16(w, x >> 15) << 15) + imul16(w, (long)(((unsigned long)x << 17) >> 17)); }
static void ian_fft(const long *in, long *mag)
{
    static const long stepC[8] = {-256, 0, 0xB5, 0xEC, 0xFB, 0xFF, 0xFF, 0x100};
    static const long stepS[8] = {0, -255, -181, -98, -50, -25, -13, -6};
    static long re[256], im[256];
    int i, b, stage;
    for (i = 0; i < 256; i++) {
        int r = 0;
        for (b = 0; b < 8; b++) r |= ((i >> b) & 1) << (7 - b);
        re[i] = in[r];
        im[i] = 0;
    }
    for (stage = 1; stage <= 8; stage++) {
        long c = 0x100, s = 0, sc = stepC[stage - 1], ss = stepS[stage - 1];
        int span = 1 << stage, half = span >> 1, j, q;
        for (j = 0; j < half; j++) {
            long c0;
            for (q = j; q < 256; q += span) {
                int p = q + half;
                long tr = (wmul(re[p], c) - wmul(im[p], s)) >> 8;
                long ti = (wmul(im[p], c) + wmul(re[p], s)) >> 8;
                long qr = re[q], qi = im[q];
                re[p] = qr - tr; im[p] = qi - ti;
                re[q] = qr + tr; im[q] = qi + ti;
            }
            c0 = c;
            c = (imul16(c, sc) - imul16(s, ss)) >> 8;
            s = (imul16(s, sc) + imul16(c0, ss)) >> 8;
        }
    }
    for (i = 0; i < 128; i++)
        mag[i] = (re[i] < 0 ? -re[i] : re[i]) + (im[i] < 0 ? -im[i] : im[i]);
}
static long ian_mono(int l, int r)
{
    long sl = ((long)l << 16) >> 20, sr = ((long)r << 16) >> 20;
    return (sl + sr) >> 1;
}
/* spectrum of the 256 * FFT_DECIM frames ending at play -> win[0..127] */
static void spectrum_at(long play, long *win)
{
    static long in[256];
    int i;
    for (i = 0; i < 256; i++) {
        long k = (play - (256 - i) * FFT_DECIM) & HIST_MASK;
        in[i] = ian_mono(histL[k], histR[k]);
    }
    ian_fft(in, win);
    for (i = 0; i < 128; i++) win[i] <<= specShift;
}

/* ---- live audio injection (patched Nuance, src/liveaudio.cpp) -------------
 * Mailbox at 0x80700000 (free RAM between the PE image and the stack): the app
 * writes magic/version/ring size; the host streams what the PC is playing
 * (WASAPI loopback) as big-endian int16 L,R frames into the ring and publishes
 * a monotonic write count, its sample rate and a state word. */
#define LIVE_MAILBOX  0x80700000
#define LIVE_MAGIC    0x564c4d41                 /* 'VLMA' */
#define LIVE_FRAMES   16384                      /* ring: 64 KB at mailbox + 0x40 */
#define LIVE_HDR(i)   (((volatile unsigned long *)LIVE_MAILBOX)[i])
#define LIVE_RING     ((volatile short *)(LIVE_MAILBOX + 0x40))
static int  liveOn;
static long liveRate;
static unsigned long liveRead;

/* ask the host for live audio; wait a few fields for it to start */
static void live_init(void)
{
#ifndef NO_LIVE
    int i;
    for (i = 1; i < 16; i++) LIVE_HDR(i) = 0;
    LIVE_HDR(1) = 1;
    LIVE_HDR(2) = LIVE_FRAMES;
    LIVE_HDR(0) = LIVE_MAGIC;
    for (i = 0; i < 12 && LIVE_HDR(5) == 0; i++) _VidSync(1);
    directVideo = (LIVE_HDR(7) & 1) != 0;   /* patched Nuance honours the DMA stride */
#ifdef COPY_VIDEO
    directVideo = 0;
#endif
    if (LIVE_HDR(5) == 1 && LIVE_HDR(4) >= 8000 && LIVE_HDR(4) <= 192000) {
        liveOn = 1;
        liveRate = LIVE_HDR(4);
        liveRead = LIVE_HDR(3);
        logf("live audio: %ld Hz from the host (%s)\n", liveRate, LIVE_HDR(6) == 2 ? "capture" : "loopback");
        kprintf("VLM2 live audio %ld Hz (%s)\n", liveRate, LIVE_HDR(6) == 2 ? "capture" : "loopback");
    } else {
        logf("live audio: not available (state %ld), using %s\n", LIVE_HDR(5),
             wavfd >= 0 ? "vlm2.wav" : "the test signal");
        LIVE_HDR(0) = 0;                         /* withdraw the request */
    }
#endif
}

/* append the frames the host wrote since last time to the history */
static void live_pull(void)
{
    unsigned long w = LIVE_HDR(3), n = w - liveRead;
    if (n > LIVE_FRAMES - 1024) {                /* fell behind: keep the newest */
        liveRead = w - 4096;
        n = 4096;
    }
    while (n--) {
        long i = histW & HIST_MASK, k = (liveRead++ & (LIVE_FRAMES - 1)) * 2;
        histL[i] = LIVE_RING[k];
        histR[i] = LIVE_RING[k + 1];
        histW++;
    }
}

/* fill the 2 x 128 window and compute beat levels for this field.
 * With audio out, the window follows the estimated playback position so the
 * visuals match what is heard; otherwise one field of audio is produced. */
static long bassLevel;                           /* sum |bass| over the last field */
static void feed_audio(long *lvlA, long *lvlB)
{
    long i, a = 0, b = 0, play;
    static long lp1, lp2, bassPlay;               /* two one-pole low-passes (~110 Hz at 44.1 kHz) */
    long bass = 0;
    long rate = liveOn ? liveRate : wavfd >= 0 ? wavRate : 44100;
    long perField = rate / 60;                   /* NTSC field */
    if (perField > 2048) perField = 2048;
    if (perField < 128) perField = 128;
    if (liveOn) {
        live_pull();
        play = histW;
    } else if (aoutOn) {
        long us = time_us() - aoutPushTime, el;
        if (us > 200000L) us = 200000L;
        el = us * (rate / 100) / 10000;
        if (el > AOUT_HALF) el = AOUT_HALF;
        play = aoutPushedFrames + el - AV_LATENCY_MS * rate / 1000;
        if (play > histW) play = histW;
        if (play < histW - HIST_FRAMES + 4096) play = histW - HIST_FRAMES + 4096;
    } else {
        produce(perField);
        play = histW;
    }
    for (i = play - perField; i < play; i++) {
        long l = histL[i & HIST_MASK], r = histR[i & HIST_MASK];
        a += l < 0 ? -l : l;
        b += r < 0 ? -r : r;
    }
    /* bass band for the beat detector: run the filter over the samples not yet seen */
    if (play - bassPlay > 4096 || play < bassPlay) bassPlay = play - perField;
    for (i = bassPlay; i < play; i++) {
        long m = ((long)histL[i & HIST_MASK] + histR[i & HIST_MASK]) << 4;   /* 16-bit -> x16 headroom */
        lp1 += (m - lp1) >> 6;
        lp2 += (lp1 - lp2) >> 6;
        if (i >= play - perField) bass += (lp2 < 0 ? -lp2 : lp2) >> 4;
    }
    bassPlay = play;
    bassLevel = bass;
    {
        int sh = curSampleShift;
        if (winMode == 1) {                      /* spectrum + mono waveform */
            spectrum_at(play, audioWin);
            for (i = 0; i < 128; i++) {
                long k = (play - 128 + i) & HIST_MASK;
                audioWin[128 + i] = (((long)histL[k] + histR[k]) >> 1) << sh;
            }
        } else
        for (i = 0; i < 128; i++) {              /* newest 128 samples -> window */
            long k = (play - 128 + i) & HIST_MASK;
            audioWin[i]       = (long)histL[k] << sh;
            audioWin[128 + i] = (long)histR[k] << sh;
        }
    }
    *lvlA = a;
    *lvlB = b;
}

/* ---- effect info: OSD text + kprintf/log line ---------------------------- */
#define OSD_COLOR 0xeb808000                    /* white in 32bpp YCrCb */

static unsigned long effect_flags(long n)
{
    unsigned char *blob = (unsigned char *)env.blob;
    unsigned long et = *(unsigned long *)(blob + 0x14);
    return *(unsigned long *)(blob + et + n * 16 + 8);
}

/* descriptor record tags, e.g. "31.0009 10.0101 31.050a" */
static void effect_tags(long n, char *out, int max)
{
    unsigned char *blob = (unsigned char *)env.blob;
    unsigned long et = *(unsigned long *)(blob + 0x14);
    unsigned long d = *(unsigned long *)(blob + et + n * 16);
    int len = 0, r;
    out[0] = 0;
    for (r = 0; r < 16 && len < max - 12; r++) {
        unsigned long t = *(unsigned long *)(blob + d + r * 64 + 0x3c);
        if (t == 0x800000ffUL) break;
        len += sprintf(out + len, "%s%lx.%04lx", r ? " " : "", t >> 16, t & 0xffff);
    }
}

/* DebugWS's LED font: digits ~16 px tall, ~9 px per character */
#define OSD_X     4
#define OSD_Y     3
#define OSD_PITCH 18
#define OSD_CW    9
#define OSD_BOX   0x10808050                    /* black, alpha (transparency) 0x50 */
static void osd_draw_into(long dst, int stride, long flags, int overlay)
{
    int i, w = 0, h, x, y, lines = 0;
    for (i = 0; i < OSD_LINES; i++) {
        int n = strlen(osdText[i]) * OSD_CW;
        if (n > w) w = n;
        if (n) lines = i + 1;
    }
    /* a dark box behind the text so it reads on bright effects: in the
     * overlay a half-transparent black, in the copy the pixels darkened */
    w += 2 * OSD_X;
    if (w > stride) w = stride;
    h = OSD_Y + lines * OSD_PITCH;
    for (y = 0; y < h; y++) {
        unsigned long *p = (unsigned long *)dst + y * stride;
        for (x = 0; x < w; x++) {
            if (overlay)
                p[x] = OSD_BOX;
            else {
                unsigned long Y = p[x] >> 24;
                p[x] = ((Y < 16 ? 16 : 16 + ((Y - 16) >> 2)) << 24) | 0x808000;
            }
        }
    }
    for (i = 0; i < OSD_LINES; i++)
        if (osdText[i][0])
            DebugWS(flags, (void *)dst, OSD_X, OSD_Y + i * OSD_PITCH, OSD_COLOR, osdText[i]);
}
static void osd_draw(long dst) { osd_draw_into(dst, VLM_W, DISP_DMAFLAGS, 0); }

/* direct mode: redraw the overlay OSD (called once per field) */
static void osd_update(void)
{
    static int shownLast = -1, cur, age;
    int vis = osdMode == OSD_ON || (osdMode == OSD_TIMED && time_us() < osdUntil);
    long buf;
    if (!directVideo) return;
    if (!vis && shownLast == 0) return;
    if (vis && shownLast == 1 && ++age < 15) return;   /* refresh 4x a second (gain) */
    age = 0;
    cur ^= 1;
    buf = OSD_BASE + cur * OSD_SIZE;
    memset((void *)buf, 0, OSD_SIZE);                  /* all transparent */
    if (vis) osd_draw_into(buf, OSD_W, OSD_DMAFLAGS, 1);
    _VidChangeBase(VID_CHANNEL_OSD, OSD_DMAFLAGS, (void *)buf);
    shownLast = vis;
}

/* direct mode: main channel = VLM framebuffer (180x120 of 360), OSD overlay */
static void video_direct_setup(void)
{
    static VidDisplay disp;
    static VidChannel mainCh, osdCh;
    memset((void *)OSD_BASE, 0, 2 * OSD_SIZE);
    memset(&disp, 0, sizeof(disp));
    _VidQueryConfig(&disp);
    memset(&mainCh, 0, sizeof(mainCh));
    mainCh.dmaflags = FB_DMAFLAGS;
    mainCh.base = (void *)FB_BASE;
    mainCh.dest_width = disp.dispwidth;
    mainCh.dest_height = disp.dispheight;
    mainCh.src_width = VLM_SRC_W;
    mainCh.src_height = VLM_H;
    osdCh = mainCh;
    osdCh.dmaflags = OSD_DMAFLAGS;
    osdCh.base = (void *)OSD_BASE;
    osdCh.src_width = OSD_SRC_W;
    osdCh.src_height = OSD_H;
    _VidConfig(&disp, &mainCh, &osdCh, 0);
    logf("video: direct %dx%d of %d-wide buffers, OSD overlay %dx%d, display %dx%d\n",
         VLM_SRC_W, VLM_H, SCREEN_W, OSD_SRC_W, OSD_H, disp.dispwidth, disp.dispheight);
}

static int autoHold;                             /* auto-advance paused */

/* Analog stick -> PE parameters 1 (X) and 2 (Y), raw -128..127; the parameter
 * programs apply the +-19 deadzone (op 10).  On the N501 the PE's input routine
 * 805d9f3a does this; the shim doesn't run the PE's main loop, so it does it here,
 * including that routine's beat-click rule: L+R held, stick Y past +0x4b (up) sets
 * parameter 7 to 1, past -0x4b to 0.
 * Without an analog controller (stock Nuance), pressing L and R together toggles
 * "D-pad = stick" (full deflection; the D-pad's own functions are off meanwhile). */
static int stickX, stickY, stickShown, dpadStick, beatClick = -1;
static long beatsA, beatsB;                     /* beats seen on channels A/B (log only) */
/* PE parameter 5 (kvlmBeatDetect) is a mask of the beat channels VLMBeat posts
 * detected beats to: at the end of VLMBeat, param[3] |= param[5] when a channel is
 * tempo-locked (0x80665210) and a beat fired (0x8062fdb4); the controller hands
 * param[3] to the analysis' beat channels (1 = A -> env[9], 2 = B -> env[10]),
 * which the effects' op 11/12 read.  0 = off, 1 = A, 2 = B (VLMInit's default),
 * 3 = both.  These are the player's "RAQ" (Rhythm Acquisition) settings: RAQ 1 =
 * channel A (the effects mostly kick feedback decay / colour with it), RAQ 2 =
 * channel B (mostly ray-burst geometry); Manual and Rock/Pop use RAQ 2, Techno
 * RAQ 1, Chill Out and Classical beat detection off.  D-pad down cycles
 * off -> RAQ 1 -> RAQ 2 -> off. */
static long beatDetect;
static void stick_update(unsigned long btn, unsigned long press)
{
    int analog = (_Controller[1].properties & CTRLR_ANALOG1) != 0;
    int both = (btn & (JOY_L | JOY_R)) == (JOY_L | JOY_R);
    int x = analog ? _Controller[1].d1.xAxis : 0;
    int y = analog ? _Controller[1].d2.yAxis : 0;
#ifdef NO_CTRL
    x = y = 0;
#endif
#ifdef DEBUG_CTRL
    {
        static int n;
        if (n++ < 6) {
            volatile unsigned char *c = (volatile unsigned char *)&_Controller[0];
            int i;
            char s[200], *p = s;
            for (i = 0; i < 48; i++) p += sprintf(p, "%02x%s", c[i], (i & 15) == 15 ? " | " : "");
            logf("ctrl @%08lx: %s\n", (unsigned long)c, s);
        }
    }
#endif
    if (!analog && both && (press & (JOY_L | JOY_R))) {
        dpadStick = !dpadStick;
        kprintf("VLM2 D-pad %s\n", dpadStick ? "= stick" : "normal");
        logf("D-pad %s\n", dpadStick ? "= stick" : "normal");
        stickShown = 1;
        stickX = 999;                             /* force an OSD/param refresh */
    }
    if (dpadStick) {
        if (btn & JOY_LEFT)  x = -127;
        if (btn & JOY_RIGHT) x = 127;
        if (btn & JOY_UP)    y = 127;
        if (btn & JOY_DOWN)  y = -127;
    }
#ifdef TEST_STICK
    x = TEST_STICK;                               /* headless test: fixed X deflection */
#endif
#ifdef TEST_STICK_Y
    y = TEST_STICK_Y;                             /* headless test: fixed Y deflection */
#endif
    if (both && y > 0x4b && beatClick != 1) {
        beatClick = 1;
        PE_VLM_CHGPARAM(7, 1);
        kprintf("VLM2 beat click on\n");
        logf("beat click on (param 7 = 1)\n");
        stickX = 999;
    }
    if (both && y < -0x4b && beatClick != 0) {
        beatClick = 0;
        PE_VLM_CHGPARAM(7, 0);
        kprintf("VLM2 beat click off\n");
        logf("beat click off (param 7 = 0)\n");
        stickX = 999;
    }
    if (x != stickX || y != stickY) {
        /* every value goes to the PE (its deadzone handles jitter); the OSD and
         * log only follow real moves: outside +-19 or by 4 or more */
        static int shownX, shownY;
        int force = stickX == 999;
        int big = x > 19 || x < -19 || y > 19 || y < -19;
        int dx = x - shownX, dy = y - shownY;
        stickX = x;
        stickY = y;
        PE_VLM_CHGPARAM(1, x);
        PE_VLM_CHGPARAM(2, y);
        if (big) stickShown = 1;
        if (stickShown && (force || dx > 3 || dx < -3 || dy > 3 || dy < -3)) {
            shownX = x;
            shownY = y;
            sprintf(osdText[3], "J%d %d%s%s", x, y, dpadStick ? " D" : "",
                    beatClick == 1 ? " C" : "");
            if (big || force) osdUntil = time_us() + OSD_US;
#ifdef DEBUG_CTRL
            logf("stick %d %d (PE params 1/2 now %ld %ld)\n", x, y,
                 ((volatile long *)0x806650fc)[1], ((volatile long *)0x806650fc)[2]);
#endif
        }
    }
}
static void announce(const char *why)
{
    long e = PE_CUR_EFFECT;
    char tags[120];
    {
        char b[8] = "";
        if (beatDetect) sprintf(b, " R%ld", beatDetect);
        sprintf(osdText[0], "E%03ld %03ld%s%s%s", e, PE_NUM_EFFECTS, autoHold ? " H" : "",
                b, liveOn ? " L" : "");
    }
    {
        /* kvlmFastBit 01, OverdrivenBit 02, AmbientBit 04, MultiColorBit 08,
         * RAQ1Bit 10, RAQ1xBit 20, RAQ2Bit 40, ClassicBit 80 */
        static const char letters[] = "FOAM1X2C";
        unsigned long f = effect_flags(e) & 0xff;
        char cat[9];
        int k, n = 0;
        for (k = 0; k < 8; k++) if (f & (1 << k)) cat[n++] = letters[k];
        cat[n] = 0;
        sprintf(osdText[1], "%02lx %s", f, cat);
    }
    if (winMode == 1)
        sprintf(osdText[2], "S%d V%d X%d A%ld", curSampleShift, curLevelShift, specShift, PE_GAIN);
    else
        sprintf(osdText[2], "S%d V%d W0 A%ld", curSampleShift, curLevelShift, PE_GAIN);
    osdUntil = time_us() + OSD_US;
    effect_tags(e, tags, sizeof(tags));
    kprintf("VLM2 %s: effect %ld/%ld flags %02lx shift %d level %d win %d spec %d gain %ld beat %ld | %s\n",
            why, e, PE_NUM_EFFECTS, effect_flags(e) & 0xff, curSampleShift, curLevelShift,
            winMode, specShift, PE_GAIN, beatDetect, tags);
    logf("%s: effect %ld flags %02lx shift %d level %d win %d spec %d gain %ld beat %ld | %s\n",
         why, e, effect_flags(e) & 0xff, curSampleShift, curLevelShift, winMode, specShift,
         PE_GAIN, beatDetect, tags);
}

#ifdef LOAD_VLM
/* NUON.VLM next to the .cof (tools/mkvlm.py builds one), checked by the PE's
 * own validator; it sets mgr+0x2c to the bank to use (built-in if invalid). */
static unsigned char vlmFile[0x40000] __attribute__((aligned(32)));
static long vlmMgr[32];
/* Table T (0x80634be4, mixed into the NUON.VLM digest) is the disc hash: the PE's
 * MP3 media manager runs 805e7d7e ("VD Hash") on the 2048-byte volume descriptor
 * it reads at mount (sector 16).  With pvd.bin (that sector) next to the .cof, the
 * shim runs the same routine on it, as a player with that disc would. */
#define PE_VD_HASH  ((fn1)0x805e7d7e)
#define PE_TABLE_T  ((volatile unsigned long *)0x80634be4)
static unsigned char pvdSector[2048] __attribute__((aligned(32)));
static void load_pvd(void)
{
    int err, fd = _FileOpen("pvd.bin", O_RDONLY, 0, &err);
    long n;
    if (fd < 0) { logf("pvd.bin: not found, table T stays zero\n"); return; }
    n = _FileRead(fd, (char *)pvdSector, sizeof(pvdSector), &err);
    _FileClose(fd, &err);
    if (n != 2048) { logf("pvd.bin: %ld bytes, need 2048\n", n); return; }
    PE_VD_HASH((long)pvdSector);
    logf("pvd.bin: table T (VD hash) = %08lx %08lx %08lx %08lx\n",
         PE_TABLE_T[0], PE_TABLE_T[1], PE_TABLE_T[2], PE_TABLE_T[3]);
}
static long load_vlm(void)
{
    int err, fd;
    long n, ok;
    load_pvd();
    fd = _FileOpen("NUON.VLM", O_RDONLY, 0, &err);
    if (fd < 0) { logf("NUON.VLM: not found, built-in bank\n"); return VLM_BLOB_BUILTIN; }
    n = _FileRead(fd, (char *)vlmFile, sizeof(vlmFile), &err);
    _FileClose(fd, &err);
    if (n <= 0) { logf("NUON.VLM: read failed\n"); return VLM_BLOB_BUILTIN; }
    ok = PE_VLM_VALIDATE((long)vlmMgr, (long)vlmFile, n);
    logf("NUON.VLM: %ld bytes, PE validator %s, bank %08lx\n", n,
         ok ? "ACCEPTED" : "REJECTED", vlmMgr[0x2c / 4]);
    kprintf("VLM2 NUON.VLM %ld bytes: %s\n", n, ok ? "accepted" : "rejected");
    return vlmMgr[0x2c / 4] ? vlmMgr[0x2c / 4] : VLM_BLOB_BUILTIN;
}
#endif

/* ---- main --------------------------------------------------------------- */
int main(void)
{
    long pkt[4];
    int info, i;
    long field, lastField = 0, frames = 0, shown = 0;
    long autoTimer, lastEffect = -99;
    unsigned long prevButtons = 0;
    long abRepeatAt = 0;                      /* A/B auto-repeat: time of the next step */
#ifdef SURVEY
    long dumpedEffect = -1;
#endif

    /* video first, so status bars are visible */
    fill_fb(FB_AREA, BLACK, 0, FB_MARGIN + FB_COUNT * FB_ROWS);   /* buffers + margins */
    _VidSetup((void *)FB_BASE, FB_DMAFLAGS, SCREEN_W, SCREEN_H, 0);
    status(0, C_WHITE);

    memset((void *)PE_BSS_START, 0, PE_BSS_SIZE);
    memset((void *)PE_COMM_START, 0, PE_COMM_SIZE);
    patch_pe();
    init_sine();
    wav_open();
    status(1, C_BLUE);

    env.fbBase   = FB_BASE;
    env.fbSize   = FB_SIZE;
    env.fbCount  = FB_COUNT;
    env.scratch  = LOCAL_SCRATCH;
#ifdef LOAD_VLM
    env.blob     = load_vlm();
#else
    env.blob     = VLM_BLOB_BUILTIN;
#endif
    env.unused14 = 0;
    env.audio    = (long)audioWin;
    env.timeUs   = pe_clock;

#ifdef DUAL_MPE
    {
        int nf = dual_patch_feedback(env.blob), nl = dual_patch_layers(env.blob);
        int nh = dual_patch_bandheight(env.blob);
        logf("dual MPE: renderers on MPE%d + MPE2; band fixes: feedback %d, border layer %d, "
             "band height %d\n", HELPER, nf, nl, nh);
    }
#endif
    PE_VLM_INIT((long)&env);            /* loads + starts renderer on MPE2 */
#ifdef FIXED_GAIN
    PE_VLM_CHGPARAM(6, 0);
    PE_VLM_CHGPARAM(0, FIXED_GAIN);
#endif
#ifdef NO_AGC
    PE_VLM_CHGPARAM(6, 0);              /* automatic gain off -> gain 0x100 */
#endif
#ifdef BEAT_MODE
    PE_VLM_CHGPARAM(5, BEAT_MODE);      /* kvlmBeatDetect: test value for parameter 5 */
#endif
#ifdef BEAT_CLICK_ON
    PE_VLM_CHGPARAM(7, 1);              /* beat click on from the start (test) */
#endif
    beatDetect = PE_VLM_GETPARAM(5);
    logf("beat detect: %ld at start (PE parameter 5)\n", beatDetect);
    PE_VLM_CHGEFFECT(START_EFFECT);
    status(2, PE_VLM_ISRUNNING() ? C_GREEN : C_RED);
    live_init();                        /* also tells us if the host is patched */
    /* clear what the status bars left in the framebuffers, then switch the
     * display to the VLM view (direct, or the packed copy on stock Nuance) */
    fill_fb(FB_AREA, BLACK, 0, FB_MARGIN + FB_COUNT * FB_ROWS);   /* buffers + margins */
    if (directVideo)
        video_direct_setup();
    else {
        volatile unsigned long *d = (volatile unsigned long *)DISP_BASE;
        for (i = 0; i < 2 * VLM_W * VLM_H; i++) d[i] = BLACK;
        _VidSetup((void *)DISP_BASE, DISP_DMAFLAGS, VLM_W, VLM_H, 0);
        logf("video: copy mode (stock Nuance), %dx%d packed\n", VLM_W, VLM_H);
    }
    logf("vlm2run: VLM running=%ld, %ld effects, starting at %ld\n",
         PE_VLM_ISRUNNING(), PE_NUM_EFFECTS, PE_CUR_EFFECT);

    scale_defaults();
    scale_load();
    if (!liveOn)
        aout_init();                    /* live mode: the PC is already playing it */
    autoTimer = time_us();
    for (;;) {
        long a, b, fb;

        /* renderer replies: 0xBABE = frame done (word1 = frame number) */
        while (_CommRecvInfoQuery(&info, pkt) >= 0) {
#ifdef DUAL_MPE
            /* A renderer reply (MPE0 0xBAAA0000, MPE1/2 0x0000BABE) only means "check":
             * the BIOS keeps one received packet and the next overwrites it, so when
             * both renderers reply within one field the shim sees one reply.  The
             * frame is done when both kernels are back in their idle loop. */
            if (pkt[0] == 0xbabe || (unsigned long)pkt[0] == 0xbaaa0000UL) {
                dualPending = 1;
                continue;
            }
#endif
            fb = PE_VLM_TICK((long)pkt, _VidSync(0));
            if (fb > 0) { show_frame(fb); shown++; }
        }
#ifdef DUAL_MPE
        if (dualPending && renderer_idle(2) && renderer_idle(HELPER)) {
            static long done[4] = { 0xbabe, 0, 0, 0 };   /* what VLMTick checks */
            dualPending = 0;
            fb = PE_VLM_TICK((long)done, _VidSync(0));
            if (fb > 0) { show_frame(fb); shown++; }
        }
#endif

        if (aoutOn) {                   /* wait one field, servicing audio */
            do { aout_service(); field = _VidSync(0); } while (field == lastField && aoutOn);
        } else
            field = _VidSync(1);
        if (field == lastField) continue;
        lastField = field;

        feed_audio(&a, &b);
        osd_update();
#ifdef TEST_SILENCE                              /* -DTEST_SILENCE=<end field> */
        if (frames >= 300 && frames < TEST_SILENCE) {     /* simulate stopping the music */
            a = b = 0;
            for (i = 0; i < 256; i++) audioWin[i] = 0;
            if (frames == 350 || frames == 400 || frames == 450)   /* and stepping effects */
                PE_VLM_CHGEFFECT((PE_CUR_EFFECT + PE_NUM_EFFECTS - 1) % PE_NUM_EFFECTS);
        }
#endif
        /* The PE's AGC (805d87c8) keeps a fast level average (7:3, /10) and a
         * slow one (99:1, /100); target = slow ? 0x4000 / fast : 0x2000, then the
         * gain halves when above the target or grows x1.5 when below.  After the
         * music stops the fast average hits 0 long before the slow one does, the
         * divide by zero gives target 0, the gain halves down to 0 and x1.5 can
         * never lift it again: the scaled spectrum stays 0 and envelope-driven
         * effects (e.g. 72-96) go blank, while effects that use the unscaled
         * copy (e.g. 33) still work.  Levels >= 4 keep the fast average >= 1
         * (integer smoothing: (7*0 + 3*4) / 10 = 1); a gain that has already
         * collapsed is revived as a backstop. */
        {
            long la = a >> BEAT_SHIFT, lb = b >> BEAT_SHIFT, lt = (a + b) >> curLevelShift;
#ifndef BEAT_FULLBAND
            /* VLMBeat's beat channels get the bass band (kick drum): with the full-band
             * level the snare, hats and bass line blur the peaks, beats are missed and the
             * tempo lock never builds up; with the bass band live music posts beats
             * (2026-11-27: 93 in 60 s).  The player's own feed (the audio DSP's "CD Beat"
             * packets) is not decoded.  -DBEAT_FULLBAND restores the old feed. */
            la = lb = bassLevel >> (BEAT_SHIFT - 2);
#endif
#ifdef NO_FIX
            PE_VLM_BEAT(la, lb, lt);                 /* original behaviour, for testing */
#else
            PE_VLM_BEAT(la < 4 ? 4 : la, lb < 4 ? 4 : lb, lt < 4 ? 4 : lt);
            if (PE_PARAM(6) && PE_GAIN < 4) PE_GAIN = 4;
#endif
        }

#ifdef TRACE_BEAT
        if (frames >= 300 && frames < 480) {
            long *c = (long *)0x806651c4;   /* per-channel beat state, 8 longs each */
            logf("f%ld lvl %ld gain %ld | A: %ld %ld %ld %ld | B: %ld %ld %ld %ld\n",
                 frames, (a + b) >> curLevelShift, PE_GAIN,
                 c[0], c[1], c[2], c[3], c[8], c[9], c[10], c[11]);
        }
#endif
#ifdef TRACE_VB
        if (frames >= TRACE_VB && frames < TRACE_VB + 600) {
            /* VLMBeat channel state: peak, interval, last beat, refractory end, avg level,
             * smoothed rate, rate, count; plus the lock bits */
            volatile long *c = (volatile long *)0x806651c4;
            logf("vb f%ld lk %lx A %ld %ld %ld %ld %ld %ld | B %ld %ld %ld %ld %ld %ld\n", frames,
                 *(volatile long *)0x80665210,
                 c[0], c[1], c[4], c[5], c[6], c[7], c[8], c[9], c[12], c[13], c[14], c[15]);
        }
#endif
#ifdef TRACE_LOCK
        {
            /* VLMBeat posts param[3] |= param[5] when a channel is locked (0x80665210)
             * and its beat flag (0x8062fdb4) is set; the controller passes param[3] to
             * the analysis' beat channels and clears it */
            static long n;
            volatile long *pp = (volatile long *)0x806650fc;
            long p3 = pp[3], lk = *(volatile long *)0x80665210, fl = *(volatile long *)0x8062fdb4;
            if (p3 || (frames % 60) == 0 || (lk && n < 40)) {
                if (n++ < 400)
                    logf("f%ld lock %lx p3 %lx flag %lx p5 %ld p7 %ld\n", frames, lk, p3, fl, pp[5], pp[7]);
            }
        }
#endif
        fb = PE_VLM_TICK(0, field);
        {
            /* beat channels A/B of the analysis (env[9], env[10]): the 0x30000 bits mark a
             * beat this frame, which the effects' op 11/12 read; counted for the log */
            long *ab = (long *)0x8062fe40;
            if (ab[0x644/4] & 0x30000) beatsA++;
            if (ab[0x648/4] & 0x30000) beatsB++;
        }
#ifndef NO_LEVEL_LOG
        /* audio diagnostics every ~5 s (DEBUG_LEVELS: every second) */
#ifdef DEBUG_LEVELS
        if ((frames % 60) == 30) {
#else
        if ((frames % 300) == 30) {
#endif
            long *ab = (long *)0x8062fe40, k, pk = 0, sp = 0, pkR = 0;
            for (k = 0; k < 128; k++) {
                long v = audioWin[128 + k]; v = v < 0 ? -v : v; if (v > pkR) pkR = v;
                if (audioWin[k] > sp) sp = audioWin[k];
            }
            for (k = 0; k < 735; k++) {
                long v = histL[(histW - 1 - k) & HIST_MASK]; v = v < 0 ? -v : v; if (v > pk) pk = v;
            }
            logf("f%ld e%ld lvl in-peak %ld win2-peak %ld spec-max %ld beatlvl %ld gain %ld live %lu | env %lx %lx %lx %lx %lx %lx %lx all %lx beat %lx %lx beats %ld %ld\n",
                 frames, PE_CUR_EFFECT, pk, pkR, sp, (a + b) >> curLevelShift, PE_GAIN,
                 liveOn ? LIVE_HDR(3) : 0UL,
                 ab[0x620/4], ab[0x624/4], ab[0x628/4], ab[0x62c/4], ab[0x630/4], ab[0x634/4], ab[0x638/4],
                 ab[0x640/4], ab[0x644/4], ab[0x648/4], beatsA, beatsB);
            /* AGC state (805d84bc/805d87c8): fast/slow level averages, target,
             * next update time vs now, auto-gain flag, window mode */
            logf("f%ld agc fast %ld slow %ld target %ld next %ld now %ld auto %ld win %d spec %d shift %d\n",
                 frames, *(volatile long *)0x80665204, *(volatile long *)0x80665208,
                 *(volatile long *)0x8062fdc0, *(volatile long *)0x8062fdbc, time_us(),
                 PE_PARAM(6), winMode, specShift, curSampleShift);
        }
#endif
#ifdef DEBUG_KNOBS
        if ((frames % 20) == 0 && frames < 1200) {
            long *k = (long *)0x8062fe40 + 0x600 / 4;
            logf("f%ld knobs %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx | %08lx %08lx %08lx %08lx\n", frames,
                 k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7], k[8], k[9], k[10], k[11]);
        }
#endif
#ifdef DEBUG_BUF
        if (fb > 0 && shown == 40) {
            long *ab = (long *)0x8062fe40, k;
            for (k = 0; k < 0x220; k += 8)
                logf("ab+%03lx: %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\n", k * 4,
                     ab[k], ab[k+1], ab[k+2], ab[k+3], ab[k+4], ab[k+5], ab[k+6], ab[k+7]);
        }
#endif
        if (fb > 0) {
            show_frame(fb);
            shown++;
#ifdef SURVEY
            if (time_us() - autoTimer > 2500000L && dumpedEffect != PE_CUR_EFFECT) {
                dumpedEffect = PE_CUR_EFFECT;
                dump_frame(fb, 1000 + PE_CUR_EFFECT);
            }
#elif defined(DUMP_EVERY)
            /* 20 frames, DUMP_EVERY apart, from frame 60: a time strip for contact sheets */
            if (shown >= 60 && shown < 60 + 20 * (DUMP_EVERY) && (shown % (DUMP_EVERY)) == 0)
                dump_frame(fb, shown);
#elif defined(DUMP_FRAMES)
            if (shown == 30 || shown == 120 || shown == 300 || (shown % 600) == 0) {
                char name[32];
                int err, fd;
                dump_frame(fb, shown);
                sprintf(name, "disp%04ld.raw", shown);   /* copy: packed 176x120 incl. OSD; direct: 2 x OSD 184x120 */
                fd = _FileOpen(name, O_WRONLY | O_CREAT | O_TRUNC, 0666, &err);
                if (fd >= 0) {
                    if (directVideo)
                        _FileWrite(fd, (char *)OSD_BASE, 2 * OSD_SIZE, &err);
                    else
                        _FileWrite(fd, (char *)(DISP_BASE + (dispCur ^ 1) * DISP_SIZE), DISP_SIZE, &err);
                    _FileClose(fd, &err);
                }
            }
#endif
        }
        frames++;
        if ((frames & 255) == 1)
            logf("field %ld frames %ld shown %ld effect %ld gain %ld pushes %ld live %lu\n",
                 field, frames, shown, PE_CUR_EFFECT, PE_GAIN, aoutPushes,
                 liveOn ? LIVE_HDR(3) : 0UL);

        /* controls: A/B = next/prev effect, START = PE random mode,
         * L/R = sample shift -/+, C-left/C-right = level shift -/+ (per effect),
         * C-up = save vlm2scale.txt, C-down = OSD timed/on/off, NUON = hold,
         * D-pad up = window mode, D-pad down = beat detection off / RAQ 1 / RAQ 2 */
        {
            unsigned long btn = Buttons(_Controller[1]);
            unsigned long press;
            long e = PE_CUR_EFFECT;
#ifdef NO_CTRL
            btn = 0;                              /* headless tests: ignore the host's controller */
#endif
#ifdef TEST_KEYS
            /* scripted presses for headless testing */
            if (frames == 240) btn |= JOY_R;
            if (frames == 260) btn |= JOY_R;
            if (frames == 280) btn |= JOY_C_LEFT;
            if (frames == 300) btn |= JOY_C_UP;
            if (frames == 320) btn |= JOY_A;
            if (frames == 340) btn |= JOY_DOWN;        /* beat detect off */
            if (frames == 360) btn |= JOY_DOWN;        /* RAQ 1 */
            if (frames == 380) btn |= JOY_DOWN;        /* RAQ 2 */
#endif
            press = btn & ~prevButtons;
            prevButtons = btn;
            stick_update(btn, press);
            /* A/B repeat while held: first step after AB_DELAY_US, then every AB_RATE_US */
            if (press & (JOY_A | JOY_B))
                abRepeatAt = time_us() + AB_DELAY_US;
            else if ((btn & (JOY_A | JOY_B)) && time_us() - abRepeatAt >= 0) {
                press |= btn & (JOY_A | JOY_B);
                abRepeatAt = time_us() + AB_RATE_US;
            }
            if (press & JOY_A) { PE_VLM_CHGEFFECT((e + 1) % PE_NUM_EFFECTS); autoTimer = time_us(); }
            if (press & JOY_B) { PE_VLM_CHGEFFECT((e + PE_NUM_EFFECTS - 1) % PE_NUM_EFFECTS); autoTimer = time_us(); }
            if (press & JOY_START) PE_VLM_CHGEFFECT(-1);
            if (e >= 0 && e < MAX_EFFECTS) {
                int ds = 0, dl = 0;
                /* not while the other shoulder is held (L+R = beat click / D-pad stick) */
                if ((press & JOY_L) && !(btn & JOY_R)) ds = -1;
                if ((press & JOY_R) && !(btn & JOY_L)) ds = +1;
                if (press & JOY_C_LEFT) dl = -1;
                if (press & JOY_C_RIGHT) dl = +1;
                if (ds || dl) {
                    int ns = sampleShiftTab[e] + ds, nl = levelShiftTab[e] + dl;
                    if (ns >= 0 && ns <= 16) sampleShiftTab[e] = (signed char)ns;
                    if (nl >= 8 && nl <= 20) levelShiftTab[e] = (signed char)nl;
                    curSampleShift = sampleShiftTab[e];
                    curLevelShift = levelShiftTab[e];
                    autoHold = 1;            /* tuning: stay on this effect */
                    announce("scale");
                }
            }
            if (press & JOY_C_UP) {
                int n = scale_save();
                kprintf("VLM2 saved vlm2scale.txt (%d entries)\n", n);
                logf("saved vlm2scale.txt (%d entries)\n", n);
                if (n >= 0) sprintf(osdText[2], "SAVED %d", n);
                else strcpy(osdText[2], "SAVE FAILED");
                osdUntil = time_us() + OSD_US;
            }
            if (dpadStick) press &= ~(JOY_UP | JOY_DOWN | JOY_LEFT | JOY_RIGHT);
            if (press & JOY_UP) { winMode ^= 1; announce("window"); }
            if (press & JOY_DOWN) {
                beatDetect = beatDetect >= 2 ? 0 : beatDetect + 1;
                PE_VLM_CHGPARAM(5, beatDetect);
                announce(beatDetect == 1 ? "RAQ 1" : beatDetect == 2 ? "RAQ 2" : "beat detect off");
            }
            if ((press & JOY_LEFT) && specShift > 0) { specShift--; announce("spectrum"); }
            if ((press & JOY_RIGHT) && specShift < 12) { specShift++; announce("spectrum"); }
            if (press & JOY_C_DOWN) {
                osdMode = (osdMode + 1) % 3;
                osdUntil = time_us() + OSD_US;
            }
            if (press & JOY_NUON) {
                autoHold = !autoHold;
                autoTimer = time_us();
                announce(autoHold ? "hold" : "auto");
            }
        }

        /* effect changed (buttons, auto-advance or the PE's random modes) */
        if (PE_CUR_EFFECT != lastEffect) {
            long e = PE_CUR_EFFECT;
            lastEffect = e;
            if (e >= 0 && e < MAX_EFFECTS) {
                curSampleShift = sampleShiftTab[e];
                curLevelShift = levelShiftTab[e];
            }
            announce("effect");
        }
#ifndef HOLD
        /* auto-advance so a hands-off run shows several effects */
        if (!autoHold && time_us() - autoTimer > AUTO_US) {
            PE_VLM_CHGEFFECT((PE_CUR_EFFECT + 1) % PE_NUM_EFFECTS);
            autoTimer = time_us();
        }
#endif
    }
    return 0;
}
