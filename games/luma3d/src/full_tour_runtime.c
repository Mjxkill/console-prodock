/* full_tour_runtime.c — implementation of the complete-tour runtime driver.
 *
 * Contract mapping:
 *   - Phase order MAIN -> CELESTIAL -> FESTIVAL -> next lap is owned by the
 *     pure scheduler; this module only performs each phase entry and drives
 *     the running phase, feeding the scheduler its explicit INIT_OK /
 *     INIT_FAIL / COMPLETED / FAILED / CANCEL events.
 *   - MAIN first walks the village quest through its ordinary adviser, then
 *     completes through the ordinary showcase once-run (status==2);
 *     lap>0 MAIN re-entry re-initializes the game from the showcase's
 *     initial world, exactly like the showcase's own loop reset, then
 *     restarts the showcase as a fresh once-run. Showcase initialization
 *     always starts at status 1; genuine failures arise during step and
 *     are propagated by ftr_drive.
 *   - CELESTIAL completes when the ordinary celestial demo checkpoint ends
 *     without failure (active==0 && failed==0). Failure (failed==1) is fatal
 *     and never fabricated. An entry that cannot begin is INIT_FAIL.
 *   - FESTIVAL completes on the real visit cycle: back in the garden
 *     (kind==L3_FESTIVAL_GARDEN, stage==0) after the post-memory map toggle
 *     (map != the map recorded at entry), with all four tables visited and
 *     the memory garden visited. No "game won" requirement is invented
 *     here and no completion is derived from elapsed time.
 *   - Leaving the festival calls the existing l3_festival_leave once so the
 *     renderer's caches are invalidated before main-adventure rendering
 *     resumes. A cancellation keeps the scene playable instead.
 *   - The phase limit is a watch-dog: it can only latch FAILED.
 * Logs are one concise LUMA3D_FULL_TOUR line per transition; failures also
 * get one stderr line with the reason.
 */
#include "full_tour_runtime.h"
#include <stdio.h>
#include <math.h>

static const char *phase_name(FTPhase p) {
    switch (p) {
    case FT_PHASE_MAIN: return "MAIN";
    case FT_PHASE_CELESTIAL: return "CELESTIAL";
    case FT_PHASE_FESTIVAL: return "FESTIVAL";
    default: return "?";
    }
}

static const char *outcome_name(FTOutcome o) {
    switch (o) {
    case FT_OUTCOME_ACTIVE: return "active";
    case FT_OUTCOME_COMPLETE: return "complete";
    case FT_OUTCOME_FAILED: return "failed";
    case FT_OUTCOME_CANCELLED: return "cancelled";
    default: return "?";
    }
}

static void ftr_log_at(const FTr *r, FTPhase phase, unsigned lap, const char *status) {
    printf("LUMA3D_FULL_TOUR mode=%s phase=%s lap=%u status=%s\n",
           r->began ? (r->tour.one_shot ? "once" : "loop") : "?",
           phase_name(phase), lap, status);
    fflush(stdout);
}

static void ftr_log(const FTr *r, const char *status) {
    ftr_log_at(r, r->tour.phase, r->tour.lap, status);
}

/* One concise failure line on stderr; success is never reported this way. */
static void ftr_fail_log(const FTr *r, FTPhase p, const char *reason) {
    fprintf(stderr, "LUMA3D_FULL_TOUR status=failed reason=%s phase=%s lap=%u\n",
            reason, phase_name(p), r->tour.lap);
    fflush(stderr);
}

/* Completion requires the reward and the adviser's physical return leg.
 * The handoff consumes this tick; showcase driving starts on the next tick. */
static void ftr_village_tick(FTr *r, float dt) {
    L3Input in = {0};
    if (l3_village_demo_done(r->game, &r->village)) {
        if (!r->game->autopilot) in.pressed = L3_TOGGLE_AUTO;
        l3_game_step(r->game, &in, dt);
        r->village.active = 0;
        r->game->village_demo_active = 0;
        r->village_pending = 0;
        printf("LUMA3D_FULL_TOUR_VILLAGE mode=%s lap=%u status=completed "
               "phase=%u mask=%u step=%u reward=%u\n",
               r->tour.one_shot ? "once" : "loop", r->tour.lap,
               r->game->village_phase, r->game->village_mask,
               r->game->village_step, r->game->village_reward);
        fflush(stdout);
        l3_showcase_init(r->showcase, r->game, 1);
    } else if (l3_village_demo_input(r->game, &r->village, &in, dt)) {
        l3_game_step(r->game, &in, dt);
    }
    /* No input may mean the adviser just finished its final return leg.
     * Observe done on the next call; elapsed time can only fail the phase. */
}

/* Perform the engine-side phase entry. Returns 1 on success; 0 means the
 * caller must report INIT_FAIL (fatal), naming an honest engine-level
 * reason in r->open_fail_reason. Only ordinary public entry functions are
 * used, so no extra game/quest/save mutation happens here. */
