#include "luma3d_celestial.h"
#include "luma3d_amber.h"
#include <math.h>
#include <stdio.h>

/* West, north and east branches surround the central reward dais. There is
 * no required discovery order and the player may leave/revisit at any time. */
const float l3_celestial_trees[3][3]={{254.5f,7,.75f},{269,6,.65f},{269,24,.7f}};
static const float sites[L3_CELESTIAL_SITES][2]={
    {263,23},{257,14},{262,6},{268,14},
    {257,10},{264,10},{268,20},{263,17}
};
L3Vec3 l3_celestial_site(const L3Game *g,unsigned i) {
    if(!g||i>=L3_CELESTIAL_SITES||!g->world.height)
        return (L3Vec3){NAN,NAN,NAN};
    L3Vec3 p={sites[i][0],0,sites[i][1]};
    p.y=g->world.height(g->world.context,p.x,p.z);return p;
}
int l3_celestial_in_zone(const L3Game *g) {
    return g&&g->story.region==1&&isfinite(g->player.position.x)&&
        isfinite(g->player.position.z)&&g->player.position.x>=254&&
        g->player.position.x<=271&&g->player.position.z>=3&&g->player.position.z<=28;
}
int l3_celestial_nearest(const L3Game *g,float *distance) {
    if(distance)*distance=0;
    if(!g||!g->valid||g->story.region!=1)return -1;
    L3Vec3 p=g->player.position;
    if(!isfinite(p.x)||!isfinite(p.y)||!isfinite(p.z))return -1;
    float best=2.25f;int found=-1;
    for(unsigned i=0;i<L3_CELESTIAL_SITES;i++) {
        L3Vec3 s=l3_celestial_site(g,i);float d=hypotf(p.x-s.x,p.z-s.z);
        if(isfinite(s.y)&&d<best&&fabsf(p.y-s.y)<1.9f){found=(int)i;best=d;}
    }
    if(found>=0&&distance)*distance=best;return found;
}
int l3_celestial_interact(L3Game *g,unsigned i) {
    if(!g||i>=L3_CELESTIAL_SITES||g->activities.arcade.active||
       g->story.dialogue>=0||g->story.journal||
       l3_celestial_nearest(g,NULL)!=(int)i)return 0;
    /* The pure state engine is independent of coordinates, UI and saves. */
    int events=l3_astrolabe_apply(&g->celestial,i);
    if(events<0)return 0;
    if(events&L3_ASTRO_CHANGED)g->story.revision++;
    return 1;
}
int l3_celestial_blocked(const L3Game *g,float x,float y,float z,float r,float h) {
    if(!g||g->story.region!=1)return 0;
    for(unsigned i=0;i<7;i++) {
        L3Vec3 p=l3_celestial_site(g,i);
        float radius=i==0?.34f:i<4?.18f:.46f;
        float height=i==0?1.7f:i<4?1.2f:1.3f;
        if(y+h>p.y&&y<p.y+height&&hypotf(x-p.x,z-p.z)<r+radius)return 1;
    }
    for(unsigned i=0;i<3;i++) {
        float px=l3_celestial_trees[i][0],pz=l3_celestial_trees[i][1],scale=l3_celestial_trees[i][2];
        float floor=g->world.height(g->world.context,px,pz);
        if(y+h>floor&&y<floor+3*scale&&hypotf(x-px,z-pz)<r+.15f*scale)return 1;
    }
    return 0;
}
const char *l3_celestial_objective(const L3Game *g) {
    if(!g)return "Jardin des astres";
    if(g->celestial.claimed)return "Jardin des astres · le compas céleste vous appartient";
    if(!g->celestial.invited)return "Jardin des astres · rencontrer Lyra près de l'observatoire";
    if(g->celestial.clues!=7)return "Trois chemins, trois constellations · explorer les stèles";
    if(l3_astrolabe_aligned(&g->celestial))return "Lumières alignées · recevoir le compas sur le cercle central";
    return "Orienter les lentilles · chaque roue entraîne aussi sa voisine";
}
const char *l3_celestial_prompt(const L3Game *g,unsigned i) {
    static char text[160];
    if(i==0)return g->celestial.invited?
        "Lyra · Chaque roue entraîne sa voisine. Les trois stèles donnent les directions.":
        "E · Lyra, cartographe des lunes · accepter sa quête";
    static const char *clue[]={
        "E · Stèle du croissant · sa lumière doit regarder l'EST",
        "E · Stèle du soleil · sa lumière doit regarder le NORD",
        "E · Stèle de la comète · sa lumière doit regarder l'OUEST"};
    if(i>=1&&i<=3)return clue[i-1];
    if(i>=4&&i<=6) {
        static const char *name[]={"CROISSANT","SOLEIL","COMÈTE"};
        static const char *heading[]={"SUD","EST","NORD","OUEST"};
        if(!g->celestial.invited||g->celestial.clues!=7)
            return "Les roues attendent · écouter Lyra et lire les trois stèles";
        snprintf(text,sizeof text,"E · %s : %s · tourne cette roue et la suivante",name[i-4],heading[g->celestial.lens[i-4]&3]);
        return text;
    }
    if(i==7&&g->celestial.failed_claims&&!g->celestial.claimed&&!l3_astrolabe_aligned(&g->celestial)) {
        snprintf(text,sizeof text,"E · Le cercle attend · %u essai(s) sans alignement",g->celestial.failed_claims);
        return text;
    }
    if(i==7)return g->celestial.claimed?"Le compas brille · les jardins restent ouverts":
        l3_astrolabe_aligned(&g->celestial)?"E · Recevoir le compas céleste":
        "E · Cercle du compas · les trois faisceaux doivent être alignés";
    return "Jardin des astres";
}

