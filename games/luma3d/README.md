# LUMA3D / MAZE

This is the maintained Linux adventure and activity engine. Its current sources
combine the **3 November 2026 MAZE release**, the reviewed puzzle damage-region
optimization, **Celestial Gardens**, and the reviewed full autonomous tour with
clover terrain and soft cloud backgrounds. The 8 November sources also cache
the invariant frustum coefficients and walk the Firefly Trail before each MAIN
tour phase. The cache preserves the measured GPU command stream; a hardware
frame-rate gain has not been established. The frozen
[MAZE release](../../releases/luma3d-maze-20261103/README.md) remains unchanged;
it reproduces that older demonstrated executable, not the newer code here.
[Source provenance](SOURCE_PROVENANCE.json) records the earlier promotion;
the [6 November integration record](../../TESTS/game_landscape_uv_20261106/canonical_01/TEST_RECORD.md)
identifies those landscape additions. The
[8 November integration record](../../TESTS/game_followup_20261108/canonical_01/TEST_RECORD.md)
records the later cache/quest sources, exact builds and promoted tests.
[Current state](CURRENT_STATE.json) distinguishes this canonical build from
the separately observed executable on a board; a source build is not a transfer.

The GPU renders the game in real time. The CPU runs gameplay, collision checks,
cameras and object matrices; G3D1 performs geometry and the V1 rasterizer draws
textured/depth-tested triangles. It is not a prerecorded video. Artwork supplies
textures and interface materials. The game is a developing prototype, not a
completed multi-hour campaign.

## Build and test

From the repository root:

```sh
make -C games/luma3d all
make -C games/luma3d riscv
make -C games/luma3d test
python3 -B games/luma3d/tests/runtime_checks.py
```

`riscv` uses `linux/build/userbin/riscv32-prodock-linux-gcc`; override `RISCV_CC`
with an absolute compatible RV32 Linux compiler path if needed. Use `BUILD=...`
to select another output directory. The common source list is in `sources.mk`.
Headers, sources, recipes, the binary pack and both raw cloud images are build
dependencies. Editing any of them rebuilds the executable. The resulting files
are `build/luma3d-host` and
`build/luma3d-riscv`. The latter needs the Linux G3D1 GPU/display interfaces.

`make test` runs native UBSan checks for movement, puzzle commands and page
history, errors, quest progression, save-file adversaries and resident graphics
resources, real Firefly Trail prelude/cancellation, and projection-cache cost
and invalidation through the public renderer API. It also checks the authored valley through an independent JSON
collision fixture. Each invocation preserves its results under `build/`.
The separate `runtime_checks.py` command exercises the full-tour scheduler,
runtime failures and cancellation with deterministic engine stubs, then checks
integration syntax and source line limits. The real-engine tour checks and
both-profile rendered comparisons are recorded in the integration evidence.
Native execution speed is not FPGA FPS. The tests do not access a board.

For an offline frame and an independent GPU interpretation:

```sh
games/luma3d/build/luma3d-host --host --frames 1 --capture /tmp/luma-frame
python3 games/luma3d/tools/render_reference.py /tmp/luma-frame
```

The reference image covers the 3D framebuffer. The capture also exports indexed
HUD layer descriptors and memory. Add `--720p` to exercise the other profile:
400×240 scene / 800×480 display on Pro Dock, 640×360 / 1280×720 on Neo. Both use
one source tree and binary. Local profile tests do not qualify Neo hardware.

## Play and automatic tours

After installing the RV32 executable on Linux, typical commands are:

```sh
./luma3d-riscv --manual --save /path/to/adventure.save
./luma3d-riscv --full-tour
./luma3d-riscv --full-tour-once
./luma3d-riscv --showcase
./luma3d-riscv --festival
./luma3d-riscv --village-demo
./luma3d-riscv --celestial-demo
```

