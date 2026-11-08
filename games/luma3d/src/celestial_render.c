#include "l3_celestial_render.h"
#include "luma3d_celestial.h"
#include "l3_celestial_art.h"
#include "l3_celestial_living.h"
#include "generated.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* These meshes use native G3D1 transformations, lighting, perspective texture
 * sampling and depth. Nothing here projects vertices on the CPU. */
enum { M_PATHS, M_DAIS, M_POST, M_WHEEL, M_CLUE, M_FERNS, M_HALO, M_COMPASS, M_COUNT };
struct L3CelestialRender {
    gpu_geom_mesh mesh[M_COUNT];
    uint32_t texture[4];
    float angle[3], last_time;
};
typedef struct {
    gpu_geom_vertex vertex[256];gpu_geom_face face[256];
    unsigned nv,nf;int failed;
} Mesh;
static L3Vec3 minus(L3Vec3 a,L3Vec3 b){return (L3Vec3){a.x-b.x,a.y-b.y,a.z-b.z};}
static float dot(L3Vec3 a,L3Vec3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
static unsigned color(unsigned r,unsigned g,unsigned b){return r|(g<<9)|(b<<18);}
static int vertex(Mesh *m,L3Vec3 p) {
    if(m->nv==256){m->failed=1;return 0;}
    gpu_geom_vertex *v=&m->vertex[m->nv++];
    if(!gpu_geom_fixed(p.x,&v->x)||!gpu_geom_fixed(p.y,&v->y)||!gpu_geom_fixed(p.z,&v->z)){m->failed=1;return 0;}
    return 1;
}
static void face(Mesh *m,unsigned a,unsigned b,unsigned c,unsigned tint) {
    if(m->nf==256){m->failed=1;return;}
    gpu_geom_face *f=&m->face[m->nf++];
    /* Two-sided small architectural sheets: flags3 retain both windings. */
    f->words[0]=2u<<24|a|b<<8|c<<16;
    f->words[1]=0;f->words[2]=127u<<16;f->words[3]=127u<<16|127u;
    L3Vec3 p={m->vertex[a].x/65536.f,m->vertex[a].y/65536.f,m->vertex[a].z/65536.f};
    L3Vec3 q={m->vertex[b].x/65536.f,m->vertex[b].y/65536.f,m->vertex[b].z/65536.f};
    L3Vec3 r={m->vertex[c].x/65536.f,m->vertex[c].y/65536.f,m->vertex[c].z/65536.f};
    L3Vec3 u=minus(q,p),v=minus(r,p),n={u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
    float length=sqrtf(dot(n,n));if(length<1e-6f){m->failed=1;return;}
    int16_t nx=(int16_t)(n.x*32767/length),ny=(int16_t)(n.y*32767/length),nz=(int16_t)(n.z*32767/length);
    f->words[4]=(uint32_t)(uint16_t)nx<<16|(uint16_t)ny;f->words[5]=(uint16_t)nz;f->words[6]=tint;
}
static void quad(Mesh *m,L3Vec3 a,L3Vec3 b,L3Vec3 c,L3Vec3 d,unsigned tint) {
    unsigned n=m->nv;if(m->nv>252||m->nf>254){m->failed=1;return;}
    if(!vertex(m,a)||!vertex(m,b)||!vertex(m,c)||!vertex(m,d))return;
    face(m,n,n+1,n+2,tint);face(m,n,n+2,n+3,tint);
    m->face[m->nf-1].words[2]=127u<<16|127u;m->face[m->nf-1].words[3]=127;
}
static void cylinder(Mesh *m,float radius,float low,float high,unsigned tint) {
    for(unsigned i=0;i<12;i++) {
        float a=i*6.2831853f/12,b=(i+1)*6.2831853f/12;
        quad(m,(L3Vec3){radius*cosf(a),low,radius*sinf(a)},
            (L3Vec3){radius*cosf(b),low,radius*sinf(b)},
            (L3Vec3){radius*cosf(b),high,radius*sinf(b)},
            (L3Vec3){radius*cosf(a),high,radius*sinf(a)},tint);
    }
}
static void annulus(Mesh *m,float inner,float outer,float y,unsigned tint) {
    for(unsigned i=0;i<16;i++) {
        float a=i*6.2831853f/16,b=(i+1)*6.2831853f/16;
        quad(m,(L3Vec3){inner*cosf(a),y,inner*sinf(a)},
            (L3Vec3){inner*cosf(b),y,inner*sinf(b)},
            (L3Vec3){outer*cosf(b),y,outer*sinf(b)},
            (L3Vec3){outer*cosf(a),y,outer*sinf(a)},tint);
        if(m->failed)return;
        /* A dial spans the whole horizontal ring; mapping a complete dial
         * onto every small segment would duplicate and shear the artwork. */
        for(unsigned f=m->nf-2;f<m->nf;f++)for(unsigned k=0;k<3;k++) {
            unsigned index=(m->face[f].words[0]>>(k*8))&255u;
            gpu_geom_vertex *v=&m->vertex[index];
            unsigned u=(unsigned)fminf(127,fmaxf(0,(v->x/65536.f/outer+1)*63.5f));
            unsigned w=(unsigned)fminf(127,fmaxf(0,(v->z/65536.f/outer+1)*63.5f));
            m->face[f].words[k+1]=(u<<16)|w;
        }
    }
}
static int upload_mesh(L3Render *r,struct L3CelestialRender *c,unsigned slot,const Mesh *m) {
    if(m->failed||!m->nv||!m->nf)return 0;
    c->mesh[slot]=(gpu_geom_mesh){l3_render_upload(r,m->vertex,m->nv*sizeof *m->vertex),
        l3_render_upload(r,m->face,m->nf*sizeof *m->face),m->nv,m->nf};
    return !r->failed;
}
static int resources(L3Render *r,const L3Game *g) {
    if(r->celestial)return 1;
    if(!l3_celestial_terrain_prepare(r))return 0;
    struct L3CelestialRender *c=calloc(1,sizeof *c);if(!c)return 0;
    r->celestial=c;c->last_time=g->time;
    for(unsigned i=0;i<3;i++)c->angle[i]=g->celestial.lens[i]*1.5707963f;
    const unsigned short *art[]={l3_celestial_stone,l3_celestial_moss,l3_celestial_dial};
    for(unsigned i=0;i<3;i++)c->texture[i]=l3_render_upload(r,art[i],128*128*2);
    uint16_t halo[32*32];
    for(unsigned y=0;y<32;y++)for(unsigned x=0;x<32;x++){
        float dx=(x-15.5f)/15.5f,dz=(y-15.5f)/15.5f,a=fmaxf(0,1-dx*dx-dz*dz);
        halo[y*32+x]=(uint16_t)((unsigned)(15*a*a)<<12)|0xaff;
    }
    c->texture[3]=l3_render_upload(r,halo,sizeof halo);
    Mesh m={0};
    /* Three connected branches are visible on the original terrain. Each
     * small segment samples that physical surface at all four corners. */
    static const float paths[][4]={{263,25,263,17},{263,17,257,14},{257,14,257,10},
        {257,10,262,6},{262,6,264,10},{264,10,268,14},{268,14,268,20},{268,20,263,23}};
    for(unsigned i=0;i<sizeof paths/sizeof*paths;i++)for(unsigned j=0;j<6;j++) {
        float a=(j+.1f)/6,b=(j+.9f)/6,dx=paths[i][2]-paths[i][0],dz=paths[i][3]-paths[i][1];
        float n=hypotf(dx,dz),px=-dz/n*.34f,pz=dx/n*.34f;
        L3Vec3 v[4]={{paths[i][0]+dx*a+px,0,paths[i][1]+dz*a+pz},
            {paths[i][0]+dx*b+px,0,paths[i][1]+dz*b+pz},
            {paths[i][0]+dx*b-px,0,paths[i][1]+dz*b-pz},
            {paths[i][0]+dx*a-px,0,paths[i][1]+dz*a-pz}};
        for(unsigned k=0;k<4;k++)v[k].y=g->world.height(g->world.context,v[k].x,v[k].z)+.045f;
        quad(&m,v[3],v[2],v[1],v[0],color(220,235,246));
    }
    if(!upload_mesh(r,c,M_PATHS,&m))return 0;
    m=(Mesh){0};annulus(&m,1.05f,1.4f,.06f,color(230,220,170));
    annulus(&m,.15f,.92f,.075f,color(160,205,245));
    if(!upload_mesh(r,c,M_DAIS,&m))return 0;
    m=(Mesh){0};cylinder(&m,.46f,0,.15f,color(140,155,190));
    cylinder(&m,.22f,.15f,1.05f,color(200,225,245));
    annulus(&m,.04f,.38f,1.05f,color(230,200,120));
    if(!upload_mesh(r,c,M_POST,&m))return 0;
    m=(Mesh){0};annulus(&m,.42f,.62f,1.12f,color(220,245,256));
    quad(&m,(L3Vec3){-.11f,1.13f,-.18f},(L3Vec3){-.11f,1.13f,.66f},
        (L3Vec3){.11f,1.13f,.66f},(L3Vec3){.11f,1.13f,-.18f},color(256,220,150));
    if(!upload_mesh(r,c,M_WHEEL,&m))return 0;
    m=(Mesh){0};cylinder(&m,.18f,0,.9f,color(210,220,240));
    quad(&m,(L3Vec3){-.36f,1.2f,-.18f},(L3Vec3){-.36f,.9f,.32f},
        (L3Vec3){.36f,.9f,.32f},(L3Vec3){.36f,1.2f,-.18f},color(256,245,200));
    if(!upload_mesh(r,c,M_CLUE,&m))return 0;
    m=(Mesh){0};
    /* Wind changes only the GPU transform. Translation compensates the shear
     * at the authored root, local y=.05, while leaf tips bend. No vertex is
     * re-uploaded. */
    for(unsigned leaf=0;leaf<8;leaf++) {
        float a=leaf*.78539816f,x=cosf(a),z=sinf(a);
        quad(&m,(L3Vec3){0,.05f,0},(L3Vec3){x*.24f-z*.18f,.72f,z*.24f+x*.18f},
            (L3Vec3){x*.82f,.46f,z*.82f},(L3Vec3){x*.24f+z*.18f,.72f,z*.24f-x*.18f},
            color(130+leaf*9,200+leaf*5,170+leaf*9));
    }
    if(!upload_mesh(r,c,M_FERNS,&m))return 0;
    m=(Mesh){0};quad(&m,(L3Vec3){-1,.09f,-1},(L3Vec3){-1,.09f,1},
        (L3Vec3){1,.09f,1},(L3Vec3){1,.09f,-1},color(256,256,256));
    for(unsigned i=0;i<m.nf;i++)for(unsigned k=1;k<4;k++) {
        unsigned uv=m.face[i].words[k];m.face[i].words[k]=(uv>>16?31u<<16:0)|(uv&65535?31:0);
    }
    for(unsigned i=0;i<m.nf;i++)m.face[i].words[0]|=GPU_GEOM_EMISSIVE<<24;
    if(!upload_mesh(r,c,M_HALO,&m))return 0;
    m=(Mesh){0};
    /* Floating octahedral compass reward, instead of an opaque square icon. */
    const L3Vec3 v[]={{0,.5f,0},{.28f,0,0},{0,0,.28f},{-.28f,0,0},{0,0,-.28f},{0,-.5f,0}};
    for(unsigned i=0;i<6;i++)vertex(&m,v[i]);
    for(unsigned i=1;i<5;i++){unsigned next=i==4?1:i+1;face(&m,0,i,next,color(230,256,256));face(&m,5,next,i,color(150,200,256));}
    return upload_mesh(r,c,M_COMPASS,&m);
}
/* One state-cached submission path for every celestial draw.  Transform,
 * light, material, texture and geometry are the standard G3D1 sequence; the
 * renderer's existing cache removes unchanged commands. */
static int submit(L3Render *r,unsigned mesh,const gpu_geom_transform *t,
                  unsigned texture,unsigned alpha,int additive,float yaw) {
    struct L3CelestialRender *c=r->celestial;float co=cosf(yaw),si=sinf(yaw);
    gpu_geom_light light={(int16_t)(-15728*co-13107*si),25558,(int16_t)(-15728*si+13107*co),additive?256:170,additive?0:86};
    gpu_material mat={.flags=1|2|16|(additive?32:4),.alpha=alpha,.r=256,.g=256,.b=256};
    gpu_texture_level tex={c->texture[texture],texture==3?32:128,texture==3?32:128,
        texture==3?64:256,texture==3?GPU_ARGB4444:GPU_RGB565,1,1,0};
    if(!gpu_geom_set_transform(&r->gpu,t)||!gpu_geom_set_light(&r->gpu,&light)||
       !gpu_v1_material(&r->gpu,&mat)||!gpu_v1_texture(&r->gpu,&tex)||
       !gpu_geom_draw(&r->gpu,&c->mesh[mesh],0))return 0;
    r->draws++;r->triangles+=c->mesh[mesh].face_count;return !r->failed;
}
/* Build local->camera rows for an authored mesh.  The local shear
 * (x += bend_x*y, z += bend_z*y) is applied before the released yaw rotation.
 * Thus only the existing matrix changes: no vertex upload, no extra draw, and
 * the authored fern root at local y=.05 stays fixed. Non-fern callers pass bend 0, which reduces exactly
 * to the released transform. */
static int draw_ex(L3Render *r,const L3Game *g,unsigned mesh,L3Vec3 pos,float scale,
                   float yaw,unsigned texture,unsigned alpha,int additive,
                   float bend_x,float bend_z) {
    gpu_geom_transform t;
    L3Vec3 rows[]={r->right,r->down,r->forward};float co=cosf(yaw),si=sinf(yaw);
    for(unsigned a=0;a<3;a++) {
        L3Vec3 v=rows[a];
        float bend=v.x*(bend_x*co+bend_z*si)+v.z*(bend_z*co-bend_x*si);
        float height_coefficient=v.y+bend;
        if(!gpu_geom_fixed((v.x*co-v.z*si)*scale,&t.values[a*4])||
           !gpu_geom_fixed(height_coefficient*scale,&t.values[a*4+1])||
           !gpu_geom_fixed((v.x*si+v.z*co)*scale,&t.values[a*4+2])||
           !gpu_geom_fixed(dot(v,minus(pos,g->camera.eye))-.05f*scale*bend,
                           &t.values[a*4+3]))return 0;
    }
    return submit(r,mesh,&t,texture,alpha,additive,yaw);
}
static int draw(L3Render *r,const L3Game *g,unsigned mesh,L3Vec3 pos,float scale,
                float yaw,unsigned texture,unsigned alpha,int additive) {
    return draw_ex(r,g,mesh,pos,scale,yaw,texture,alpha,additive,0,0);
}
/* M_HALO stores its quad in local X/Z (local Y is the constant .09 sheet
 * offset).  For a camera-facing firefly, map local X to camera right and
 * local Z to camera down, ignore local Y, and use the transformed world
 * centre for translation.  The quad is flat at centre depth, so its additive
 * material can depth-test without writing depth, exactly like the released
 * halos.  Reusing M_HALO and texture[3] adds zero GPU resource bytes. */
static int draw_billboard(L3Render *r,const L3Game *g,unsigned mesh,L3Vec3 centre,
                          float radius,unsigned texture,unsigned alpha) {
    gpu_geom_transform t;L3Vec3 rows[]={r->right,r->down,r->forward};
    L3Vec3 rel=minus(centre,g->camera.eye);int32_t half;
    if(!gpu_geom_fixed(radius,&half))return 0;
    for(unsigned a=0;a<3;a++) {
        t.values[a*4+0]=a==0?half:0;
        t.values[a*4+1]=0;
        t.values[a*4+2]=a==1?half:0;
        if(!gpu_geom_fixed(dot(rows[a],rel),&t.values[a*4+3]))return 0;
    }
    return submit(r,mesh,&t,texture,alpha,1,0);
}
int l3_celestial_prepare(L3Render *r,const L3Game *g) {
    if(g->story.region!=1||hypotf(g->camera.eye.x-263,g->camera.eye.z-15)>38)return 1;
    return resources(r,g);
}
int l3_celestial_render(L3Render *r,const L3Game *g,int transparent) {
    if(g->story.region!=1||hypotf(g->camera.eye.x-263,g->camera.eye.z-15)>38)return 1;
    if(!resources(r,g))return 0;
    struct L3CelestialRender *c=r->celestial;
    L3Vec3 dais=l3_celestial_site(g,7);
    if(transparent) {
        if(!draw(r,g,M_HALO,dais,l3_astrolabe_aligned(&g->celestial)?2.6f:1.5f,0,3,95,1))return 0;
        for(unsigned i=0;i<3;i++) {
            L3Vec3 p=l3_celestial_site(g,i+4);
            unsigned lit=g->celestial.lens[i]==i+1?170:55;
            if(!draw(r,g,M_HALO,p,1.15f,0,3,lit+(unsigned)(15*sinf(g->time*1.5f+i)+15),1))return 0;
        }
        /* Eight additive fireflies, each one existing M_HALO quad (2
         * triangles).  Their alpha and radius come from the pure motion
         * functions; no bitmap, mesh or allocation is made per frame. */
        for(unsigned i=0;i<L3_CELESTIAL_FIREFLIES;i++) {
            L3CelestialFirefly f=l3_celestial_firefly(g->time,i);
            L3Vec3 p={f.x,0,f.z};
            p.y=g->world.height(g->world.context,p.x,p.z)+f.y;
            if(!draw_billboard(r,g,M_HALO,p,f.radius,3,f.alpha))return 0;
        }
        return 1;
    }
    float dt=fminf(.1f,fmaxf(0,g->time-c->last_time));c->last_time=g->time;
    if(!draw(r,g,M_PATHS,(L3Vec3){0,0,0},1,0,0,256,0)||
       !draw(r,g,M_DAIS,dais,1,0,2,256,0))return 0;
    for(unsigned i=0;i<3;i++) {
        L3Vec3 p=l3_celestial_site(g,i+4);
        float target=g->celestial.lens[i]*1.5707963f;
        float delta=remainderf(target-c->angle[i],6.2831853f);
        c->angle[i]+=delta*fminf(1,dt*5);
        if(!draw(r,g,M_POST,p,1,0,0,256,0)||!draw(r,g,M_WHEEL,p,1,c->angle[i],2,256,0)||
           !draw(r,g,M_CLUE,l3_celestial_site(g,i+1),1,0,2,256,0))return 0;
    }
    static const float plants[][3]={{255,8,1},{259,5,.8f},{265,5,1.15f},{270,10,.8f},
        {270,18,1.1f},{266,22,.8f},{260,20,.8f},{255,14,.9f},{260,12,.8f}};
    for(unsigned i=0;i<sizeof plants/sizeof*plants;i++) {
        L3Vec3 p={plants[i][0],0,plants[i][1]};p.y=g->world.height(g->world.context,p.x,p.z);
        L3CelestialWind bend=l3_celestial_wind(g->time,i);
        if(!draw_ex(r,g,M_FERNS,p,plants[i][2],i+.04f*sinf(g->time*.8f+i),
                    1,256,0,bend.x,bend.z))return 0;
    }
    unsigned blossom=~0u;
    for(unsigned i=0;i<l3_asset_mesh_count;i++)if(!strcmp(l3_asset_meshes[i].name,"blossom_low_budget")){blossom=i;break;}
    if(blossom==~0u)return 0;
    for(unsigned i=0;i<3;i++) {
        L3Vec3 p={l3_celestial_trees[i][0],0,l3_celestial_trees[i][1]};p.y=g->world.height(g->world.context,p.x,p.z);
        float size=l3_celestial_trees[i][2];
        if(!l3_render_world_mesh(r,g,blossom,p,(L3Vec3){size,size,size},i*.8f))return 0;
    }
    if(l3_astrolabe_aligned(&g->celestial)&&!g->celestial.claimed) {
        dais.y+=1.35f+.12f*sinf(g->time*1.6f);
        if(!draw(r,g,M_COMPASS,dais,.75f,g->time*.6f,2,256,0))return 0;
    }
    if(g->celestial.claimed) {
        L3Vec3 carried=g->player.position;carried.x+=.35f;carried.y+=1.05f;
        if(!draw(r,g,M_COMPASS,carried,.20f,g->time*.6f,2,256,0))return 0;
    }
    return 1;
}
void l3_celestial_render_close(L3Render *r){if(r){free(r->celestial);r->celestial=NULL;}}
