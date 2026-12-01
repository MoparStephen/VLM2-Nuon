# Add a [LockAspect4x3] option to nuance.cfg

**Files:** `src/GLWindow.h`, `src/GLWindow.cpp`, `src/video.h`, `src/video.cpp`, `src/NuonEnvironment.h`, `src/NuonEnvironment.cpp`, `src/NuanceMain.cpp`, `src/NuanceMain_linux.cpp`, `nuance.cfg`
**Depends on:** nothing; based on master at b7afd86.
**Branch:** `lock-aspect-4x3`

## Problem
The display window can be resized to any shape, and the picture is stretched to fill the client area. The default client area is 720x480 (3:2), so even the starting window is not 4:3. Fullscreen stretches the picture to the screen's shape (16:9 on most monitors); the code already notes this as `//!! aspect ratio of widescreens wrong for Nuon!`.

## Change
`[LockAspect4x3]`, default **Disabled** (no change in behaviour). With `Enabled`:
- **Window (Windows):**
  - It starts with a 4:3 client area (720x540).
  - `WM_SIZING` keeps the client area 4:3 while an edge or corner is dragged. The dragged edge sets the size and the other dimension follows; for a corner, height follows width. The opposite edge stays put.
  - `WM_GETMINMAXINFO` makes Maximize give the largest 4:3 window that fits the monitor's work area, centred. It is guarded for the messages that arrive before `WM_CREATE`.
- **Picture (all front ends):** whenever the window or screen isn't 4:3 (fullscreen, Aero Snap, rounding), `RenderVideo` clears the whole window to black and draws into the largest centred 4:3 viewport.
  - The CRT shader's `windowRes` uniform and the window texture coordinates get that viewport's size, so the scanline/mask pattern is computed for the picture rather than the window.
- Linux: only the picture part applies (the X11 window isn't locked). An `XSizeHints` `PAspect` follow-up would add that.

The libretro core never sets the flag; the frontend already gets `aspect_ratio = 4/3`.

## Risk
Low. Every new path is behind the flag. With it enabled, the extra per-frame cost is one `glClear` and one `glViewport`.

## Testing
Windows, VS 2022 (v143, Release|Win32), 4K monitor at 150% scaling:
- Builds on its own on master and merged with the other open branches.
- Startup: the client area is 720x540.
- Maximize: client 1806x1354 (4:3 to within a pixel), centred in the work area. Restore returns to 720x540.
- Fullscreen (F1) with the CRT shader, running a program: the picture is drawn 2880 px wide, centred, with black bars of 480 px at each side. Scanlines look as in windowed mode. Back to windowed: 720x540 again.
- By hand: resizing by dragging stays locked to 4:3.
- Fullscreen with `[UseCRTshader] Disabled`: the picture is pillarboxed the same way.
- Not done: building the Linux front end (only `NuanceMain_linux.cpp` gains one line setting `bVideoKeep4x3`).