`--full-tour` repeats MAIN → CELESTIAL → FESTIVAL from fresh checkpoints;
`--full-tour-once` exits after the festival phase. MAIN first walks the optional
Firefly Trail, earns its reward and physically returns to the courier path,
then starts the ordinary showcase. This adds about 30.33 simulated seconds per
MAIN entry; wall-clock time depends on rendering. The tour uses normal gameplay
and activity controllers, reports each phase and lap, and propagates failures.
It rejects save options, manual mode, competing tours, capture and diagnostics.
Player input takes control of the current scene; Q quits while the tour is
active. Tour progress is not written to campaign saves. A festival visit does
not imply that every game was won. `--village-demo` still runs the same village
adviser on its own; manual play does not require completing this optional quest.

Choose a writable save location for manual play. `--celestial-demo` starts a
fresh isolated Amber checkpoint and walks through the new quest using ordinary
movement and interactions. It rejects `--manual`, save-file options and competing
tours; it does not overwrite a campaign save. Its scripted path takes 1,686
simulation steps, about 28.1 simulated seconds, not a guaranteed wall-clock
running time. Player input takes control.

WASD moves, I/U/K/L controls the camera, space jumps, E interacts, J opens the
journal and T toggles world autopilot. Activities use their own controls shown
on screen. Tab leaves an activity or changes its automatic/manual mode; Q is
context-sensitive (it can be a letter in Hangman). Return to the world before
quitting. Only one renderer should own the GPU at a time.

The world includes the valley courier story, relay puzzle, wind workshop,
Amber waterworks, village discovery and the optional Celestial Gardens. The
activity set includes falling blocks, merging numbered tiles, maze chase,
platform climbing, shooter, Simon, and table activities such as solitaire,
Othello, Chroma, Hangman and memory. Their detailed rules remain in
[minigames/README.md](minigames/README.md) and the [game guide](../../docs/GAMES.md).

## Celestial Gardens

Beyond the Amber observatory, Lyra and three clue steles introduce three linked
rotating lenses. Turning a lens rotates it and its neighbour; aligning the
Crescent east, Sun north and Comet west opens the central reward. The area has
multiple approaches and a traversable perimeter, and can be left and revisited.
The reward is granted once. Version 8 saves retain this progress; version 7 saves
import with the new quest untouched. Invalid or truncated saves are rejected
without partially altering the destination game.

New materials, rotating lenses and additive light halos use resident GPU assets.
Nine ferns now bend in continuous wind about their rooted base. Eight drifting
fireflies use camera-facing G3D1 quads with progressive ARGB4444 glow, additive
blending and depth testing, so foreground geometry can hide them. They reuse
the existing halo geometry and texture: no additional GPU asset bytes or
per-frame resource copies. In fixed-camera host captures, the extension adds
40 commands, eight draws and 16 triangles on either display profile. These
counts are not a hardware FPS measurement. See [the effect test record](docs/CELESTIAL_LIVING.md).

The added resource region is 721,152 bytes and remains unchanged during the
scripted visit. Two existing 16-metre terrain groups use 384×384 RGB565 clamp
atlases, providing about 24 texels per metre. Their UVs change; all vertices,
normals, indices and collisions stay unchanged. The original shared atlas stays
resident and byte-identical. The selected clover artwork replaces the 128² moss
source at the existing density of 24 texels/m (5.333 m source-repeat period).
It changes pixels only: atlas dimensions, geometry and resource allocation are
unchanged. The [near/normal/far comparison and mapping diagnosis](../../TESTS/game_landscape_uv_20261106/TEST_RECORD.md)
explain the remaining grazing-angle magnification. The denser 64-texel/m
experiment is excluded.

The static allocation limit remains 8..14 MiB **relative to the mapped GPU
window**. A rejected experiment used two 512-square local atlases: a direct tour
fit, but visiting the village first exhausted the arena and the allocator
correctly failed. The 384 variant was chosen after that reproduced failure.
With the existing 267,648-byte village and 36,992-byte Amber lazy resources also
resident, 300,224 bytes remain. The native test visits village → garden → village
→ garden on both profiles and asserts stable allocation after preparation.
This is a checked budget for these environments, not a guarantee that every
future asset will fit. No larger arena or hidden eviction was added. Column
ornament mapping remains a separate visual improvement to make.

