# Make the analog stick axes configurable in Configure Input

**Files:** `src/NuonEnvironment.h`, `src/NuonEnvironment.cpp`, `src/InputManager.cpp`, `src/NuanceMain.cpp`, `Nuance.rc`, `nuance.cfg`
**Depends on:** nothing; based on master at b7afd86 (needs #89, already merged).
**Branch:** `analog-axis-mapping`

## Problem
#89 feeds the joystick's analog stick into the NUON controller, but always from the first two DirectInput axes (`lX`, `lY`). The Configure Input dialog already has Analog X and Analog Y boxes, but they are disabled (`WS_DISABLED` in `Nuance.rc`). On pads where the left stick isn't axes 0/1, or for anyone who wants the right stick, there is no way to change it.

## Change
- The two boxes are enabled and work like the button boxes: focus one and push the stick **right** (Analog X) or **up** (Analog Y). The existing half-travel axis detection reports which axis moved and which end of it.
  - Only joystick axes are accepted in these boxes. Keys and buttons are ignored, and Tab/Escape keep their normal behaviour.
- New lines in `[Controller1Mappings]`: `ANALOG_X = JOYAXIS_<axis>_<end>` and `ANALOG_Y = …`. Here `<end>` says which end of the axis is right/up: 1 = its maximum, 0 = its minimum. Capturing by pushing the stick in the positive direction gives exactly that value, and inverting an axis is just capturing it the other way.
- The defaults, `ANALOG_X = JOYAXIS_0_1` and `ANALOG_Y = JOYAXIS_1_0`, are the current fixed behaviour (DirectInput Y grows downwards, so Y's minimum is up). Configs without the lines behave exactly as before.
- `InputManager::UpdateState` reads the two mapped axes out of `DIJOYSTATE2` (the same `lX..rglSlider[1]` order that `JOYAXIS_<n>` already uses for digital mappings). `AxisCount` moved up a few lines so this code can use it too.
- In the parser, `ANALOG_X`/`ANALOG_Y` take the two slots after the 16 button bits. `SetAnalogMapping()` rejects anything but `JOYAXIS`.

The Linux front end and libretro core don't use these mappings; the shared `NuonEnvironment` code only parses and saves them.

## Risk
Low. With the default mappings the analog values are computed exactly as before. The button mappings are unchanged.

## Testing
Windows, VS 2022 (v143, Release|Win32):
- Builds on its own on master and merged with the other open branches.
- A cfg with `ANALOG_X = JOYAXIS_5_1` and `ANALOG_Y = JOYAXIS_2_0`: the dialog shows both values in the (now enabled) boxes, and OK → Save writes them back unchanged next to the button lines.
- By hand with a PS4 pad: the axes can be captured from the stick, and capturing the opposite direction flips the input direction in a running program (Breakout).
