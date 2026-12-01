# VLM-2 for Nuance

Jeff Minter's **VLM-2** (Virtual Light Machine 2), the music visualiser built into the
Samsung DVD-N501 NUON DVD player, running on its own in the
[Nuance](https://github.com/andkrau/NuanceResurrection) NUON emulator and following
whatever your PC is playing.

![The 152 built-in effects at 352x240, 0–49](docs/survey_dual_000-049.png)

All 152 built-in effects render, beat detection (RAQ 1 / RAQ 2) locks to the music, and
the analog stick and effect categories behave as on the player. This is a research
project: it explores how the Jaguar VLM grew into VLM-2 on NUON.

**New in 1.1: full resolution.** VLM-2 now renders at **352x240 on two MPEs**, where the
N501 renders 176x120 on one. The renderer already had an unfinished two-MPE path. The
runner switches it on and fixes the three band bugs it had, so all effects draw
correctly. One 54 MHz MPE can't hold 20 fps at 352x240: about 2.2M instruction packets per frame
against a 2.7M budget. That is why the player ran at half resolution, and why the work
is now split across two MPEs. The details are in
[technical-notes.md](docs/technical-notes.md#full-resolution-and-two-mpes-full_res-dual_mpe-the-default-build-since-v11);
the stock look is one build switch away (below).

## Running it

1. Download the ZIP from [Releases](../../releases) and unzip it into one folder.
2. Copy **your own DVD-N501 BIOS dump** (v1.2, 2 MB, usually `dvd-n501_xaa_ver1.2.nic11`)
   into that folder, or drag it onto `VLM2.bat`.
3. Your own BIOS dump may have been saved to https://mdk.cab/game/n501, please check to make sure your own BIOS dump matches the key of this one.  That way you know it has been successfully dumped.
4. Double-click `VLM2.bat`.

The first run builds `vlm2run.cof` from your BIOS (about a second); after that the bat
just starts Nuance. The BIOS is not included: VLM-2 is part of the player's firmware
(the Presentation Engine, © Samsung / VM Labs), and this repository and the ZIP contain
none of it. `README.txt` in the ZIP has the controls and audio options.

**The public N501 firmware update.** Samsung's firmware update for the N501 has been
freely available for years from [NUON-Dome](https://www.nuon-dome.com/n501firmware.html) (`nuon.zip`, a
`NUON/NUON.CD` disc image, or `nuon51.zip`, an ISO). It carries a whole flash image, but
a newer one: BIOS 1.3.52, while the v1.2 dump has 1.3.42 and PE v1.3.45. Its
Presentation Engine is a different build (the VLM-2 code sits at other addresses), so
the runner can't use it yet. The runner calls the PE at fixed v1.3.45 addresses. Support
for the update's PE is an open item in the technical notes.

## How it works

VLM-2 is not a separate program on the N501. It lives inside the player's
**Presentation Engine** (PE v1.3.45, a packed COFF at flash offset 0x60000): C code on
MPE3 manages it, and a renderer on MPE2 draws the effects from an effect bank.

The runner (`shim/vlm2run.c`) is a small NUON app. `make_vlm2run.ps1` (or `tools/merge.py`)
merges the PE's sections, at their original addresses, into the runner's COFF. At run
time the runner never starts the PE. It calls VLM-2's own functions directly (`VLMInit`,
`VLMTick`, `VLMBeat`), redirects a few PE call sites, and supplies everything the
player's media code would normally provide:

- the audio sample window (FFT spectrum + waveform) and the beat-detector levels,
- framebuffers, scratch memory and the effect bank pointer,
- the PE's 90 kHz clock,
- the comm-bus link to the MPE2 renderer.

Audio comes from the PC through a small Nuance addition (WASAPI loopback, through a
mailbox in NUON memory), or from a WAV file.

The details are in the docs:

- [docs/technical-notes.md](docs/technical-notes.md): the full write-up. It covers the flash
  layout, the PE architecture, the control API, the shim's patches, audio, the effect
  bank and its record types, the parameter programs, beat detection, pixel-store
  accuracy, the renderer overlay interface, and the new overlays (starfield, wave
  surface, ring, sharp feedback).
- [docs/jaguar_vs_vlm2.md](docs/jaguar_vs_vlm2.md): how the effect engine evolved from
  the Jaguar VLM.
- [nuance-patch/](nuance-patch/): the Nuance changes, one upstream pull request per
  folder, each with its evidence.

## Building from source

Needs the NUON SDK (`VMLABS` set, `%VMLABS%\bin` on `PATH`), Python 3 and GNU make.

```
python -I tools\extract_pe.py path\to\dvd-n501_xaa_ver1.2.nic11   # -> extract\ (local only, gitignored)
cd shim
gmake                                                          # vlm2app.cof, then vlm2run.cof
```

`gmake` builds the 352x240 two-MPE runner (`-DFULL_RES -DDUAL_MPE`). `gmake DEFAULTS=`
builds the N501's own 176x120 on one MPE; delete `vlm2run.o` when you switch.

Run `shim\vlm2run.cof` in the patched Nuance. The build switches are listed at the top of
`vlm2run.c` and in the technical notes. `tools/vlmdump.py` decodes the effect bank
(`python -I tools/vlmdump.py > docs/effects.txt`). `tools/unpack.py` and
`tools/disasm_all.py` produce the PE disassembly that the notes refer to.

To make the release ZIP: `release\make_zip.ps1 -NuanceDir <built Nuance> -Flash <FlashEEPROM.bin
from the official Nuance release> -NuanceLicense <its License.txt>`.

## Layout

| Folder | Contents |
|---|---|
| `shim/` | the runner: `vlm2run.c`, `Makefile`, prebuilt `vlm2app.cof`, test track `vlm2.wav` |
| `release/` | `VLM2.bat`, `make_vlm2run.ps1`, `make_zip.ps1`, `nuance.cfg`, `README.txt` |
| `tools/` | COFF extract/unpack/merge, disassembly helpers, bank decoder, frame-dump viewers |
| `overlays/` | source of the new renderer overlays (they build from your extracted bank) |
| `nuance-patch/` | the Nuance changes as upstream PRs |
| `docs/` | technical notes, Jaguar comparison, effect contact sheets (`survey_dual_*` 352x240, `survey_*` stock 176x120) |

## Nuance

The ZIP's `Nuance.exe` is built from NuanceResurrection master. Merged upstream:

- the negative-Y pixel store fix,
- the DMA-flags display stride fix,
- analog stick input, with configurable axes (Configure Input, `ANALOG_X` / `ANALOG_Y`),
- `[StartFullscreen]`,
- `[LockAspect4x3]`, enabled in the ZIP's `nuance.cfg`,
- `[WindowSize]`, `[WindowPosition]` and `[RememberWindow]` (enabled in the ZIP).

Added on top, and not merged upstream yet:

- the live-audio feed (PR open),
- `[AlwaysOnTop]` (PR open),
- a `-mute` command-line switch.

Source: branch `vlm2-nuon-1.2` of
[MoparStephen/NuanceResurrection](https://github.com/MoparStephen/NuanceResurrection).
Nuance is © Mike Perry and the Nuance development team; see `License-Nuance.txt` in the ZIP.

## Legal

VLM-2 is © Jeff Minter / VM Labs, and the Presentation Engine is © VM Labs / Samsung.
Neither is distributed here: the firmware comes only from a BIOS dump you supply. The
code in this repository was written for this project (see `LICENSE`). The project isn't
affiliated with, or endorsed by, Jeff Minter, VM Labs, Samsung or the Nuance authors.