static int ftr_open(FTr *r, FTPhase phase) {
    r->open_fail_reason = 0;
    if (phase == FT_PHASE_MAIN) {
        if (r->tour.lap > 0) {
            /* Mirror the showcase's own new-lap reset: fresh game on the
             * showcase's initial world, then a fresh once-run showcase. */
            if (!l3_game_init(r->game, &r->showcase->initial_world, 1)) {
                r->open_fail_reason = "init_fail";
                return 0;
            }
        }
        /* Preserve the fresh world while showcase initialization is deferred. */
        r->showcase->initial_world = r->game->world;
        l3_village_demo_init(&r->village);
        r->village_pending = 1;
        r->game->village_demo_active = 1;
        printf("LUMA3D_FULL_TOUR_VILLAGE mode=%s lap=%u status=started\n",
               r->tour.one_shot ? "once" : "loop", r->tour.lap);
        fflush(stdout);
        return 1;
    }
    if (phase == FT_PHASE_CELESTIAL) {
        if (!l3_celestial_demo_begin(r->game, r->celestial)) {
            r->open_fail_reason = "init_fail";
            return 0;
        }
        return 1;
    }
    /* FESTIVAL: enter the garden; remember its map so the completion test
     * can notice the post-memory toggle. */
    r->festival_map0 = r->festival->map;
    r->festival_cycle_done = 0;
    l3_festival_enter(r->festival, L3_FESTIVAL_GARDEN);
    return 1;
}

/* Drive one tick of the running phase and classify it. Sets *completed or
 * *failed exactly once per observation. */
static void ftr_drive(FTr *r, float dt, int *completed, int *failed) {
    *completed = 0;
    *failed = 0;
    if (r->tour.phase == FT_PHASE_MAIN) {
        if (r->village_pending) {
            ftr_village_tick(r, dt);
            return;
        }
        l3_showcase_step(r->showcase, r->game, dt);
        if (r->showcase->status == 2) {
            *completed = 1;
        } else if (r->showcase->status == 3) {
            *failed = 1;
        }
        return;
    }
    if (r->tour.phase == FT_PHASE_CELESTIAL) {
        /* Same sequencing as the root celestial_advance: demo input feeds
         * the ordinary game step; the transient flag follows the demo. */
        L3Input in;
        memset(&in, 0, sizeof(in));
        r->game->celestial_demo_active = r->celestial->active;
        if (r->celestial->active) {
            if (l3_celestial_demo_input(r->game, r->celestial, &in, dt)) {
                l3_game_step(r->game, &in, dt);
            }
        } else {
            l3_game_step(r->game, NULL, dt);
        }
        r->game->celestial_demo_active = r->celestial->active;
        if (r->celestial->failed) {
            *failed = 1;
        } else if (!r->celestial->active) {
            *completed = 1;
        }
        return;
    }
    /* FESTIVAL phase. */
    if (!r->festival->active) {
        *failed = 1; /* left externally; nothing plausible may be invented */
        return;
    }
    l3_festival_step(r->festival, dt);
    if (!r->festival_cycle_done && r->festival->kind == L3_FESTIVAL_GARDEN
        && r->festival->stage == 0 && r->festival->map != r->festival_map0
        && (r->festival->visited & 0xFu) == 0xFu
        && r->festival->memory_visited) {
        r->festival_cycle_done = 1;
        *completed = 1;
    }
}

FTRResult ftr_begin(FTr *r, L3Game *game, L3Showcase *showcase,
                    L3Festival *festival, L3CelestialDemo *celestial,
                    L3Render *renderer, int one_shot) {
    if (!r || !game || !showcase || !festival || !celestial || !renderer) {
        return FTR_ERR_ARG;
    }
    if (r->began) {
        return FTR_ERR_STATE; /* no silent restart of a wired runtime */
    }
    if (ft_init(&r->tour, one_shot) != FT_OK) {
        return FTR_ERR_STATE;
    }
    r->game = game;
    r->showcase = showcase;
    r->festival = festival;
    r->celestial = celestial;
    r->renderer = renderer;
    r->began = 1;
    r->boot_marked = 0;
    r->festival_map0 = 0;
    r->festival_cycle_done = 0;
    r->open_fail_reason = 0;
    r->phase_time = 0.0;
    r->village = (L3VillageDemo){0};
    r->village_pending = 0;
    ftr_log(r, "started");
    return FTR_OK;
}

