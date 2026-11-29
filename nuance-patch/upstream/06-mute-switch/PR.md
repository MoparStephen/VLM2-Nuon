# Add a -mute command line switch

**Files:** `src/NuonEnvironment.h`, `src/NuonEnvironment.cpp`, `src/NuanceMain.cpp`, `src/NuanceMain_linux.cpp`, `README.md`
**Depends on:** nothing; based on master at b7afd86.

## Problem
There is no way to run Nuance without sound. Automated or scripted test runs (launch a program, let it run, read a log or a frame dump, close it) play the program's audio through the PC speakers every time. The existing mute is the NUON BIOS `AudioMute` call, which belongs to the program: it can unmute whenever it wants, so the front end can't use it.

## Change
- A new host-side flag, `hostMuted`, set with `SetHostMute()`. The audio callback emits silence when either the program's mute or the host mute is on.
- The ring is still drained, so the emulated audio timing doesn't change. Only what reaches the speakers does.
- Windows: options before the file name, `Nuance.exe -mute C:\path\to\game.cof`.
  - `-mute` with no file still opens the load dialog, if that is enabled.
  - Without options, the command line is parsed exactly as before (quoted or unquoted paths).
- Linux/macOS: `nuance -mute /path/to/game.zip`. The usage text lists the switch.
- README: both usage sections mention it.

The libretro core has no command line; it is unaffected.

## Risk
Very low. Without `-mute` the audio path is unchanged; the new flag is one extra relaxed atomic load per callback.

## Testing
Windows, VS 2022 (v143, Release|Win32):
- `Nuance.exe -mute "<path>\breakout.cof"` and `Nuance.exe "<path>\breakout.cof"`: both load and run the program. The program's own log shows the game running in both cases.
- To do before submitting: confirm by ear that `-mute` is silent and that without it sound plays as before; build the Linux front end.
