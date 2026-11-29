# Live audio input: stream host audio into a NUON RAM ring buffer

**Files:** new `src/liveaudio.cpp/.h`; hooks in `src/NuanceMain.cpp`, `src/NuanceMain_linux.cpp` and `src/NuonEnvironment.cpp`; `Nuance.vcxproj`, `CMakeLists.txt`
**Depends on:** nothing to build; based on master at f28138d. Uses the miniaudio library already in `external/`. Pairs with #88 (DMA-flags stride); see "Features word" below.

## Why
VLM-2, the Virtual Light Machine music visualiser in NUON DVD players (Samsung N501, Extiva), can be extracted from the player firmware and run as a standalone NUON program. On hardware it is fed by the player's own audio decoder. A program running in Nuance has no audio input at all, so VLM-2 has nothing to react to, and the visualiser is pointless without music.

The emulator is the only place where audio can come from, so this PR adds an opt-in host feature: a program asks for it through a mailbox in RAM, and Nuance streams the PC's audio into a ring buffer that the program reads like any other memory.

**It does nothing unless a program asks.** Nothing changes until a program writes the magic `'VLMA'` to the mailbox. No commercial title does, so existing games are unaffected: no device is opened, and no RAM is written.

## What it does
When the magic is present, Nuance opens a miniaudio capture device and writes big-endian int16 L,R frames into the ring after the mailbox:
- **Loopback** (the default) captures what the PC is playing. It uses WASAPI, so it is Windows only.
- **Capture** uses the default recording device. On Linux and macOS, Loopback also falls back to this. On PulseAudio/PipeWire, setting a monitor source as the default gives the same result as loopback.

Mailbox at NUON address `0x80700000` (big-endian longs):

| Offset | Field | Written by |
|---|---|---|
| +0x00 | magic `'VLMA'` | program |
| +0x04 | version 1 | program |
| +0x08 | ring frames (power of 2, 256..65536) | program |
| +0x0C | total frames written (wraps at 2^32) | host |
| +0x10 | sample rate | host |
| +0x14 | state: 0 idle, 1 running, 2 failed, 3 disabled | host |
| +0x18 | source: 1 loopback, 2 capture | host |
| +0x1C | host features: bit 0 = the DMA-flags row stride is honoured | host |
| +0x40 | ring of int16 L,R frames | host |

- **Polling:** the host polls the mailbox once per video field, in both the Windows and the Linux/macOS main loops.
- **Stopping:** capture stops when the magic is cleared, when a new program loads (the mailbox is cleared on reload), and at exit.
- **Configuration:** a `[LiveAudio]` section in `nuance.cfg` takes `Loopback` (the default), `Capture` or `Disabled`.
- **libretro:** the core gets its audio from the frontend and does not link miniaudio, so there the functions are no-op stubs.

## Open points for you to decide
- **Mailbox address.** `0x80700000` is fixed. It is free RAM for the program this was written for, but a general feature might be better as a BIOS call, or at an address you prefer. I'm happy to change it.
- **Features word.** Bit 0 tells the program that Nuance honours the DMA-flags row stride (#88), so it can display VLM-2's 360-wide framebuffers directly rather than copying them. If #88 isn't merged, that bit should be dropped from `LIVEAUDIO_FEATURES` in `liveaudio.h`.

## Testing
- Windows, VS 2022 (v143, Release|Win32): with 48 kHz loopback, 47.9 k frames/s arrive. VLM-2's AGC and beat detection follow the music.
- Capture stops on program reload and at exit.
- For a game that never writes the mailbox, the per-field poll only reads one long and returns, so no capture device is opened.
- libretro: `verify-platforms` was run on the branch. In the Linux i686, Windows mingw and Android jobs, `liveaudio.cpp` and `NuonEnvironment.cpp` compile with the stubs. Those jobs still fail later, at `src/libretro.cpp:410` (`struct retro_message` incomplete); master at f28138d fails in exactly the same way, so that error is unrelated to this PR. The Apple jobs couldn't run on my fork (no macOS runners).
- Not run on Linux or macOS: the Capture fallback there is untested.
