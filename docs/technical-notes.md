# VLM-2 extraction from the Samsung DVD-N501 BIOS

> **About this public copy.** These are the project's working notes, published to explain
> how VLM-2 works and how the runner drives it. The PE itself is Samsung / VM Labs code
> and is **not** in this repository. Everything the notes call `extract/` (the carved
> COFFs, `vlm_builtin.blob`, the `extract/dis/*.s` disassembly) is produced locally from
> your own DVD-N501 BIOS dump with `tools/extract_pe.py`, `tools/unpack.py` and
> `tools/disasm_all.py`; addresses refer to PE v1.3.45 (BIOS v1.2). Also not included:
> `docs/effects.txt` (regenerate it with `python -I tools/vlmdump.py > docs/effects.txt`),
> `tools/mkvlm.py` and `build_bank.bat` (the `NUON.VLM` bank signer; the custom effects
> 152–155 described below need it), the hardware capture screenshots, and the local
> `nuance-live` / `nuance-build` trees (the patched Nuance is in the release ZIP; its
> changes are in `nuance-patch/`).

Personal research: how Jeff Minter's Jaguar VLM evolved into VLM-2 on NUON.
Status (2026-11-25): **VLM-2 runs as a standalone NUON app in Nuance 0.6.7**, driven
by a WAV file. All 152 built-in effects render; beat detection locks onto tempo.

## Quick start

```
python -I tools\extract_pe.py dvd-n501_xaa_ver1.2.nic11    # your BIOS dump -> extract\
cd shim
gmake                                # needs VMLABS set, %VMLABS%\bin on PATH, python on PATH
Nuance.exe shim\vlm2run.cof
```
(The release ZIP does the same without the SDK: `VLM2.bat` merges the PE into the
prebuilt `vlm2app.cof` with `make_vlm2run.ps1`.)

The default build renders 352x240 on MPE1 + MPE2; `gmake DEFAULTS=` gives the N501's own
176x120 on MPE2 (see "Full resolution and two MPEs").

- **Live audio:** run it in the patched Nuance instead,
  (the `Nuance.exe` in the release ZIP; `nuance-patch/` has the changes). VLM-2 then reacts to whatever the PC
  is playing (WASAPI loopback, typically 48 kHz). The shim's own audio output is off in
  this mode, so the loopback doesn't hear itself. The OSD shows `L` on the first line,
  and the log says `live audio: 48000 Hz from the host (loopback)`.
  - `[LiveAudio] Capture` in `nuance.cfg` uses the default recording device
    instead; `Disabled` turns it off.
  - The stock Nuance (or `-DNO_LIVE`) falls back to `vlm2.wav`.
  - The patched build also fixes Nuance's DMA-flags stride bug, so VLM's framebuffers
    are displayed directly, with no copy (see "Render size" below).
  - Building the patch: `nuance-patch/README.md`.

- Put any 16-bit PCM WAV next to the `.cof` as `vlm2.wav` (it loops) and it plays
  through Nuance's audio output. The rate must be a NUON rate (44100, 48000, 32000,
  22050, 24000, 16000, 88200, 96000, 64000), otherwise it runs silent. Without a WAV, a
  built-in synth test signal is used. To convert music:
  `ffmpeg -i song.mp3 -ac 2 -ar 44100 -c:a pcm_s16le vlm2.wav`
