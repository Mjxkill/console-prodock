#include "luma3d_celestial.h"
#include "luma3d_render.h"
#include "luma3d_progress.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static const uint32_t ids[]={0x4c455431,0x4c455432,0x4c455433,0x4c455434};
static const L3ProgressSchema schema={0x56414c31,8,4,ids};
static unsigned char buffer[L3_PROGRESS_MAX_BYTES],copy[L3_PROGRESS_MAX_BYTES];
static void save_roundtrip(const L3Game *g) {
 size_t n=0;L3Game decoded=*g;
 assert(l3_progress_encode(g,&schema,buffer,sizeof buffer,&n)==L3_PROGRESS_OK);
 decoded.celestial.failed_claims=999;
 assert(l3_progress_decode(&decoded,&schema,buffer,n)==L3_PROGRESS_OK);
 assert(!memcmp(&decoded.celestial,&g->celestial,sizeof g->celestial));
 memcpy(copy,buffer,n);copy[n-1]^=1;L3Game before=decoded;
 assert(l3_progress_decode(&decoded,&schema,copy,n)==L3_PROGRESS_INVALID);
 assert(!memcmp(&before,&decoded,sizeof before));
}
static void walk_to(L3Game *g,float x,float z) {
 for(unsigned tick=0;tick<1800;tick++) {
  float dx=x-g->player.position.x,dz=z-g->player.position.z,d=hypotf(dx,dz);
  if(d<.35f)return;
  float k=fminf(1,d)/d,c=cosf(g->camera.yaw),s=sinf(g->camera.yaw);
  L3Input in={.move_x=(-c*dx+s*dz)*k,.move_z=(s*dx+c*dz)*k};
  l3_game_step(g,&in,1.f/60);
 }
 fprintf(stderr,"Cannot walk to %.2f,%.2f from %.2f,%.2f\n",x,z,g->player.position.x,g->player.position.z);
 assert(0);
}
int main(void) {
 L3World w;L3Game g;L3CelestialDemo d;l3_world_init(&w);assert(l3_game_init(&g,&w,0));
 /* Old saves remain readable and start the new district fresh. */
 L3ProgressSchema legacy=schema;legacy.version=7;size_t oldsize=0;
 assert(l3_progress_encode(&g,&legacy,buffer,sizeof buffer,&oldsize)==L3_PROGRESS_OK);
 g.celestial.invited=1;
 assert(l3_progress_decode(&g,&schema,buffer,oldsize)==L3_PROGRESS_OK);
 assert(!g.celestial.invited);save_roundtrip(&g);
 assert(l3_celestial_demo_begin(&g,&d));save_roundtrip(&g);
 unsigned prior=0,frames=0,seen=0;
 for(;d.active&&frames<12000;frames++) {
   L3Input in={0};unsigned stage=d.stage;
   int advance=l3_celestial_demo_input(&g,&d,&in,1.f/60);
   if(d.failed){fprintf(stderr,"DEMO FAIL stage=%u position=%.3f,%.3f,%.3f elapsed=%.3f\n",d.stage,g.player.position.x,g.player.position.y,g.player.position.z,d.elapsed);return 1;}
   if(advance)l3_game_step(&g,&in,1.f/60);
   assert(l3_astrolabe_valid(&g.celestial));
   if(stage!=d.stage){printf("stage=%u position=%.3f,%.3f,%.3f clues=%u lenses=%u,%u,%u claimed=%u\n",d.stage,g.player.position.x,g.player.position.y,g.player.position.z,g.celestial.clues,g.celestial.lens[0],g.celestial.lens[1],g.celestial.lens[2],g.celestial.claimed);save_roundtrip(&g);seen++;}
   assert(g.celestial.claimed>=prior);prior=g.celestial.claimed;
 }
 assert(!d.active&&!d.failed&&g.celestial.claimed&&seen==16);save_roundtrip(&g);
 L3Game completed=g;
 assert(l3_celestial_interact(&g,7));assert(!memcmp(&completed,&g,sizeof g));
 /* A separate optional perimeter circuit is physically navigable in BOTH
  * directions. It never relies on the demo route or its puzzle completion. */
 L3Game roaming=g;L3CelestialDemo fresh;
 assert(l3_celestial_demo_begin(&roaming,&fresh));
 static const float loop[][2]={{263,26},{269,26},{270,23},{270,16},{268,8},{264,5},{259,6},{255,10},{255,15},{258,17},{263,20},{265,22},{265,25},{263,26}};
 for(unsigned i=0;i<sizeof loop/sizeof*loop;i++)walk_to(&roaming,loop[i][0],loop[i][1]);
 for(unsigned i=sizeof loop/sizeof*loop;i>0;i--)walk_to(&roaming,loop[i-1][0],loop[i-1][1]);
 assert(!roaming.celestial.invited&&!roaming.celestial.claimed);
 /* Physically leave the district, save there, then revisit without clearing
  * progress. No checkpoint restore or teleport substitutes for these walks. */
 walk_to(&g,265,20);walk_to(&g,265,25);walk_to(&g,265,31);
 assert(!l3_celestial_in_zone(&g));save_roundtrip(&g);
 walk_to(&g,265,25);walk_to(&g,263,26);
 assert(l3_celestial_in_zone(&g)&&g.celestial.claimed);save_roundtrip(&g);
 /* A stalled controller must report failure without inventing progress. */
 L3Game stalled=roaming;L3CelestialDemo blocked;
 assert(l3_celestial_demo_begin(&stalled,&blocked));
 for(unsigned tick=0;tick<11000&&!blocked.failed;tick++) {
   L3Input ignored={0};l3_celestial_demo_input(&stalled,&blocked,&ignored,1.f/60);
 }
 assert(blocked.failed&&!stalled.celestial.invited&&!stalled.celestial.claimed);
 L3Game before=g;assert(!l3_celestial_interact(&g,99));assert(!memcmp(&before,&g,sizeof g));
 g.story.region=0;assert(l3_celestial_nearest(&g,NULL)<0);assert(!l3_celestial_interact(&g,7));
 printf("CELESTIAL WORLD PASS frames=%u simulated_seconds=%.3f stages=%u presses=%u saved_at_every_stage=1\n",frames,frames/60.f,seen,d.presses);return 0;
}
