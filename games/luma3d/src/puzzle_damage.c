/* Puzzle damage geometry and single-rect decision module.
 * One responsibility: decide what must be repainted between two validated
 * frames of the same physical page, and expose the exact pose geometry the
 * renderer emits. It holds no GPU state and emits no commands. */
#include "l3_puzzle_damage.h"
#include <limits.h>

unsigned l3_puzzle_damage_body_index(const L3MiniView *view,const L3MotionPose *pose)
{
    /* Verbatim legacy atlas selection: blocks key on color%8 plus the
     * active row, 1024 keys on value (2..1024 -> 0..9). */
    if(view->kind==L3_MINI_BLOCKS)return pose->color%8u+(pose->active?8u:0u);
    unsigned value=pose->value,index=0;
    while(value>2){value>>=1;index++;}
    return index;
}

void l3_puzzle_damage_pose_rect(const L3PuzzleLayout *l,const L3MotionPose *p,
                               L3PuzzleRect *body,L3PuzzleRect *shadow)
{
    /* Exact legacy rounding, copied from the rendering expressions so the
     * damage footprint can never drift from the emitted quads. */
    int size=(int)(l->cell*p->scale_q8+128)/256;
    int x=(int)(l->board_x-l->window_x)+(int)(((int64_t)p->x_q16*l->cell+32768)/65536)+((int)l->cell-size)/2;
    int y=(int)(l->board_y-l->window_y)+(int)(((int64_t)p->y_q16*l->cell+32768)/65536)+((int)l->cell-size)/2;
    if(body)*body=(L3PuzzleRect){x,y,(unsigned)size,(unsigned)size};
    /* The legacy shadow quad grows three pixels left, one down, six both. */
    if(shadow)*shadow=(L3PuzzleRect){x-3,y+1,(unsigned)size+6,(unsigned)size+6};
}

int l3_puzzle_damage_overlaps(const L3PuzzleRect *a,const L3PuzzleRect *b)
{
    if(!a || !b || !a->w || !a->h || !b->w || !b->h)return 0;
    return (long long)a->x<(long long)b->x+b->w && (long long)b->x<(long long)a->x+a->w &&
           (long long)a->y<(long long)b->y+b->h && (long long)b->y<(long long)a->y+a->h;
}

int l3_puzzle_damage_frame_ok(const L3PuzzleLayout *l,const L3PuzzleGpuAssets *a,const L3MotionFrame *f)
{
    if(!l || !a || !f)return 0;
    /* Page history is caller data too. Reject corrupt metadata before any
     * command rather than interpreting an unknown kind as number tiles. */
    if(f->logical.kind!=L3_MINI_BLOCKS && f->logical.kind!=L3_MINI_MERGE1024)return 0;
    unsigned cols=f->logical.kind==L3_MINI_BLOCKS?8:4;
    unsigned rows=f->logical.kind==L3_MINI_BLOCKS?14:4;
    if(f->logical.width!=cols || f->logical.height!=rows)return 0;
    /* Same bounds as the renderer's asset check; keeps the unsigned
     * texture-bound comparisons below free of underflow for any caller. */
    if(a->body_width>a->bodies.width || a->body_height>a->bodies.height)return 0;
    if(f->count>L3_MOTION_POSES)return 0;
    /* Verbatim legacy pose loop, including atlas bounds: a rejected pose is
     * a data failure (explicit fail), not a reason to redraw everything. */
    for(unsigned i=0;i<f->count;i++){
        const L3MotionPose *p=&f->poses[i];
        unsigned idx=l3_puzzle_damage_body_index(&f->logical,p);
        if(idx>=16 || p->alpha_q8>256 || !p->scale_q8 || p->scale_q8>288 || p->x_q16<0 || p->y_q16<0 ||
           p->x_q16>20*65536 || p->y_q16>20*65536 ||
           a->uv_x[idx]>a->bodies.width-a->body_width || a->uv_y[idx]>a->bodies.height-a->body_height)return 0;
    }
    return 1;
}

