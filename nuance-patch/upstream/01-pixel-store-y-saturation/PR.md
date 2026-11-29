# Pixel stores: saturate a negative Y to $00, not $FF

**Files:** `src/ExecuteMEM.cpp` (one line, plus a comment)
**Depends on:** nothing; based on master at f28138d.

## Problem
When `st_p` / `st_pz` (and the other pixel stores that go through `SaturateColorComponentsOrg`) store a pixel whose Y is negative, Nuance writes **$FF (white)**. The MPE manual, and real hardware, give **$00**.

```cpp
// src/ExecuteMEM.cpp, SaturateColorComponentsOrg()
const uint32 YLookup[4] = {(Y >> (16 + 13 - 7)) & 0xFFU,0xFFU,0xFFU,0xFFU}; //!! was X,FF,0,0 before
```

The table is indexed by Y bits 31–30:

| Bits 31–30 | Y range (signed 2.14) | Before | After |
|---|---|---|---|
| 00 | [0, 1) | Y bits 29–22 | Y bits 29–22 |
| 01 | [1, 2) | $FF | $FF |
| 10 | [−2, −1) | $FF | **$00** |
| 11 | [−1, 0) | $FF | **$00** |

The `//!!` comment shows the table used to be `{X, FF, 0, 0}`, which matches the manual. It was changed at some point.

**Question for the author:** do you know which title prompted that change? Is there a game that looked wrong with `{X, FF, 0, 0}`? If so, the cause may lie elsewhere, for example a Y that should have been positive before the store.

## Evidence
1. **The manual.** *NUON Multi-Media Architecture*, Revision 26, pixel data types 2, 4, 5 and 6 (pages 34–37). The same paragraph appears under each type:

   > For stores, the pixel value is saturated from the 2.14 bit representation in the small vector, so that the Y value lies in the range 0-1 ($00 to $FF), and so the Cr and Cb values lie in the range -½ to +½ ($80 to $7F).

   Nuance already saturates Cr and Cb this way; only Y differs.

2. **Real hardware.** These were recorded with a phone from a CRT, on a Samsung Extiva DVD player, which has VLM-2 in its firmware. They were compared with the same effects from the Samsung N501 firmware's VLM-2, running in Nuance.
   - Several VLM-2 effects drive their feedback "overdriven". The feedback overlay computes `fade + (c − fade) · decay` with `mul_p` and `add_p`, then `st_p`, with a decay above 1.0 or negative: 2.14 value 0x8900 = −1.86.
   - Pixels darker than the fade colour then come out with a negative Y.
   - On hardware they are stored as Y = $00 with their chroma kept: deep, saturated reds, greens and blues.
   - In Nuance they turn white, and as they fade back that white becomes washed-out pastel cyan, yellow and magenta.

   Each image below shows the hardware (CRT photo), then Nuance 0.6.7, then Nuance with this patch:

   - VLM-2 effect 92 ("Maxxed Out 01" on the Extiva):
     ![effect 92](https://raw.githubusercontent.com/MoparStephen/NuanceResurrection/pr-assets/effect92_hw_stock_patched.png)
   - effect 147 ("Not In Kansas 06"):
     ![effect 147](https://raw.githubusercontent.com/MoparStephen/NuanceResurrection/pr-assets/effect147_hw_stock_patched.png)
   - effect 148 ("Not In Kansas 07"):
     ![effect 148](https://raw.githubusercontent.com/MoparStephen/NuanceResurrection/pr-assets/effect148_hw_stock_patched.png)

   Effect 99 ("Maxxed Out 08") was also confirmed, by eye, against the hardware with live music: stock Nuance shows blocky near-white areas, and with this patch they are dark, saturated blue/violet, as on the Extiva.

   The CRT and phone camera shift the hues: the encoder's strong red shows as orange. The structure and the deep, saturated colours match the patched build, not stock.

3. **Arithmetic checked.** Nuance's `mul_p`, `add_p`, `sub_sv` and `add_sv` (`ExecuteMUL.cpp`, `ExecuteALU.cpp`, `EmitMUL.cpp`) match the manual: 16-bit elements, wrapping, signed multiply. So the difference is only in the store.

   A full-wrap store (no saturation at all) was also tried, as an experiment. It turns these effects into noise, so the hardware does saturate, as documented.

## Change
```cpp
const uint32 YLookup[4] = {(Y >> (16 + 13 - 7)) & 0xFFU,0xFFU,0x00U,0x00U};
```
`GenerateSaturateColorTables()` builds `satColY` and `satColY16` from this function, so:
- the interpreter and the dynamic-compiler paths change together (the emitted stores call `_StorePixelAbsolute` / `_StorePixelZAbsolute`, which use the tables);
- the 32-bit and 16-bit pixel formats change together.

## Risk
- **Only stores of a negative Y change.** Programs that keep Y in [0, 2) are unaffected.
- A program that relied on the 0.6.7 behaviour (negative Y as white) would get black instead. If the `//!!` change was made for a specific game, that game should be rechecked.
- Not yet run against the wider game library. Suggested spot checks: titles that use `st_p` with blending or fades (Tempest 3000, Ballistic, Space Invaders XL, Merlin Racing, the VLM in the N501 / Extiva BIOS).

## Testing
- **Build:** VS 2022, `MSBuild Nuance.vcxproj -p:Configuration=Release -p:Platform=Win32 -p:PlatformToolset=v143`, on master (f28138d) with only this change, and on 0.6.7 with only this change.
- **Runs:** VLM-2, extracted from the N501 BIOS and run as a standalone NUON program, effects 91, 92, 99, 100 and 147–149.
  - Before/after frame dumps with the same WAV input. The runs are not frame-exact (two runs of the same build differ as well), so the comparison is visual, over 20-frame contact sheets.
  - Effects 92, 100, 147 and 148 change from white/pastel to deep colours as shown above.
  - Effects 91 and 149 look the same in both builds.
