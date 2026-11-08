/* test_full_tour.c — native tests for the pure phase scheduler.
 *
 * Runs the real full_tour.c (compiled together by analyze.py with
 * gcc -Wall -Wextra -Werror -std=c99). Coverage mapped to the contract:
 * initial entry, duplicate/stale events, all phases, one-shot, looping,
 * failure, cancel and explicit reset, plus the entry-action regression from
 * the root entry_action.c repro (enter_valid must drop to 0 after INIT_OK).
 * One CASE line per case; analyze.py parses these lines into evidence.json.
 */
#include "full_tour.h"
#include <stdio.h>
#include <string.h>

static const char *g_case = "unassigned";
static const char *g_detail = "";
static int g_bad = 0;      /* current case has a failed expectation */
static int g_ran = 0;      /* cases executed */
static int g_failed = 0;   /* cases failed */

/* Record the first failed expectation of the current case only. */
static void expect(int cond, const char *what) {
    if (!cond && !g_bad) {
        g_bad = 1;
        g_detail = what;
    }
}

static void case_begin(const char *name) {
    g_case = name;
    g_detail = "";
    g_bad = 0;
}

static void case_end(void) {
    g_ran++;
    if (g_bad) {
        g_failed++;
        printf("CASE %s FAIL %s\n", g_case, g_detail);
    } else {
        printf("CASE %s PASS\n", g_case);
    }
}

/* Build one event with an explicit phase tag. */
static FTEvent ev(FTEventKind k, FTPhase p) {
    FTEvent e;
    e.kind = k;
    e.phase = p;
    return e;
}

/* Apply one event; returns the scheduler's verdict for inspection. */
static FTResult send(FTour *t, FTEventKind k, FTPhase p) {
    FTEvent e = ev(k, p);
    return ft_apply(t, &e);
}

/* Poll while ACTIVE; asserts poll succeeded and returns the action. */
static FTAction action(FTour *t) {
    FTAction a;
    memset(&a, 0, sizeof a);
    expect(ft_poll(t, &a) == FT_OK, "ft_poll must return FT_OK while ACTIVE");
    return a;
}

/* Run one phase completely: report init success, then consume completion. */
static void run_phase(FTour *t, FTPhase p) {
    expect(send(t, FT_EV_INIT_OK, p) == FT_OK, "init success accepted");
    expect(send(t, FT_EV_COMPLETED, p) == FT_OK, "completion accepted once");
}

static void c_initial_entry(void) {
    FTour t;
    FTAction a, b;
    case_begin("initial_entry");
    expect(ft_init(&t, 0) == FT_OK, "ft_init accepts loop mode");
    expect(t.one_shot == 0, "one_shot flag stored");
    a = action(&t);
    expect(a.enter_valid && a.enter == FT_PHASE_MAIN && a.await_init,
           "first action is MAIN entry awaiting init");
    expect(a.lap == 0 && a.laps_done == 0, "lap 0, no completed laps");
    b = action(&t);
    expect(b.enter_valid && b.enter == FT_PHASE_MAIN && b.await_init &&
           b.lap == 0 && b.laps_done == 0, "repeat poll re-reports same action");
    expect(t.awaiting_init == 1 && t.running == 0, "state still awaiting init");
    case_end();
}

static void c_entry_action_pending_only(void) {
    FTour t;
    FTAction a;
    case_begin("entry_action_pending_only");
    /* Root regression (entry_action.c, kept read-only): before the fix
     * ft_poll returned enter_valid=1 forever, so an initialized phase kept
     * requesting entry on every poll. After the fix the entry is requested
     * only until its INIT_OK ack, then the running window reports 0. */
    ft_init(&t, 0);
    a = action(&t);
    expect(a.enter_valid && a.await_init && a.enter == FT_PHASE_MAIN,
           "entry requested while the init report is pending");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_OK, "init acked");
    a = action(&t);
    expect(!a.enter_valid && !a.await_init && a.enter == FT_PHASE_MAIN,
           "running phase must not re-request entry (root regression)");
    a = action(&t);
    expect(!a.enter_valid && !a.await_init, "repeated polls stay quiet while running");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_ERR_STATE,
           "duplicate init still rejected while running");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_OK,
           "completion consumable while no entry is requested");
    a = action(&t);
    expect(a.enter_valid && a.await_init && a.enter == FT_PHASE_CELESTIAL,
           "next phase entry re-sets both flags until its own ack");
    case_end();
}

