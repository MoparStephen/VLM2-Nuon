# Jaguar VLM → NUON VLM-2: how the effect engine evolved

Sources:
- **Jaguar VLM:** the Jaguar CD VLM source (`vlm.s`, `omega.gas`, the module
  `.gas` files, `iandsp.das`), as modelled bit-exactly in VLM_PC (`src/core/omega.c`,
  `ianfft.c`).
- **VLM-2:** the PE v1.3.45 in the DVD-N501 BIOS:
  - parameter-program interpreter: 805d94b8, opcodes via jump table 0x8066d164;
  - analysis: 805d90ee;
  - renderer overlays: `extract/dis/r_ov*.s` (made locally from your BIOS, see technical-notes.md).

`tools/vlmdump.py` decodes every VLM-2 effect into `docs/effects.txt` (generated locally, not in the repo).

## At a glance

| | Jaguar VLM (1994) | VLM-2 (NUON, c. 2000) |
|---|---|---|
| Presets | 9 banks × 9 effects (+ hidden bank 0), chosen by pad digits | 152 effects in one list, each with a category flags byte; random/category modes |
| Preset structure | up to 6 **slots**, each an object run by a GPU **module** (alpha, beta = digital video feedback, gamma, delta, epsilon, theta, sigma, tau, shu; psi = audio analysis; dbeast = delay lines) | a list of 64-byte **records**, each run by one of 10 MPE2 renderer **overlays** paged in from the bank (tag `TTTT.VVOO`, OO = overlay) |
| Where effects run | GPU (modules), DSP (FFT), 68000 (UI/editor) | MPE2 (renderer overlays), MPE3 (PE controller: analysis + parameter programs), audio DSP (spectrum + beat) |
| Audio front end | ib2's DSP FFT: every 7th sample, mono 12-bit, 256 points, 128 magnitudes `\|re\|+\|im\|` | 1 KB window from the BIOS audio DSP: 128 spectrum bins (first half; the band analysis treats it as FFT bins) + 128 waveform samples |
| Spectrum analysis | psi: **5 triggers** (band LO..HI over a MIN level) firing ADSR envelopes | 7 **bands** per preset table (5 tables at 0x8066cf5c: bin bounds `[0,3,12,18,25,30,40,56]`, per-band weights rising with frequency, attack/decay rates); instantaneous levels +0x600, envelopes +0x620, overall +0x640, 2 beat channels +0x644/+0x648; AGC on the spectrum (gain = 0x4000 / level) |
| Oscillators | 8 per slot: `phase += step` each frame; type = wave table (interpolated), ramp, constant, user X/Y | op 9 = 16-bit phase accumulators (`step R[i].hi/.lo += k`), packed two per long; the first record of most effects (`0031.0009`, overlay 9) holds 16 such phases plus packed byte configs, which looks like the oscillator bank evaluated on the renderer side |
| Modulation | **64 links** per slot: param = base + (product of up to 8 oscillators) × amplitude × envelope, scaled by a typed range (centred or not) | **bytecode program** per effect (13 opcodes, 16-byte ops), run on MPE3 each frame and written straight into the descriptor before it goes to the renderer: `field = base + source × k >> 14/16`, or `+=` variants |
| Sources | oscillators, envelopes (from triggers), user X/Y | spectrum averages (op 0), slew-limited spectrum (ops 1, 3, 4), band levels (op 8), band/overall envelopes (ops 6, 7), beat channels as triggers (ops 11, 12), constant drift (op 5), phase steps (op 9), analog stick (op 10) |
| User control | pad A/B/C drive envelopes, d-pad = user X/Y oscillator types | analog stick X/Y (PE params 1/2, deadzone ±19, with abs/negate options) modulate fields directly; stick past ±0x4b toggles beat-detect (param 7) |
| Pixel format | CRY 16-bit | 32bpp YCrCb, 176×120 render scaled 2× by the VDG |

