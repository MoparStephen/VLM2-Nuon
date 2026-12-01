VLM-2 for Nuance
================

Jeff Minter's VLM-2 (Virtual Light Machine 2), the music visualiser built into
the Samsung DVD-N501 NUON DVD player, running on its own in the Nuance NUON
emulator and reacting to whatever your PC is playing.

All 152 built-in effects, beat detection (RAQ 1 / RAQ 2), the analog stick
controls and the effect categories behave as on the player. Version 1.1
renders at 352x240 on two MPEs (the N501 itself renders 176x120 on one). The emulator in this
package is a build of Nuance with a few fixes and a live-audio feed; see "Nuance"
below.


What you need
-------------
- Windows 10 or 11 (PowerShell 5.1, which Windows includes).
- Your own Samsung DVD-N501 BIOS dump (version 1.2, a 2 MB flash image usually
  named dvd-n501_xaa_ver1.2.nic11). It is NOT included: VLM-2 is part of the
  player's firmware (the Presentation Engine, (c) Samsung / VM Labs), and this
  package contains none of it.
  Samsung's public N501 firmware update (https://www.nuon-dome.com/n501firmware.html)
  is a newer version (BIOS 1.3.52) and doesn't work with this release yet.
- Optional: a gamepad. An analog stick adds the stick controls.


First run
---------
1. Unzip everything into one folder.
2. Copy your BIOS dump into that folder, OR drag the BIOS file onto VLM2.bat.
3. Double-click VLM2.bat.

On the first run VLM2.bat builds vlm2run.cof from your BIOS (make_vlm2run.ps1:
it takes the Presentation Engine out of the flash image, checks it against the
known v1.2 MD5, and merges it into vlm2app.cof, the VLM-2 runner). That takes
about a second. After that, VLM2.bat just starts Nuance. Delete vlm2run.cof to
build it again.

If it says the BIOS doesn't match: only the DVD-N501 BIOS v1.2 works, because
the runner calls the Presentation Engine at fixed addresses.


Audio
-----
- Live (default): VLM-2 follows whatever Windows is playing (loopback of the
  default output device). Play music in any player and it reacts. The OSD shows
  "L" on its first line when live audio is on.
- In nuance.cfg, [LiveAudio] can be Loopback, Capture (the default recording
  device, e.g. line-in) or Disabled.
- With live audio disabled, vlm2.wav (next to the .cof, looped) is played and
  visualised. The included vlm2.wav is a generated 128 BPM test track. Use any
  16-bit PCM WAV at 44100 or 48000 Hz, e.g.:
    ffmpeg -i song.mp3 -ac 2 -ar 44100 -c:a pcm_s16le vlm2.wav


Controls
--------
NUON button    Keyboard (Nuance default)   Action
-----------    -------------------------   ------
A / B          D / F                       next / previous effect (hold to step through)
START          A                           PE random mode
NUON           S                           hold (stop the 15 s auto-advance) / resume
L / R          Q / T                       sample shift -/+ for this effect
C-left/right   W / R                       level shift -/+ for this effect
C-up           3                           save per-effect settings to vlm2scale.txt
C-down         E                           on-screen display: timed / always / off
D-pad up       Up arrow                    window mode: spectrum + waveform / L-R waveform
D-pad down     Down arrow                  beat detection: off / RAQ 1 / RAQ 2
D-pad L/R      Left / Right arrows         spectrum shift -/+
analog stick                               effect parameters 1/2 (as on the N501)
L+R + stick up/down                        beat click on / off
L+R (no analog stick)                      toggle "D-pad acts as the stick"

F1 toggles fullscreen (Nuance starts fullscreen; [StartFullscreen] in nuance.cfg).
The picture keeps its 4:3 shape ([LockAspect4x3]). The window reopens at the
size and place you left it ([RememberWindow]). [AlwaysOnTop] Disabled lets
other windows cover it.
Gamepad buttons are mapped in nuance.cfg, [Controller1Mappings].

On-screen display: E = effect number / count (H = held, R1/R2 = beat detection),
the effect's category flags, S/V/X = sample, level and spectrum shift, A = live
gain, J = stick position.


Files
-----
VLM2.bat             launcher (builds vlm2run.cof on the first run)
make_vlm2run.ps1     BIOS + vlm2app.cof -> vlm2run.cof
vlm2app.cof          the VLM-2 runner (compiled from src\vlm2run.c)
vlm2.wav             test track
src\                 runner source (vlm2run.c, Makefile; to rebuild it, use the project
                     repository: it needs the NUON SDK and the repository's tools\)
Nuance.exe, *.cof, *.vs, *.fs, nuance.cfg, FlashEEPROM.bin   the emulator
License-Nuance.txt   Nuance's licence
Written at run time: vlm2run.cof, vlm2log.txt, vlm2scale.txt


How it works
------------
VLM-2 isn't a separate program on the N501: it is part of the player's
Presentation Engine (PE). The runner loads the PE's code and data at their
original addresses, but never starts the PE. Instead it calls VLM-2's own
functions directly (init, tick, beat) and supplies everything the player would:
the audio sample window and FFT input, beat levels, framebuffers, the 90 kHz
clock and the link to the renderer on MPE2. The full technical write-up (memory
layout, the effect bank, parameter programs, beat detection, the renderer
overlays, and how VLM-2 grew out of the Jaguar VLM) is in the project repository:
docs/technical-notes.md and docs/jaguar_vs_vlm2.md.


Nuance
------
Nuance.exe is built from NuanceResurrection master. Merged upstream:
  - negative pixel Y stored as 0, as on real hardware (fixes the washed-out
    look of some effects)
  - display row stride taken from the DMA flags
  - analog stick input; its axes can be set in Configure Input
    (ANALOG_X / ANALOG_Y in nuance.cfg)
  - [StartFullscreen], [LockAspect4x3], [WindowSize], [WindowPosition] and
    [RememberWindow] options
Added on top (not merged upstream yet):
  - live audio feed (WASAPI loopback / capture) for programs that ask for it
  - [AlwaysOnTop] option
  - -mute command-line switch (no audio output)
Source: https://github.com/MoparStephen/NuanceResurrection (branch vlm2-nuon-1.2)
Official Nuance: https://github.com/andkrau/NuanceResurrection
Nuance is (c) Mike Perry and the Nuance development team; see License-Nuance.txt.


Credits
-------
VLM-2 (c) Jeff Minter / VM Labs; Presentation Engine (c) VM Labs / Samsung.
This package contains only the runner and tools written for this project, plus
Nuance. Not affiliated with or endorsed by any of them.