static void c_duplicate_init_rejected(void) {
    FTour t;
    case_begin("duplicate_init_rejected");
    ft_init(&t, 1);
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_OK, "first init accepted");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_ERR_STATE,
           "duplicate init rejected without advancing");
    expect(t.running == 1 && t.awaiting_init == 0, "scheduler stays RUNNING");
    case_end();
}

static void c_complete_before_init_rejected(void) {
    FTour t;
    case_begin("complete_before_init_rejected");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_ERR_STATE,
           "completion before a successful init is rejected");
    expect(t.awaiting_init == 1 && t.outcome == FT_OUTCOME_ACTIVE &&
           t.phase == FT_PHASE_MAIN, "state unchanged, still awaiting INIT_OK");
    case_end();
}

static void c_stale_completion_rejected(void) {
    FTour t;
    case_begin("stale_completion_rejected");
    ft_init(&t, 0);
    run_phase(&t, FT_PHASE_MAIN);
    expect(t.phase == FT_PHASE_CELESTIAL && t.awaiting_init == 1,
           "MAIN completion advances to CELESTIAL init");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_ERR_STATE,
           "stale MAIN completion rejected");
    expect(t.phase == FT_PHASE_CELESTIAL && t.awaiting_init == 1,
           "stale event changed nothing");
    case_end();
}

static void c_wrong_phase_events_rejected(void) {
    FTour t;
    case_begin("wrong_phase_events_rejected");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_CELESTIAL) == FT_ERR_STATE,
           "celestial init rejected while MAIN init pending");
    expect(send(&t, FT_EV_INIT_FAIL, FT_PHASE_FESTIVAL) == FT_ERR_STATE,
           "festival init-failure rejected while MAIN init pending");
    run_phase(&t, FT_PHASE_MAIN);
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_FESTIVAL) == FT_ERR_STATE,
           "festival completion rejected while celestial init pending");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_CELESTIAL) == FT_OK,
           "celestial init accepted for the pending phase");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_ERR_STATE,
           "stale-phase completion rejected while celestial runs");
    expect(send(&t, FT_EV_FAILED, FT_PHASE_MAIN) == FT_ERR_STATE,
           "failure tagged for a stale phase rejected");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_CELESTIAL) == FT_OK,
           "celestial completion consumed");
    case_end();
}

static void c_all_phases_one_shot_completes(void) {
    FTour t;
    FTAction a, b;
    case_begin("all_phases_one_shot_completes");
    ft_init(&t, 1);
    run_phase(&t, FT_PHASE_MAIN);
    expect(t.phase == FT_PHASE_CELESTIAL, "MAIN -> CELESTIAL");
    run_phase(&t, FT_PHASE_CELESTIAL);
    expect(t.phase == FT_PHASE_FESTIVAL, "CELESTIAL -> FESTIVAL");
    a = action(&t);
    expect(a.enter_valid && a.enter == FT_PHASE_FESTIVAL && a.await_init,
           "festival entry action emitted");
    run_phase(&t, FT_PHASE_FESTIVAL);
    expect(t.outcome == FT_OUTCOME_COMPLETE && t.laps_done == 1,
           "one-shot completes after festival");
    memset(&b, 0, sizeof b);
    expect(ft_poll(&t, &b) == FT_ERR_DONE, "poll reports DONE after completion");
    expect(!b.enter_valid, "no entry action after completion");
    case_end();
}

