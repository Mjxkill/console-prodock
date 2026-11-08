/* Additional real-engine public API adversaries. No hardware or mocked engine. */
#include "full_tour_runtime.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static L3Game game;
static L3World world;
static L3Showcase showcase;
static L3Festival festival;
static L3CelestialDemo celestial;
static L3Render render;
static FTr runtime;

static void fresh(void) {
    memset(&runtime,0,sizeof runtime);memset(&showcase,0,sizeof showcase);
    memset(&festival,0,sizeof festival);memset(&celestial,0,sizeof celestial);
    memset(&render,0,sizeof render);
    l3_world_init(&world);assert(l3_game_init(&game,&world,1));
}

static void begin(void) {
    assert(ftr_begin(&runtime,&game,&showcase,&festival,&celestial,&render,1)==FTR_OK);
}

int main(void) {
    fresh();
    assert(ftr_step(&runtime,.01f)==FTR_ERR_STATE);
    assert(ftr_step(NULL,.01f)==FTR_ERR_ARG&&ftr_cancel(NULL)==FTR_ERR_ARG);
    assert(ftr_begin(NULL,&game,&showcase,&festival,&celestial,&render,1)==FTR_ERR_ARG);
    assert(ftr_begin(&runtime,NULL,&showcase,&festival,&celestial,&render,1)==FTR_ERR_ARG);
    assert(ftr_begin(&runtime,&game,NULL,&festival,&celestial,&render,1)==FTR_ERR_ARG);
    assert(ftr_begin(&runtime,&game,&showcase,NULL,&celestial,&render,1)==FTR_ERR_ARG);
    assert(ftr_begin(&runtime,&game,&showcase,&festival,NULL,&render,1)==FTR_ERR_ARG);
    assert(ftr_begin(&runtime,&game,&showcase,&festival,&celestial,NULL,1)==FTR_ERR_ARG);
    assert(!runtime.began);begin();FTr before=runtime;L3Game before_game=game;
    assert(ftr_begin(&runtime,&game,&showcase,&festival,&celestial,&render,1)==FTR_ERR_STATE);
    const float invalid[]={0,-1,NAN,INFINITY};
    for(unsigned i=0;i<sizeof invalid/sizeof *invalid;i++) {
        assert(ftr_step(&runtime,invalid[i])==FTR_ERR_ARG);
        assert(!memcmp(&runtime,&before,sizeof runtime));
        assert(!memcmp(&game,&before_game,sizeof game));
    }
    assert(ftr_cancel(&runtime)==FTR_OK&&ftr_cancelled(&runtime));
    assert(!runtime.village_pending&&!runtime.village.active&&!game.village_demo_active);
    assert(!game.village_reward&&!game.village_mask&&!showcase.status);
    assert(!memcmp(&game.player.position,&before_game.player.position,sizeof(L3Vec3)));
    assert(ftr_cancel(&runtime)==FTR_ERR_STATE&&ftr_step(&runtime,.01f)==FTR_ERR_STATE);
    puts("PASS invalid begin/delta transactional; cancel before first entry");

    fresh();begin();
    assert(ftr_step(&runtime,1.0f/60)==FTR_OK&&runtime.village_pending);
    before=runtime;before_game=game;
    for(unsigned i=0;i<sizeof invalid/sizeof *invalid;i++) {
        assert(ftr_step(&runtime,invalid[i])==FTR_ERR_ARG);
        assert(!memcmp(&runtime,&before,sizeof runtime));
        assert(!memcmp(&game,&before_game,sizeof game));
    }
    /* A stale prior-lap showcase status cannot consume prelude presentations. */
    showcase.status=2;showcase.frames=123;ftr_presented(&runtime);assert(showcase.frames==123);
    showcase.status=0;
    for(unsigned tick=0;tick<20000&&runtime.village_pending;tick++)
        assert(ftr_step(&runtime,1.0f/60)==FTR_OK);
    assert(!runtime.village_pending&&showcase.status==1&&showcase.frames==0);
    assert(game.village_reward&&runtime.tour.phase==FT_PHASE_MAIN);
    assert(!memcmp(&showcase.initial_world,&world,sizeof world));
    ftr_presented(&runtime);assert(showcase.frames==1);
    showcase.status=3;
    assert(ftr_step(&runtime,1.0f/60)==FTR_ERR_STATE);
    assert(ftr_failed(&runtime)&&!ftr_complete(&runtime));
    assert(ftr_step(&runtime,1.0f/60)==FTR_ERR_STATE);
    puts("PASS pending presentation ownership, deferred world, visible showcase failure");
    return 0;
}
