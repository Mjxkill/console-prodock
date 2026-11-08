#!/usr/bin/env python3
"""checks.py — acceptance gates for the full-tour candidate runtime.
Executed through test_entry.py (python3 -B test_entry.py).

Gates, in order:
  1. full_tour.c + test_full_tour.c: the pure scheduler's own native tests
     build with -Werror, run, and every CASE line must be PASS (SUMMARY
     failed=0).
  2. full_tour_runtime.c + full_tour.c against deterministic C stubs (the
     harness is written to a /tmp build directory at run time; every stub
     mirrors a real API signature from include and is driven by
     per-case knobs, never by clocks). Every case must print
     "RT_CASE <name> PASS", produce the exact mode/phase/lap/status
     transition sequence the contract requires (compared per log line as
     the semantic mode/phase/lap/status tokens), put one concise reason
     line on stderr exactly when the runtime fails, and end with the one
     LUMA3D_FULL_TOUR_RESULT line whenever the case asks ftr_report.
  3. main.c still compiles (syntax-only) against the real headers with the
     full-tour integration included.
  4. Produced files stay within the 1000-physical-line limit.

Exits 0 only when every gate passes.
"""

import os
import subprocess
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GCC = "gcc"
INC = ["-I" + ROOT + "/include", "-I" + ROOT + "/minigames",
       "-I" + ROOT + "/../../fw_console", "-I" + ROOT + "/../../linux/drivers"]

problems = []


def check(cond, msg):
    if not cond:
        problems.append(msg)


