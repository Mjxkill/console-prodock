/* Damage-module oracle: geometry and decisions checked against
 * independently recomputed reference formulas. Command-level behavior is
 * covered by test_damage_gpu.c; no GPU context is used here. */
#include "l3_puzzle_damage.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>

static unsigned checks;
#define CHECK(x) do{checks++;assert(x);}while(0)

static void build_layout(L3PuzzleLayout *l,unsigned wide,unsigned blocks)
{
    CHECK(l3_puzzle_gpu_layout(wide?1280u:800u,wide?720u:480u,
          blocks?L3_MINI_BLOCKS:L3_MINI_MERGE1024,l));
}
/* Reference formulas, recomputed here independently of the module. */
static void oracle_rect(const L3PuzzleLayout *l,const L3MotionPose *p,
                        int *bx,int *by,int *sz,int *sx,int *sy)
{
    unsigned cell=l->cell;
    int size=(int)(cell*p->scale_q8+128)/256;
    *sz=size;
    *bx=(int)(l->board_x-l->window_x)+(int)(((int64_t)p->x_q16*cell+32768)/65536)+((int)cell-size)/2;
    *by=(int)(l->board_y-l->window_y)+(int)(((int64_t)p->y_q16*cell+32768)/65536)+((int)cell-size)/2;
    *sx=*bx-3;*sy=*by+1;
}
/* Reference single-pose footprint, clamped to the window. */
static void oracle_union(const L3PuzzleLayout *l,const L3MotionPose *p,
                         int ghost,L3PuzzleRect *out)
{
    int bx,by,sz,sx,sy;oracle_rect(l,p,&bx,&by,&sz,&sx,&sy);
    long long x0=bx,y0=by,x1=(long long)bx+sz,y1=(long long)by+sz;
    if(!ghost){ /* the shadow pass paints a ghost's body only, never its shadow */
        if(sx<x0)x0=sx;
        if(sy<y0)y0=sy;
        if((long long)sx+sz+6>x1)x1=(long long)sx+sz+6;
        if((long long)sy+sz+6>y1)y1=(long long)sy+sz+6;
    }
    x0=x0<0?0:x0;y0=y0<0?0:y0;
    if(x1>(long long)l->window_width)x1=l->window_width;
    if(y1>(long long)l->window_height)y1=l->window_height;
    if(x0>=x1 || y0>=y1){*out=(L3PuzzleRect){0,0,0,0};return;}
    *out=(L3PuzzleRect){(int)x0,(int)y0,(unsigned)(x1-x0),(unsigned)(y1-y0)};
}
/* Union of two clamped footprints (intersection distributes over union). */
static L3PuzzleRect oracle_two(const L3PuzzleRect *r,const L3PuzzleRect *s)
{
    if(!r->w || !r->h)return *s;
    if(!s->w || !s->h)return *r;
    int x=r->x<s->x?r->x:s->x,y=r->y<s->y?r->y:s->y;
    long long e1=(long long)r->x+r->w,e2=(long long)s->x+s->w,east=e1>e2?e1:e2;
    long long s1=(long long)r->y+r->h,s2=(long long)s->y+s->h,south=s1>s2?s1:s2;
    return (L3PuzzleRect){x,y,(unsigned)(east-(long long)x),(unsigned)(south-(long long)y)};
}
static void rect_make(L3MotionPose *p,uint8_t kind,int cell_x,int cell_y,
                      uint16_t value,uint8_t color,uint8_t active,
                      uint16_t alpha,uint16_t scale,int32_t dx,int32_t dy)
{
    memset(p,0,sizeof(*p));
    p->x_q16=(int32_t)cell_x*65536+dx;p->y_q16=(int32_t)cell_y*65536+dy;
    p->value=value;p->color=color;p->kind=kind;p->active=active;
    p->alpha_q8=alpha;p->scale_q8=scale;
}
static int rect_eq(const L3PuzzleRect *a,const L3PuzzleRect *b)
{return a->x==b->x && a->y==b->y && a->w==b->w && a->h==b->h;}
static unsigned area(const L3PuzzleRect *r){return r->w*r->h;}

