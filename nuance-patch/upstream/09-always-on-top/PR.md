# Add an [AlwaysOnTop] option to nuance.cfg

**Files:** `src/GLWindow.h`, `src/GLWindow.cpp`, `src/NuonEnvironment.h`, `src/NuonEnvironment.cpp`, `src/NuanceMain.cpp`, `nuance.cfg`
**Depends on:** nothing; based on master at b7afd86.
**Branch:** `always-on-top-option`

## Problem
Every successful load calls `SetWindowPos(display.hWnd, HWND_TOPMOST, …)`, so the display window stays above every other window for the rest of the session. While debugging a program (a debugger, an editor, a log viewer next to Nuance) the window has to be moved out of the way all the time.

There is also a latent issue in fullscreen. It sets `WS_EX_TOPMOST` with `SetWindowLongPtr`, but changing that style bit doesn't change a window's topmost state; only `SetWindowPos` does. Fullscreen only covered the taskbar and other windows because the load had already made the window topmost. For the same reason, leaving fullscreen never cleared it.

## Change
`[AlwaysOnTop]`, default **Enabled** (no change in behaviour). With `Disabled`:
- A load still brings the window to the front (`HWND_TOP`) but doesn't make it topmost.
- Entering fullscreen now calls `SetWindowPos(HWND_TOPMOST)` explicitly, so fullscreen stays on top whatever the option says.
- Leaving fullscreen sets `HWND_TOPMOST` or `HWND_NOTOPMOST` from the option, so F1→F1 returns to the configured state.

Windows only; the Linux and libretro front ends have no topmost window.

## Risk
Very low. With the default `Enabled`, the only difference is that fullscreen makes the window topmost explicitly rather than relying on the earlier load.

## Testing
Windows, VS 2022 (v143, Release|Win32), loading a program from the command line with `[AlwaysOnTop] Disabled`:
- After load, the window isn't topmost (`WS_EX_TOPMOST` clear).
- F1: fullscreen and topmost, covering the other windows.
- F1 again: windowed, at the previous position and size, not topmost.
- Builds on its own on master and merged with the other open branches.
- By hand: while debugging, other windows can now cover the display window.
- With `Enabled`: topmost after load, in fullscreen and after leaving it, as on master.