def run(cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


HARNESS = r'''/* rt_harness.c — deterministic test-only stubs for full_tour_runtime.
 * Built with full_tour.c + full_tour_runtime.c by checks.py (run through
 * test_entry.py). Every stub mirrors a real signature declared in
 * include; behavior is fixed by per-case knobs, never by clocks
 * or randomness. */
#include "full_tour_runtime.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int fails, total;
static const char *cur_case;
#define CHECK(c) do{ if(!(c)){ printf("RT_FAIL %s:%d %s\n",cur_case,__LINE__,#c); fails++; } }while(0)

/* knobs */
static int s_showcase_step_fail;      /* showcase step fail() sets status 3 */
static int s_showcase_complete_after; /* showcase steps until status 2 */
static int s_cel_begin_ok;            /* celestial demo begin succeeds */
static int s_cel_fail;                /* celestial input reports failure */
static int s_cel_done_at;             /* input call count that ends the demo */
static int s_fest_cycle_after;        /* festival steps until the visit cycle */
static int s_fest_bits, s_fest_mem;   /* visited bits / memory flag at flip */
static int s_gs_fail_from;            /* l3_game_init fails from call n on */
static int s_fest_done;               /* cycle flip guard within one visit */
/* counters */
static long s_sc_init, s_sc_steps, s_sc_cancel, s_pres, s_cel_begin, s_cel_input;
static long s_gstep, s_fest_garden, s_fest_steps, s_fest_leave, s_gs_init;

#define KRESET() do{ s_showcase_step_fail=0;s_showcase_complete_after=0;s_cel_begin_ok=0;\
    s_cel_fail=0;s_cel_done_at=0;s_fest_cycle_after=0;s_fest_bits=0;s_fest_mem=0;\
    s_gs_fail_from=0;s_fest_done=0;\
    s_sc_init=0;s_sc_steps=0;s_sc_cancel=0;s_pres=0;s_cel_begin=0;s_cel_input=0;\
    s_gstep=0;s_fest_garden=0;s_fest_steps=0;s_fest_leave=0;s_gs_init=0; }while(0)

static void fresh(const char *name){ cur_case=name; fails=0; KRESET(); }
static int done_rc(void){ total+=fails; printf("RT_CASE %s %s\n",cur_case,fails?"FAIL":"PASS"); return fails; }

/* ---- engine stubs (exact real signatures) ---- */
int l3_game_init(L3Game *g,const L3World *w,int autopilot){
    s_gs_init++;
    if(s_gs_fail_from&&s_gs_init>=s_gs_fail_from)return 0;
    if(g&&w){g->world=*w;g->autopilot=autopilot?1:0;g->valid=1;}
    return 1;
}
void l3_game_step(L3Game *g,const L3Input *in,float dt){(void)g;(void)in;(void)dt;s_gstep++;}

/* This control-flow fixture starts the adviser at its completed return leg.
 * Real movement/reward/cancellation are covered by test_full_tour_prelude.c.
 * The explicit handoff tick must still precede any showcase drive. */
void l3_village_demo_init(L3VillageDemo *d){*d=(L3VillageDemo){.active=1,.stage=4};}
int l3_village_demo_done(const L3Game *g,const L3VillageDemo *d){
    return g&&d&&d->active&&d->stage>=4&&g->village_phase==3&&g->village_reward;
}
int l3_village_demo_input(const L3Game *g,L3VillageDemo *d,L3Input *in,float dt){
    (void)g;(void)d;(void)in;(void)dt;return 0;
}

void l3_showcase_init(L3Showcase *s,L3Game *g,int once){
    (void)once;s_sc_init++;s_sc_steps=0;
    if(!s||!g)return;
    memset(s,0,sizeof *s);
    s->initial_world=g->world;s->once=once?1:0;
    s->status=1; /* real l3_showcase_init always opens at status 1 */
}
void l3_showcase_step(L3Showcase *s,L3Game *g,float dt){
    (void)g;s_sc_steps++;
    if(!s)return;
    s->elapsed+=dt;
    if(s_showcase_complete_after&&s_sc_steps>=s_showcase_complete_after)s->status=2;
    if(s_showcase_step_fail)s->status=3; /* genuine step-time fail() */
}
void l3_showcase_cancel(L3Showcase *s,L3Game *g){
    s_sc_cancel++;
    if(!s||!g)return;
    s->status=0;
    g->showcase_status=0;g->showcase_stage=0;g->autopilot=0;
}
void l3_showcase_presented(L3Showcase *s){s_pres++;if(s)s->frames++;}

int l3_celestial_demo_begin(L3Game *g,L3CelestialDemo *d){
    (void)g;s_cel_begin++;
    if(!s_cel_begin_ok)return 0;
    d->active=1;d->failed=0;d->stage=0;return 1;
}
int l3_celestial_demo_input(const L3Game *g,L3CelestialDemo *d,L3Input *in,float dt){
    (void)g;(void)dt;s_cel_input++;
    if(!d)return 0;
    if(s_cel_fail){d->failed=1;return 0;}
    if(s_cel_done_at&&s_cel_input>=s_cel_done_at){d->active=0;return 0;}
    if(in)in->move_z=1;
    return 1;
}

void l3_festival_enter(L3Festival *f,unsigned game){
    if(!f)return;
    f->active=1;
    if(game==L3_FESTIVAL_GARDEN){
        s_fest_garden++;
        /* The real garden re-entry restarts the visit cycle: reset the
         * once-per-visit flip guard so a later lap can complete again. */
        s_fest_done=0;
    }
    else if(game==L3_FESTIVAL_MEMORY){f->kind=L3_FESTIVAL_MEMORY;f->memory_visited=1;}
    else {f->kind=game;f->visited|=1u<<game;}
}
void l3_festival_step(L3Festival *f,float dt){
    (void)dt;
    if(!f)return;
    s_fest_steps++;
    if(s_fest_cycle_after&&s_fest_steps>=s_fest_cycle_after&&!s_fest_done){
        s_fest_done=1;
        f->kind=L3_FESTIVAL_GARDEN;f->stage=0;f->map^=1;
        f->visited|=(unsigned)s_fest_bits;
        if(s_fest_mem)f->memory_visited=1;
    }
}
void l3_festival_leave(L3Render *r,L3Festival *f){
    (void)r;
    if(f){s_fest_leave++;f->active=0;}
}

/* ---- case objects ---- */
typedef struct { L3Game g; L3Showcase sc; L3Festival f; L3CelestialDemo c; L3Render rnd; } Obj;
static void obj_zero(Obj *o){
    memset(o,0,sizeof *o);
    o->f.automatic=1;o->f.kind=L3_FESTIVAL_GARDEN;o->f.z=13;o->f.camera_z=21;
    o->g.autopilot=1;o->g.valid=1;
    o->g.village_phase=3;o->g.village_mask=7;o->g.village_step=3;o->g.village_reward=1;
}

/* ---- cases ---- */
static void case_loop_two_laps(void){
    Obj o;FTr r;int i,after=0;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=3;s_cel_begin_ok=1;s_cel_done_at=2;
    s_fest_cycle_after=5;s_fest_bits=0xF;s_fest_mem=1;
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_active(&r));
    CHECK(ftr_phase(&r)==FT_PHASE_MAIN);
    for(i=0;i<5000;i++){
        CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
        if(r.tour.lap>=2){ if(++after>2)break; }
    }
    CHECK(r.tour.lap==2);
    CHECK(r.tour.laps_done==2);
    CHECK(ftr_active(&r));
    CHECK(ftr_phase(&r)==FT_PHASE_MAIN);
    CHECK(s_sc_init==3);       /* lap 0..2 opened, entry consumed once each */
    CHECK(s_gs_init==2);       /* lap 1..2 re-entries only */
    CHECK(s_cel_begin==2);     /* third entry comes after MAIN lap 2 completes */
    CHECK(s_fest_garden==2);
    CHECK(s_fest_leave==2);    /* caches invalidated once per lap exit */
    CHECK(s_gstep>0);          /* celestial phases stepped the ordinary game */
    ftr_report(&r);
}

static void case_one_shot(void){
    Obj o;FTr r;int i;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=2;s_cel_begin_ok=1;s_cel_done_at=1;
    s_fest_cycle_after=3;s_fest_bits=0xF;s_fest_mem=1;
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,1)==FTR_OK);
    for(i=0;i<500;i++){ if(ftr_complete(&r))break; CHECK(ftr_step(&r,1.0f/60)==FTR_OK); }
    CHECK(ftr_complete(&r));
    CHECK(!ftr_failed(&r));
    CHECK(!ftr_active(&r));
    CHECK(ftr_phase(&r)==FT_PHASE_COUNT);
    CHECK(s_sc_init==1);
    CHECK(s_gs_init==0);       /* one-shot never re-enters lap 1 */
    CHECK(s_cel_begin==1);
    CHECK(s_fest_leave==1);
    CHECK(ftr_step(&r,0.1f)==FTR_ERR_STATE);   /* terminal refuses ticks */
    CHECK(ftr_cancel(&r)==FTR_ERR_STATE);      /* terminal refuses cancel */
    ftr_report(&r);
}

static void case_cancel_mid_showcase(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=100;s_cel_begin_ok=1;
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_active(&r)&&ftr_phase(&r)==FT_PHASE_MAIN);
    CHECK(ftr_cancel(&r)==FTR_OK);
    CHECK(ftr_cancelled(&r)&&!ftr_active(&r));
    CHECK(ftr_phase(&r)==FT_PHASE_COUNT);
    CHECK(s_sc_cancel==1);
    CHECK(o.g.autopilot==0);   /* coherent handoff: manual takes over */
    CHECK(s_cel_begin==0);
    CHECK(s_fest_leave==0);
    CHECK(ftr_cancel(&r)==FTR_ERR_STATE);
    CHECK(ftr_step(&r,0.1f)==FTR_ERR_STATE);
}

static void case_cancel_mid_celestial(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=1;s_cel_begin_ok=1;s_cel_done_at=0;
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_phase(&r)==FT_PHASE_CELESTIAL);
    CHECK(ftr_cancel(&r)==FTR_OK);
    CHECK(o.c.active==0);
    CHECK(o.g.celestial_demo_active==0);
    CHECK(s_sc_cancel==1);
    CHECK(s_fest_leave==0);
    CHECK(ftr_cancelled(&r));
}

static void case_cancel_mid_festival(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=1;s_cel_begin_ok=1;s_cel_done_at=1;
    s_fest_cycle_after=1000;
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_phase(&r)==FT_PHASE_FESTIVAL);
    CHECK(ftr_cancel(&r)==FTR_OK);
    CHECK(o.f.active==1);      /* scene stays playable for the player */
    CHECK(o.f.automatic==1);
    CHECK(s_fest_leave==0);    /* no cache invalidation on cancel */
    CHECK(s_sc_cancel==1);
    CHECK(ftr_cancelled(&r));
}

static void case_showcase_step_failure(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_step_fail=1;    /* the engine opens fine; only step may fail */
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    /* One prelude handoff, then the first showcase drive observes failure. */
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(s_sc_init==1&&s_sc_steps==0);
    CHECK(ftr_step(&r,1.0f/60)==FTR_ERR_STATE);
    CHECK(o.sc.status==3);     /* genuine engine-side step failure */
    CHECK(ftr_failed(&r)&&!ftr_active(&r));
    CHECK(ftr_phase(&r)==FT_PHASE_COUNT);
    CHECK(s_sc_init==1);       /* one entry: nothing was re-opened */
    CHECK(s_sc_steps==1);      /* exactly one step before the latch */
    CHECK(s_cel_begin==0);     /* no later phase entry was ever made */
    CHECK(s_fest_garden==0);
    CHECK(ftr_step(&r,1.0f/60)==FTR_ERR_STATE); /* terminal refuses ticks */
    CHECK(s_sc_steps==1);      /* still one step: no further drive */
    CHECK(ftr_cancel(&r)==FTR_ERR_STATE);       /* terminal refuses cancel */
    ftr_report(&r);
}

static void case_celestial_init_fail(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=1;  /* s_cel_begin_ok stays 0 -> begin fails */
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK); /* prelude handoff */
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_ERR_STATE);
    CHECK(s_cel_begin==1);
    CHECK(s_fest_garden==0);
    CHECK(ftr_failed(&r));
    ftr_report(&r);
}

static void case_game_reinit_failure_lap1(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_gs_fail_from=1;
    s_showcase_complete_after=1;s_cel_begin_ok=1;s_cel_done_at=1;
    s_fest_cycle_after=1;s_fest_bits=0xF;s_fest_mem=1;
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK); /* prelude handoff */
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_step(&r,1.0f/60)==FTR_ERR_STATE);
    CHECK(s_gs_init==1);       /* the lap-1 attempt was made exactly once */
    CHECK(s_sc_init==1);       /* showcase not re-opened after the failure */
    CHECK(s_fest_leave==1);    /* lap 0 did finish through the festival */
    CHECK(ftr_failed(&r));
    ftr_report(&r);
}

static void case_festival_cycle_gate(void){
    Obj o;FTr r;int i;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=1;s_cel_begin_ok=1;s_cel_done_at=1;
    s_fest_cycle_after=4;s_fest_bits=0x7;s_fest_mem=0; /* partial first flip */
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    for(i=0;i<7;i++)CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    /* The garden map toggled with three tables visited: no cycle yet. */
    CHECK(ftr_phase(&r)==FT_PHASE_FESTIVAL);
    CHECK(o.f.map!=0);                       /* the map really toggled */
    CHECK(o.f.kind==L3_FESTIVAL_GARDEN&&o.f.stage==0);
    CHECK((o.f.visited&0x8u)==0);            /* memory table still missing */
    CHECK(o.f.memory_visited==0);
    /* Real-world gap: memory visited last; then the cycle is complete. */
    o.f.memory_visited=1;o.f.visited|=0x8;
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK); /* completion on the next tick */
    CHECK(r.tour.lap==1);
    CHECK(s_fest_leave==1);
    CHECK(ftr_phase(&r)==FT_PHASE_MAIN); /* boundary: lap 1 MAIN awaits init */
    /* Lap-1 MAIN must open and keep running, not complete spuriously. */
    s_showcase_complete_after=99;
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    CHECK(ftr_active(&r)&&ftr_began(&r));
    CHECK(ftr_phase(&r)==FT_PHASE_MAIN);
    ftr_report(&r);
}

static void case_boot_pending(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_boot_pending(&r,0)==1);
    CHECK(ftr_boot_pending(&r,0)==1);  /* stays pending until marked */
    CHECK(ftr_boot_pending(&r,1)==0);  /* only frame 0 qualifies */
    ftr_mark_boot(&r);
    CHECK(ftr_boot_pending(&r,0)==0);
    ftr_presented(NULL);               /* no crash on NULL (void call) */
    CHECK(s_pres==0);                  /* showcase uninitialized: no count */
    CHECK(ftr_step(&r,1.0f/60)==FTR_OK);
    ftr_presented(&r);
    CHECK(s_pres==1);
    ftr_report(&r);
}

static void case_arg_safety(void){
    Obj o;FTr r;
    obj_zero(&o);
    CHECK(ftr_begin(NULL,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_ERR_ARG);
    memset(&r,0,sizeof r);
    CHECK(ftr_begin(&r,NULL,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_ERR_ARG);
    CHECK(ftr_begin(&r,&o.g,NULL,&o.f,&o.c,&o.rnd,0)==FTR_ERR_ARG);
    CHECK(ftr_begin(&r,&o.g,&o.sc,NULL,&o.c,&o.rnd,0)==FTR_ERR_ARG);
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,NULL,&o.rnd,0)==FTR_ERR_ARG);
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,NULL,0)==FTR_ERR_ARG);
    CHECK(ftr_step(NULL,1.0f)==FTR_ERR_ARG);
    CHECK(ftr_cancel(NULL)==FTR_ERR_ARG);
    CHECK(!ftr_began(NULL)&&!ftr_active(NULL)&&ftr_phase(NULL)==FT_PHASE_COUNT);
    CHECK(!ftr_failed(NULL)&&!ftr_complete(NULL)&&!ftr_cancelled(NULL));
    memset(&r,0,sizeof r);
    CHECK(ftr_step(&r,1.0f)==FTR_ERR_STATE);   /* not begun */
    CHECK(ftr_cancel(&r)==FTR_ERR_ARG);        /* not begun */
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_ERR_STATE);
    CHECK(ftr_step(&r,0.0f)==FTR_ERR_ARG);
    CHECK(ftr_step(&r,-1.0f)==FTR_ERR_ARG);
    CHECK(ftr_step(&r,NAN)==FTR_ERR_ARG);
    CHECK(ftr_step(&r,INFINITY)==FTR_ERR_ARG);
    CHECK(s_sc_init==0&&s_sc_steps==0); /* rejected deltas cannot enter */
    CHECK(ftr_boot_pending(&r,0)==1);
    ftr_mark_boot(&r);
    CHECK(ftr_cancel(&r)==FTR_OK);    /* cancel first, then report it */
    CHECK(ftr_cancelled(&r));
    ftr_report(&r);                   /* exactly one concise result line */
    ftr_report(NULL);                 /* NULL: no line, no crash */
    ftr_presented(NULL);
}

static void case_phase_timeout(void){
    Obj o;FTr r;
    obj_zero(&o);memset(&r,0,sizeof r);
    s_showcase_complete_after=0;  /* never completes */
    CHECK(ftr_begin(&r,&o.g,&o.sc,&o.f,&o.c,&o.rnd,0)==FTR_OK);
    CHECK(ftr_step(&r,0.5f)==FTR_OK);
    CHECK(ftr_step(&r,0.5f)==FTR_OK);          /* exactly at the limit:
                                                  still running, no fake win */
    CHECK(ftr_active(&r));
    CHECK(ftr_step(&r,0.5f)==FTR_ERR_STATE);   /* past the limit: FAILED */
    CHECK(ftr_failed(&r)&&!ftr_active(&r));
    CHECK(ftr_complete(&r)==0);
    ftr_report(&r);
}

int main(int argc,char **argv){
    if(argc<2){ printf("usage: rt_harness <case>\n"); return 2; }
    if(!strcmp(argv[1],"loop_two_laps")){ fresh("loop_two_laps"); case_loop_two_laps(); }
    else if(!strcmp(argv[1],"one_shot")){ fresh("one_shot"); case_one_shot(); }
    else if(!strcmp(argv[1],"cancel_mid_showcase")){ fresh("cancel_mid_showcase"); case_cancel_mid_showcase(); }
    else if(!strcmp(argv[1],"cancel_mid_celestial")){ fresh("cancel_mid_celestial"); case_cancel_mid_celestial(); }
    else if(!strcmp(argv[1],"cancel_mid_festival")){ fresh("cancel_mid_festival"); case_cancel_mid_festival(); }
    else if(!strcmp(argv[1],"showcase_step_failure")){ fresh("showcase_step_failure"); case_showcase_step_failure(); }
    else if(!strcmp(argv[1],"celestial_init_fail")){ fresh("celestial_init_fail"); case_celestial_init_fail(); }
    else if(!strcmp(argv[1],"game_reinit_failure_lap1")){ fresh("game_reinit_failure_lap1"); case_game_reinit_failure_lap1(); }
    else if(!strcmp(argv[1],"festival_cycle_gate")){ fresh("festival_cycle_gate"); case_festival_cycle_gate(); }
    else if(!strcmp(argv[1],"boot_pending")){ fresh("boot_pending"); case_boot_pending(); }
    else if(!strcmp(argv[1],"arg_safety")){ fresh("arg_safety"); case_arg_safety(); }
    else if(!strcmp(argv[1],"phase_timeout")){ fresh("phase_timeout"); case_phase_timeout(); }
    else { printf("RT_UNKNOWN_CASE %s\n",argv[1]); return 2; }
    return done_rc() ? 1 : 0;
}
'''

CASES = ["loop_two_laps", "one_shot", "cancel_mid_showcase", "cancel_mid_celestial",
         "cancel_mid_festival", "showcase_step_failure", "celestial_init_fail",
         "game_reinit_failure_lap1", "festival_cycle_gate", "boot_pending", "arg_safety"]

LOG_STARTED_LOOP = "LUMA3D_FULL_TOUR mode=loop phase=MAIN lap=0 status=started"
LOG_STARTED_ONCE = "LUMA3D_FULL_TOUR mode=once phase=MAIN lap=0 status=started"


def logs(out):
    return [l for l in out.splitlines()
            if l.startswith("LUMA3D_FULL_TOUR ")]


def check_village_logs(out, label):
    """The completed-adviser fixture emits one start/end pair per MAIN entry."""
    expected = []
    for line in logs(out):
        tokens = dict(part.split('=', 1) for part in line.split()[1:])
        if tokens.get('phase') == 'MAIN' and tokens.get('status') == 'running':
            prefix = 'LUMA3D_FULL_TOUR_VILLAGE mode=%s lap=%s status=' % (tokens['mode'], tokens['lap'])
            expected += [prefix+'started', prefix+'completed phase=3 mask=7 step=3 reward=1']
    actual = [line for line in out.splitlines() if line.startswith('LUMA3D_FULL_TOUR_VILLAGE ')]
    check(actual == expected, label+': village transition sequence mismatch')


def result_line(out):
    return [l for l in out.splitlines() if l.startswith("LUMA3D_FULL_TOUR_RESULT")]


def phase_seq(mode, lap, phase, status):
    """One expected transition line; the runtime always prints mode= too."""
    return "LUMA3D_FULL_TOUR mode=%s phase=%s lap=%u status=%s" % (
        mode, phase, lap, status)


def log_tokens(line):
    """Semantic tokens of one transition log: (mode, phase, lap, status)."""
    toks = dict(t.split("=", 1) for t in line.split() if "=" in t)
    return (toks.get("mode", ""), toks.get("phase", ""), toks.get("lap", ""),
            toks.get("status", ""))


def expect_loop():
    seq = [LOG_STARTED_LOOP]
    for lap in (0, 1):
        for phase in ("MAIN", "CELESTIAL", "FESTIVAL"):
            seq.append(phase_seq("loop", lap, phase, "running"))
            seq.append(phase_seq("loop", lap, phase, "completed"))
    seq.append(phase_seq("loop", 2, "MAIN", "running"))
    return seq


def expect_once():
    seq = [LOG_STARTED_ONCE]
    for phase in ("MAIN", "CELESTIAL", "FESTIVAL"):
        seq.append(phase_seq("once", 0, phase, "running"))
        seq.append(phase_seq("once", 0, phase, "completed"))
    seq.append(phase_seq("once", 0, "FESTIVAL", "tour_complete"))
    return seq


def build_runtime(tmp, extra=()):
    harness = os.path.join(tmp, "rt_harness.c")
    with open(harness, "w") as fh:
        fh.write(HARNESS)
    binary = os.path.join(tmp, "rt_harness")
    cmd = [GCC, "-std=c99", "-Wall", "-Wextra", "-Werror", *extra, *INC,
           os.path.join(ROOT, "src/full_tour_runtime.c"), os.path.join(ROOT, "src/full_tour.c"),
           harness, "-o", binary]
    return run(cmd), binary


CASE_SPECS = {
    "loop_two_laps": dict(seq=expect_loop(),
                          result="outcome=active phase=MAIN lap=2 laps_done=2 once=0"),
    "one_shot": dict(seq=expect_once(),
                     result="outcome=complete phase=FESTIVAL lap=0 laps_done=1 once=1"),
    "cancel_mid_showcase": dict(seq=[LOG_STARTED_LOOP,
                                     phase_seq("loop", 0, "MAIN", "running"),
                                     phase_seq("loop", 0, "MAIN", "cancelled")]),
    "cancel_mid_celestial": dict(seq=[LOG_STARTED_LOOP,
                                      phase_seq("loop", 0, "MAIN", "running"),
                                      phase_seq("loop", 0, "MAIN", "completed"),
                                      phase_seq("loop", 0, "CELESTIAL", "running"),
                                      phase_seq("loop", 0, "CELESTIAL", "cancelled")]),
    "cancel_mid_festival": dict(seq=[LOG_STARTED_LOOP,
                                     phase_seq("loop", 0, "MAIN", "running"),
                                     phase_seq("loop", 0, "MAIN", "completed"),
                                     phase_seq("loop", 0, "CELESTIAL", "running"),
                                     phase_seq("loop", 0, "CELESTIAL", "completed"),
                                     phase_seq("loop", 0, "FESTIVAL", "running"),
                                     phase_seq("loop", 0, "FESTIVAL", "cancelled")]),
    "showcase_step_failure": dict(seq=[LOG_STARTED_LOOP,
                                       phase_seq("loop", 0, "MAIN", "running")],
                                  stderr=["LUMA3D_FULL_TOUR status=failed reason=showcase_status phase=MAIN lap=0"],
                                  result="outcome=failed"),
    "celestial_init_fail": dict(seq=[LOG_STARTED_LOOP,
                                     phase_seq("loop", 0, "MAIN", "running"),
                                     phase_seq("loop", 0, "MAIN", "completed")],
                               stderr=["LUMA3D_FULL_TOUR status=failed reason=init_fail phase=CELESTIAL lap=0"],
                               result="outcome=failed"),
    "game_reinit_failure_lap1": dict(seq=[LOG_STARTED_LOOP,
                                          phase_seq("loop", 0, "MAIN", "running"),
                                          phase_seq("loop", 0, "MAIN", "completed"),
                                          phase_seq("loop", 0, "CELESTIAL", "running"),
                                          phase_seq("loop", 0, "CELESTIAL", "completed"),
                                          phase_seq("loop", 0, "FESTIVAL", "running"),
                                          phase_seq("loop", 0, "FESTIVAL", "completed")],
                                     stderr=["LUMA3D_FULL_TOUR status=failed reason=init_fail phase=MAIN lap=1"],
                                     result="outcome=failed"),
    "festival_cycle_gate": dict(seq=[LOG_STARTED_LOOP,
                                     phase_seq("loop", 0, "MAIN", "running"),
                                     phase_seq("loop", 0, "MAIN", "completed"),
                                     phase_seq("loop", 0, "CELESTIAL", "running"),
                                     phase_seq("loop", 0, "CELESTIAL", "completed"),
                                     phase_seq("loop", 0, "FESTIVAL", "running"),
                                     phase_seq("loop", 0, "FESTIVAL", "completed"),
                                     phase_seq("loop", 1, "MAIN", "running")],
                               result="outcome=active phase=MAIN lap=1 laps_done=1 once=0"),
    "boot_pending": dict(seq=[LOG_STARTED_LOOP, phase_seq("loop", 0, "MAIN", "running")],
                         result="outcome=active phase=MAIN lap=0 laps_done=0 once=0"),
    "arg_safety": dict(seq=[LOG_STARTED_LOOP, phase_seq("loop", 0, "MAIN", "cancelled")],
                       result="outcome=cancelled phase=MAIN lap=0 laps_done=0 once=0"),
}


def gate_scheduler():
    with tempfile.TemporaryDirectory(prefix="runtime_test_") as tmp:
        binary = os.path.join(tmp, "sched_tests")
        r = run([GCC, "-std=c99", "-Wall", "-Wextra", "-Werror", "-I" + ROOT + "/include",
                 os.path.join(ROOT, "src/full_tour.c"), os.path.join(ROOT, "tests/test_full_tour.c"),
                 "-o", binary])
        check(r.returncode == 0, "scheduler test build failed:\n" + r.stderr)
        if r.returncode != 0:
            return
        r = run([binary])
        cases = [l for l in r.stdout.splitlines() if l.startswith("CASE ")]
        summary = [l for l in r.stdout.splitlines() if l.startswith("SUMMARY")]
        check(r.returncode == 0, "scheduler tests exited %d" % r.returncode)
        check(bool(cases), "scheduler tests printed no CASE lines")
        for l in cases:
            check(" PASS" in l and " FAIL" not in l.split("PASS")[1], "scheduler case not passing: " + l)
        check(any("failed=0" in l for l in summary), "scheduler SUMMARY shows failures: " + " | ".join(summary))


def gate_runtime():
    with tempfile.TemporaryDirectory(prefix="runtime_test_") as tmp:
        r, binary = build_runtime(tmp)
        check(r.returncode == 0, "runtime harness build failed:\n" + r.stderr)
        if r.returncode != 0:
            return
        for name in CASES:
            r = run([binary, name])
            spec = CASE_SPECS[name]
            check(r.returncode == 0, "%s: exit %d\nstdout:\n%s\nstderr:\n%s" % (name, r.returncode, r.stdout, r.stderr))
            check("RT_CASE %s PASS" % name in r.stdout, "%s: no PASS line" % name)
            check("RT_FAIL" not in r.stdout, "%s: RT_FAIL lines present" % name)
            got = logs(r.stdout)
            check_village_logs(r.stdout, name)
            if "seq" in spec:
                got_toks = [log_tokens(l) for l in got]
                want_toks = [log_tokens(l) for l in spec["seq"]]
                check(got_toks == want_toks,
                      "%s: transition sequence mismatch (mode/phase/lap/status)\n  got:  %s\n  want: %s"
                      % (name, got, spec["seq"]))
            if "result" in spec:
                res = result_line(r.stdout)
                check(len(res) == 1 and spec["result"] in res[0],
                      "%s: result line mismatch: %r (want %r...)" % (name, res, spec["result"]))
            for want in spec.get("stderr", []):
                check(want in r.stderr, "%s: stderr missing %r (got %r)" % (name, want, r.stderr.splitlines()[:3]))
            if "stderr" in spec:
                check(len([l for l in r.stderr.splitlines() if l]) == len(spec["stderr"]),
                      "%s: unexpected extra stderr lines: %r" % (name, r.stderr.splitlines()))
        # The phase limit is exercised with a small overridden limit.
        r2, binary2 = build_runtime(tmp, extra=["-DFTR_PHASE_LIMIT_SECONDS=1.0"])
        check(r2.returncode == 0, "timeout harness build failed:\n" + r2.stderr)
        if r2.returncode == 0:
            r = run([binary2, "phase_timeout"])
            check(r.returncode == 0, "phase_timeout: exit %d\nstdout:\n%s\nstderr:\n%s" % (r.returncode, r.stdout, r.stderr))
            check("RT_CASE phase_timeout PASS" in r.stdout, "phase_timeout: no PASS line")
            got_toks = [log_tokens(l) for l in logs(r.stdout)]
            check_village_logs(r.stdout, 'phase_timeout')
            want_toks = [log_tokens(l) for l in [LOG_STARTED_LOOP,
                                                 phase_seq("loop", 0, "MAIN", "running")]]
            check(got_toks == want_toks, "phase_timeout: sequence mismatch %r" % logs(r.stdout))
            check("LUMA3D_FULL_TOUR status=failed reason=phase_timeout phase=MAIN lap=0" in r.stderr,
                  "phase_timeout: stderr reason missing: %r" % r.stderr.splitlines()[:3])
            res = result_line(r.stdout)
            check(len(res) == 1 and "outcome=failed" in res[0], "phase_timeout: result line %r" % res)


def gate_main_compile():
    r = run([GCC, "-std=c11", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
             "-Wno-misleading-indentation", *INC, os.path.join(ROOT, "src/main.c")])
    check(r.returncode == 0, "main.c syntax gate failed:\n" + r.stderr)


def gate_line_limits():
    for name in ("include/full_tour_runtime.h", "src/full_tour_runtime.c", "src/main.c",
                 "tests/runtime_checks.py", "tests/test_full_tour.c"):
        path = os.path.join(ROOT, name)
        if not os.path.exists(path):
            problems.append("line-limit gate: %s missing" % name)
            continue
        with open(path, "r", errors="replace") as fh:
            n = sum(1 for _ in fh)
        check(n <= 1000, "%s has %d physical lines (limit 1000)" % (name, n))


def main():
    gate_scheduler()
    gate_runtime()
    gate_main_compile()
    gate_line_limits()
    if problems:
        print("test_runtime: FAILED (%d problem(s))" % len(problems))
        for p in problems:
            print("  - " + p)
        return 1
    print("test_runtime: all gates passed (%d runtime cases, scheduler tests, main.c syntax, line limits)"
          % len(CASES))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