- Controls:

  | Button | Action |
  |---|---|
  | A / B | next / previous effect; held, they step every 0.25 s after 0.9 s |
  | START | PE random mode |
  | NUON | hold (stop the 15 s auto-advance) / resume |
  | L / R | sample shift −/+ for the current effect (0..16) |
  | C-left / C-right | level shift −/+ for the current effect (8..20) |
  | C-up | save the per-effect table to `vlm2scale.txt` |
  | C-down | OSD: timed (4 s after a change) → always on → off |
  | D-pad up | window mode: 1 spectrum + waveform (default) / 0 L/R waveform |
  | D-pad down | beat detection: off → RAQ 1 → RAQ 2 (PE parameter 5 = 0 / 1 / 2; 2 at start, as in Manual mode; see "Beat detection") |
  | D-pad left / right | spectrum shift −/+ (0..12) |
  | analog stick | PE parameters 1/2, which the effects' stick ops read (patched Nuance) |
  | L+R held + stick up / down | beat click on / off (PE parameter 7, as on the N501) |
  | L+R together (no analog stick) | toggle "D-pad = stick" (full deflection; the D-pad's own functions are off meanwhile) |

  Any scale change also holds the current effect. L or R alone changes the sample
  shift; pressing one while the other is held doesn't.
- **Analog stick:** on the N501 the PE's input routine (805d9f3a) copies the stick
  into parameters 1/2. The shim doesn't run the PE's main loop, so it does this itself
  every field, with that routine's beat-click rule. Values are raw −128..127, up =
  positive; the parameter programs apply a ±19 deadzone. Stock Nuance has no analog
  input; the patched build (`nuance-patch/`, change 3) supplies it. `-DTEST_STICK=n`
  fixes X for headless tests, and `-DDEBUG_CTRL` logs the raw controller block and
  stick changes.
- **OSD** (top left, LED font):
  - `E026 152`: effect / count, plus `H` when held and `R1` / `R2` for the RAQ beat-detection setting (nothing when off).
  - `85 FAC`: category flags byte and its letters (F Fast, O Overdriven, A Ambient, M MultiColor, 1 RAQ1, X RAQ1x, 2 RAQ2, C Classic).
  - `S10 V16 X0 A256`: sample shift, level shift, spectrum shift (`W0` in waveform mode), live AGC gain.
  - `J100 -3 D C`: stick X / Y, `D` = D-pad stick mode, `C` = beat click on. This line appears once the stick moves past ±19.
- **kprintf**: each effect or scale change also prints a line to Nuance's
  **Console (kprintf)** panel (F5) and to `vlm2log.txt`. The line includes the
  effect's descriptor record tags.
- `vlm2scale.txt` (`effect sampleShift levelShift` per line, `#` comments) is
  reloaded at start; only entries that differ from the defaults are saved.
- `vlm2log.txt` is written next to the `.cof` (Nuance maps BIOS file I/O there).
- Build switches: `gmake EXTRA="-DSTART_EFFECT=24 -DHOLD -DDUMP_FRAMES"`; also
  `SURVEY` (3 s per effect + one frame dump each), `NO_AGC`, `BEAT_MODE=n` (parameter 5 at start; replaces `BEAT_DETECT`), `BEAT_CLICK_ON`, `TRACE_LOCK`, `TRACE_VB=f`, `BEAT_SHIFT=n` (8), `BEAT_FULLBAND`, `PE_CLOCK_US`,
  `TRACE_BEAT`, `DEBUG_BUF`, `LEVEL_SHIFT=n`, `SAMPLE_SHIFT=n`, `NO_AUDIO_OUT`,
  `DEBUG_KNOBS`, `FIXED_GAIN=n`, `AV_LATENCY_MS=n` (how far the visuals trail the audio handed to Nuance; default 120),
  `DUMP_EVERY=n` (20 frame dumps, n frames apart, from frame 60: a time strip for `contact.py`),
  `NO_CTRL` (ignore the controller, for headless tests).
- **Headless A/B tests:**
  - Build with `-DHOLD -DNO_CTRL -DNO_AUDIO_OUT -DNO_LIVE` (silent, no stray button presses).
  - Delete `vlm2run.o` first: gmake doesn't rebuild when only `EXTRA` changes.
  - Runs aren't frame-exact (two runs of one build differ), so compare contact sheets, not bytes.
  - Close any interactive Nuance that runs the shim: it shares `vlm2log.txt` and the controller.
- Frame dumps (`frameNNNN.raw`, 360x240 32bpp YCrCb) → PNG:
  `python -I tools/raw2png.py frame0120.raw 360 240 out.png 176 120 2`
  or a grid: `python -I tools/contact.py sheet.png 10 176 120 *.raw`.
- Headless test run: `powershell -ExecutionPolicy Bypass -File tools/nuance_run.ps1 <cof> <seconds>`.

## Flash layout (`dvd-n501_xaa_ver1.2.nic11`, 2 MB)

| Offset | Contents |
|---|---|
| 0x000000 | boot code, zlib 1.1.3 inflate, `SYSTEM=Samsung N501` |
| 0x040000 | HAL v1.03.45 (I2C, front-panel UART, tray, flash) |
| 0x060000 | packed COFF: **PE (Presentation Engine) v1.3.45**, entry 0x805a0000, 43 sections |
| 0x0B0000 | packed COFF: UI shell (script engine), entry 0x80010000 |
| 0x120000 | ROM disk: 150 files (`.bbo` scripts, `.npg` pages, `.npx` images, `.stg` strings) |

Packed COFF = VM Labs COFF (magic 0x0120, 44-byte section headers) whose section
payloads are raw deflate (wbits −15); file flag 0x4000. `tools/unpack.py`,
`tools/repack.py` (→ `extract/pe_unpacked.cof`, loadable by vmdisasm and Nuance).
ROM disk entries are (name, offset, size | 0x80000000 if compressed); each file is a
u32 length + zlib stream (`tools/romdisk.py`).

## Architecture of VLM-2 inside the PE

VLM-2 is not a separate program: it is a module of the DVD player app.

```
 MPE3 (PE, C code)                                   MPE2 (renderer)
 ─────────────────                                   ───────────────
 audio DSP ──"CD Beat" pkt──► VLMBeat (805d84bc)       kernel 0x5F0 B @ blob+0x21EC0
 audio DSP ──DMA──► 1 KB sample window (2 x 128 longs)   → IRAM 0x20300000
                    │                                  pages renderer overlays from blob
 VLMTick (805d8b1c) ├─ copy + gain → 0x8062FE40 buf    reads audio buf / params by DMA
   per field        ├─ controller (805d94b8):          renders 176x120 into 32bpp fb
                    │    analysis (805d90ee)           replies 0xBABE + frame#
                    │    + effect parameter program ──┐
                    └─ comm pkt {fb, audioBuf, blob, effect} ──►
```

- **Env object** (built by StartUp 0x805da462): fbBase, fbSize (0x54600), fbCount (3),
  MPE3 scratch (0x20100d30), blob ptr, —, audio window ptr, clock fn (90 kHz ticks; see "The PE clock is 90 kHz").
- **Audio buffer** 0x8062FE40: +0x000 gain-scaled samples (128 longs), +0x200 raw,
  +0x400 analysis output, +0x600 controller outputs (≈15 effect "knobs").
  Blob header +0x20..+0x47 is a runtime parameter area (frame geometry, DMA flags,
  +0x44 = second sample half).
- **Render size** (stock; 352x240 with `FULL_RES`, see "Full resolution and two MPEs") 176x120 in a 360-wide buffer, measured: columns 176+ and rows 120+
  stay black even in full-screen effects. The PE had the VDG show 180x120 of it,
  scaled 2x (DMA flags 0x002DC040 = 360 wide, pixel type 4 = 32bpp YCrCb).
  - **Patched Nuance** (`nuance-patch/`, host feature bit 0): the channel honours the
    DMA-flags stride. The shim shows VLM's framebuffers directly via `_VidConfig`
    (176x120 of 360; `-DVLM_SRC_W=180` for the PE's framing). The OSD sits on the
    overlay channel: 184x120, 32bpp, double-buffered, transparent except the text and
    a half-transparent box. Nothing is drawn into VLM's buffers, so the OSD can't leak
    into the feedback effects.
  - **Stock Nuance** uploads the main channel as a packed src_width x src_height
    texture and ignores the stride. The shim then copies each 176x120 area into one of
    two packed buffers (DISP_BASE, flags 0x0016C040) and draws the OSD into the copy.
    `-DCOPY_VIDEO` forces this path.
  - The log says which path is in use (`video: direct ...` / `video: copy mode ...`).
- **Frame pacing**: one frame per ≥3 fields (20 fps NTSC); timeout 450000 ticks of the PE clock (5 s at 90 kHz, see "The PE clock") → renderer reset.
- **AGC** (805d84bc / 805d87c8):
  - The routine keeps a fast level average (`(7·f + 3·level) / 10`) and a slow one
    (`(99·s + level) / 100`).
  - Every 90000 PE clock ticks (1 s; it was 90 ms while the shim fed a µs clock): target = `slow ? 0x4000 / fast : 0x2000`, capped at 0x2000. The gain
    **halves** when it is above the target and grows **×1.5** when below. 0x100 is
    nominal.
  - **Silence bug:** after the music stops, the fast average reaches 0 while the slow
    one is still non-zero. The divide by zero gives target 0, the gain halves to 0, and
    ×1.5 can never lift it. The scaled spectrum then stays 0, so envelope-driven
    effects (e.g. 72–96) go blank, while effects on the unscaled copy (e.g. 33) keep
    working. This happened with live audio when the music was stopped and restarted.
  - The shim keeps every level ≥ 4, so the fast average stays ≥ 1, and revives a
    collapsed gain as a backstop (`-DNO_FIX` restores the original behaviour;
    `-DTEST_SILENCE=<field>` mutes from field 300 to test it).
  - The log line every 5 s includes the AGC state (`agc fast/slow/target`).
  Feeding `sum|x| per field >> 16` keeps it near nominal (default `LEVEL_SHIFT=16`).
- **Beat detector** per channel keeps {decaying peak, beat interval µs, last two beat
  times, …} at 0x806651C4 (8 longs/channel). With the 128 BPM test track the interval
  reads 466 564 µs = 60/128 s.

### Sample scale (why effects 0–23 were blank)

Each effect descriptor is a list of 64-byte records ending in a tag word
`TTTT.VVOO`. OO is the renderer overlay that executes the record (load table at
blob+0x990: 11 code/data pairs, code always at MPE2 IRAM 0x20300000). Bits 20–22 of the
tag tell the shared loader which parts of the audio buffer to DMA in: bit 0 is +0x000
(AGC-scaled L) → 0x201001b0; bit 1 is +0x200..+0x5FF (raw L + analysis) → 0x201003b0;
bit 2 is +0x600 (knobs) → 0x201007b0.

Effects 0–23 (and only those) end with a `0031.xx0a` record, which is **overlay 10**. It
is the same warp as overlay 8 but with a built-in waveform plot, and it has no `0071`
object records. That plot uses the **raw**, un-AGC'd samples: forcing the gain to
0x100 or 0x2000 changes nothing. With 16-bit samples it drew a flat, almost-black line on
row 59, so the effect looked blank. Lit pixels for effect 0 by sample shift: 0 → 0,
8 → 125, 12 → 3729.

The PE's copy loop (805d8096) stores raw L at +0x200 and `raw*gain/8` at +0x000 (gain
0x100 nominal). Above about <<10, loud peaks overflow the scaled copy, so the default is
`SAMPLE_SHIFT=10` (gain settles about 0x0d0). This also fills out many dim effects in
50–151. The native BIOS scale is probably in this region, but it isn't confirmed: the
window is filled by the BIOS audio DSP from the control block the PE builds at
0x806097b8 (word0 0x2117a010/b010, +0x44 = window 0x8062f910, +0x60 = 0x20010000).
The PE copies that block to 0x8074FF00 (805a9390) and sends a comm packet.

### Control API (all in the PE, called directly by the shim)

| Address | Function |
|---|---|
| 805d8140 | `VLMInit(env)` – MPELoad renderer kernel to MPE2, run |
| 805d8b1c | `VLMTick(pkt or 0, field)` → fb to display / 0 / −1 |
| 805d84bc | `VLMBeat(levelA, levelB, total)` |
| 805d8350 | `VLMChangeEffect(n)`; −1 / −2 = auto modes |
| 805d83c2 | `VLMTranslateEffectNumber(n)` (category filter) |
| 805d8a02 | `VLMSetCategory(mask, value)` – filter on effect flags word |
| 805d89ae / 805d8aea | `VLMChangeParameter(i,v)` / `VLMGetParameter(i)`; params at 0x806650FC. Shell constants: kvlmGain 0, kvlmXAxis 1, kvlmYAxis 2 (analog stick, set by 805d9f3a), kvlmRAQs 3, kvlmBeatDetect 5, kvlmAutomaticGain 6; 7 = beat click (L+R + stick Y past ±0x4b) |
| 805d8330 / 805d830e | `VLMIsRunning()` / `VLMRequestStop()` |

UI shell names (from ROM-disk scripts): EnterVLM, ExitVLM, VLMSetCategory,
VLMChangeEffect, VLMGetParameter/VLMChangeParameter (kvlmAutomaticGain, kvlmBeatDetect),
categories via kvlmFastBit / OverdrivenBit / AmbientBit / ClassicBit (menus: Chill Out,
Techno, Rock/Pop, Classical), modes RAQ 1, RAQ 2, Time Random, Power Random, Manual.

### Shim patches (runtime, in `shim/vlm2run.c`)

| Site | Original target | Replacement | Why |
|---|---|---|---|
| 805d8060 | HAL 0x80006160 | `hal_write` (memcpy) | Nuance HAL slot is a no-op |
| 805d8d3a | IRAM 0x203009c8 | `pe_comm_send` → `_CommSendInfo` | PE's MPE3 IRAM code isn't loaded |
| 805aa9ea | IRAM 0x203009c8 | `pe_nop` | beat "click" sample to audio DSP |
| 805d99fa | 0x805abfe0 | `pe_nop` | PE housekeeping (HAL/I2C poll) never returns |
| 805fb600 | printf | `rts,nop` (0xF231) | debug output |

`mv_s #imm32,rN` encoding: prefix = 0x88000000 | imm[31:20]<<15 | imm[19:5];
op[4:0] = imm[4:0]. `tools/merge.py` adds the PE sections (≥0x80500000, minus
`pejmp`) to the linked shim COFF.

## Audio output (`aout_*` in the shim)

Nuance's audio model (`NuanceMain.cpp` main loop, `NuonEnvironment::TryPushAudioPeriod`):
the app sets rate (`_AudioSetSampleRate`), DMA buffer (`_AudioSetDMABuffer`, must be
below 0x90000000) and channel mode (`_AudioSetChannelMode`). Nuance copies **one half** of
the DMA buffer to its host ring (4 periods) only when the `ENABLE_HALF_INT`/`ENABLE_WRAP_INT`
bits differ from the ones at the previous push, at most once per video field and only
when the ring has room. `HALF` set copies the first half, otherwise the second. Each
push then sets intsrc bit 27 (kIntrAudio) on every MPE, whether or not it is enabled.

The shim uses an 8 KB buffer (2 × 1024 frames of big-endian 16-bit L,R) with no ISR.
While it waits for the next field it polls MPE3 `intsrc` (`ld_s intsrc` / `st_s intclr`).
On each push it refills the half just taken and flips HALF↔WRAP to arm the other half.
So the host pulls audio in real time, and the WAV is read by the audio path, not per field.
Decoded audio goes into a 16384-frame history. Each field's 2×128 window and beat levels
are taken at the estimated playback position: frames pushed − `AV_LATENCY_MS` + time
since the last push. This keeps the visuals in step with what is heard. If Nuance
makes no push within 1.5 s (no audio device), the shim falls back to the old
video-paced, silent mode.

## Live audio injection (`nuance-patch/`, `live_*` in the shim)

`src/liveaudio.cpp` in the patched Nuance opens a miniaudio WASAPI **loopback**
device (or a capture device) when a program writes the magic `'VLMA'` to the
mailbox at NUON address 0x80700000. That address is free RAM between the PE image
(ends 0x806ed8b0) and the stack. Nuance polls the mailbox once per video field. The
capture thread writes big-endian int16 L,R frames into the ring at +0x40 (the shim
asks for 16384 frames, 64 KB), then publishes the write count (+0x0C). The rate is
at +0x10 and the state at +0x14 (1 = running). Capture stops on program reload,
exit, or when the magic is cleared.

The shim requests it at start-up and waits up to 12 fields for state 1. In live
mode it pulls new frames into its history every field; if it falls more than
`LIVE_FRAMES - 1024` behind, it skips to the newest 4096 frames. The window follows
the newest audio, so the visuals trail the speakers only by the loopback period.
Tested: 47.9k frames/s arrive at 48 kHz, and the AGC follows the music.

## Effect bank (built-in blob at 0x80637A1C, 0x2BB70 bytes)

- Header: +0x04 effect count (152), +0x10 → load table (kernel 0x5F0 B → IRAM
  0x20300000; 0x20 B → 0x20100AB0), +0x14 → effect table, +0x18/+0x1C end markers,
  +0x90 a float table.
- Effect table at +0xAF0: 152 × {descriptor offset, parameter-program offset,
  category flags, 0}. Preset data ≈ +0x1478..+0x18400; renderer overlays after.
- **Category flags** (byte 2 of each effect-table entry), from the shell's constant
  table (shell data 0x800da8ec):

  | Bit | Name | OSD letter |
  |---|---|---|
  | 0x01 | kvlmFastBit | F |
  | 0x02 | kvlmOverdrivenBit | O |
  | 0x04 | kvlmAmbientBit | A |
  | 0x08 | kvlmMultiColorBit | M |
  | 0x10 | kvlmRAQ1Bit | 1 |
  | 0x20 | kvlmRAQ1xBit | X |
  | 0x40 | kvlmRAQ2Bit | 2 |
  | 0x80 | kvlmClassicBit | C |

  `VLMSetCategory(mask, value)` keeps the effects with `flags & mask == value` (a byte
  list at 0x8066511c, count at 0x806651bc); `VLMTranslateEffectNumber` maps through it.
  The menu names (Chill Out, Techno, Rock/Pop, Classical) probably map to Ambient,
  Fast, Overdriven and Classic; the RAQ bits are the RAQ 1 / RAQ 2 modes.
- **Descriptor records and parameter programs**: see "Parameter programs" below,
  `tools/vlmdump.py` (→ `docs/effects.txt`) and `docs/jaguar_vs_vlm2.md`.
- **`NUON.VLM`** (validator 805da232; found as NUON.VLM or nuon.vlm on the disc):
  - +0x00 'VLMD'.
  - +0x04 a check word derived from the digest and a 4-byte key K.
  - +0x10 MD5 (805e91f8/924a/933c) of K + T (16 bytes at 0x80634be4) + the bank.
    (The key and the exact construction are left out of the public notes.)
  - +0x20 the bank.

  **T is the disc hash**, so a `NUON.VLM` only validates on the disc it was signed for:
  - The PE's MP3 media manager sets T to the MD5 of the 2048-byte ISO 9660 volume
    descriptor it reads at mount (805e7d7e, debug string "VD Hash"). That is sector 16;
    `MP3MediaMgr::Mount` (805de32a) reads it when T is still zero.
  - For a disc whose first track is audio, 805e7c14 ("TOC Hash") first stores an MD5
    of the TOC entries; the VD hash replaces it when the file system mounts. On a
    data-first disc it zeroes T ("First track is data - no TOC hash!").
  - The player finds the file during the ISO 9660 directory scan (805dd8e6, next to
    the `NUON.CD` check), so it goes on a data/MP3 CD.
  - **Verified in the shim:** with `pvd.bin` (a disc's sector 16) next to the `.cof`,
    `-DLOAD_VLM` runs the PE's own 805e7d7e on it. That gave the same MD5 as Python
    for the CHOMP disc's volume descriptor; a bank signed with it was ACCEPTED, the
    same bank with T = 0 REJECTED.

  `tools/mkvlm.py` builds and checks banks: `--table`/`--iso`/`--pvd` for T, `--set`
  to patch longs, `--add-overlay`/`--effect` for new code and effects.

  **Making a disc:**
  1. Master the ISO with a placeholder `NUON.VLM` of exactly the signed size
     (32 + bank bytes) in the root.
  2. Run `mkvlm.py inject image.iso bank.blob [options]`. It hashes the image's
     volume descriptor, signs the bank and writes it over the placeholder; the
     volume descriptor doesn't change, so T stays valid.

  Not yet tried on a real N501.

## Parameter programs (controller 805d94b8, run on MPE3 every frame)

Each effect has a program of 16-byte ops `{w0, w1, w2, dest}`, ended by 0xFFFFFFFF.
- `w0 = n<<16 | a<<8 | opcode`.
- `dest = mode<<16 | long index into the effect's own descriptor`. Mode 0 writes the
  whole long; 1 writes the low 16 bits; 3 writes the high 16 bits.
- The ops rewrite descriptor fields in place before the descriptor is sent to the
  renderer.

| op | meaning | uses |
|---|---|---|
| 0 | dest = w1 + (avg(spectrum[a..a+n]) >> 7) * w2 >> 16 | 0 |
| 1 | dest += same, over the slew-limited copy (+0x400) | 0 |
| 2 | configure analysis: w1 = slew rate, w2 = band preset (0–4), dest = beat config | 152 |
| 3 | as 0 over the slew-limited copy | 0 |
| 4 | dest = w1 + peak(slew[a..a+n]) * w2 | 0 |
| 5 | dest += w1 (long; slow drift) | 294 |
| 6 | dest += w1 + env[a] * w2 >> 14 | 0 |
| 7 | dest = w1 + env[a] * w2 >> 14 | 203 |
| 8 | dest = w1 + level[a] * w2 >> 14 | 39 |
| 9 | dest += w1 (16-bit wrap: phase accumulator / oscillator) | 1184 |
| 10 | analog stick X or Y (bit 16) * w1, optional abs (bit 18) / negate (bit 19); bit 17: set = v >> 6 + w2, else add | 363 |
| 11 | on beat (`env[a] & 0x30000`): dest = w1 + (env[a] & 0xffff) * w2 >> 14 | 214 |
| 12 | as 11, else dest = w1 | 39 |

Sources come from the analysis routine 805d90ee, which works on the audio buffer
0x8062fe40:
- +0x400: a slew-limited copy of the scaled spectrum.
- 7 bands from a preset table at 0x8066cf5c (5 presets of 26 longs). Each preset holds
  bin bounds such as `[0,3,12,18,25,30,40,56]`, weights rising with frequency, and
  attack/decay rates.
- **level[i]**: +0x600 + 4i, each band's instantaneous level.
- **env[i]**: +0x620 + 4i, each band's attack/decay envelope, clamped to 0..0x3fff.
- env[8]: +0x640, the overall-level envelope.
- env[9], env[10]: +0x644 and +0x648, beat channels A and B.

### Window mode (`WIN_MODE`, D-pad up)

The band analysis reads the first half of the window as FFT bins. The Jaguar VLM ran
ib2's DSP FFT for the same purpose ("Spectrum and triggers"; `iandsp.das`). So
mode 1 (the default) puts a Jaguar-exact spectrum in the first half: every 7th sample,
mono 12-bit, 256-point FFT, 128 magnitudes `|re|+|im|`, ported from VLM_PC `ianfft.c`.
The second half gets the mono waveform << sample shift.

With spectrum shift 0, the AGC settles at about 0x100–0x120, its nominal gain.
Effects 28, 29 and 34 then become spectrum-analyser bars. Mode 0 is the old L/R
waveform window. D-pad left/right changes the spectrum shift.

Contact sheets of all 152 effects (one frame each, 2.5 s in, test WAV, SAMPLE_SHIFT 10): `docs/survey_*.png`. Regenerated 2026-11-27 with the pixel-store fix (`gmake EXTRA="-DSURVEY -DNO_CTRL -DNO_AUDIO_OUT -DNO_LIVE"`, about 8 minutes, then `tools/contact.py` over frame1000..1151, 50 per sheet).

## Beat detection (PE parameter 5, 2026-11-27)
Two detectors:
- **VLMBeat** (805d84bc), fed per field with levels (the shim calls it directly; the
  player calls it from the audio DSP's "CD Beat" packet handler, 805d7bc4 / 805db6c6).
  Per channel it tracks peak, interval and beat times (0x806651c4), sets a tempo-lock bit
  in 0x80665210, and a beat flag 0x8062fdb4 (cleared by the controller every frame).
  At its end: `if (param[5] && lock && flag) param[3] |= param[5]`.
- **The analysis' beat channels** (805d8e4e, called twice from 805d90ee with channel id
  1 = A and 2 = B). They take param[3] (the controller passes it in and clears it) and
  produce env[9] / env[10] (+0x644 / +0x648); bits 0x30000 mark a beat, which op 11 / 12
  read (zoom kicks, ray intensity, decay dips).

So **parameter 5 (kvlmBeatDetect) is a channel mask**: 0 off, 1 A, 2 B, 3 both.

**These are the player's RAQ modes** ("Rhythm Acquisition"; nuon-dome.com article on the
N501's VLM: two beat-detection algorithms, RAQ 1 changing colour intensity and feedback
levels, RAQ 2 the geometry, and beat detection can be off). The effects confirm it: of the
op 11/12 beat ops, beatA (RAQ 1) mostly drives the feedback decay (52 of 117), plus zoom
and ray length; beatB (RAQ 2) mostly drives the ray burst's geometry (start radius, field
[13], width). So RAQ 1 = 1, RAQ 2 = 2, off = 0.