int main(void)
{
    L3PuzzleLayout l;
    /* Atlas selection table, legacy semantics. */
    build_layout(&l,0,0);
    L3MiniView merge_view={.kind=L3_MINI_MERGE1024},blocks_view={.kind=L3_MINI_BLOCKS};
    L3MotionPose p0;rect_make(&p0,L3_MOTION_KEEP,0,0,1024,0,0,256,256,0,0);
    CHECK(l3_puzzle_damage_body_index(&merge_view,&p0)==9);
    static const unsigned atlas_index[]={0,0,1,2,3,4,5,6,7,8};
    for(unsigned value=1,slot=0;value<=512;value*=2,slot++){
        L3MotionPose p;rect_make(&p,L3_MOTION_KEEP,0,0,(uint16_t)value,0,0,256,256,0,0);
        CHECK(l3_puzzle_damage_body_index(&merge_view,&p)==atlas_index[slot]);
    }
    L3MotionPose pb;rect_make(&pb,L3_MOTION_KEEP,0,0,2,12,0,256,256,0,0);
    CHECK(l3_puzzle_damage_body_index(&blocks_view,&pb)==4);
    pb.active=1;CHECK(l3_puzzle_damage_body_index(&blocks_view,&pb)==12);
    pb.color=3;CHECK(l3_puzzle_damage_body_index(&blocks_view,&pb)==11);

    /* Pose rectangles match the reference rounding in all four layouts. */
    for(unsigned wide=0;wide<2;wide++)for(unsigned blocks=0;blocks<2;blocks++){
        L3PuzzleLayout lay;build_layout(&lay,wide,blocks);
        for(unsigned s=0;s<3;s++){
            uint16_t scale=s==0?1:s==1?256:288;
            L3MotionPose p;rect_make(&p,L3_MOTION_KEEP,2,3,64,1,0,256,scale,98304,-49152);
            L3PuzzleRect body,shadow;
            l3_puzzle_damage_pose_rect(&lay,&p,&body,&shadow);
            int bx,by,sz,sx,sy;oracle_rect(&lay,&p,&bx,&by,&sz,&sx,&sy);
            CHECK(body.x==bx && body.y==by && body.w==(unsigned)sz && body.h==(unsigned)sz);
            CHECK(shadow.x==sx && shadow.y==sy && shadow.w==(unsigned)sz+6 && shadow.h==(unsigned)sz+6);
        }
        /* Overlap primitive. */
        L3PuzzleRect r1={3,4,10,10},r2={13,4,3,3},r3={12,5,1,1},r4={0,0,0,5};
        CHECK(l3_puzzle_damage_overlaps(&r1,&r2)==0 && l3_puzzle_damage_overlaps(&r1,&r3)==1 &&
              l3_puzzle_damage_overlaps(&r1,&r4)==0 && l3_puzzle_damage_overlaps(&r4,&r1)==0);
    }

    /* Decisions: full, none and single-rect cases. */
    build_layout(&l,0,0);
    CHECK(l3_puzzle_damage_plan(&l,0,0).kind==L3_PUZZLE_DAMAGE_FULL);
    L3MotionFrame a,b;memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));
    a.logical.kind=L3_MINI_MERGE1024;a.logical.width=4;a.logical.height=4;a.settled=b.settled=0;
    b.logical=a.logical;
    L3PuzzleDamage d;
    /* Identical frames are NONE, even when only non-render fields change. */
    a.count=b.count=2;
    rect_make(&a.poses[0],L3_MOTION_KEEP,0,0,64,1,0,256,256,0,0);
    rect_make(&a.poses[1],L3_MOTION_KEEP,3,2,8,2,0,128,250,0,0);
    b=a;b.poses[1].reserved=7;b.progress_q16=1234;b.event_kind=5;
    d=l3_puzzle_damage_plan(&l,&b,&a);
    CHECK(d.kind==L3_PUZZLE_DAMAGE_NONE);
    /* Kind or logical dimension change falls back to full. */
    b=a;b.logical.width=3;
    d=l3_puzzle_damage_plan(&l,&b,&a);CHECK(d.kind==L3_PUZZLE_DAMAGE_FULL);
    b=a;b.logical.kind=L3_MINI_BLOCKS;
    d=l3_puzzle_damage_plan(&l,&b,&a);CHECK(d.kind==L3_PUZZLE_DAMAGE_FULL);
    /* Empty frames are NONE. */
    a.count=0;b=a;
    d=l3_puzzle_damage_plan(&l,&b,&a);CHECK(d.kind==L3_PUZZLE_DAMAGE_NONE);
    /* A removed pose damages only its old footprint. */
    a.count=3;b=a;b.count=2;
    rect_make(&a.poses[2],L3_MOTION_KEEP,2,1,4,3,0,256,256,0,0);
    d=l3_puzzle_damage_plan(&l,&b,&a);
    L3PuzzleRect oracle;oracle_union(&l,&a.poses[2],0,&oracle);
    CHECK(d.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&d.rect,&oracle));

    /* Per-layout union cases, both window sizes and both minigames. */
    for(unsigned wide=0;wide<2;wide++)for(unsigned blocks=0;blocks<2;blocks++){
        L3PuzzleLayout lay;build_layout(&lay,wide,blocks);
        L3MotionFrame f,g;memset(&f,0,sizeof(f));memset(&g,0,sizeof(g));
        f.logical.kind=g.logical.kind=blocks?L3_MINI_BLOCKS:L3_MINI_MERGE1024;
        f.logical.width=g.logical.width=blocks?8u:4u;
        f.logical.height=g.logical.height=blocks?14u:4u;
        f.count=g.count=1;
        rect_make(&f.poses[0],L3_MOTION_KEEP,0,0,64,1,0,256,256,0,0);
        g=f;
        /* Subcell motion damages the union of old and new footprints. */
        g.poses[0].x_q16+=512;g.poses[0].y_q16+=256;
        L3PuzzleRect ro,ri;oracle_union(&lay,&f.poses[0],0,&ri);oracle_union(&lay,&g.poses[0],0,&ro);
        L3PuzzleRect want=oracle_two(&ri,&ro),rwant;
        L3PuzzleDamage dd=l3_puzzle_damage_plan(&lay,&g,&f);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&dd.rect,&want));
        CHECK(area(&dd.rect)<(unsigned)lay.window_width*(unsigned)lay.window_height);

        /* Alpha-only change damages the identical footprint. */
        f.count=1;g=f;g.poses[0].alpha_q8=200;
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        oracle_union(&lay,&f.poses[0],0,&oracle);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&dd.rect,&oracle));

        /* Scale change spans both old and new footprints. */
        g=f;g.poses[0].scale_q8=288;
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        oracle_union(&lay,&f.poses[0],0,&ri);oracle_union(&lay,&g.poses[0],0,&ro);
        rwant=oracle_two(&ri,&ro);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&dd.rect,&rwant));

        /* Moved ghost: body pass only, no shadow band on either side. */
        f.count=1;rect_make(&f.poses[0],L3_MOTION_GHOST,0,3,64,3,0,80,256,0,0);
        g=f;rect_make(&g.poses[0],L3_MOTION_GHOST,2,2,64,3,0,80,256,0,0);
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        oracle_union(&lay,&f.poses[0],1,&ri);oracle_union(&lay,&g.poses[0],1,&ro);
        rwant=oracle_two(&ri,&ro);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&dd.rect,&rwant));

        /* A ghost appearing where a solid tile stood adds only both sides. */
        f.count=1;rect_make(&f.poses[0],L3_MOTION_KEEP,1,1,64,3,0,80,256,0,0);
        g=f;rect_make(&g.poses[0],L3_MOTION_GHOST,1,1,64,3,0,80,256,0,0);
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        oracle_union(&lay,&f.poses[0],0,&ri);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&dd.rect,&ri));

        /* Reorder damages every displaced footprint, exactly. */
        L3MotionPose t,u;
        rect_make(&t,L3_MOTION_KEEP,0,0,64,1,0,256,256,0,0);
        rect_make(&u,L3_MOTION_KEEP,1,0,64,2,0,256,256,0,0);
        f.count=2;f.poses[0]=t;f.poses[1]=u;g=f;
        g.poses[0]=u;g.poses[1]=t;
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        oracle_union(&lay,&u,0,&ri);oracle_union(&lay,&t,0,&ro);
        rwant=oracle_two(&ri,&ro);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_RECT && rect_eq(&dd.rect,&rwant));

        /* A pose wholly outside the window contributes no damage. */
        f.count=2;g=f;
        g.poses[0].x_q16=19*65536;f.poses[0].x_q16=10*65536;
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_NONE);

        /* The rect always stays inside the window bounds. */
        f.count=1;g=f;
        g.poses[0].scale_q8=288;g.poses[0].x_q16+=(int32_t)(lay.cell-1)*65536;
        dd=l3_puzzle_damage_plan(&lay,&g,&f);
        CHECK(dd.kind==L3_PUZZLE_DAMAGE_NONE || dd.kind==L3_PUZZLE_DAMAGE_RECT);
        if(dd.kind==L3_PUZZLE_DAMAGE_RECT)
            CHECK(dd.rect.x>=0 && dd.rect.y>=0 &&
                  (long long)dd.rect.x+dd.rect.w<=lay.window_width &&
                  (long long)dd.rect.y+dd.rect.h<=lay.window_height);
    }

    /* Validation gate: accept the legacy-renderable set, reject the rest. */
    build_layout(&l,0,0);
    L3PuzzleGpuAssets ast;memset(&ast,0,sizeof(ast));
    unsigned stride=(l.window_width*2+31)&~31u;
    ast.background=(gpu_target){0x1600000u,0,l.window_width,l.window_height,stride,stride};
    unsigned slot=l.cell>64?128:64,aw=slot*4,ah=slot*(l.cell>64?3:4);
    unsigned off=0x1600000u+stride*l.window_height;
    ast.bodies=(gpu_texture_level){off,aw,ah,aw*2,GPU_RGB565,0,0,0};
    ast.shadow=(gpu_texture_level){off+aw*ah*2,128,128,256,GPU_ARGB4444,0,0,0};
    ast.body_width=ast.body_height=l.cell;
    for(unsigned i=0;i<16;i++){ast.uv_x[i]=i%4*slot;ast.uv_y[i]=i/4*slot;}
    L3MotionFrame v;memset(&v,0,sizeof(v));
    v.logical.kind=L3_MINI_MERGE1024;v.logical.width=4;v.logical.height=4;
    v.count=2;
    rect_make(&v.poses[0],L3_MOTION_KEEP,1,1,64,0,0,256,256,0,0);
    rect_make(&v.poses[1],L3_MOTION_KEEP,2,2,16,1,0,80,100,0,0);
    CHECK(l3_puzzle_damage_frame_ok(&l,&ast,&v));
    L3MotionFrame bad;
    bad=v;bad.count=L3_MOTION_POSES+1;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;bad.poses[0].alpha_q8=257;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;bad.poses[0].scale_q8=0;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;bad.poses[0].scale_q8=289;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;bad.poses[0].x_q16=-1;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;bad.poses[0].y_q16=20*65536+1;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;ast.uv_x[5]=UINT_MAX;CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;ast.uv_x[5]=slot;bad.poses[0].y_q16=20*65536+1;
    ast.uv_y[15]=ast.uv_y[0];
    CHECK(!l3_puzzle_damage_frame_ok(&l,&ast,&bad));
    bad=v;
    CHECK(!l3_puzzle_damage_frame_ok(&l,0,&v) && !l3_puzzle_damage_frame_ok(0,&ast,&v) &&
          !l3_puzzle_damage_frame_ok(&l,&ast,0));
    printf("PASS DAMAGE_DECISION checks=%u\n",checks);return 0;
}