## What carried over
- **Phase-accumulator oscillators.** The Jaguar's `phase += step` per frame becomes op 9.
  Effects 0–51 open with 16 of them (8 hi/lo pairs in record 0), the same count as two
  Jaguar slots' oscillator banks. From effect 52, record 0 is an overlay-7 record with
  fewer phases. The step values are small negative wraps (−256, −1024,
  −2048, −7936 …): slow, detuned drifts, like the Jaguar presets' oscillator speeds.
- **FFT-driven analysis.** The band layout and the treble-boosting weights are the Jaguar psi
  idea (spectrum → triggers → envelopes) made table-driven. "Spectrum and triggers" became
  bands, envelopes and beat channels.
- **Digital video feedback.** The `0031` warp records (overlays 7/8/10: rotation, zoom and
  shift terms in 2.30 fixed point, e.g. `40000400`, `01400000`) play beta's role. Effects
  0–23 are feedback-only presets with an injected waveform (overlay 10). Most others pair a
  warp with a `0071` object record (overlay 6).
- **Live user steering.** Jaguar user X/Y became the analog stick (op 10).

## What changed
- **Links → bytecode.** The Jaguar's fixed 64-link matrix (oscillator products ×
  envelope × range) is replaced by a short linear program per effect. Each op maps one
  source to one field. Products of oscillators are gone from the controller; oscillator
  phases are written into the descriptor and the renderer evaluates them. Programs are
  short (typically 15–25 ops; 2,488 ops over 152 effects):

  | op | count |
  |---|---|
  | 9 | 1184 |
  | 10 | 363 |
  | 5 | 294 |
  | 11 | 214 |
  | 7 | 203 |
  | 2 | 152 (one per effect) |
  | 8 | 39 |
  | 12 | 39 |

  Ops 0, 1, 3, 4 and 6 (spectrum averages, slew peaks, accumulate-from-envelope) exist in
  the interpreter but no built-in effect uses them.

- **Beat awareness.** The Jaguar's triggers were level thresholds. VLM-2 adds two
  beat-timing channels: interval tracking at 0x806651c4, locking to tempo. Ops 11/12 latch
  fields on beats, which the Jaguar could only approximate with envelopes.
- **Engine split across processors.** Analysis and modulation run on MPE3. Rendering is
  paged overlays on MPE2, so new effect types can ship in a `NUON.VLM` bank, renderer code
  included.
- **No editor.** The Jaguar had a full on-screen editor. VLM-2 exposes only categories,
  random modes, gain/beat options and the stick.

## Record types vs Jaguar modules
| VLM-2 record (overlay) | Jaguar counterpart |
|---|---|
| `0030` feedback (5): zoom, rotate, shift, decay to a colour | beta, digital video feedback (rotation, zoom, offset, fade) |
| `0031.xx09` colour oscillators (9) | the oscillators driving colour cycling |
| `0031.xx08` figure (8): symmetric Lissajous plot | the symmetry generator (planes, rotational symmetry) applied to wave plots |
| `0011` shaded area (2): 4 animated corner colours | "Colour plasma area" presets |
| `0031.xx07` ray burst (7) | new in VLM-2 (no direct Jaguar module) |
| `0071` object (6): vector polylines from bank data (the built-in shape is a llama) | the "Poly object" type (ot1): line/polygon objects from data (no llama in the Jaguar VLM source; the llama is Minter's signature motif) |
| `0010` / `0000` layers (1, 3): clear, fade, smear | the screen clear / fade options of the slots |

## Record 0 = colour oscillators (overlay 9, decoded)
The `0031.xx09` record that opens effects 0–51 is a **wave-driven palette generator**,
the counterpart of the Jaguar VLM's colour cycling:
- Each group of three longs is two longs holding four 16-bit phases, then one config
  long with one byte per phase.
- Each phase goes through the overlay's sine routine (203004e0).
- Each config byte is `amp<<4 | base`, and the output is
  `base×16 + sin01(phase) × amp×16` (0..255).
- The four outputs form R, G, B and a fourth channel.
- They are converted to a YCrCb pixel through a 3×3 matrix (`dotp` with the vectors at
  0x201007c0) and stored in a renderer palette at 0x20100048 + index.
- Word 14 is `count | mode<<8 | dest<<16`. Count is normally 4 colours. Mode 1 instead
  sums the four sines into one scalar (5 effects).
- The op-9 phase steps in each program are the colours' animation speeds.

## Bringing Jaguar effects into VLM-2
Feasible within what a `NUON.VLM` bank can carry: new renderer overlays plus the
existing 13 program opcodes, at VLM-2's 20 Hz. The Jaguar's alpha module (3D starfield,
wave surface, ring of pixels, with planar symmetry and, for rings, the delay line) runs as
overlay 11 (`overlays/alpha.s`), as added effects 152–155 (155 is preset 1-5: over the stock feedback with a short fade, which looked better than sharp feedback); details in NOTES.md, "Renderer overlays
and new effects".

- **Resolution (384×384 → 176×120).** Jaguar effects work in fixed-point coordinates
  around (192,192), and DVF is a fixed-point transform. Porting scales coordinates, with
  scale and centre as record fields; nothing depends on the buffer size. Detail is lost,
  and drawing is cheaper.
- **Frame rate (60 → 20 Hz).** The PE paces one frame per 3 fields, and a bank can't
  change that. Each VLM-2 frame does 3 Jaguar frames' worth of motion (steps ×3; a DVF
  decay d per Jaguar frame is d³). Speeds match, but motion is less smooth.
