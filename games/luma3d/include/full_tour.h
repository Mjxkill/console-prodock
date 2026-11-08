/* full_tour.h — pure phase scheduler for the complete LUMA3D tour.
 *
 * Contract ordering: main adventure -> celestial -> festival -> main
 * adventure (next lap). The scheduler is pure: it holds no clock, never
 * infers success from elapsed time, performs no I/O, mutates no game,
 * quest or save data, uses no callbacks, no heap and no global mutable
 * state. Callers drive it with explicit events and one required-action
 * poll; invalid phase/event combinations are rejected (FT_ERR_STATE)
 * instead of silently advancing.
 *
 * This header contains types and declarations only (no function bodies).
 */
#ifndef FULL_TOUR_H
#define FULL_TOUR_H

/* Visitor-facing phases of one complete lap. The festival phase covers all
 * five stands (four table games + memory garden) as a single phase; the
 * scheduler never inspects stand progress (contract: no fabricated wins). */
typedef enum {
    FT_PHASE_MAIN = 0,      /* main adventure lap (currently --showcase) */
    FT_PHASE_CELESTIAL,     /* celestial garden tour */
    FT_PHASE_FESTIVAL,      /* festival: five stands as one phase */
    FT_PHASE_COUNT
} FTPhase;

/* Result codes returned by every scheduler call. */
typedef enum {
    FT_OK = 0,              /* accepted */
    FT_ERR_ARG,             /* NULL pointer or impossible enum value */
    FT_ERR_STATE,           /* invalid phase/event combination; state kept */
    FT_ERR_TERMINAL,        /* scheduler already FAILED or CANCELLED */
    FT_ERR_DONE             /* one-shot lap already COMPLETE */
} FTResult;

/* Lifespan classification. FAILED and CANCELLED are terminal and visible;
 * only an explicit reset leaves a terminal state. */
typedef enum {
    FT_OUTCOME_ACTIVE = 0,  /* still scheduling */
    FT_OUTCOME_COMPLETE,    /* one-shot mode finished its single lap */
    FT_OUTCOME_FAILED,      /* fatal init/game failure, retained */
    FT_OUTCOME_CANCELLED    /* external cancel request, retained */
} FTOutcome;

/* Caller-reported events. INIT_OK / INIT_FAIL / COMPLETED / FAILED carry the
 * phase they refer to and are accepted only for the phase the scheduler is
 * currently awaiting/running. CANCEL and RESET carry no phase (their phase
 * field is ignored). Elapsed-time observation may report FAILED (timeout)
 * but can never report success — there is no timer inside the scheduler. */
typedef enum {
    FT_EV_INIT_OK = 0,      /* requested phase initialized successfully */
    FT_EV_INIT_FAIL,        /* requested phase failed to initialize (fatal) */
    FT_EV_COMPLETED,        /* running phase completed (consumed exactly once) */
    FT_EV_FAILED,           /* running phase failed (fatal; also caller timeout) */
    FT_EV_CANCEL,           /* external cancel: terminal */
    FT_EV_RESET,            /* explicit reset to a fresh lap; valid in any state */
    FT_EVENT_KIND_COUNT
} FTEventKind;

typedef struct {
    FTEventKind kind;
    FTPhase phase;          /* phase the event refers to */
} FTEvent;

/* Required action returned by ft_poll(). enter_valid marks a pending phase
 * entry: it is 1 only while the named phase still awaits its initialization
 * report and 0 once INIT_OK acks the entry (a running phase must not keep
 * requesting entry) and in every terminal state. While pending, await_init
 * demands that init report (INIT_OK or INIT_FAIL) before completion may be
 * consumed. Per phase entry the scheduler emits exactly one entry action;
 * repeated polls return the same unchanged pending action until an event
 * is applied. */
typedef struct {
    unsigned enter_valid;   /* 1 iff `enter` names a pending, unacked entry */
    FTPhase enter;
    unsigned await_init;    /* 1 iff an init report is required for `enter` */
    unsigned lap;           /* in-progress lap, 0-based */
    unsigned laps_done;     /* fully completed laps (festival finished) */
} FTAction;

/* Scheduler state. Plain struct so callers avoid heap; read-only access is
 * expected (functions never return pointers into it). */
typedef struct {
    int one_shot;           /* 1: complete after festival; 0: loop laps */
    unsigned lap;           /* in-progress lap */
    unsigned laps_done;     /* completed laps */
    int awaiting_init;      /* entry emitted, init outcome pending */
    int running;            /* initialized, awaiting completion/failure */
    FTPhase phase;          /* valid while ACTIVE */
    FTOutcome outcome;
} FTour;

/* Initialize a tour scheduler in one-shot or loop mode. Responsibility:
 * establish the fresh, awaiting-init MAIN state. */
FTResult ft_init(FTour *t, int one_shot);

/* Apply one explicit event. Responsibility: validate the phase/event
 * combination and consume it at most once (terminal states refuse events;
 * RESET is the only event accepted from any state). */
FTResult ft_apply(FTour *t, const FTEvent *e);

/* Report the action the caller must perform now. Responsibility: pure
 * observation of the current state; never mutates the scheduler. */
FTResult ft_poll(const FTour *t, FTAction *out);

#endif /* FULL_TOUR_H */
