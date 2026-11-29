# Add a [StartFullscreen] option to nuance.cfg

**Files:** `src/NuonEnvironment.h`, `src/NuonEnvironment.cpp`, `src/NuanceMain.cpp`, `nuance.cfg`
**Depends on:** nothing; based on master at f28138d.

## Problem
When a program is given on the command line (`Nuance.exe game.cof`), the Windows front end always switches to fullscreen. The only way to keep the window is to set a `[DebugLogFile]`, which is a side effect of the "dont want fullscreen when programming" check, not a setting. Anyone who launches Nuance from a script or a frontend and wants a window has to write a debug log to get it.

## Change
- A new `[StartFullscreen]` section in `nuance.cfg` takes `Enabled` or `Disabled`.
- With `Disabled`, a command-line load keeps the window.
- `Enabled` is the default, and gives exactly the current behaviour, including the debug-log exception, so existing setups are unchanged.
- The option is read and saved like the other `Enabled`/`Disabled` options.
- The sample `nuance.cfg` documents it.
- F1 still toggles fullscreen at any time.

The Linux/macOS front end never switches to fullscreen on its own, so it is unaffected, and the option isn't added to its ImGui settings panel.

## Risk
Very low. With no `[StartFullscreen]` section, or with `Enabled`, the code path is the same as before.

## Testing
Windows, VS 2022 (v143, Release|Win32), loading a program from the command line:
- `[StartFullscreen] Disabled`: the window stays at its normal size (495x357) and the program runs in it.
- `[StartFullscreen] Enabled`: the window switches to fullscreen (2560x1440), as before.
