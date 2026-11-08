/* Adapted host proof from puzzle_motion_r1/tests/test_presentation.c.
 * Uses public functions and links actual latest MAZE sources separately;
 * no .c inclusion. Gameplay and UI checked across both page histories. */
#include "l3_puzzle_presentation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
static unsigned commands,checks;
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"CHECK_FAIL line%u %s\n",__LINE__,#x);abort();}}while(0)
static void emit(const gpu_command *c){(void)c;commands++;}
static void setup(L3Render *r,unsigned wide)
{
    memset(r,0,sizeof(*r));r->host=1;r->width=wide?640:400;r->height=wide?360:240;r->pitch=r->width*4;r->page_bytes=wide?2u<<20:1u<<20;r->memory=calloc(1,32u<<20);CHECK(r->memory);CHECK(l3_mini_ui_open(r));gpu_v1_init(&r->gpu,emit);
}
static void compare(L3Render *r,L3Render *ref,const L3Game *g)
{
    struct prodock_scene s={0};CHECK(l3_mini_ui_prepare(ref,g,&s));const L3PuzzleLayout *l=&r->puzzle_presentation->layout;
    unsigned w=r->width*2,h=r->height*2;unsigned differences=0;
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)if(!(x>=l->window_x&&x<l->window_x+l->window_width&&y>=l->window_y&&y<l->window_y+l->window_height)){
        if(r->mini_pixels[y*w+x]!=ref->mini_pixels[y*w+x]){if(differences<3)fprintf(stderr,"DIFF %u,%u got%u ref%u\n",x,y,r->mini_pixels[y*w+x],ref->mini_pixels[y*w+x]);differences++;}
    }
    CHECK(!differences);unsigned page=r->frame&1;CHECK(!memcmp(r->memory+(22u<<20)+page*(1u<<20),r->mini_pixels,(size_t)w*h));ref->frame++;
}
int main(void)
{
    for(unsigned wide=0;wide<2;wide++)for(unsigned kind=1;kind<=3;kind+=2){
        L3Render r,ref;setup(&r,wide);setup(&ref,wide);CHECK(l3_puzzle_presentation_open(&r));CHECK(!l3_puzzle_presentation_open(&r));
        L3Game g={0};l3_arcade_init(&g.activities.arcade);CHECK(l3_arcade_enter(&g.activities.arcade,kind,17));l3_arcade_step(&g.activities.arcade,0,0,0);
        double now=0;struct prodock_scene scene={0};CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));CHECK(scene.format==3);compare(&r,&ref,&g);r.frame++;
        CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));compare(&r,&ref,&g);r.frame++;
        unsigned bytes=r.puzzle_presentation->ui.published_bytes,raster=r.puzzle_presentation->ui.rasterized_pixels;commands=0;
        CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));CHECK(!commands);CHECK(r.puzzle_presentation->ui.published_bytes==bytes && r.puzzle_presentation->ui.rasterized_pixels==raster);r.frame++;
        /* Fault injection: force a draw while an invalid pitch must refuse.
         * A failure clears the page history; a later explicit call restores
         * the whole page rather than reusing possibly partial GPU contents. */
#ifdef TEST_DELTA_FAILURE
        unsigned badpage=r.frame&1, saved_pitch=r.pitch;
        r.puzzle_presentation->page_frame[badpage].count=159;
        r.pitch++;
        CHECK(!l3_puzzle_motion_prepare(&r,&g,&scene,now));
        CHECK(!r.puzzle_presentation->page_valid[badpage]);
        r.pitch=saved_pitch;commands=0;
        CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));
        CHECK(commands>0 && r.puzzle_presentation->page_valid[badpage]);
        compare(&r,&ref,&g);r.frame++;
#endif
        unsigned turns=0;
        for(;turns<1200;turns++){
            L3ArcadeView before,after;CHECK(l3_arcade_view(&g.activities.arcade,&before));if(before.status!=L3_MINI_RUNNING)break;
            uint32_t p,h,ms;CHECK(l3_arcade_demo_input(&g.activities.arcade,&p,&h,&ms));l3_arcade_step(&g.activities.arcade,p,h,ms);CHECK(l3_arcade_view(&g.activities.arcade,&after));
            now+=.3;l3_puzzle_presentation_observe(&r,&before,&after,p,h,0,now,1);
            CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));compare(&r,&ref,&g);r.frame++;
            for(unsigned i=1;i<=3;i++){CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now+i*.08));compare(&r,&ref,&g);r.frame++;}
            l3_arcade_step(&g.activities.arcade,0,0,0);
        }
        CHECK(turns<1200);now+=1;CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));compare(&r,&ref,&g);r.frame++;
        CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));r.frame++;bytes=r.puzzle_presentation->ui.published_bytes;raster=r.puzzle_presentation->ui.rasterized_pixels;commands=0;
        CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));CHECK(!commands);CHECK(bytes==r.puzzle_presentation->ui.published_bytes && raster==r.puzzle_presentation->ui.rasterized_pixels);
        unsigned assets=r.puzzle_presentation->ui.asset_bytes;
        const unsigned display_states[]={1,0,3,0};
        for(unsigned i=0;i<4;i++){
            g.showcase_status=display_states[i];
            for(unsigned page=0;page<2;page++){commands=0;CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));compare(&r,&ref,&g);CHECK(!commands);r.frame++;}
        }
        CHECK(r.puzzle_presentation->ui.asset_bytes==assets);
        L3ArcadeView final;CHECK(l3_arcade_view(&g.activities.arcade,&final));now+=1;
        l3_puzzle_presentation_observe(&r,&final,0,0,0,0,now,2);CHECK(!r.puzzle_presentation->motion.valid && !r.mini_stamp[0] && !r.mini_canvas_stamp);
        l3_puzzle_presentation_observe(&r,0,&final,0,0,0,now,3);CHECK(l3_puzzle_motion_prepare(&r,&g,&scene,now));compare(&r,&ref,&g);r.frame++;
        printf("PRESENTATION %ux%u kind%u turns%u frames%u skipped%u raster_pixels%u scanned%u published%u asset_upload%u\n",r.width*2,r.height*2,kind,turns,r.puzzle_presentation->frames,r.puzzle_presentation->skipped,raster,r.puzzle_presentation->ui.scanned_bytes,bytes,r.puzzle_presentation->ui.asset_bytes);fflush(stdout);
        /* The loaded console framebuffer is outside our candidate reservation.
         * Command capture does not execute GPU writes; asset/chrome CPU writes
         * must leave all15..22MiB and24..32MiB byte-exact at their zero canary. */
        for(unsigned i=15u<<20;i<(22u<<20);i++)CHECK(r.memory[i]==0);
        for(unsigned i=24u<<20;i<(32u<<20);i++)CHECK(r.memory[i]==0);
        l3_puzzle_presentation_reset(&r);CHECK(!r.puzzle_presentation->motion.valid);l3_puzzle_presentation_close(&r);l3_puzzle_presentation_close(&r);CHECK(!r.puzzle_presentation);l3_mini_ui_close(&r);l3_mini_ui_close(&ref);free(r.memory);free(ref.memory);
    }
    printf("PASS PRESENTATION checks=%u\n",checks);return 0;
}