The menu modes, from the article, match single `VLMSetCategory(mask, value)` filters on the
effect flags:

| Mode | Effects (article) | Filter | Beat |
|---|---|---|---|
| Manual | 152 | all | RAQ 2 |
| Chill Out | 70 | not Fast, Ambient | off |
| Techno | 76 | Fast | RAQ 1 |
| Rock/Pop | 135 | not Overdriven | RAQ 2 |
| Classical | 55 | not Fast, Classic | off |

Each mode also has Time Random (change effect after a random time) and Power Random
(change on the beat, at random intervals); only Manual can be customised (gain off or 14
levels, beat detection).

**The beat click (parameter 7)** is toggled by the PE's input routine 805d9f3a: buttons
mask 0x00300000 of the controller word (= R and L) held, stick **Y** past +0x4b turns it
on, past −0x4b off (up is positive if Nuance's stick patch has the sign right).

The controller object at 0x80635b5c is filled by 805ed016 from `_Controller[1]` (port 1;
the entries are 16 bytes): +4 = held buttons & 0xff7f0000, +8 = buttons debounced for
900 ticks (10 ms) in bits 31-16, stick X in bits 15-8, Y in bits 7-0. Helpers:
805ed234 = +8 word, 805ed250 = X (bits 15-8), 805ed272 = Y (bits 7-0). 805d9f3a sets
parameter 1 = X, 2 = Y, then with L+R held: Y > +0x4b → param 7 = 1, Y < −0x4b → 0;
X < −0x4b → flag 0x80630698 = 1, X > +0x4b → 0. That flag (used only here) enables, in
player state 0x80609738 == 9, a handler for A (bit 30) and C-right / C-left (bits 16 /
18) that doubles a value 1 → 64 at 0x80665214 and passes it to 805decce(0x806306a0, ...):
most likely the CD seek speed: per the author, on the N501 the C buttons control the CD
during play (C-up / C-down change track, C-left / C-right seek), which fits the
doubling; the details are not decoded. The poll also
checks L+R+Start+NUON (0x30300000) and calls 203009c8(0x45, ...).

The click It plays (805aa9b6) only when VLMBeat sets its beat flag, which needs the
tempo lock and more than 3 consecutive beats; it does not depend on the RAQ setting. The
shim no-ops the click sample (805aa9ea), so it is silent here. On the author's N501
(2026-11-28) L+R + stick right gave no click, in Manual mode with several effects and
music, over several tries: expected, since stick right only clears flag 0x80630698. This
note first said stick X for the click; the helper decode above corrects it to Y.
VLMInit sets it to **2** (and parameter 6, auto gain, to 1). The old `-DBEAT_DETECT` set
1, i.e. channel A instead of B. The player shell writes it in `SetVLMCategory` and the
Pause handler (player.bbo); the values aren't decoded.

In the shim, D-pad down toggles it between 0 and the last non-zero value; the OSD shows
`B2`, and the effect/log lines include `beat N`. The 5 s log line counts the beats seen
on each channel (`beats A B`). `-DTRACE_LOCK` logs lock / param[3] / flag.

### The PE clock is 90 kHz
The clock in the env object (+0x1c) is called by VLMBeat, the analysis' beat channels,
the AGC and VLMTick's renderer timeout. On the N501 it is 0x805daac6, which returns the
word at MPE3 0x20100800. An MPE3 timer interrupt (20300ad4) adds 1 to that word; the
PE's start-up (805a041e) sets the timer to 600 counts (0x257 + 1) of the 54 MHz clock,
i.e. **90 kHz**, the MPEG system clock. The PE's constants fit it exactly:

| Constant | At 90 kHz |
|---|---|
| VLMBeat tempo `5400000 / interval` | BPM |
| VLMBeat refractory 27000 | 0.3 s (200 BPM max) |
| AGC period 90000 | 1 s |
| renderer timeout 450000 (also used elsewhere in the PE) | 5 s |

The shim used to supply a µs clock. That made the tempo BPM / 11 (about 11), and the
integer smoothing `S5 = (9·S5 + rate) / 10` sticks at rate − 9, so the lock (rate within
20% of S5) could never hold. It also ran the AGC 11× too often. The shim now supplies 90
kHz ticks (`pe_clock`; `-DPE_CLOCK_US` for the old clock).

### The level feed
VLMBeat's detector is integer, per call:
- `avg = (999·avg + L) / 1000`;
- `peak = max(998·peak / 1000, avg)` when L ≤ peak;
- a beat when L > peak and the refractory time has passed.

The levels must therefore be large and peaky:
- At `>> 16` (about 60) avg stayed 0 and the peak fell one unit per call, so noise
  counted as beats. The channel levels now use `BEAT_SHIFT` (8); the total level for
  the AGC stays at `LEVEL_SHIFT` (16).
- The full-band level (snare, hats, bass line) blurs the kick, so beats are missed.
  The channels now get a bass band: two one-pole low-passes at about 110 Hz on mono,
  summed per field. `-DBEAT_FULLBAND` restores the old feed.

The player's real feed is the audio DSP's "CD Beat" packet: VLMBeat(+0x0c >> 10,
+0x10 / 10, +0x14 >> 10), from 805d7bc4 / 805db6c6. What the DSP computes is not
decoded.

### Result (2026-11-27)
With live music, beats now reach the effects:
- VLMBeat locks, sets its flag and posts param[3] |= 2.
- Channel B's envelope then stays active for about 93 fields: one post starts a run of
  beat pulses that the effects' op 11 / 12 read.
- Posts are rare, though. S5 climbs slowly from below (39 → 86 in 90 s at ~120 BPM),
  and each missed or doubled beat pulls it back.
- One 60 s run got a post, a 45 s run none.

Logs: `beats A B` in the 5 s line; `-DTRACE_VB=f` dumps both VLMBeat channels per frame;
`-DTRACE_LOCK` shows the lock, param[3] and the flag.

## Pixel stores: negative Y → 0 (Extiva captures, 2026-11-26)
The author recorded the Samsung Extiva (the model before the N501; same VLM-2, 120 presets, no user control of VLM) from a CRT (captures not included here).

Extiva preset names map to our (0-based) effects:

| Extiva | Our effect |
|---|---|
| Maxxed Out 01 | 92 |
| Maxxed Out 08 | 99 |
| Not In Kansas 06 | 147 |
| Not In Kansas 07 | 148 |

**Bug:** in stock Nuance, effects 92, 100, 147 and 148 were bright pastels (cyan, yellow, magenta) with white areas. The hardware shows deep reds, greens and blues.

**Cause: the Nuance pixel store.**
- These effects overdrive the feedback. Overlay 5 computes `fade + (c − fade)·decay` (`mul_p r23,v4,>>#14,v4 ; add_p v6,v4,v4 ; st_p`), with decay above 1.0 or negative: 0x8900 = −1.86 in 2.14.
- Pixels darker than the fade colour therefore come out with a negative Y.
- The MPE manual (pixel data types, pp. 34–37) says stores saturate Y to 0..1, so a negative Y is stored as **$00** and keeps its chroma. On a CRT that shows as deep, saturated colour.
- Nuance 0.6.7 stored **$FF**: `ExecuteMEM.cpp`, `YLookup = {X,FF,FF,FF} //!! was X,FF,0,0 before`. The white then fades back through pastels.
- `mul_p` / `add_p` / `add_sv` in Nuance match the manual (16-bit, wrapping), so only the store differed.
- A full-wrap store (no saturation) was tried as an experiment and gives noise, so the hardware does saturate.

**Fix:** `YLookup = {X, FF, 00, 00}` in `nuance-live`; change 4 in `nuance-patch/`, and upstream PR 01. Before/after against the CRT frames: `nuance-patch/upstream/01-pixel-store-y-saturation/images/`.
- Effect 92 under the fix matches Maxxed Out 01; 147 and 148 match Not In Kansas 06 and 07.
- **Stock Nuance still shows the old white/pastel look.** Only the patched build is accurate here.
- **Effect 99** (Maxxed Out 08) was confirmed by the author live with music: the blocky near-white areas are gone. The headless runs can't show it, because the test WAV never fires its rays and it stays at its fade colour.
- Nuance changes are now kept as separate upstream PRs: `nuance-patch/upstream/README.md`, regenerated with `tools/split_nuance_patch.py`.

## Full resolution and two MPEs (`FULL_RES`, `DUAL_MPE`; the default build since v1.1)

The release build renders at **352x240 on two MPEs (MPE1 + MPE2)**, where the N501 renders
176x120 on MPE2 alone. Both are shim switches: `shim/Makefile` sets
`DEFAULTS ?= -DFULL_RES -DDUAL_MPE`, and `gmake DEFAULTS=` builds the player's own
176x120 single-MPE mode. Survey sheets of all effects in the new mode:
`docs/survey_dual_*.png` (148 effects: 74, 76, 115 and 119 missed their dump window, so
the later tiles run ahead of the file names).

### Why the N501 renders 176x120
- **It isn't a renderer limit.** The geometry routine `805d7f20(zoomX, zoomY, nMPE)`
  derives the render area as 352x240 / zoom. It writes the bank header's runtime area:
  - +0x20 the band height;
  - +0x24 the number of rendering MPEs;
  - +0x30 / +0x34 the x and y range;
  - +0x3c the half-pixel factor;
  - +0x40 the zoom in 8.8.

  Every overlay reads its geometry from there.
- VLMInit (805d8164) and VLMTick (805d8c4e, every frame) both pass zoom 0x20001 (about
  2.0, so 176x120). With 0x10001 the area is 352x240.
- Nothing else depends on the zoom:
  - the framebuffers are already 360x240;
  - effect records use a 360x240 half-pixel space;
  - the overlays work in tiles and spans of 64 pixels or less.
- **The reason was time.** A packet meter in Nuance counted MPE2's executed packets per
  frame on effect 62 (feedback, object, rays):

  | Render | MPE2 packets/frame avg / max | Budget for 20 fps at 54 MHz |
  |---|---|---|
  | 176x120 | 0.88M / 1.59M | 2.7M |
  | 352x240 | 2.21M / 3.17M | 2.7M |

  Packets are a lower bound on cycles, because stalls and DMA waits aren't counted. So
  one MPE can't hold 20 fps at full resolution.

### FULL_RES
- The shim patches both zoom immediates to 0x10001 and resizes the display path to
  352x240. The OSD channel stays 176x120, scaled.
- **Black margins around the framebuffers.** Overlay 1's smear layer (effects 24–31)
  reads each row 2 pixels below, unscaled (2030052e).
  - At 176x120 that is the never-drawn black lower half of the 360x240 buffer, so the
    trails only climb upward.
  - At 352x240 the frame fills the buffer, and "below" was the next buffer's top. Old
    frames then leaked up from the bottom (effect 29 with the stick up).
  - The shim leaves 16 black rows below each buffer and 16 above the first:
    1440 × 256 bytes per buffer, 512-byte aligned like the PE's.
  - `-DNO_FB_MARGIN` restores the leaking look.

### DUAL_MPE: the renderer's unfinished two-MPE path
**What the code already supports.** The renderer was written to run on two MPEs; the
PE just never enables it.
- The geometry routine's third argument (header +0x24) is the number of rendering MPEs.
  With 2, the band height is 32 rows, and the kernel's band loop (203001b6) gives each
  MPE every other band.
- The kernel picks its band set from `configa >> 9`: 0 on MPE0 and MPE1, 1 on MPE2 and
  MPE3.
- Overlays 4, 6 and 10 clip their drawing to the bands.
- The intended partner was MPE0: overlays 2, 7, 8 and 9 return at once there (common
  routine 203005e6). On the N501, though, MPE0 runs the audio DSP, which is presumably
  why the PE passes 1.

**What the shim does**
- It patches the `mv_s #1,r2` at 805d8182 and 805d8c62 to `mv_s #2,r2`.
- It redirects VLMInit's MPEStop, MPELoad and MPERun (805d8204, 805d8230, 805d826c), so
  whatever is done to MPE2 is also done to the helper.
- It sends each frame packet to both renderers.
- **The helper is MPE1** (`-DHELPER=n`). MPE0 can't be used in Nuance: it is the media
  MPE that runs the mini-BIOS and its file I/O, and `MPERun` on it sends the mini-BIOS a
  start packet instead of jumping. On MPE1, overlays 2, 7, 8 and 9 run on both
  renderers, which compute identical values.
- **A frame is done when both kernels are back in their idle loop** (pcexec in
  203000a6..203000b2, read with `_MPEReadRegister`). Replies only trigger that check:
  the BIOS keeps a single received comm packet and the next one overwrites it, so two
  replies in one field arrive as one.

**Three band bugs.** A single band hides all three. The shim patches them in the bank in
memory, and only under `DUAL_MPE`:
1. **Overlay 5 (feedback) clips a band's end exclusively.** The kernel passes an
   inclusive end (start + height − 1, at 203001da), so the feedback never draws a band's
   last row.
   - In the stock renderer that row is only the frame's bottom row, which is why row 119
     is always black.
   - With two MPEs, every 32-row band lost a row, and the feedback smeared it into
     stripes.
   - `dual_patch_feedback` makes yend (end + 1) << 16: 20300748 `asl #-16,r31` →
     `add #1,r31`, and the `nop` at 2030074e → `asl #-16,r31`.
2. **Overlay 1's border variant (`0010.03xx`, 22 effects) mutates its record.** It draws
   four edges by rewriting record words 0 and 1, and leaves the last edge there.
   - The record is loaded once per frame, but the handler runs once per band. So later
     bands drew from the wrong area: scanlines at the bottom of effects 7, 8 and 24–30.
   - `dual_patch_layers` branches the epilogue (203006fe) to a stub in dead code at
     2030072a. The stub writes the original area back, then runs the epilogue.
3. **Overlays 4 and 10 read the band height as 16.16.** The kernel and overlay 6 use
   whole rows.
   - With one MPE the geometry routine writes 0x00770000, which happens to work. With
     two it writes 0x20: 1/2048 of a row to these overlays, so 24 effects drew nothing.
   - `dual_patch_bandheight` turns their `ld_s $20100020,r1` into `ld_w $20100022,r1`,
     which gives 0x00200000 = 32.0.

**Cost** (packet meter, 352x240, budget 2.7M per frame at 20 fps)
- Effect 62: MPE1 0.98M average, MPE2 1.34M. One MPE needed 2.21M.
- Dual 352x240 is in the same load class as what Samsung shipped:
  - mean of the per-effect averages: 1.39M per MPE, against 1.22M for the stock
    176x120 on one MPE;
  - worst peaks: 3.70M against 3.63M. The stock player is itself over budget on the
    peaks of 13 effects.
- Nuance doesn't count cycles, so it runs this at host speed.

## Open items

0. **The public firmware update** (https://www.nuon-dome.com/n501firmware.html: `nuon.zip` =
   `NUON/NUON.CD`, `nuon51.zip` = the same as an ISO) is a NUON ROM disk (`NUONROM-DISK`;
   files `nuon.n16` and `nuon.run`). The updater `nuon.run` carries a complete 2 MB flash
   image at file offset 0x34048 of `NUON.CD`.
   - It is BIOS 1.3.52; the v1.2 dump is 1.3.42, with PE v1.3.45.
   - Its packed PE is at 0x60000 as usual: 43 sections, entry 0x805a0000. Unpacked
     (`tools/repack.py`), it has MD5 fac107a4ce227b634ff92e332ee95ff8, not
     480df604…, and is 1,240 bytes larger.
   - Of its 29 loaded sections only one is identical. The `text` section grows from
     431,736 to 432,888 bytes, and every shim patch site and the built-in bank
     (0x80637a1c) hold different bytes.
   - Supporting it means mapping every PE address the shim uses to the 1.3.52 build.
     Whether its VLM-2 (bank, renderer, manager) differs beyond being moved is still
     unchecked.

1. **Exact sample format/scale** written by the player BIOS's audio driver (control
   block DMA'd to 0x8074FF00 in the BIOS area; the tap lives in the BIOS, not the PE).
   Current choice: 16-bit samples << 10 in longs, L then R, newest 128 per field
   (see "Sample scale" above); the true BIOS scale is still unconfirmed.
   **Calibrating against a real N501:**
   - Play the same track on both.
   - Hold an effect with NUON, then step L/R (sample shift) and C-left/C-right
     (level shift) until it matches.
   - Save with C-up; `vlm2scale.txt` then records per-effect values.
   - If the values cluster by record type (see the OSD flags and the kprintf tags),
     that shows whether the scale really differs per effect or per overlay.
2. **Descriptor fields:** the main record types are mapped (see "Record types" below).
   Still open:
   - (solved: the "?" fields and the object shape format; see "Record types" and "Object shapes".)
   - (solved: table T is the disc's volume-descriptor MD5; see "NUON.VLM" above.)
3. **Beat detection is weak** (see "Beat detection"). The chain works with the 90 kHz
   clock and the bass-band feed, but VLMBeat posts rarely. Next steps:
   - decode what the audio DSP sends in the "CD Beat" packets (the real feed);
   - check on the N501 whether the beat click (L+R + stick up) clicks regularly with
     a steady 4/4 track (techno around 128 BPM), in Manual or Rock/Pop (RAQ 2), waiting
     a minute: regular clicks mean the real feed locks easily and ours is the weak link.

## Record types (descriptor fields)

How these were found:
- Record 0 (overlay 9) from its code.
- The rest from single-field `NUON.VLM` edits (`mkvlm.py --set`, run through the PE
  validator with `-DLOAD_VLM`, compared frame against frame) on effects 26, 42, 52
  and 62.
- Fields that a program rewrites every frame were tested by changing the op's base
  value instead.
- Untested fields are left out. The last guessed fields were settled from the overlay code (overlays 5, 7, 8) plus experiments; animated frames carry some timing noise, so small differences alone don't count.

`tools/vlmdump.py` prints these names in `docs/effects.txt`.

| Tag / overlay | What it draws | Fields |
|---|---|---|
| `0031.xx09` / 9 | **colour oscillators**: palette colours from sine waves | [0,1], [3,4], [6,7], [9,10] = 16-bit phases (op-9 steps); [2], [5], [8], [11] = one `amp<<4 \| base` byte per phase (out = base·16 + sin01·amp·16, giving R, G, B and a fourth channel → YCrCb via a matrix); [14] = `count \| mode<<8 \| dest<<16` (mode 1 = sum of sines to one scalar) |
| `0030` / 5 | **feedback**: transform the previous frame and fade it (the Jaguar's DVF) | [0] area w,h; [1] buffer w,h; [2]/[3] shift X/Y per frame (16.16); [4]/[5] zoom X/Y (16.16, >1 expands); [6] rotation per frame (0x10000 = 360°; 0x2aaa gives hexagonal trails); [7].hi decay (2.14: 0 = no feedback, 0x4000 = keep all, 0x3e00 = slow fade); [8] DMA flags; [9] colour source (0 = [11], n = palette entry n); [10] edge colour (overlay 5 fills a 64-word strip at 0x201009b0 with it, for samples outside the area; invisible when zooming in); [11] fade colour |
| `0031.xx07` / 7 | **ray burst**: radial rays | [3] ray width/glow; [4] length; [6] angular step (0x1550 → 12 rays, 0x4000 → 4); [8] ray start radius (added to the length/width setup; 0x00400000 hollows the centre); [10] ray colour (YCrCb + intensity byte); [12] intensity |
| `0031.xx08` / 8 | **figure**: symmetric harmonograph / Lissajous plot | [0]/[1] plot origin x/y (overlay 8 adds half of stretch × points to [0] to centre the plot); [2] symmetry flags (byte 2: 0x0f mirrored, 0x01 single); [4] X stretch; [5] size (16.16); [6] point count; [7] dot intensity (0 = invisible); [9].hi, [10], [11] wave frequencies (phase-stepped) |
| `0031.xx0a` / 10 | as overlay 8, plus a waveform plot injected into the feedback (effects 0–23) | as overlay 8; [13] plot config (`1001001f` …) |
| `0071` / 6 | **object**: a vector shape (polylines) from bank data; the built-in one is **Jeff Minter's llama** | [0] centre x\|y (half pixels; 180,120 = screen centre); [1] not read; [2]/[3] colour 1 → colour 2 along each line (YCrCb + intensity); [4] size x\|y (bits 16–25 / 0–9; 0x100 = 1 shape unit per half pixel); [5] style: bits 30–31 brightness boost (0 dim … 0xc bright), bits 24–27 line intensity (0 = invisible), low byte pen width (0 = nothing, 2–3 normal, 6 thick/soft); [6] rotation (0x10000 = 360°, 0 = upright; the built-in effects use 0x4000); [7] shape stream (bank offset; see "Object shapes") |
| `0011` / 2 | **shaded area**: a 4-corner gradient (the Jaguar's "colour plasma area") | [4], [6], [8], [10] corner x,y (phase-stepped, so the gradient drifts); [5], [7], [9], [11] corner colours |
| `0010` / 1 | **layer**: clear / fade / band fill | [1] buffer w,h; [2] mode or band colour (variant 3: a band at the bottom; variant 1: 2 = decay, 0 = crisper); [3] clear colour (confirmed); [8] DMA flags |
| `0000` / 3 | **fade / smear layer** | [3] colour; [4]/[5] zoom X/Y of the layer (0x10000 = 1; 0xfff0 shrinks slightly, so it smears; 0xc000 stretches X visibly); [8] colour source (0 = [3], 4 = palette entry 4) |
| `0001` / 0 | marker: no overlay code; precedes the object records ([0] = 1) | – |
| `0001.000b` / 11 | **alpha** (new, `overlays/alpha.s`; not in the built-in bank): the Jaguar's starfield, wave surface and ring of pixels | [10] mode 0 / 2 / 9 / 10; [11] symmetry; [5] colour; [6] Sx\|Sy; [7] cx\|cy; [8] clip W\|H; the rest per mode (see "The alpha overlay") |
| `0010.000c` / 12 | **sharp feedback** (new, `overlays/sharpfb.bin`): overlay 5 with point sampling | as `0030` / 5; the tag must load block 0 (bit 20), see "Sharp feedback" |
| `0010.000d` / 13 | **subtractive sharp feedback** (new, `overlays/sharpsub.bin`): overlay 12 with a Jaguar-like fade | as 12, but [7].hi is the subtract amount k (Y × 64) and [11] is unused |

### Object shapes (overlay 6, `0071` word 7)
The shape is a stream of big-endian words, read through a 64-long window (any length):
- **(x, y) int16 pair: a point.** At the start or after a pen-up it is a move; after
  that each point draws a line from the previous one, shaded colour 1 → colour 2.
- **`0x8000xxxx`: a command,** `xxxx & 15` (jump table in overlay 6's data, 0x20100d40):

  | Cmd | Words after | Effect |
  |---|---|---|
  | 0, 5 | 1 | word → [5] high half (style) |
  | 1 | – | end |
  | 2 | – | pen up (next point starts a new polyline) |
  | 3 | 1 | colour 1 |
  | 4 | 2 | colour 2, colour 1 |
  | 6 | 1 | load a 16-colour palette from that bank address |
  | 7 | – | colour 1 = palette[(w >> 8) & 15], colour 2 = palette[(w >> 12) & 15] |
  | 8 / 9 | 0 / 1 | add bits 4–15 to / set a counter at 0x20100d70 (nothing in overlay 6 reads it) |

- **Points** are rotated by [6], scaled by [4] (0x100 = 1 unit per half pixel), offset
  by the centre [0], then halved by the header's half-pixel factor (+0x3c).
- **Built-in shapes:** the bank holds one shape twice (+0x18d50, used by 116 records;
  +0x184d8, used by 12). Both are a 28-point **llama** outline, about 110 × 105 units.
  The built-in effects draw it tiny (size 0x18 ≈ 5 pixels, or 0x68 in effect 42),
  rotated 90° in the brightest glow style, so it reads as a glowing blob or ring.
  With rotation 0, crisp style and size 0x100 it is a clear llama in profile.
- `vlmdump.py` decodes the shapes at the end of `docs/effects.txt`. Effect specs can
  define new ones (`shape NAME ...` and `7=@NAME` in `mkvlm.py`). A square with a
  separate diagonal (pen up) rendered as expected.

Record-type pairings in the bank:
- feedback (`0030`) + object (`0071`) + optionally rays (overlay 7): effects 52–151;
- colour oscillators + figure (overlay 8) + layers + object: effects 24–51;
- colour oscillators + figure-with-waveform (overlay 10) and layers, no object:
  effects 0–23.

## Renderer overlays and new effects (`overlays/`)

### Overlay interface (MPE2, from `extract/dis/r_kernel.s`)
`tools/fixregs.py` rewrites vmdisasm's `??register` operands (absolute DTRAM/DTROM
loads and stores) with their real addresses; the `r_*.s` files have been through it.

- **Image:** every overlay image starts with the same 0x4dc-byte kernel; loading an
  overlay DMAs the whole image to 0x20300000, over the running kernel. The record
  handler is at **0x203004dc**. Images are at most 0x1000 bytes (about 0xb24 for the
  handler). Load-table entry (32 bytes): `{code off, 0x20300000, size, 0, data off,
  DTRAM dest, size, 0}`; the kernel copies `(size >> 2) + 1` longs of each.
- **Selection:** the tag's low byte indexes the load table (`bits #7`, 0xfe = skip,
  0xff = end) with **no count check**, so a bank can add overlays.
- **DTRAM the kernel provides:**

  | Address | Contents |
  |---|---|
  | 0x20100000 | first 0x80 bytes of the bank header (+0x2c audio buffer, +0x34 band rows) |
  | 0x20100080 | the current 64-byte record (tag at 0x201000bc) |
  | 0x201000c0 | DMA command block the kernel uses |
  | 0x20100160 | comm packet from MPE3 |
  | 0x20100184 | framebuffer address; 0x20100194 bank; 0x20100188 frame << 16 \| effect (comm packet word 3; the kernel echoes the frame in its 0xBABE reply); 0x201001ac audio buffer |
  | 0x20100190 | bits 0–2: audio blocks loaded; bits 8–15: overlay loaded |
  | 0x201001b0 / 0x201003b0 / 0x201007b0 | blocks 0 / 1 / 2 (tag bits 20 / 21 / 22), copied from the buffer at header +0x2c ("scaled / raw / knob audio"). **Overlay 5 needs block 0**: its divide (0x20300e06) takes its seeds from a table at 0x201001b0+ (the static bank has a reciprocal table at +0x2c → +0x90). With the bit clear, whatever is left there wrecks the transform: a dot floods a quadrant or repeats as nested ×3 copies. It doesn't need block 1 |
  | stack | grows down from 0x20101000 |

- **Calling:** tag bit 16 set (`0001`, `0031`, `0071`, `0011`): the audio blocks the
  tag asks for are loaded, then the handler is called once. Bit 16 clear (`0030`,
  `0010`, `0000`): the handler is called once per horizontal band (0x20100034 = rows).
  The kernel saves v1, v2 and v4 around the call; return with `rts`.
- **Pixels:** direct-mode main-bus DMA, as the kernel's own fill does. Command block
  `{0x082dc040 (direct | 360 wide | 32bpp), framebuffer, len<<16 | x, len<<16 | y,
  colour}`, then `st_s` its address to `mdmacptr` and wait for `mdmactl` bits 0–4 to
  clear.
- **Order:** the feedback overlay (5) rewrites the whole frame from the previous one,
  so anything drawn directly must come after it in the descriptor. (The ray burst comes
  before because it only queues a command list.)

### Building the bank
*(Needs `tools/mkvlm.py`, which is not in the public repository; kept for reference.)*

From a Command Prompt, `build_bank.bat` (repo root, runs from any directory) does all of
the below except the shim: `build_bank` for the normal bank, `build_bank sharp` to also
copy the sharp bank over `shim\NUON.VLM`. Otherwise run these from the repo root in Git
Bash (the bat calls Git for Windows' bash for `build.sh` itself).
```sh
bash overlays/build.sh       # alpha.bin/.dat (overlay 11), sharpfb.bin (12); sharpsub.bin unused
python -I tools/mkvlm.py build extract/vlm_builtin.blob shim/NUON.VLM \
    --add-overlay overlays/alpha.bin overlays/alpha.dat 201005c0 \
    --add-overlay overlays/sharpfb.bin overlays/sharpfb.dat 20100e30 \
    --add-effect overlays/starfield_effect.txt --add-effect overlays/surface_effect.txt \
    --add-effect overlays/ring_effect.txt --add-effect overlays/jag15_effect.txt
cd shim && gmake EXTRA="-DLOAD_VLM -DSTART_EFFECT=155"   # add -DHOLD to stay on it
```
- This gives **effects 152 (starfield), 153 (wave surface), 154 (ring) and 155 (Jaguar
  preset 1-5)**; the 152 stock effects are unchanged. A/B step into them like any other
  effect. The overlays must be added in this order (11 = alpha, 12 = sharp feedback;
  no added effect uses 12, it is there for `--sharp-feedback`).
- `--sharp-feedback 12` (after the overlays) points overlay 5 at overlay 12, so **every
  stock feedback effect turns sharp** (127 of the 152 use overlay 5): an opt-in look,
  see "Sharp feedback". `shim/NUON_SHARP.VLM` is the same bank built with it; copy it
  over `NUON.VLM` to try it.
- `--add-effect` copies the effect table to the end with one more entry and raises the
  count at +0x04. The PE takes the count from there (VLMInit 805d82e2), and its
  category list is a 160-byte array (0x8066511c), so **at most 160 effects**.
- `--effect N=SPEC` replaces stock effect N instead.
- Each `overlays/*_effect.txt` holds an effect's records and program as text: records
  and ops copied from stock effects, plus new ones.
- `tools/fieldtest.sh` deletes `shim/NUON.VLM` when it finishes; rebuild it afterwards.

### Sharp feedback (overlay 12, `overlays/build_sharp.py`)
VLM-2's smoke comes from overlay 5's sampling. Its pixel routine (0x20300a4c, the only
entry its routine table at 0x20100e40 selects) reads each output pixel's four source
neighbours, stepping between them with `addr #±$10000` on ru/rv and rx/ry, and blends
them by the coordinates' fractions (`mul_p ru/rv`: bilinear), then applies
`fade + (c − fade)·decay`. A bilinear resample every frame is a low-pass filter, so
every feedback trail blurs into smoke. The Jaguar's blitter copied the nearest pixel.

`build_sharp.py` copies overlay 5 (code and data, byte for byte) and changes two things:
- **Point sampling:** the ten neighbour steps in the loop (0x20300a8e–0x20300b1e) become
  `addr #0`. They are 16-bit `addr #n` with a 5-bit n in bits 5–9, so clearing those
  bits keeps every length. All four reads hit one pixel, the differences are zero, and
  the output is the floor sample. Checked by disassembly: only those ten operands differ.
- **Half-pixel bias:** floor needs the coordinates at pixel centres. At zoom 1 they sit
  on whole pixels give or take an LSB, so floor flips to the neighbour wherever the
  rounding goes negative (a dot floods outward). On average it also drifts the picture
  half a pixel per frame: a dot at the zoom centre streams downward (45 pixels after 30
  frames, against 1 with the bias). The band setup's `jsr $20300822` at 0x20300810 goes
  to a 12-byte stub in the image's spare tail (0x20300f14), which adds 0x8000 to the
  start coordinate (r25, r26) and jumps on. The record's shift fields [2]/[3] did not
  do it.
- The record is a `0030`-style record with tag `0010.000c`: overlay 12, block 0 only
  (which it needs, see the DTRAM table). The fields are overlay 5's.
- **The look:** crisp dots and streaks. With long decays and small zooms, nearest
  neighbour magnifies old pixels into blocks (effect 62 with `--sharp-feedback` turns
  into large squares), which is probably why VLM-2 blends. Short decays suit it.
  The fade is still overlay 5's multiply, so dim tails linger where the Jaguar's
  subtraction ended them. Fading towards Y = 0 instead of black (16) helps, because
  pixels drop below black sooner. Overlay 13 subtracts instead (below).

### Point detail: short fades, not sharp sampling (verdict, 2026-11-25)
Preset 1-5 was tried three ways, the same rings and settings (zoom 1.53, decay 0x1c00
towards Y = 0) over three feedbacks: sharp (overlay 12), sharp with the subtractive fade
(13), and the **stock bilinear feedback (5)**. The author's verdict: the stock feedback
looks "way better", and 12 and 13 hardly differed from each other.
- **For effects that need point-style detail, use a short fade with the stock
  feedback,** not the sharp overlays. The smoke is the blur piling up over a long fade;
  with a dot gone in about 3 frames it has no time to build, and the bilinear blend
  then softens the trails nicely instead of magnifying them into blocks.
- The fade model hardly matters at this length: multiply and subtract both end a dot
  within 3–5 frames, so they differ only in that brief tail.
- Effect 155 is the stock-feedback version; the sharp and subtractive versions
  (effects 155/156 of commit 20daa31) were dropped. Overlays 12/13 stay: 12 for
  `--sharp-feedback` on the stock effects (being judged), 13 as a documented experiment
  (built, not added to the bank).

### Subtractive fade (overlay 13, `sharpsub.bin` from the same script; not in the bank)
The Jaguar fades DVF by subtracting intensity, so a dot ends after a fixed number of
frames with no dim tail. Overlay 13 is overlay 12 with the end of the pixel loop changed
(four instructions, same lengths):
```
sub  r23,r16,r24          ; Y - k   (was addr #0,ry + sub_sv v6,v4: c - fade)
abs  r24                  ;         (was add_sv v3,v4: a bilinear term, zero now)
mul_p r24,v4,>>#14,v4     ; c * |Y - k|   (was c * decay)
sub_p v6,v6,v6            ; dead    (was add_p v6,v4,v4: + fade)
```
- k is the decay word's high half ([7].hi, in Y × 64 units: 0x500 = 20). Y' =
  Y (Y − k) / 256: Y 235 fades 197, 136, 62, 10, gone, about the Jaguar's 5 frames at
  −51 per VLM-2 frame. Dim pixels drop out at once, bright ones hold for a few frames.
- Cr and Cb are scaled by the same factor, so the colour fades with the brightness. A
  Y-only subtraction would leave the chroma behind at Y = 0, which shows as dark colour.
- **The abs mattered in stock Nuance:** there, a negative Y saturates to **0xff (white)**
  on the pixel store (`SaturateColorComponentsOrg`, commented "was X,FF,0,0 before"; the
  first try filled the screen with white blocks). That is a Nuance bug: the manual and
  the hardware give 0, and `nuance-live` is now fixed (see "Pixel stores: negative Y
  → 0"). The abs is harmless either way. Below k, |Y − k| keeps Y' under k²/1024 (0.4
  for k = 20), which stores as 0.
- In the loop, v6 (r24–r26) is free once the fade colour is unused; the epilogue
  restores it. The `addr #0` removed is one of the zeroed neighbour steps.
- **The look (1-5 on it, since dropped):** the faint grey haze of 155's multiplying fade is gone; the
  dots stay full colour until they vanish. The magnified blocks at the edges remain:
  they come from the zoom (1.53 per frame over a 5-frame life), which the Jaguar has too.
  A larger k shortens them (k = 0x800 dies in 3–4 frames).

### The alpha overlay (Jaguar alpha module: sub-modes 0, 2, 9, plus 10)
Overlay 11 (`overlays/alpha.s`, tag `0001.000b`) ports VLM_PC `alpha.c`. Word [10]
picks the mode, numbered as the Jaguar's sub-modes:

| Mode | Jaguar | What it draws | Fields |
|---|---|---|---|
| 0 | 3D starfield | three LFSRs (taps 0x3500) give x, y, z, offset by px/py/pz | [0] count−1; [1] seed; [2]/[3]/[4] px/py/pz (16.16); [9] z below which stars are 2×2 |
| 2 | WaveSurf | a grid of points; rows recede in z, heights from the wave table (the Jaguar's uncentred read) | [0] cols−1 << 16 \| rows−1; [1] amplitude; [2] x spacing; [3] y offset; [4] first-row z; [9] z step per row (all 16.16); [12] phase; [13]/[14] phase step per point / per row |
| 9 | Ring of pixels | a Lissajous ring: y = wave(mul1·phase), x = wave(mul2·(phase + offset)) | [0] points−1; [1] Rx << 16 \| Ry (pixels); [2] mul1 << 16 \| mul2; [9] dot size; [12] phase; [13] x phase offset |
| 10 | Ring in a delay line | mode 9 plus up to 9 older copies of itself, each aged (the Jaguar's dbeast delay line) | as mode 9, plus [3] colour phases c << 16 \| r; [4] copies << 24 \| spacing << 20 \| buffer << 16 \| radius growth per frame of age (signed 8.8 px); [5] colour step per frame of age dc << 16 \| dr; [6] wobble amplitude Ax << 16 \| Ay; [14] wobble phases px << 16 \| py |

- **Common fields:** [5] colour (Y scaled by intensity); [6] Sx\|Sy (projection
  scale); [7] cx\|cy (centre); [8] W\|H (clip); [11] symmetry mask.
- **Symmetry** (the Jaguar's planar symmetry, every mode): bit 0 plots the point,
  bits 1–3 its mirrors (−x, y), (−x, −y), (x, −y) about the centre, and bits 4–7 the
  same four of the transposed point (y, x). The Jaguar mirrors about 382 on its square
  screen; here it is relative to the centre. 0xff gives an 8-way kaleidoscope.
- **Projection** (modes 0, 2): `screen = xi·S/z + centre` with xi in the Jaguar
  starfield's units (16.16 >> 14) and z 1..511, intensity (511 − z) << 7, as on the
  Jaguar. Jaguar `x·128/z + 192` on a 384 screen becomes Sx = 59, Sy = 54 (round on a
  4:3 display), centre 88,60.
- **Mode 10, the delay line.** On the Jaguar, slots 2 and 3 are the two delay-line
  slots (`initdela`). Every frame dbeast stores the object and redraws older copies (15
  of them, every other entry, ages 2–30 frames), and each redraw ages the copy (for a
  ring: radius += [0x40] >> 3, CRY colour += [0xD8]/[0xDC]). Mode 10 keeps a history
  per ring:
  - Buffer n (0, 1) is at 0x201003c0 + n × 0x100. It holds a magic word, frame << 16 \|
    effect, the write index, frames since the last store, the live entry, and 9 stored
    entries of 6 words (wobble offset, radii, phase, x offset, colour phases, dot size).
  - Every `spacing` frames the live entry is stored. The newest `copies` entries are
    drawn oldest first at their real age k in frames (radius + k·growth, colour +
    k·step), then the live ring.
  - It sits in block 1 (0x201003b0..), which no record of such an effect may load
    (feedback goes through overlay 12 with tag `0010.000c`), so it persists from frame to
    frame. Another effect, or a gap of more than 3 frames, clears it.
- **Colour (mode 10):** the Jaguar's CRY walk. Each phase folds as the Jaguar does,
  `|((v >> 11) & 0x1e) − 15|` (16-bit phases, i.e. the Jaguar's 16.16 values >> 5). The
  result is the colour byte c << 4 \| r, looked up in a 256-entry table of CRY colours as
  YCrCb (`overlays/cry_rgb.py`, from VLM_PC's provisional table, BT.601).
- **Wobble (mode 10):** the ring's centre is [7] + A·wave(p). The symmetry still mirrors
  about [7], as the Jaguar mirrors about its screen centre while the ring wanders.
- **Divide, waves, colours:** the MPE has no divide, so the overlay uses a table of
  16384/z. The wave table is a 257-byte sine (0x80 centre), where the Jaguar picks one
  of its tables per object. With the CRY table they make the 0x904-byte data block at
  0x201005c0, over blocks 1 and 2. The handler clears those blocks' "loaded" bits, so
  later records reload them.
- **Code layout:** the handler saves `rz` and calls three leaf routines (`wave`,
  `project`, `plot`); mode 10 loops over the copies through mode 9's point loop. Scratch
  words live in DTRAM at 0x20100ed0+, because absolute `ld_s`/`st_s` can't reach
  instruction RAM. That is below the end of overlay 5's own data, so clear of the stack.
  The code is 0x6a8 bytes; the image is 0xb84.
- **20 Hz:** speeds are per VLM-2 frame, so a Jaguar per-frame step is ×3, or ×1.5 for
  a preset the Jaguar ran at 30 fps, like 1-5. VLM_PC `data/deepdive` has each preset's
  pace.
- Not ported: rotational symmetry and the Jaguar's choice of wave tables.

### The effects
- **152 starfield:** feedback (zoom 1.06, decay 0x2400), then stars, each with a short
  trail. Decay was 0x3e00 (×0.97): long smoky warp streaks. 0x2400 was chosen over
  0x3000 and 0x3600 in an A/B (see "Point detail: short fades").
  - pz falls by 8 + overall envelope × 16 per frame (op 6, which no built-in effect uses);
    z wraps at 512, so a star comes through in about 3 s (was 2 + env × 8: 13 s).
  - Band-0 envelope sets the star count.
  - The stick steers (px/py). Effect 62's stick→decay op was dropped: stick X past
    about +100 pushes decay over 0x4000, so trails brighten until the screen goes
    white. Effect 62 itself does this when pushed right.
  - Beat B dips the decay (op 12, which falls back to its base between beats).
- **153 wave surface:** a 32×16 grid from z = 400 to 100, over a fading clear (the
  feedback record with no zoom, decay 0x2800).
  - Band-0 envelope sets the height.
  - The overall envelope speeds up the scroll.
  - Stick X bends the rows; stick Y moves the surface.
- **154 ring:** a 256-point 2:3 Lissajous ring in feedback (zoom 1.016, decay 0x3400).
  - The figure morphs (x phase offset += 0x40000 per frame), and the overall
    envelope spins it.
  - Band-0 envelope swells the radius.
  - Stick X morphs it by hand; stick Y zooms.
  - Beat B cuts the trails short.
- **155 Jaguar preset 1-5** (`overlays/jag15_effect.txt`): the stock feedback with a
  short fade, then two mode-10 rings with 8-way symmetry, with values from
  `vlmpc --dump-preset 1 5`. See "Point detail: short fades".
  - Feedback: overlay 5 with tag `0010.0005` (block 0 only: the stock `0030` would load
    block 1 over the rings' history), zoom 1.53 (the Jaguar's 1.33 per frame at its
    30 fps; beta.c's blitter steps 0.754 source pixels per pixel), decay 0x1c00 towards
    Y = 0.
  - Ring A: 5 points, 2:1, dots 1–2 px; 9 copies 2 frames apart, shrinking 2.9 px a
    frame. Its offset, radius and dot size follow band 0 (the Jaguar's envelope 0).
  - Ring B: 11 points, 1:1 (an ellipse); 9 copies expanding 2.5 px a frame, their
    colours sweeping the CRY range (the expanding multicoloured echoes).
  - Stick X zooms the feedback (±0.25); stick Y spreads or gathers ring B's echoes.
    Beat B dips the decay.
  - Compared with VLM_PC renders of 1-5, it has the structure and the colours. The
    trails are softer and coarser (20 Hz, lower resolution).
- A clean shape needs a real clear. Effect 27's `0010` layer only decays, even in its
  crisp mode, while the feedback record with decay 0 repaints the frame in its fade
  colour.
- **Tested in the shim:** the validator accepts the bank; all three render and hold;
  8-way symmetry draws without stalling the renderer. Effect 0 from a bank with an
  added overlay is byte-identical to the built-in bank's.
- **Not tested:** MPE2 time on real hardware (Nuance isn't cycle-accurate; one DMA per
  point per symmetry copy). A real disc needs the bank signed for it (`mkvlm.py inject`).

## Layout (public repository)

```
shim/          vlm2run.c (the runner), Makefile, vlm2.wav (generated test track)
release/       VLM2.bat, make_vlm2run.ps1 (BIOS + vlm2app.cof -> vlm2run.cof), make_zip.ps1, nuance.cfg
tools/         extract_pe (BIOS -> extract/), unpack/repack/merge COFF, romdisk,
               xref/annotate/disasm_all, mkcoff, raw2png, contact, make_test_wav,
               nuance_run.ps1, vlmdump (bank decoder), fixregs (vmdisasm's ??register),
               split_nuance_patch
overlays/      new renderer overlays (source): alpha.s, build_sharp.py, cry_rgb.py, build.sh, *_effect.txt
nuance-patch/  the Nuance changes, one upstream PR per folder
docs/          technical-notes.md (this file), jaguar_vs_vlm2.md, effect contact sheets
extract/       (local only, from your BIOS) carved COFFs, vlm_builtin.blob, dis/
```