- **New code.** The renderer kernel indexes the load table without a count check, so a
  bank can add overlays: the 0x4dc-byte kernel plus about 2.8 KB of handler code, with
  data loaded into DTRAM.
- **New effects.** A bank can append effects (up to 160, the size of the PE's category
  list); the stock 152 stay as they are.
- **Order with feedback.** VLM-2's feedback rewrites the frame from the previous one;
  directly drawn layers go after it, and their output then feeds the next frame's
  feedback (trails), much as Jaguar objects drawn into a DVF area did.

| Jaguar module / object | How it could come across |
|---|---|
| alpha: 3D starfield | **done**: overlay 11 mode 0 (effect 152) |
| alpha: wave surface, ring of pixels | **done**: overlay 11 modes 2 and 9 (effects 153, 154) |
| CRY colour walk | **done** for rings (mode 10): the Jaguar's colour fold through a CRY → YCrCb table |
| planar symmetry | **done** in overlay 11 (mirrors and transposes about the centre) |
| rotational symmetry | not yet: rotated, scaled copies of each point (the Jaguar's `$A0` bit 16) |
| beta: DVF, scale2/scale4 | existing `0030` feedback (zoom, rotate, shift, decay), which blends (smoke); **sharp** (nearest-pixel) feedback as overlay 12, a patched copy of overlay 5 (`--sharp-feedback` applies it to the stock effects); overlay 13 adds the Jaguar's subtractive fade (`c·|Y − k|`) |
| colour plasma 1/2 | existing `0011` shaded area |
| poly object | `0071` objects partly; true polygons need new code |
| particle object / motion | new overlay; per-particle state needs DTRAM or bank memory written by the overlay |
| psychedelic / I-ripple bitmaps | new overlay; per-pixel work at 176×120 is affordable, but bitmaps must fit in the bank |
| dbeast delay lines | **done for rings**: alpha mode 10 keeps each ring's last frames in DTRAM that the effect leaves unloaded and redraws them aged (effect 155 = preset 1-5) |
| oscillator products (links) | not expressible with the existing opcodes; an overlay can multiply the phases the program steps |

## Open questions
- Record fields and the object shape format are mapped (NOTES.md, "Record types" and
  "Object shapes"). `NUON.VLM` table T is the disc's volume-descriptor MD5, so a bank
  only validates on the disc it was signed for (`mkvlm.py inject`).
- The exact spectrum scale and decimation the N501 audio DSP uses. The shim uses the
  Jaguar's (÷7, 12-bit mono, unshifted); D-pad left/right changes the scale live.