static void c_one_shot_rejects_events_after_complete(void) {
    FTour t;
    case_begin("one_shot_rejects_events_after_complete");
    ft_init(&t, 1);
    run_phase(&t, FT_PHASE_MAIN);
    run_phase(&t, FT_PHASE_CELESTIAL);
    run_phase(&t, FT_PHASE_FESTIVAL);
    expect(t.outcome == FT_OUTCOME_COMPLETE, "one-shot lap complete");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_FESTIVAL) == FT_ERR_DONE,
           "repeat completion refused as DONE");
    expect(send(&t, FT_EV_CANCEL, FT_PHASE_MAIN) == FT_ERR_DONE,
           "cancel after completion refused");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_ERR_DONE,
           "init after completion refused");
    expect(t.outcome == FT_OUTCOME_COMPLETE, "outcome stays COMPLETE");
    case_end();
}

static void c_one_shot_reset_restarts(void) {
    FTour t;
    FTAction a;
    case_begin("one_shot_reset_restarts");
    ft_init(&t, 1);
    run_phase(&t, FT_PHASE_MAIN);
    run_phase(&t, FT_PHASE_CELESTIAL);
    run_phase(&t, FT_PHASE_FESTIVAL);
    expect(t.outcome == FT_OUTCOME_COMPLETE, "terminal COMPLETE reached");
    expect(send(&t, FT_EV_RESET, FT_PHASE_MAIN) == FT_OK,
           "explicit reset accepted from COMPLETE");
    expect(t.outcome == FT_OUTCOME_ACTIVE && t.awaiting_init == 1 &&
           t.running == 0 && t.phase == FT_PHASE_MAIN && t.lap == 0 &&
           t.laps_done == 0, "reset restores fresh lap-0 state");
    expect(t.one_shot == 1, "configured one-shot mode preserved");
    a = action(&t);
    expect(a.enter_valid && a.enter == FT_PHASE_MAIN && a.await_init,
           "MAIN entry re-emitted after reset");
    case_end();
}

static void c_loop_advances_laps(void) {
    FTour t;
    FTAction a;
    unsigned i;
    case_begin("loop_advances_laps");
    ft_init(&t, 0);
    for (i = 0; i < 3; i++) {
        a = action(&t);
        expect(a.enter_valid && a.enter == FT_PHASE_MAIN && a.lap == i,
               "MAIN entry emitted for the new lap");
        run_phase(&t, FT_PHASE_MAIN);
        expect(t.laps_done == i, "laps_done grows only on festival completion");
        run_phase(&t, FT_PHASE_CELESTIAL);
        expect(t.laps_done == i, "celestial completion adds no lap");
        run_phase(&t, FT_PHASE_FESTIVAL);
        expect(t.laps_done == i + 1 && t.outcome == FT_OUTCOME_ACTIVE,
               "festival completion advances the completed-lap count");
    }
    a = action(&t);
    expect(a.laps_done == 3 && a.lap == 3 && a.enter_valid &&
           a.enter == FT_PHASE_MAIN, "fourth lap entry with laps_done=3");
    case_end();
}

static void c_loop_reset_clears_laps(void) {
    FTour t;
    case_begin("loop_reset_clears_laps");
    ft_init(&t, 0);
    run_phase(&t, FT_PHASE_MAIN);
    run_phase(&t, FT_PHASE_CELESTIAL);
    run_phase(&t, FT_PHASE_FESTIVAL);
    expect(t.lap == 1 && t.laps_done == 1, "one full lap recorded");
    expect(send(&t, FT_EV_RESET, FT_PHASE_MAIN) == FT_OK, "reset accepted");
    expect(t.lap == 0 && t.laps_done == 0 && t.phase == FT_PHASE_MAIN &&
           t.awaiting_init == 1 && t.outcome == FT_OUTCOME_ACTIVE,
           "reset clears lap counters explicitly");
    case_end();
}

