# Video channels: step framebuffer rows by the DMA-flags width

**Files:** `src/video.cpp` only
**Depends on:** nothing; based on master at f28138d.

## Problem
The main and overlay channels assume that each framebuffer row is exactly `src_width` pixels long. On the NUON, a channel's DMA flags (passed to `_VidConfig` / `_VidSetup` / `_VidChangeBase`) carry the buffer's real row width:
- bits 16–23 hold width / 8;
- `(flags >> 13) & 0x7F8` decodes it, as Nuance's DMA engine already does.

A program can therefore show only part of each row. VLM-2 in the Samsung N501 / Extiva BIOS does this: it renders 176x120 into a **360-wide** buffer and shows 180x120 of it, with flags 0x002DC040. Nuance reads that buffer as if the rows were 180 wide, so the picture comes out sheared and scrambled. The only workaround is for the program to copy the area into a packed buffer.

## Change
- A helper, `ChannelStride(channel)`, returns the DMA-flags width. It falls back to `src_width` when the flags give 0 or a width smaller than `src_width`, so existing programs that pass packed buffers behave exactly as before.
- Rows are stepped by that stride in:
  - the start offset of the displayed area;
  - the software pixel conversion paths;
  - the texture upload: a packed copy is made row by row when the stride is wider (`CopyPacked`); when the stride equals the width it is still one `memcpy`;
  - the framebuffer range checks in the DMA code (`UpdateBufferLengths`);
  - the 16+16Z multi-buffer offsets.
- 4-bit overlays are unchanged; their stride isn't encoded the same way.

## Risk
- When the stride equals `src_width` (packed buffers, the usual case) the code paths produce the same output as before.
- A program that passes flags with a *wider* width but really packs its rows would now display wrongly. That would be a bug in the program on real hardware as well, since the VDG uses the flags.

## Testing
- VLM-2 from the N501 BIOS shows its 360-wide framebuffers directly and correctly, with no copy.
- Tempest 3000, which uses packed buffers, displays with no rendering issues.
- Not checked: the SDK samples, and other commercial titles.
- Builds with VS 2022 (v143, Release|Win32) on master.
