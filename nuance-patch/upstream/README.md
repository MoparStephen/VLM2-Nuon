# Nuance changes, split for upstream pull requests

Each folder holds one proposed PR:
- a `.diff` against stock **NuanceResurrection 0.6.7** that applies **on its own** (`git apply --check` on a clean extract);
- a `PR.md` with the problem, the evidence, the change, the risks and the testing.

Applied in order, they reproduce `../nuance-vlm2.diff`, which is used to build `nuance-live`.

| PR | Files | Upstream? |
|---|---|---|
| [01-pixel-store-y-saturation](01-pixel-store-y-saturation/PR.md) | `src/ExecuteMEM.cpp` (one line) | **Yes.** An accuracy fix, backed by the MPE manual and real-hardware captures. [#87](https://github.com/andkrau/NuanceResurrection/pull/87) |
| [02-dma-flags-stride](02-dma-flags-stride/PR.md) | `src/video.cpp` | **Yes.** Display accuracy (row stride from the DMA flags). [#88](https://github.com/andkrau/NuanceResurrection/pull/88) |
| [03-analog-stick](03-analog-stick/PR.md) | `src/InputManager.*`, `src/Bios.h`, `src/NuanceMain.cpp` | **Yes.** A missing feature. [#89](https://github.com/andkrau/NuanceResurrection/pull/89) |
| [04-live-audio](04-live-audio/PR.md) | new `src/liveaudio.*`, hooks, project files | **Yes.** VLM-2 needs it to work in mainline Nuance. [#90](https://github.com/andkrau/NuanceResurrection/pull/90) |
| [05-start-fullscreen](05-start-fullscreen/PR.md) | `src/NuonEnvironment.*`, `src/NuanceMain.cpp`, `nuance.cfg` | **Yes.** A `[StartFullscreen]` option for command-line loads. [#92](https://github.com/andkrau/NuanceResurrection/pull/92) |
| [06-mute-switch](06-mute-switch/PR.md) | `src/NuonEnvironment.*`, `src/NuanceMain.cpp`, `src/NuanceMain_linux.cpp`, `README.md` | **Yes.** A `-mute` command line switch for test runs. Branch `mute-option` on master b7afd86 (made on master, no 0.6.7 diff). Not opened yet. |
| [07-analog-axis-mapping](07-analog-axis-mapping/PR.md) | `src/NuonEnvironment.*`, `src/InputManager.cpp`, `src/NuanceMain.cpp`, `Nuance.rc`, `nuance.cfg` | **Yes.** Analog X/Y selectable in Configure Input (`ANALOG_X`/`ANALOG_Y` in the cfg). Branch `analog-axis-mapping` on b7afd86. [#96](https://github.com/andkrau/NuanceResurrection/pull/96) |
| [08-lock-aspect-4x3](08-lock-aspect-4x3/PR.md) | `src/GLWindow.*`, `src/video.*`, `src/NuonEnvironment.*`, `src/NuanceMain*.cpp`, `nuance.cfg` | **Yes.** `[LockAspect4x3]`: 4:3 window resize/maximize, pillarboxed fullscreen. Branch `lock-aspect-4x3` on b7afd86. [#97](https://github.com/andkrau/NuanceResurrection/pull/97) |
| [09-always-on-top](09-always-on-top/PR.md) | `src/GLWindow.*`, `src/NuonEnvironment.*`, `src/NuanceMain.cpp`, `nuance.cfg` | **Yes.** `[AlwaysOnTop]` option; fullscreen topmost made explicit. Branch `always-on-top-option` on b7afd86. [#98](https://github.com/andkrau/NuanceResurrection/pull/98) |
| [10-window-geometry](10-window-geometry/PR.md) | `src/NuonEnvironment.*`, `src/GLWindow.*`, `src/NuanceMain.cpp`, `nuance.cfg` | **Yes.** `[WindowSize]`, `[WindowPosition]`, `[RememberWindow]` (saved in place on exit). Branch `window-geometry` on top of `lock-aspect-4x3`; its diff is against that branch. [#99](https://github.com/andkrau/NuanceResurrection/pull/99) (depends on #97) |

PRs 06–10 were made on master; their `.diff` files are against upstream master b7afd86 (`git diff upstream/master <branch>`), not 0.6.7. Each applies on its own. 08 and 09 both add a `GLWindow` member and a WinMain line next to each other, so merging both gives a trivial conflict: keep both lines.

**Merged upstream (seen 2026-11-29):** #87, #88, #89 and #92. #90 (live audio) is still open.

**Opened 2026-11-30:** #96 (07), #97 (08), #98 (09), #99 (10, on top of #97).

**Merged upstream (seen 2026-12-01):** #96 (07), #97 (08) and #99 (10) as well. Still open: #90 (live audio), #98 (always on top). 06 (`-mute`) not opened yet.

## Submitted (2026-11-28)
The PRs were opened from branches in the fork github.com/MoparStephen/NuanceResurrection, based on upstream master f28138d:
- `pixel-store-y-saturation`, `dma-flags-stride`, `analog-stick`, `live-audio` and `start-fullscreen-option` (#92; 05 was made on master directly, so it has no 0.6.7 diff) (local clone `VLM2/nuance-upstream`; `live-audio` is checked out in the worktree `VLM2/nuance-upstream-la`);
- the PR #87 images are on the `pr-assets` branch.

The four diffs applied to master without conflicts. The `live-audio` branch differs from `04-live-audio.diff`:
- `liveaudio.cpp` has no-op stubs under `LIBRETRO`, and falls back to capture where WASAPI loopback isn't available;
- `NuanceMain_linux.cpp`, which master added, also polls the mailbox.

The diffs here are still against 0.6.7, for `nuance-build`. For a PR revision, change the branch in the fork.

Building master with the `.vcxproj` currently fails (`embedded_shaders.h` can't find `video_generic.vs`: the repo root isn't on the include path). For a local build, set `CL=/I<repo root>`.

## Regenerating
After changing `nuance-build/`:

```
python -I tools/split_nuance_patch.py <clean NuanceResurrection-0.6.7 folder>
```

This rewrites `nuance-vlm2.diff` and every `upstream/*/*.diff`. The PR assignment is by file. `NuanceMain.cpp` is split per hunk: the live-audio hunks go to 04, the rest to 03.

To check, on a clean extract, run `git apply --check` for each diff on its own, then apply all four in order and compare the result with `nuance-build/`.

**Line endings:** most Nuance sources are CRLF. Git Bash's `sed -i` strips the CRs, so edit them with an editor or Python (binary-safe) instead.