/* Inputs describe a visit, not a precomputed camera or a state mutation.
 * The route deliberately discovers east, west, then north and finishes by
 * changing only the two wheels required by the published clues. */
static const struct {float x,z;int site;} visit[]={
    {263,25,-1},{263,24.4f,0},{266,23,-1},{268,15.6f,3},
    {266,16,-1},{261,16,-1},{257,15.6f,1},{258.5f,12,-1},
    {260,8,-1},{262,7.6f,2},{264,11.6f,5},{264,11.6f,5},
    {266,15,-1},{268,18.4f,6},{265,20,-1},{263,18.6f,7}
};
int l3_celestial_demo_begin(L3Game *g,L3CelestialDemo *d) {
    if(!g||!g->valid||!d)return 0;
    /* Explicit fresh checkpoint for this tour; ordinary/manual games discover
     * the district from the existing Amber observatory with their own state. */
    L3Game next=*g;
    next.story.phase=4;next.story.relay_step=3;next.story.workshop_phase=4;
    next.story.workshop_mode=5;next.story.wind_a=3;next.story.wind_b=2;
    next.story.amber_phase=5;next.story.amber_intake=1;next.story.amber_sluice=2;
    next.story.amber_met_nils=1;next.story.amber_lift=1;
    next.collected_mask=next.world.collectible_count==32?~0u:(1u<<next.world.collectible_count)-1;
    next.collected_count=next.world.collectible_count;next.objective_complete=1;
    next.autopilot=0;next.story.dialogue=-1;next.story.journal=0;
    l3_amber_bind(&next,1);l3_astrolabe_reset(&next.celestial);
    next.player.yaw=next.camera.yaw=3.14159265f;
    next.camera.pitch=.34f;next.camera.distance=8;
    if(!l3_game_restore_position(&next,(L3Vec3){263,0,26}))return 0;
    next.celestial_demo_active=1;*g=next;*d=(L3CelestialDemo){.active=1};return 1;
}
int l3_celestial_demo_input(const L3Game *g,L3CelestialDemo *d,L3Input *in,float dt) {
    if(!g||!d||!in||!d->active||!isfinite(dt)||dt<=0)return 0;
    *in=(L3Input){0};d->elapsed+=dt;
    if(d->failed)return 0;
    if(d->elapsed>180){d->failed=1;return 0;}
    if(d->pause>0){d->pause=fmaxf(0,d->pause-dt);return 1;}
    if(d->stage>=sizeof visit/sizeof*visit) {
        if(!g->celestial.claimed)d->failed=1;
        d->active=0;return 0;
    }
    float dx=visit[d->stage].x-g->player.position.x;
    float dz=visit[d->stage].z-g->player.position.z;
    float dist=hypotf(dx,dz);int site=visit[d->stage].site;
    if(dist>.35f) {
        float f=fminf(1,dist)/dist,c=cosf(g->camera.yaw),s=sinf(g->camera.yaw);
        in->move_x=(-c*dx+s*dz)*f;in->move_z=(s*dx+c*dz)*f;
    } else {
        if(site>=0) {
            if(l3_celestial_nearest(g,NULL)!=site){d->failed=1;return 0;}
            in->pressed=L3_INTERACT;d->presses++;d->pause=1.8f;
        }
        d->stage++;
    }
    return 1;
}
