#ifndef L3_PUZZLE_DAMAGE_H
#define L3_PUZZLE_DAMAGE_H
#include "l3_puzzle_gpu.h"

/* Damage-decision module backing l3_puzzle_gpu_draw_delta.
 * Declarations only by project rule: every symbol here is implemented in
 * puzzle_damage.c, exactly once, with no copy of renderer internals.
 *
 * Caller contract for the two-page history (see CONTRACT.md, Codex owns):
 * - Layout and assets are immutable while a page history is valid.
 * - previous is the content of the SAME physical framebuffer page, not the
 *   previous temporal frame; page history is alternating and caller-tracked.
 * - History invalidation is caller responsibility: pass previous==NULL to
 *   restore the full window after any invalidation/enter/exit/load.
 * - On any failed draw invalidate that page history and propagate failure.
 *   Earlier queued commands may have changed memory; do not reuse stale
 *   history. A later explicit retry must supply NULL for a full restore.
 *
 * Geometry is shared with the renderer on purpose: the body/shadow
 * rectangles here use the exact legacy rounding, so damage decisions can
 * never drift from the quads l3_puzzle_gpu_draw_delta emits. */

typedef struct { int x,y; unsigned w,h; } L3PuzzleRect; /* window pixels */

typedef enum {
    L3_PUZZLE_DAMAGE_FULL, /* delegate to the exact full-frame renderer */
    L3_PUZZLE_DAMAGE_NONE, /* frames render identically: zero commands */
    L3_PUZZLE_DAMAGE_RECT  /* conservative single union rectangle */
} L3PuzzleDamageKind;

typedef struct { L3PuzzleDamageKind kind; L3PuzzleRect rect; } L3PuzzleDamage;

/* Legacy texture-atlas selection, shared verbatim with the renderer. */
unsigned l3_puzzle_damage_body_index(const L3MiniView *view,const L3MotionPose *pose);

/* Accept the same renderable pose set as the legacy full path: count,
 * alpha, scale, coordinates and atlas bounds per pose. Nothing else. */
int l3_puzzle_damage_frame_ok(const L3PuzzleLayout *layout,const L3PuzzleGpuAssets *assets,
                             const L3MotionFrame *frame);

/* Exact legacy rounding. Either rectangle output may be NULL. */
void l3_puzzle_damage_pose_rect(const L3PuzzleLayout *layout,const L3MotionPose *pose,
                               L3PuzzleRect *body,L3PuzzleRect *shadow);

/* True when the two rectangles overlap; used for scissor-side culling. */
int l3_puzzle_damage_overlaps(const L3PuzzleRect *a,const L3PuzzleRect *b);

/* Damage decision for two non-settled, already-validated frames. Requires
 * full redraw (kind FULL, rect unused) for NULL logic or a kind/board
 * layout change; NONE when every pose index is render-equal (the reserved
 * byte is ignored); otherwise the clamped union of old and new footprints
 * of every changed, removed or reordered pose, ghost bodies without their
 * skipped shadow, in window coordinates. */
L3PuzzleDamage l3_puzzle_damage_plan(const L3PuzzleLayout *layout,
                                    const L3MotionFrame *current,
                                    const L3MotionFrame *previous);
#endif
