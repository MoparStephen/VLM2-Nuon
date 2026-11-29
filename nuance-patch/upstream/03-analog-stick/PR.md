# Controller: report the analog stick

**Files:** `src/InputManager.cpp`, `src/InputManager.h`, `src/Bios.h`, `src/NuanceMain.cpp` (the Windows DirectInput front end)
**Depends on:** nothing; based on master at f28138d.

## Problem
Nuance forces every joystick axis to −1/0/+1 and only uses axes as digital buttons. The NUON controller block's analog fields (`d1.xAxis`, `d2.yAxis`) are never written, and the controller doesn't report `CTRLR_ANALOG1`. So programs that read the analog stick get nothing.

## Change
- **Axes report −128..127.** DirectInput axis values are scaled into that range instead of −1/0/+1.
- **The stick reaches the controller block.** The selected joystick's X and Y are written to controller 1's `d1.xAxis` and `d2.yAxis` each time the buttons are updated (`NuanceMain.cpp`). Y is negated, so up is positive, as on a NUON controller.
- **The controller reports `CTRLR_ANALOG1`** in its properties (`Bios.h`).
- Axis-to-button mappings (`JOYAXIS_n_0/1` in the config) still work. They now trigger past half travel instead of at any deflection.

## Risk
- **Programs that check `CTRLR_ANALOG1`** may now take their analog path. That is the intended behaviour for a controller with a stick.
- **A centred stick reads about ±2** because of jitter. Programs apply their own dead zone, as on hardware (VLM-2's is ±19).
- **Half-travel button mapping:** users with axis-mapped buttons need half deflection. Before, any deflection that DirectInput reported as non-zero counted.

## Testing
- VLM-2 (N501 BIOS) reads the stick through its parameter programs; the effects respond as on hardware.
- Tested with a homebrew Breakout game that has its own controller configuration screen, which reads the analog stick.
- Tested with the controller dump program that VM Labs provided.
- Builds with VS 2022 (v143, Release|Win32) on master.
- The Linux/macOS front end (`joystick.h`) and the libretro core are not changed by this PR.
