/* full_tour.c — implementation of the pure complete-tour phase scheduler.
 *
 * Contract mapping:
 *   - Exactly one phase-entry action is emitted per entry (ft_poll), then the
 *     caller must report initialization (INIT_OK / INIT_FAIL) before any
 *     completion is consumable. Success is never inferred from a timer: this
 *     module holds no clock at all; timeout stays a caller decision reported
 *     as FT_EV_FAILED.
 *   - The entry action stays valid only while the entry's init report is
 *     pending: repeated polls before INIT_OK re-report the same pending
 *     entry, and once INIT_OK acks it, ft_poll reports enter_valid=0 while
 *     the phase runs (an initialized phase must not keep requesting entry —
 *     see the root entry_action.c regression and case
 *     entry_action_pending_only) and in every terminal state.
 *   - Completion is consumed exactly once: a second COMPLETED (duplicate or
 *     stale phase) is rejected with FT_ERR_STATE.
 *   - Fatal init/game failure (INIT_FAIL / FAILED) latches FT_OUTCOME_FAILED,
 *     visible via ft_poll()/state fields; every event except RESET is then
 *     refused. CANCEL likewise latches FT_OUTCOME_CANCELLED. RESET is the
 *     only explicit way back and restarts the whole configured tour (lap 0).
 *   - One-shot mode completes after the festival phase; loop mode advances
 *     `laps_done` and re-emits the MAIN entry for the next lap.
 *   - No I/O, no heap, no callbacks, no global mutable state, no editing of
 *     game/quest/save data — only the scheduler struct is touched.
 * Invalid phase/event combinations return FT_ERR_STATE without mutating
 * anything; impossible argument values or NULLs return FT_ERR_ARG.
 */
#include "full_tour.h"

/* True when p names a real phase (rejects FT_PHASE_COUNT and negatives). */
static int phase_valid(FTPhase p) {
    return p >= FT_PHASE_MAIN && p < FT_PHASE_COUNT;
}

/* Responsibility: restore the freshly-initialized state, preserving only the
 * configured tour mode. Used by ft_init and the explicit RESET event. */
static void ft_fresh(FTour *t) {
    t->lap = 0;
    t->laps_done = 0;
    t->phase = FT_PHASE_MAIN;
    t->awaiting_init = 1;
    t->running = 0;
    t->outcome = FT_OUTCOME_ACTIVE;
}

FTResult ft_init(FTour *t, int one_shot) {
    if (!t) {
        return FT_ERR_ARG;
    }
    t->one_shot = one_shot ? 1 : 0;
    ft_fresh(t);
    return FT_OK;
}

FTResult ft_apply(FTour *t, const FTEvent *e) {
    if (!t || !e) {
        return FT_ERR_ARG;
    }
    if (e->kind < FT_EV_INIT_OK || e->kind >= FT_EVENT_KIND_COUNT) {
        return FT_ERR_ARG; /* unknown event kind is an impossible value */
    }
    /*
     * Phase-tagged events must name a real phase. CANCEL and RESET are
     * deliberately phase-free (documented in the header).
     */
    switch (e->kind) {
    case FT_EV_INIT_OK:
    case FT_EV_INIT_FAIL:
    case FT_EV_COMPLETED:
    case FT_EV_FAILED:
        if (!phase_valid(e->phase)) {
            return FT_ERR_ARG;
        }
        break;
    case FT_EV_CANCEL:
    case FT_EV_RESET:
        break;
    default:
        return FT_ERR_ARG;
    }

    /* Explicit reset is valid from every state, including terminal ones. */
    if (e->kind == FT_EV_RESET) {
        ft_fresh(t);
        return FT_OK;
    }

    /* Terminal states refuse every non-reset event loudly. */
    if (t->outcome != FT_OUTCOME_ACTIVE) {
        return t->outcome == FT_OUTCOME_COMPLETE ? FT_ERR_DONE : FT_ERR_TERMINAL;
    }

    switch (e->kind) {
    case FT_EV_INIT_OK:
        if (!t->awaiting_init || e->phase != t->phase) {
            return FT_ERR_STATE; /* duplicates or wrong phase never advance */
        }
        t->awaiting_init = 0;
        t->running = 1;
        return FT_OK;
    case FT_EV_INIT_FAIL:
        if (!t->awaiting_init || e->phase != t->phase) {
            return FT_ERR_STATE;
        }
        t->awaiting_init = 0;
        t->running = 0;
        t->outcome = FT_OUTCOME_FAILED; /* fatal init failure, visible */
        return FT_OK;
    case FT_EV_COMPLETED:
        if (!t->running || e->phase != t->phase) {
            return FT_ERR_STATE; /* before init, duplicate or stale: rejected */
        }
        t->running = 0; /* consumed exactly once */
        if (t->phase == FT_PHASE_MAIN) {
            t->phase = FT_PHASE_CELESTIAL;
        } else if (t->phase == FT_PHASE_CELESTIAL) {
            t->phase = FT_PHASE_FESTIVAL;
        } else {
            /* Festival completed: one lap is fully done. */
            t->laps_done++;
            if (t->one_shot) {
                t->outcome = FT_OUTCOME_COMPLETE; /* completes after festival */
                return FT_OK;
            }
            t->lap++;
            t->phase = FT_PHASE_MAIN;
        }
        t->awaiting_init = 1; /* next phase entry requires its init report */
        return FT_OK;
    case FT_EV_FAILED:
        if (!t->running || e->phase != t->phase) {
            return FT_ERR_STATE; /* a phase cannot fail before it initialized */
        }
        t->running = 0; /* terminal failure leaves nothing running */
        t->outcome = FT_OUTCOME_FAILED; /* fatal game failure, visible */
        return FT_OK;
    case FT_EV_CANCEL:
        t->awaiting_init = 0;
        t->running = 0;
        t->outcome = FT_OUTCOME_CANCELLED; /* terminal, no silent resume */
        return FT_OK;
    case FT_EV_RESET:
    default:
        return FT_ERR_STATE; /* unreachable: RESET handled above */
    }
}

FTResult ft_poll(const FTour *t, FTAction *out) {
    if (!t || !out) {
        return FT_ERR_ARG;
    }
    out->lap = t->lap;
    out->laps_done = t->laps_done;
    out->enter = t->phase;
    if (t->outcome != FT_OUTCOME_ACTIVE) {
        /* Terminal: classify why via the result code, no action required. */
        out->enter_valid = 0;
        out->await_init = 0;
        return t->outcome == FT_OUTCOME_COMPLETE ? FT_ERR_DONE : FT_ERR_TERMINAL;
    }
    /* The same unchanged action is re-reported until an event is applied:
     * this is the one phase-entry action per entry, not a new one per poll.
     * The entry is requested only while the phase's init report is pending;
     * once INIT_OK acks it, enter_valid drops to 0 for the whole running
     * window (an initialized phase must not keep requesting entry) and
     * stays 0 in every terminal state handled above. */
    out->enter_valid = t->awaiting_init ? 1 : 0;
    out->await_init = t->awaiting_init ? 1 : 0;
    return FT_OK;
}