## Puzzle copy reduction

Blocks and numbered-tile motion keep their sliding poses, shadows and artwork.
The renderer restores the union of old and new moving-piece bounds on the same
physical framebuffer page, redraws overlapping pieces and invalidates page
history after an error. Settled or unknown-history states restore the full
window. No hidden retry or per-frame asset upload was added.

On the reviewed moving-frame fixtures, COPY pixel counts fall by roughly 58%
for blocks and 33–34% for merging tiles, with byte-identical final images at
both display profiles. These are counts from emitted commands, not a measured
whole-game speedup. Long frame-time spikes and broader optimization remain
open. Board performance must be measured after integration.

## Binary resources

The original 596 numeric resources use a single linked binary pack. That pack
migration preserved their bytes and removed three duplicate festival arrays.
The clover material remains a separate 128² RGB565 C resource. Two linked raw
cloud images serve the 400×240 and 640×360 scene profiles; they add 652,800 static
resource bytes and reuse the existing 6 MiB background cache. A CPU row copy
populates that cache when it is refreshed, with no new geometry or GPU asset
allocation. The sky remains fixed relative to the screen, without directional
parallax. No frame-rate gain is claimed. See [asset provenance and regeneration](docs/assets.md)
and [the container format](docs/asset-format.md).

## Validation and maintenance boundaries

The 6 November canonical sources reproduce the reviewed full-tour + clover24 +
clouds candidate byte for byte on host and RV32. Four raw-asset dependency cases
reproduced stale builds before the Makefile fix and requested recompilation
afterward; touching the cloud assets then rebuilt both actual executables.
The candidate had already passed 14 real-engine runtime checks and six integer
GPU frame replays across both profiles. Geometry counts are unchanged and
festival pixels match the earlier full-tour build. The [integration test record](../../TESTS/game_landscape_uv_20261106/canonical_01/TEST_RECORD.md)
links those results and the exact build hashes.

The earlier full-tour binary, SHA `953d5049…cd17`, completed
MAIN → CELESTIAL → FESTIVAL → MAIN on the first Pro Dock in a
[passive hardware observation](../../TESTS/game_fulltour_20261106/HARDWARE_VERIFIED.json).
The combined artwork binary, SHA `0d350c16…96c3de`, has not been transferred or
hardware-qualified. Canonical integration did not access or disturb the running
game. Profile checks do not establish Neo hardware operation or hardware FPS.

The initial canonical promotion was byte-identical to an independently
composed MAZE-plus-two-patches candidate on host and RV32. The subsequent terrain
change applies the three exact reviewed source deltas; its seven scene captures
match the isolated 384 candidate in commands, full GPU memory and indexed HUD.
The 32 puzzle-frame command and memory fixtures remain byte-identical to the
previously executed integer pixel oracle. Native checks
cover both screen profiles, GPU command/memory equivalence, page invalidation,
quests and save corruption. No board was reloaded as part of this promotion.
The older [hardware record](../../TESTS/prodock_game_restore_20261103/TEST_RECORD.md)
qualifies its recorded MAZE build only; it does not qualify Celestial Gardens
or the new optimization. Root-level dual-board and hardware testing are separate.

`SOURCE_PROVENANCE.json` also inventories inherited generated data files over
1,000 lines and legacy headers containing implementations. Those are existing
release debt, not newly split or duplicated engines. New modules expose
prototypes in headers and implementation in `.c` files. Large tables should
later move to a documented asset format with a reproducible packer; refactoring
them is outside this promotion. Older tests/reports are retained as history;
`make test` is the current maintained native test entry point.

See [installation](../../docs/INSTALLATION.md), [Linux console](../../docs/LINUX_CONSOLE.md),
[architecture](../../docs/ARCHITECTURE.md) and [development](../../docs/SOFTWARE_DEVELOPMENT.md)
for platform setup and GPU interfaces.