/* Render-relevant pose fields only; the reserved byte renders nothing. */
static int pose_match(const L3MotionPose *a,const L3MotionPose *b)
{
    return a->x_q16==b->x_q16 && a->y_q16==b->y_q16 && a->value==b->value &&
           a->alpha_q8==b->alpha_q8 && a->scale_q8==b->scale_q8 &&
           a->color==b->color && a->kind==b->kind && a->active==b->active;
}

/* Half-open window-space union accumulator, kept in wide integers so the
 * shadow offsets can never overflow the accumulation. */
typedef struct { long long x0,y0,x1,y1; } L3PuzzleBox;
static void box_grow(L3PuzzleBox *box,const L3PuzzleRect *r)
{
    if(!r->w || !r->h)return;
    if(r->x<box->x0)box->x0=r->x;
    if((long long)r->x+r->w>box->x1)box->x1=(long long)r->x+r->w;
    if(r->y<box->y0)box->y0=r->y;
    if((long long)r->y+r->h>box->y1)box->y1=(long long)r->y+r->h;
}

/* A pose repaints its body quad in the body pass, and its grown shadow quad
 * in the shadow pass unless it is a ghost: the legacy shadow pass skips
 * ghosts, so their footprint is body-only. Zero-alpha poses paint nothing
 * but are still included conservatively; the single union stays bounded. */
static void pose_damage(const L3PuzzleLayout *l,const L3MotionPose *p,L3PuzzleBox *box)
{
    L3PuzzleRect body,shadow;
    l3_puzzle_damage_pose_rect(l,p,&body,&shadow);
    box_grow(box,&body);
    if(p->kind!=L3_MOTION_GHOST)box_grow(box,&shadow);
}

L3PuzzleDamage l3_puzzle_damage_plan(const L3PuzzleLayout *l,const L3MotionFrame *cur,
                                    const L3MotionFrame *prev)
{
    L3PuzzleDamage d={L3_PUZZLE_DAMAGE_FULL,{0,0,0,0}};
    if(!l || !cur || !prev)return d;
    /* A different kind or board layout has no per-index correspondence:
     * the caller restores the full window per the contract rule. */
    if(prev->logical.kind!=cur->logical.kind || prev->logical.width!=cur->logical.width ||
       prev->logical.height!=cur->logical.height)return d;
    unsigned n=cur->count>prev->count?cur->count:prev->count;
    if(!n){d.kind=L3_PUZZLE_DAMAGE_NONE;return d;}
    L3PuzzleBox box={LLONG_MAX,LLONG_MAX,LLONG_MIN,LLONG_MIN};
    for(unsigned i=0;i<n;i++){
        const L3MotionPose *o=i<prev->count?&prev->poses[i]:0;
        const L3MotionPose *c=i<cur->count?&cur->poses[i]:0;
        if(o && c && pose_match(o,c))continue; /* removed/reordered still differ */
        if(o)pose_damage(l,o,&box); /* old footprint clears vacated pixels */
        if(c)pose_damage(l,c,&box);
    }
    if(box.x0>box.x1 || box.y0>box.y1){d.kind=L3_PUZZLE_DAMAGE_NONE;return d;}
    /* Clamp to the window: the COPY and scissor must stay inside it. */
    long long x0=box.x0<0?0:box.x0,y0=box.y0<0?0:box.y0;
    long long x1=box.x1>(long long)l->window_width?l->window_width:box.x1;
    long long y1=box.y1>(long long)l->window_height?l->window_height:box.y1;
    if(x0>=x1 || y0>=y1){d.kind=L3_PUZZLE_DAMAGE_NONE;return d;}
    d.kind=L3_PUZZLE_DAMAGE_RECT;
    d.rect=(L3PuzzleRect){(int)x0,(int)y0,(unsigned)(x1-x0),(unsigned)(y1-y0)};
    return d;
}
