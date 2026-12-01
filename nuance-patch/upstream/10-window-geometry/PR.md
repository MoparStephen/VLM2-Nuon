# Add [WindowSize], [WindowPosition] and [RememberWindow] to nuance.cfg

**Files:** `src/NuonEnvironment.h`, `src/NuonEnvironment.cpp`, `src/GLWindow.h`, `src/GLWindow.cpp`, `src/NuanceMain.cpp`, `nuance.cfg`
**Depends on:** 08 (`lock-aspect-4x3`); the diff is against that branch.
**Branch:** `window-geometry`

## Problem
The display window always opens at 720x480 (720x540 with `[LockAspect4x3]`) at 100,100. Anyone who prefers a bigger window, or keeps it on another monitor, has to resize and move it at every start.

## Change
- `[WindowSize]` `WxH` sets the size of the picture (client) area. With `[LockAspect4x3] Enabled` the height follows the width. Accepted range: 64x48 to 16384x16384.
- `[WindowPosition]` `X,Y` sets where the top left corner of the picture area goes on screen. A position that is on no monitor (e.g. after a monitor was disconnected) falls back to 100,100.
- `[RememberWindow]`, default **Disabled**. With `Enabled`, the size and position the window had at exit are written back into `[WindowSize]` and `[WindowPosition]`, so it reopens where it was left.
  - Only those two values are rewritten, in place (`SaveWindowGeometry`). A missing section is appended at the end. The rest of the file (comments, order, line endings) is untouched: the full `SaveConfigFile` rewrite isn't used.
  - The normal (restored) geometry is saved even when the window is maximized (`GetWindowPlacement`) or fullscreen (the values saved when fullscreen was entered) at exit.
- `SaveConfigFile` (Configure Input → Save) also writes the three entries.
- Values are in physical pixels (Nuance is DPI-aware).

Windows only. The Linux front end and libretro core ignore the entries; the shared parsing code is portable (`strtol`, no `sscanf_s`).

## Risk
Low. Without the new entries, the window opens as before. The only file write happens at exit, and only with `[RememberWindow] Enabled`.

## Testing
Windows, VS 2022 (v143, Release|Win32), 4K monitor at 150% scaling, `[LockAspect4x3] Enabled`, `[RememberWindow] Enabled`:
- First run without the entries: 720x540. Resized and moved, then closed: the two sections were appended with the file's CRLF line endings, and all comments survived.
- Second run: reopened at the saved size and position. Maximized, then closed: the restored size was saved, not the maximized one.
- Fullscreen (F1), then closed: the size from before fullscreen was saved.
- `[LockAspect4x3] Disabled`, `[WindowSize] 1000x500`: the window opens at 1000x500. `[WindowPosition] -20000,-20000` falls back to 100,100. With `[RememberWindow] Disabled` the cfg is left byte-for-byte unchanged.
- Builds on its own on top of 08, and merged with the other open branches.
- In daily use: the window's size and position are remembered and restored across restarts.
- Not done: building the Linux front end.
