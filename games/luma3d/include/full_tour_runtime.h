/* full_tour_runtime.h — small explicit driver for the complete LUMA3D tour.
 *
 * The pure scheduler (full_tour.h) decides the phase order; this module
 * performs the engine-side work the scheduler cannot: phase entry (ordinary
 * game/showcase/celestial/festival initialization), one drive tick per call,
 * honest success/failure observation of the running phase, and cancel with a
 * coherent handoff to manual play. Rules kept from the contract:
 *   - No timers inside success: elapsed time only latches a caller-visible
 *     failure (FTR_PHASE_LIMIT_SECONDS), never a completion.
 *   - No game, quest or save mutation beyond what the reused public entry
 *     functions already do (including the village movement/input adviser).
 *   - No callbacks, no heap, no global mutable state.
 *   - A phase whose engine entry fails (INIT_FAIL) is never reported as
 *     running and never driven; the failure reason stays in the struct.
 *
 * This header contains types and declarations only (no function bodies).
 */
#ifndef FULL_TOUR_RUNTIME_H
#define FULL_TOUR_RUNTIME_H

#include "full_tour.h"
#include "luma3d_game.h"
#include "luma3d_showcase.h"
#include "luma3d_celestial.h"
#include "luma3d_village.h"
#include "luma3d_render.h"
#include "l3_festival.h"

/* Result codes returned by every runtime call. */
typedef enum {
    FTR_OK = 0,             /* accepted */
    FTR_ERR_ARG,            /* NULL pointer or delta not finite-positive */
    FTR_ERR_STATE           /* not begun, already terminal, or refused */
} FTRResult;

/* Simulated seconds one phase may run before the runtime reports failure.
 * This is a watch-dog against a stalled automatic game, never a success
 * signal: reaching the limit always latches FT_OUTCOME_FAILED. Overridable
 * at compile time so tests can exercise it quickly. */
#ifndef FTR_PHASE_LIMIT_SECONDS
#define FTR_PHASE_LIMIT_SECONDS 7200.0
#endif

/* Runtime state. Plain struct, no heap: ftr_begin wires the engine objects,
 * ftr_step drives one simulation tick, ftr_cancel leaves manual play. */
typedef struct {
    FTour tour;             /* pure scheduler state (phase, lap, outcome) */
    L3Game *game;           /* the ordinary main-adventure game instance */
    L3Showcase *showcase;   /* the ordinary showcase demo controller */
    L3Festival *festival;   /* the ordinary festival scene */
    L3CelestialDemo *celestial; /* the ordinary celestial demo checkpoint */
    L3Render *renderer;     /* only used for l3_festival_leave on exit */
    int began;              /* ftr_begin succeeded */
    int boot_marked;        /* frame-0 initial-state publish consumed */
    unsigned festival_map0; /* garden map at festival phase entry */
    int festival_cycle_done;/* the visit cycle was already consumed once */
    double phase_time;      /* simulated seconds spent in the current phase */
    const char *open_fail_reason; /* set only while an INIT_FAIL is reported */
    L3VillageDemo village;  /* real movement adviser, absent from saves */
    int village_pending;    /* MAIN quest before showcase initialization */
} FTr;

/* Wire the engine objects and arm the scheduler in one-shot or loop mode.
 * Does not open any phase yet: the first ftr_step performs the lap-0 MAIN
 * entry (exactly one per entry, per the scheduler contract). */
FTRResult ftr_begin(FTr *r, L3Game *game, L3Showcase *showcase,
                    L3Festival *festival, L3CelestialDemo *celestial,
                    L3Render *renderer, int one_shot);

/* Drive exactly one simulation tick: poll the scheduler, open a pending
 * phase at most once, step the running phase, then classify the observed
 * result (COMPLETED / FAILED). Terminal states refuse further ticks. */
FTRResult ftr_step(FTr *r, float dt);

/* External cancel: latches CANCELLED once and hands control back to manual
 * play. A village prelude stops without clearing quest or movement progress.
 * The showcase is cancelled through its ordinary API; a running
 * celestial demo checkpoint is stopped; a running festival scene stays
 * active and playable (l3_festival_leave is NOT called — the visit stays
 * resumable). Terminal states refuse a second cancel. */
FTRResult ftr_cancel(FTr *r);

int ftr_began(const FTr *r);        /* ftr_begin succeeded            */
int ftr_active(const FTr *r);       /* scheduling still in progress   */
FTPhase ftr_phase(const FTr *r);    /* FT_PHASE_COUNT when inactive   */
int ftr_failed(const FTr *r);       /* terminal failure               */
int ftr_complete(const FTr *r);     /* one-shot tour fully completed  */
int ftr_cancelled(const FTr *r);    /* cancelled by manual input      */

/* Frame-0 publish support: while pending, the caller skips simulation for
 * that first frame so the exact initial state is rendered unadvanced. Only
 * the lap-0 MAIN entry qualifies. */
int ftr_boot_pending(const FTr *r, unsigned frame);
void ftr_mark_boot(FTr *r);

/* Presentation notice, forwarded to the ordinary showcase API (the runtime
 * itself never counts presentations). NULL is ignored. */
void ftr_presented(const FTr *r);

/* Final one-line summary. A NULL pointer names no runtime and prints
 * nothing; an un-begun runtime reports outcome=inactive. */
void ftr_report(const FTr *r);

#endif /* FULL_TOUR_RUNTIME_H */
