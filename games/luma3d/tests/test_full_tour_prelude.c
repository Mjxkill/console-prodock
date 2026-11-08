/* Real engine contracts, linked against the production runtime and adviser.
 * The stalled experiment blocks adviser input only; it is not a game fix. */
#include "full_tour_runtime.h"
#include "luma3d_village.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int block_adviser;
int __real_l3_village_demo_input(const L3Game *,L3VillageDemo *,L3Input *,float);
int __wrap_l3_village_demo_input(const L3Game *g,L3VillageDemo *d,L3Input *in,float dt) {
    return block_adviser ? 0 : __real_l3_village_demo_input(g,d,in,dt);
}

/* Reference orchestration is the existing standalone CLI contract. It uses
 * the real adviser and engine, never copies runtime quest state into a game. */
static void reference_tick(L3VillageDemo *d,L3Game *g,float dt) {
    g->village_demo_active=d->active;
    if(!d->active){l3_game_step(g,NULL,dt);return;}
    if(l3_village_demo_done(g,d)) {
        L3Input in={0};if(!g->autopilot)in.pressed=L3_TOGGLE_AUTO;
        l3_game_step(g,&in,dt);d->active=0;g->village_demo_active=0;return;
    }
    L3Input in={0};
    if(l3_village_demo_input(g,d,&in,dt))l3_game_step(g,&in,dt);
}

int main(int argc,char **argv) {
    assert(argc==2);
    static L3Game game,reference;
    static L3World world;
    static L3Showcase showcase;
    static L3Festival festival;
    static L3CelestialDemo celestial;
    static L3Render render;
    FTr runtime={0};L3VillageDemo demo={0};
    l3_world_init(&world);assert(l3_game_init(&game,&world,1));
    reference=game;l3_village_demo_init(&demo);
    assert(ftr_begin(&runtime,&game,&showcase,&festival,&celestial,&render,1)==FTR_OK);
    if(!strcmp(argv[1],"stalled")) {
        block_adviser=1;
        for(unsigned tick=0;tick<(unsigned)FTR_PHASE_LIMIT_SECONDS+2&&!ftr_failed(&runtime);tick++)ftr_step(&runtime,1);
        assert(ftr_failed(&runtime)&&!ftr_complete(&runtime));
        assert(!game.village_reward&&!game.village_mask&&!showcase.status);
        puts("PASS stalled adviser reaches failure, never success");return 0;
    }
    unsigned tick,previous_mask=0;
    for(tick=0;tick<20000;tick++) {
        float before=game.time;
        assert(ftr_step(&runtime,1.0f/60)==FTR_OK);
        reference_tick(&demo,&reference,1.0f/60);
        if(showcase.status&&!game.village_reward) {
            fputs("FAIL showcase began before real village reward\n",stderr);return 2;
        }
        if(fabsf(game.time-reference.time)>.0001f||game.time-before>.018f) {
            fprintf(stderr,"FAIL one-tick handoff: tick=%u game=%.9g reference=%.9g delta=%.9g\n",
                    tick,game.time,reference.time,game.time-before);return 3;
        }
        assert(!memcmp(&game.player.position,&reference.player.position,sizeof(L3Vec3)));
        assert(game.village_phase==reference.village_phase&&game.village_mask==reference.village_mask);
        assert(game.village_step==reference.village_step&&game.village_reward==reference.village_reward);
        assert(game.autopilot==reference.autopilot);
        if(previous_mask!=game.village_mask) {
            printf("PROGRESS tick=%u mask=%u pos=%.3f,%.3f\n",tick,game.village_mask,
                   game.player.position.x,game.player.position.z);previous_mask=game.village_mask;
        }
        int cancel=(!strcmp(argv[1],"cancel_walk")&&tick==10)||
                   (!strcmp(argv[1],"cancel_progress")&&game.village_mask);
        if(cancel) {
            L3VillageView before_view,after_view;
            L3Vec3 position=game.player.position;
            assert(l3_village_view(&game,&before_view));
            assert(ftr_cancel(&runtime)==FTR_OK&&ftr_cancelled(&runtime));
            assert(!game.village_demo_active&&!showcase.status&&!game.autopilot);
            assert(l3_village_view(&game,&after_view));
            /* Struct padding is not quest state; compare every defined field. */
            assert(before_view.phase==after_view.phase&&before_view.mask==after_view.mask&&
                   before_view.step==after_view.step&&before_view.wrong==after_view.wrong&&
                   before_view.reward==after_view.reward&&
                   !memcmp(before_view.order,after_view.order,sizeof before_view.order));
            assert(!memcmp(&position,&game.player.position,sizeof position));
            assert(ftr_step(&runtime,1.0f/60)==FTR_ERR_STATE);
            L3Input manual={0};manual.move_x=.25f;l3_game_step(&game,&manual,1.0f/60);
            assert(game.village_mask==before_view.mask&&game.village_step==before_view.step);
            printf("PASS %s tick=%u mask=%u\n",argv[1],tick,game.village_mask);return 0;
        }
        if(showcase.status)break;
        ftr_presented(&runtime);assert(showcase.frames==0);
    }
    assert(tick<20000&&showcase.status==1&&!demo.active);
    assert(game.village_phase==3&&game.village_mask==7&&game.village_step==3&&game.village_reward==1);
    assert(!game.village_demo_active);
    printf("PASS real prelude ticks=%u time=%.6f return=%.3f,%.3f phase=3 mask=7 step=3 reward=1\n",
           tick+1,game.time,game.player.position.x,game.player.position.z);
    return 0;
}