FTRResult ftr_step(FTr *r, float dt) {
    FTAction act;
    FTEvent ev;
    FTPhase phase;
    unsigned lap;
    int completed, failed;
    if (!r || !isfinite(dt) || !(dt > 0.0f)) {
        return FTR_ERR_ARG;
    }
    if (!r->began || r->tour.outcome != FT_OUTCOME_ACTIVE) {
        return FTR_ERR_STATE;
    }
    if (ft_poll(&r->tour, &act) != FT_OK) {
        return FTR_ERR_STATE;
    }
    if (act.enter_valid && act.await_init) {
        int ok = ftr_open(r, act.enter);
        ev.kind = ok ? FT_EV_INIT_OK : FT_EV_INIT_FAIL;
        ev.phase = act.enter;
        ft_apply(&r->tour, &ev);
        if (!ok) {
            /* The phase never started: it is never reported running and
             * never driven; the tour latches the fatal init failure. */
            ftr_fail_log(r, act.enter,
                         r->open_fail_reason ? r->open_fail_reason : "init_fail");
            return FTR_ERR_STATE;
        }
        r->phase_time = 0.0;
        ftr_log(r, "running");
    }
    phase = r->tour.phase;
    lap = r->tour.lap;
    ftr_drive(r, dt, &completed, &failed);
    if (failed) {
        ev.kind = FT_EV_FAILED;
        ev.phase = phase;
        ft_apply(&r->tour, &ev);
        ftr_fail_log(r, phase, phase == FT_PHASE_MAIN ? "showcase_status"
                     : phase == FT_PHASE_CELESTIAL ? "celestial_failed"
                     : "festival_inactive");
        return FTR_ERR_STATE;
    }
    if (completed) {
        ev.kind = FT_EV_COMPLETED;
        ev.phase = phase;
        ft_apply(&r->tour, &ev);
        ftr_log_at(r, phase, lap, "completed");
        if (phase == FT_PHASE_FESTIVAL) {
            /* Lap fully done: invalidate the festival render caches once. */
            l3_festival_leave(r->renderer, r->festival);
            if (r->tour.outcome == FT_OUTCOME_COMPLETE) {
                ftr_log_at(r, phase, lap, "tour_complete");
            }
        }
        return FTR_OK;
    }
    /* Still running: accumulate honest simulated time for the watch-dog.
     * The limit can only fail the phase, never complete it. */
    r->phase_time += dt;
    if (r->phase_time > FTR_PHASE_LIMIT_SECONDS) {
        ev.kind = FT_EV_FAILED;
        ev.phase = phase;
        ft_apply(&r->tour, &ev);
        ftr_fail_log(r, phase, "phase_timeout");
        return FTR_ERR_STATE;
    }
    return FTR_OK;
}

FTRResult ftr_cancel(FTr *r) {
    FTEvent ev;
    FTPhase phase;
    if (!r || !r->began) {
        return FTR_ERR_ARG;
    }
    if (r->tour.outcome != FT_OUTCOME_ACTIVE) {
        return FTR_ERR_STATE;
    }
    phase = r->tour.phase;
    ev.kind = FT_EV_CANCEL;
    ev.phase = phase;
    ft_apply(&r->tour, &ev);
    /* Stop only the adviser; retain the player's position and quest progress. */
    if (r->village_pending) {
        r->village.active = 0;
        r->village_pending = 0;
        r->game->village_demo_active = 0;
    }
    /* Coherent handoff to manual play via ordinary APIs. */
    l3_showcase_cancel(r->showcase, r->game);
    if (phase == FT_PHASE_CELESTIAL) {
        r->celestial->active = 0;
        r->game->celestial_demo_active = 0;
    }
    /* FESTIVAL: intentionally left active and playable; no leave() call and
     * no automatic-mode change, so the visit stays resumable by hand. */
    ftr_log(r, "cancelled");
    return FTR_OK;
}

int ftr_began(const FTr *r) {
    return r ? r->began : 0;
}

int ftr_active(const FTr *r) {
    return r && r->began && r->tour.outcome == FT_OUTCOME_ACTIVE;
}

FTPhase ftr_phase(const FTr *r) {
    if (!ftr_active(r)) {
        return FT_PHASE_COUNT;
    }
    return r->tour.phase;
}

int ftr_failed(const FTr *r) {
    return r && r->began && r->tour.outcome == FT_OUTCOME_FAILED;
}

int ftr_complete(const FTr *r) {
    return r && r->began && r->tour.outcome == FT_OUTCOME_COMPLETE;
}

int ftr_cancelled(const FTr *r) {
    return r && r->began && r->tour.outcome == FT_OUTCOME_CANCELLED;
}

int ftr_boot_pending(const FTr *r, unsigned frame) {
    if (!ftr_active(r) || r->boot_marked || frame != 0) {
        return 0;
    }
    /* Only the lap-0 MAIN entry represents the exact initial state. */
    return r->tour.phase == FT_PHASE_MAIN && r->tour.lap == 0;
}

void ftr_mark_boot(FTr *r) {
    if (r) {
        r->boot_marked = 1;
    }
}

void ftr_presented(const FTr *r) {
    if (r && r->began && !r->village_pending && r->showcase->status) {
        l3_showcase_presented(r->showcase);
    }
}

void ftr_report(const FTr *r) {
    if (!r) {
        return; /* NULL names no runtime: no line, no crash */
    }
    if (!r->began) {
        printf("LUMA3D_FULL_TOUR_RESULT outcome=inactive\n");
        fflush(stdout);
        return;
    }
    printf("LUMA3D_FULL_TOUR_RESULT outcome=%s phase=%s lap=%u laps_done=%u once=%d"
           " celestial_stage=%u celestial_failed=%u\n",
           outcome_name(r->tour.outcome), phase_name(r->tour.phase),
           r->tour.lap, r->tour.laps_done, r->tour.one_shot,
           r->celestial->stage, r->celestial->failed);
    fflush(stdout);
}
