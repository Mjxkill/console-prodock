# Celestial living effects

This presentation extension leaves quest state, saves, collision geometry and
the tour route unchanged. Nine fern instances bend about the authored root at
local Y=0.05 metres. Eight fireflies move in continuous world coordinates with
independent phases, gentle radius changes and progressive alpha.

The renderer reuses the existing 32×32 ARGB4444 halo and two-triangle mesh.
G3D1 transforms make the quads face the camera. The material tests depth,
adds light and does not write depth. Indexed compositor sprites cannot perform
this depth test, so the effects are geometry billboards, not overlay sprites.
The existing layer arrangement stays unchanged. Resources are prepared once;
only transforms and materials change during a frame.

## Recorded host tests

The same source builds for Pro Dock and the Neo `--720p` profile. Four frozen
camera samples at 2, 2+1/60, 2.5 and 3 seconds were captured before and after
the change. Scene time advances explicitly; the renderer does not change the
saved game state. Actual emitted commands were replayed through the independent
integer GPU model, including the original cached-sky initialization commands.

| Measurement | Before | After | Change |
|---|---:|---:|---:|
| Commands per sample | 252 | 292 | +40, or 1,280 bytes |
| Draws per sample | 63 | 71 | +8 |
| Input triangles per sample | 2,885 | 2,901 | +16 |
| Additional resident asset bytes | 0 | 0 | 0 |

These counts match on both display profiles. The entire 8..14 MiB GPU arena is
byte-identical between versions at each sampled time. Existing mixed-region
tests render 1,690 tour steps, including backtracking, and enforce stable
allocation. The normal `make test` suite also checks continuous motion bounds,
determinism, saves, quests and both display profiles with UBSan.

Command inspection checks depth-test/additive/no-depth-write flags, smooth
movement between adjacent samples and the unchanged world position of all
nine plant roots. Deliberately disabling depth test, enabling depth writes,
freezing the motion or shifting the roots makes these checks fail. An
independent capture-tool test also rejects a frozen scene clock.

The reference images contain 1,203..1,457 changed pixels at 400×240 and
2,836..3,825 at 640×360, confirming that the effect is visible in this view.
These are local rendering and behavior checks. Board display, frame rate and
frame-time impact remain to be measured; Neo hardware is not qualified by
these host tests.

## Build and run

Use the main installation guide for the toolchain. In this directory:

```sh
make all riscv test
./build/luma3d-host --host --celestial-demo --frames 120
./build/luma3d-host --host --720p --celestial-demo --frames 120
```

On an already running console Linux, launch the transferred executable with
`--celestial-demo`. Use the normal SOFT-USB/SD software path. No FPGA rebuild
is required by this effect.
