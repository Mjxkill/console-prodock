# Game assets and regeneration

LUMA3D stores its original 596 numeric resources in `assets/game_assets.l3ap`, a single
little-endian binary resource pack. It is linked once into the executable by
`assets/packed_assets.S`. Existing typed C declarations remain available to the
renderer. Materials, meshes and scene/collision catalogues contain native C
pointers and remain in `world/packed_materials.c`, `packed_meshes.c` and
`packed_scene.c`; pointers are never encoded into the pack.

The same source and resource pack serve the Pro Dock and Neo profiles. No
runtime decompression, filesystem lookup, memory allocation or per-frame copy
was added by that pack migration. It reduced the measured RV32 executable from 16,806,188 to
14,066,052 bytes. In particular, the three festival image arrays previously
linked twice now each have one definition. This is a binary-size measurement,
not a measured frame-rate or SD loading-time gain.

## Build

From the repository root:

```sh
make -C games/luma3d all
make -C games/luma3d riscv RISCV_CC=riscv32-linux-gcc
make -C games/luma3d test
```

The cross-compiler must target the RV32 Linux ABI used by the console. The
resource assembler requires GNU-compatible `.incbin`, symbol aliases and
section alignment. No art-generation service is required to build the game.
The Makefile tracks the pack and both raw cloud images as prerequisites of the
host and RV32 executables, including when `BUILD` selects a separate directory.

## Edit the world

World geometry, materials, scene placement and collision/height data remain
editable in `world/meshes.json`, `world/scene.json` and `world/heightfield.json`.
Regenerate the resources after an edit:

```sh
python3 games/luma3d/world/export_c.py
```

The exporter writes binary geometry directly, rather than C initializer tables.
It preserves current texture pixels and the minigame/UI art in the existing
pack. `assets/world_textures.json` explicitly records all 38 texture names,
resource symbols and dimensions. The pack is their pixel-data source; the
historic eight-file material directory is not a complete world texture bank.

The resource pack and `assets/resource_index.json` are a matched pair. Validation
checks the complete pack and each resource before producing output. Keep both
under version control with generated bindings and native catalogues. A normal
rebuild does not require the old `world/data.c` or giant header initializers.

## Replace textures deliberately

A texture override requires a directory and each texture ID to replace:

```sh
python3 games/luma3d/world/export_c.py \
  --texture-dir reviewed-rgb565 \
  --texture-id grass --texture-id stone
```

The example reads `grass.rgb565` and `stone.rgb565` as little-endian RGB565
pixels at the dimensions recorded in `assets/world_textures.json`. Other
textures are preserved. Unknown IDs, duplicate IDs, a missing file or an
incorrect byte length are errors; there is no silent substitute. The reviewed
material activation tool uses this same explicit interface and does not rebuild
the original world over later authored scenes.

For an isolated experiment, add `--output-dir new-output`. Alternate
pack/index/catalogue inputs can be supplied with `--pack`, `--index` and
`--textures`. Changing asset dimensions or catalogue ordering is an ABI change
and requires updating the corresponding renderer contract and tests.

## Clover terrain and cloud background

These newer resources are separate from the original pack and its 38-texture
world catalogue. `world/export_c.py` does not regenerate them. The selected
material is `src/celestial_moss.c`, a 128×128 RGB565 table (32,768 pixel bytes).
It is baked into the existing 384² terrain atlases at the unchanged source
density of 24 texels/m. Atlas size, GPU allocations, mesh UVs, vertices and
collisions remain unchanged. The 64-texel/m experiment was not integrated.

The clover source was generated with the existing Qwen Image 2512/Lightning
4-step ComfyUI workflow on gx10-2, seed 110604. The
[source PNG](../../../TESTS/game_landscape_uv_20261106/art/source/clover.png),
[workflow](../../../TESTS/game_landscape_uv_20261106/art/clover_workflow.json),
[conversion script](../../../TESTS/game_landscape_uv_20261106/art/convert_clover.py)
and [output manifest](../../../TESTS/game_landscape_uv_20261106/art/converted/MANIFEST.json)
retain source, parameters and hashes. Conversion uses RGB, LANCZOS to 128²,
Gaussian blur 0.35 target pixels, an eight-pixel symmetric border crossfade and
rounded little-endian RGB565. The script reuses the reviewed shared importer;
its `converted` directory must be absent. Reproduce in a fresh copy of the
recorded directory layout, preserving the archived outputs for comparison.
The resulting `clover.c` must match `src/celestial_moss.c` exactly. Generating
new artwork is a separate creative operation from this deterministic import.

`assets/cloud_background.S` links `cloud_400.rgb565` (192,000 bytes) and
`cloud_640.rgb565` (460,800 bytes). Both are in the shared executable, selected
by the existing scene profile. The [cloud source/workflow](../../../TESTS/game_landscape_polish_20261106/workflows/clouds_soft.json)
uses the same generation pipeline with seed 110603. Its
[manifest](../../../TESTS/game_landscape_polish_20261106/converted/manifest.json)
pins the source PNG, crop `(77, 0, 1459, 768)`, per-profile aspect crop,
LANCZOS resize and RGB565 output hashes. To reproduce these pixels offline:

```sh
python3 -B TESTS/game_landscape_polish_20261106/tools/assets.py \
  --source TESTS/game_landscape_polish_20261106/source \
  --out /tmp/luma-cloud-reproduction
```

The output directory must not exist. Compare the two `.rgb565` files to the
canonical assets before replacing anything. This archived importer also emits
olive/sage experiments and assembly with output-specific paths; those are not
the selected clover material or the canonical `cloud_background.S`.

`sky_background.c` copies the chosen pixels into the existing 6 MiB background
cache when that cache is refreshed. Normal frames keep the existing GPU cache
copy. No extra GPU resource allocation or geometry is introduced; executable
resources grow by 652,800 bytes. The sky is fixed relative to the screen and
has no directional camera parallax. Neither smoother artwork nor fewer cache
initialization commands establishes a frame-rate gain.

The [visual/mapping record](../../../TESTS/game_landscape_uv_20261106/TEST_RECORD.md)
contains actual RGB565 GPU replays, near/normal/far comparisons and the reason
clover24 was selected. The [canonical integration record](../../../TESTS/game_landscape_uv_20261106/canonical_01/TEST_RECORD.md)
links exact source and binary hashes, build dependencies and the limits of
hardware evidence. The combined art has not been hardware-qualified.

## Verification

`tests/test_asset_pack.py` checks the wire-format fixture and adversarial
container mutations. `tests/test_asset_export.py` checks deterministic
regeneration, byte-identical unchanged resources/catalogues, localized geometry
and texture edits, and rejection of malformed inputs before output is written.
The current gameplay regression runner retains its normal public-API tests.

The migration additionally checked all 596 resources in the RV32 ELF, their
32-byte alignment, and one definition for each festival array. Host and RV32
executables regenerated from the authored world matched the qualified prototype
byte for byte. Hardware frame rate, SD throughput and USB transfer time remain
separate measurements. See [the pack layout](asset-format.md) for wire details.