static void c_init_failure_terminal(void) {
    FTour t;
    FTAction a;
    case_begin("init_failure_terminal");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_INIT_FAIL, FT_PHASE_MAIN) == FT_OK,
           "init failure reported for the awaited phase");
    expect(t.outcome == FT_OUTCOME_FAILED, "terminal FAILED is visible");
    memset(&a, 0, sizeof a);
    expect(ft_poll(&t, &a) == FT_ERR_TERMINAL, "poll reports terminal");
    expect(!a.enter_valid, "no entry action after failure");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "late init success refused after failure");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "completion refused after failure");
    expect(send(&t, FT_EV_CANCEL, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "cancel refused after failure");
    expect(t.outcome == FT_OUTCOME_FAILED, "failure latched");
    case_end();
}

static void c_game_failure_terminal(void) {
    FTour t;
    case_begin("game_failure_terminal");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_OK, "init ok");
    expect(send(&t, FT_EV_FAILED, FT_PHASE_MAIN) == FT_OK,
           "running-phase failure reported");
    expect(t.outcome == FT_OUTCOME_FAILED && t.running == 0,
           "terminal FAILED, nothing running");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "late completion refused after fatal failure");
    case_end();
}

static void c_timeout_reported_as_failure_by_caller(void) {
    FTour t;
    case_begin("timeout_reported_as_failure_by_caller");
    /* The scheduler owns no clock. Elapsed-time observation belongs to the
     * caller and may only mark a failure, never a success — exercised here
     * with an explicit event, exactly as main.c's wall timeout would map. */
    ft_init(&t, 0);
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_OK, "init ok");
    expect(send(&t, FT_EV_FAILED, FT_PHASE_MAIN) == FT_OK,
           "caller-observed timeout reported as failure");
    expect(t.outcome == FT_OUTCOME_FAILED, "timeout latched terminal FAILED");
    case_end();
}

static void c_fail_before_init_rejected(void) {
    FTour t;
    case_begin("fail_before_init_rejected");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_FAILED, FT_PHASE_MAIN) == FT_ERR_STATE,
           "running-phase failure rejected before init");
    expect(t.awaiting_init == 1 && t.outcome == FT_OUTCOME_ACTIVE,
           "state unchanged");
    expect(send(&t, FT_EV_INIT_FAIL, FT_PHASE_MAIN) == FT_OK,
           "INIT_FAIL is the correct pre-init failure path");
    expect(t.outcome == FT_OUTCOME_FAILED, "init failure terminal");
    case_end();
}

static void c_cancel_terminal(void) {
    FTour t;
    FTAction a;
    case_begin("cancel_terminal");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_OK, "init ok");
    expect(send(&t, FT_EV_CANCEL, FT_PHASE_MAIN) == FT_OK, "cancel accepted");
    expect(t.outcome == FT_OUTCOME_CANCELLED, "terminal CANCELLED");
    memset(&a, 0, sizeof a);
    expect(ft_poll(&t, &a) == FT_ERR_TERMINAL && !a.enter_valid,
           "poll reports terminal, no action");
    expect(send(&t, FT_EV_CANCEL, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "second cancel refused");
    expect(send(&t, FT_EV_COMPLETED, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "completion refused after cancel");
    expect(send(&t, FT_EV_RESET, FT_PHASE_MAIN) == FT_OK,
           "only the explicit reset leaves the terminal state");
    expect(t.outcome == FT_OUTCOME_ACTIVE && t.awaiting_init == 1,
           "reset restores fresh state");
    case_end();
}

static void c_cancel_awaiting_init_terminal(void) {
    FTour t;
    case_begin("cancel_awaiting_init_terminal");
    ft_init(&t, 0);
    expect(send(&t, FT_EV_CANCEL, FT_PHASE_MAIN) == FT_OK,
           "cancel accepted while awaiting init");
    expect(t.outcome == FT_OUTCOME_CANCELLED && t.awaiting_init == 0,
           "terminal CANCELLED before any phase ran");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_ERR_TERMINAL,
           "late init refused after cancel");
    case_end();
}

static void c_explicit_reset_from_running(void) {
    FTour t;
    FTAction a;
    case_begin("explicit_reset_from_running");
    ft_init(&t, 0);
    run_phase(&t, FT_PHASE_MAIN); /* running celestial init now */
    expect(t.awaiting_init == 1 && t.phase == FT_PHASE_CELESTIAL,
           "mid-lap state (celestial init pending)");
    expect(send(&t, FT_EV_RESET, FT_PHASE_MAIN) == FT_OK,
           "explicit reset accepted while mid-lap");
    a = action(&t);
    expect(a.enter_valid && a.enter == FT_PHASE_MAIN && a.await_init &&
           a.lap == 0 && a.laps_done == 0, "fresh MAIN entry after reset");
    case_end();
}

static void c_poll_is_pure_no_timer_inference(void) {
    FTour t;
    FTAction a, b;
    case_begin("poll_is_pure_no_timer_inference");
    ft_init(&t, 0);
    a = action(&t);
    b = action(&t);
    expect(a.enter_valid == b.enter_valid && a.enter == b.enter &&
           a.await_init == b.await_init && a.lap == b.lap &&
           a.laps_done == b.laps_done, "consecutive polls are identical");
    expect(t.awaiting_init == 1 && t.running == 0 && t.laps_done == 0,
           "no event means no state change (no timer can complete a phase)");
    expect(send(&t, FT_EV_INIT_OK, FT_PHASE_MAIN) == FT_OK, "init ok");
    expect(t.running == 1, "scheduler stays running without a completion event");
    expect(t.outcome == FT_OUTCOME_ACTIVE && t.lap == 0,
           "time cannot and does not complete the phase");
    case_end();
}

static void c_bad_arguments_rejected(void) {
    FTour t;
    FTAction a;
    FTEvent e;
    case_begin("bad_arguments_rejected");
    expect(ft_init((FTour *)0, 1) == FT_ERR_ARG, "ft_init NULL refused");
    expect(ft_poll((FTour *)0, &a) == FT_ERR_ARG, "ft_poll NULL tour refused");
    expect(ft_apply((FTour *)0, &e) == FT_ERR_ARG, "ft_apply NULL tour refused");
    ft_init(&t, 0);
    expect(ft_apply(&t, (FTEvent *)0) == FT_ERR_ARG, "ft_apply NULL event refused");
    expect(ft_poll(&t, (FTAction *)0) == FT_ERR_ARG, "ft_poll NULL action refused");
    e.kind = FT_EV_RESET + 1;      /* impossible kind */
    e.phase = FT_PHASE_MAIN;
    expect(ft_apply(&t, &e) == FT_ERR_ARG, "unknown event kind refused");
    e.kind = FT_EV_INIT_OK;
    e.phase = FT_PHASE_COUNT;      /* impossible phase */
    expect(ft_apply(&t, &e) == FT_ERR_ARG, "impossible phase tag refused");
    e.kind = FT_EV_CANCEL;         /* CANCEL ignores its phase tag */
    e.phase = FT_PHASE_COUNT;
    expect(ft_apply(&t, &e) == FT_OK, "phase-free cancel accepted");
    expect(t.outcome == FT_OUTCOME_CANCELLED, "cancel landed");
    ft_init(&t, 0); /* clean up for any later case */
    case_end();
}

int main(void) {
    c_initial_entry();
    c_entry_action_pending_only();
    c_duplicate_init_rejected();
    c_complete_before_init_rejected();
    c_stale_completion_rejected();
    c_wrong_phase_events_rejected();
    c_all_phases_one_shot_completes();
    c_one_shot_rejects_events_after_complete();
    c_one_shot_reset_restarts();
    c_loop_advances_laps();
    c_loop_reset_clears_laps();
    c_init_failure_terminal();
    c_game_failure_terminal();
    c_timeout_reported_as_failure_by_caller();
    c_fail_before_init_rejected();
    c_cancel_terminal();
    c_cancel_awaiting_init_terminal();
    c_explicit_reset_from_running();
    c_poll_is_pure_no_timer_inference();
    c_bad_arguments_rejected();
    printf("SUMMARY cases=%d failed=%d\n", g_ran, g_failed);
    return g_failed ? 1 : 0;
}
