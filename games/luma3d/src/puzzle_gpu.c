/* Puzzle GPU renderer: exact full-frame drawing plus a single-rect damage
 * fast path. Both paths share one validation and one pose-emission core, so
 * command streams and geometry cannot drift between them. The full path is
 * byte-for-byte the legacy behavior protected by test_legacy_gpu.c. */
#include "l3_puzzle_gpu.h"
#include "l3_puzzle_damage.h"
#include <string.h>

int l3_puzzle_gpu_layout(unsigned w,unsigned h,unsigned kind,L3PuzzleLayout *out)
{
    if(!out || !((w==800 && h==480)||(w==1280 && h==720)) ||
       (kind!=L3_MINI_MERGE1024 && kind!=L3_MINI_BLOCKS))return 0;
    unsigned scale=h==720?3:2,top=86*scale/2,bottom=h-54*scale/2;
    unsigned right=w-244*scale/2,area=right-42*scale/2;
    unsigned cols=kind==L3_MINI_BLOCKS?8:4,rows=kind==L3_MINI_BLOCKS?14:4;
    unsigned cell=(bottom-top-14*scale/2)/rows,other=(area-42*scale/2)/cols;
    if(other<cell)cell=other;
    L3PuzzleLayout l={0};l.native_width=w;l.native_height=h;l.cell=cell;
    l.board_width=cell*cols;l.board_height=cell*rows;
    l.board_x=22*scale/2+(area-l.board_width)/2;l.board_y=top+(bottom-top-l.board_height)/2;
    l.window_x=(l.board_x-8)&~15u;l.window_y=l.board_y-8;
    l.window_width=l.board_x+l.board_width+8-l.window_x;l.window_height=l.board_height+16;
    if(l.window_width>1024 || l.window_height>512 || l.window_x+l.window_width>w || l.window_y+l.window_height>h)return 0;
    *out=l;return 1;
}
static int quad(gpu_v1_context *gpu,int x,int y,int w,int h,unsigned u,unsigned v,unsigned tw,unsigned th)
{
    gpu_vertex a[4]={{0}};
    a[0].x=x;a[0].y=y;a[1].x=x+w;a[1].y=y;a[2].x=x+w;a[2].y=y+h;a[3].x=x;a[3].y=y+h;
    a[0].u=a[3].u=(int)u;a[1].u=a[2].u=(int)(u+tw);a[0].v=a[1].v=(int)v;a[2].v=a[3].v=(int)(v+th);
    for(unsigned i=0;i<4;i++){a[i].q=65536;a[i].r=a[i].g=a[i].b=256;}
    return gpu_v1_quad(gpu,a);
}
static int material(gpu_v1_context *gpu,unsigned flags,unsigned alpha)
{
    gpu_material m={0};m.flags=(uint16_t)flags;m.alpha=(uint16_t)alpha;m.r=m.g=m.b=256;
    return gpu_v1_material(gpu,&m);
}
static int static_frame(const L3MiniView *v,L3MotionFrame *f)
{
    unsigned active[4],n=0;
    *f=(L3MotionFrame){0};f->logical=*v;
    for(unsigned y=0;y<v->height;y++)for(unsigned x=0;x<v->width;x++){
        const L3MiniCell *c=&v->cells[y*20+x];
        if(c->kind!=L3_MINI_CELL_NUMBER && c->kind!=L3_MINI_CELL_BLOCK)continue;
        if(f->count==L3_MOTION_POSES)return 0;
        L3MotionPose *p=&f->poses[f->count++];p->x_q16=(int32_t)x*65536;p->y_q16=(int32_t)y*65536;
        p->value=c->value;p->color=c->color;p->alpha_q8=p->scale_q8=256;p->active=!!(c->flags&L3_MINI_FLAG_ACTIVE);
        if(p->active){if(n==4)return 0;active[n++]=y*20+x;}
    }
    if(v->kind==L3_MINI_BLOCKS && n==4){
        unsigned drop=0;
        for(unsigned d=1;d<14;d++){
            int fit=1;for(unsigned i=0;i<4;i++){
                unsigned q=active[i]+d*20;if(q/20>=14){fit=0;break;}
                const L3MiniCell *c=&v->cells[q];if(c->kind==L3_MINI_CELL_BLOCK && !(c->flags&L3_MINI_FLAG_ACTIVE)){fit=0;break;}
            }
            if(!fit)break;
            drop=d;
        }
        if(drop)for(unsigned i=0;i<4;i++){
            if(f->count==L3_MOTION_POSES)return 0;
            L3MotionPose *p=&f->poses[f->count++];p->x_q16=(int32_t)(active[i]%20)*65536;p->y_q16=(int32_t)(active[i]/20+drop)*65536;
            p->color=v->cells[active[i]].color;p->alpha_q8=80;p->scale_q8=256;p->kind=L3_MOTION_GHOST;
        }
    }
    return 1;
}
/* This candidate owns 14..15MiB; draws may never alias immutable assets. */
static int span(uint32_t base,unsigned stride,unsigned height,uint32_t low,uint32_t high)
{return !(base&31u) && !(stride&31u) && stride && height && base>=low && (uint64_t)base+(uint64_t)stride*height<=high;}
static int apart(uint32_t a,unsigned an,uint32_t b,unsigned bn)
{return (uint64_t)a+an<=b || (uint64_t)b+bn<=a;}
static int texture_ok(const gpu_texture_level *t)
{return t->width && t->width<=512 && t->height && t->height<=512 && t->stride>=t->width*2 &&
        !t->u_mode && !t->v_mode && !t->lod && span(t->base,t->stride,t->height,0x01600000u,0x01700000u);}

/* Validate exactly like the legacy full path, in the legacy order, and
 * normalize a settled input through static_frame. Returns the frame to draw
 * or NULL so callers reject with zero commands. Full and delta paths share
 * this, which keeps "existing validation intact" by construction. */
static const L3MotionFrame *validated_frame(const gpu_v1_context *gpu,const L3PuzzleLayout *l,
    const L3PuzzleGpuAssets *a,const L3MotionFrame *input,uint32_t page,uint32_t depth,
    unsigned pitch,L3MotionFrame *scratch)
{
    if(!gpu || !gpu->emit || !l || !a || !input)return 0;
    if(pitch!=l->native_width*2 || a->body_width!=l->cell || a->body_height<l->cell ||
       a->body_height>l->cell+1 || a->bodies.format!=GPU_RGB565 || a->shadow.format!=GPU_ARGB4444 ||
       a->background.width!=l->window_width || a->background.height!=l->window_height)return 0;
    L3PuzzleLayout checked;
    if(!l3_puzzle_gpu_layout(l->native_width,l->native_height,input->logical.kind,&checked) ||
       memcmp(l,&checked,sizeof(checked)))return 0;
    unsigned cols=input->logical.kind==L3_MINI_BLOCKS?8:4,rows=input->logical.kind==L3_MINI_BLOCKS?14:4;
    if(input->logical.width!=cols || input->logical.height!=rows ||
       !span(page,pitch,l->native_height,0x00800000u,0x01600000u) ||
       !span(depth,pitch,l->native_height,0x00800000u,0x01600000u) ||
       !apart(page,pitch*l->native_height,depth,pitch*l->native_height))return 0;
    if(a->background.stride<a->background.width*2 ||
       !span(a->background.color,a->background.stride,a->background.height,0x01600000u,0x01700000u) ||
       !texture_ok(&a->bodies) || !texture_ok(&a->shadow) ||
       a->body_width>a->bodies.width || a->body_height>a->bodies.height)return 0;
    const L3MotionFrame *f=input;
    if(input->settled){if(!static_frame(&input->logical,scratch))return 0;f=scratch;}
    if(!l3_puzzle_damage_frame_ok(l,a,f))return 0;
    return f;
}

/* Full-drawn target setup: one V1 target command, window-aligned offsets. */
static int issue_target(gpu_v1_context *gpu,const L3PuzzleLayout *l,uint32_t page,uint32_t depth,unsigned pitch)
{
    uint32_t offset=l->window_y*pitch+l->window_x*2;
    gpu_target target={page+offset,depth+offset,(uint16_t)l->window_width,(uint16_t)l->window_height,
                       (uint16_t)pitch,(uint16_t)pitch};
    return gpu_v1_target(gpu,&target);
}

/* Two passes (shadow, then body) over every paintable pose. clip==NULL is
 * the exact legacy full path with no culling; a clip rectangle, which is
 * always the damage rect, culls only quads wholly outside the scissor. The
 * material cache is per pass and counts only actually drawn quads, so every
 * drawn quad is covered by its own material state. */
static int emit_passes(gpu_v1_context *gpu,const L3PuzzleLayout *l,const L3PuzzleGpuAssets *a,
                       const L3MotionFrame *f,const L3PuzzleRect *clip,L3PuzzleGpuStats *stats)
{
    for(unsigned pass=0;pass<2;pass++){
        if(!gpu_v1_texture(gpu,pass?&a->bodies:&a->shadow))return 0;
        unsigned idx=0,previous=~0u;
        for(unsigned i=0;i<f->count;i++){
            const L3MotionPose *p=&f->poses[i];
            if(!p->alpha_q8 || (!pass && p->kind==L3_MOTION_GHOST))continue;
            L3PuzzleRect body,shadow;
            l3_puzzle_damage_pose_rect(l,p,&body,&shadow);
            const L3PuzzleRect *q=pass?&body:&shadow;
            if(clip && !l3_puzzle_damage_overlaps(clip,q))continue;
            unsigned alpha=pass?p->alpha_q8:(p->alpha_q8*112u)/256u;
            if(alpha!=previous){if(!material(gpu,pass?9:1,alpha))return 0;previous=alpha;}
            if(pass){
                idx=l3_puzzle_damage_body_index(&f->logical,p);
                if(!quad(gpu,q->x,q->y,(int)q->w,(int)q->h,a->uv_x[idx],a->uv_y[idx],a->body_width,l->cell))return 0;
                stats->body_quads++;
            }else{
                if(!quad(gpu,q->x,q->y,(int)q->w,(int)q->h,0,0,a->shadow.width,a->shadow.height))return 0;
                stats->shadow_quads++;
            }
            stats->quads++;
        }
    }
    return 1;
}

int l3_puzzle_gpu_draw(gpu_v1_context *gpu,const L3PuzzleLayout *l,const L3PuzzleGpuAssets *a,
                       const L3MotionFrame *input,uint32_t page,uint32_t depth,
                       unsigned pitch,L3PuzzleGpuStats *stats)
{
    if(!stats)return 0;
    L3MotionFrame static_view;
    const L3MotionFrame *f=validated_frame(gpu,l,a,input,page,depth,pitch,&static_view);
    if(!f)return 0;
    memset(stats,0,sizeof(*stats));
    if(!issue_target(gpu,l,page,depth,pitch) ||
       !gpu_v1_scissor(gpu,0,0,l->window_width,l->window_height) ||
       !gpu_v1_copy(gpu,&a->background,0,0,0,0,l->window_width,l->window_height))return 0;
    stats->copy_pixels=l->window_width*l->window_height;
    return emit_passes(gpu,l,a,f,NULL,stats);
}

/* Damage fast path. previous is the content of the SAME physical page; the
 * caller owns page history, invalidation and NULL previous (full restore).
 * Validate both frames before the first command: a malformed previous fails
 * explicitly here instead of silently escalating to a redraw. Either frame
 * settled, or a kind/layout change, delegates to the byte-exact full draw;
 * empty damage succeeds with zero commands. */
int l3_puzzle_gpu_draw_delta(gpu_v1_context *gpu,const L3PuzzleLayout *l,const L3PuzzleGpuAssets *a,
                             const L3MotionFrame *input,const L3MotionFrame *previous,
                             uint32_t page,uint32_t depth,unsigned pitch,L3PuzzleGpuStats *stats)
{
    if(!stats)return 0;
    L3MotionFrame static_view;
    const L3MotionFrame *cur=validated_frame(gpu,l,a,input,page,depth,pitch,&static_view);
    if(!cur)return 0;
    if(!previous)return l3_puzzle_gpu_draw(gpu,l,a,input,page,depth,pitch,stats);
    if(!l3_puzzle_damage_frame_ok(l,a,previous))return 0;
    if(input->settled || previous->settled)
        return l3_puzzle_gpu_draw(gpu,l,a,input,page,depth,pitch,stats);
    L3PuzzleDamage plan=l3_puzzle_damage_plan(l,cur,previous);
    if(plan.kind==L3_PUZZLE_DAMAGE_FULL)
        return l3_puzzle_gpu_draw(gpu,l,a,input,page,depth,pitch,stats);
    memset(stats,0,sizeof(*stats));
    if(plan.kind==L3_PUZZLE_DAMAGE_NONE)return 1;
    if(!issue_target(gpu,l,page,depth,pitch) ||
       !gpu_v1_scissor(gpu,plan.rect.x,plan.rect.y,plan.rect.w,plan.rect.h) ||
       !gpu_v1_copy(gpu,&a->background,plan.rect.x,plan.rect.y,plan.rect.x,plan.rect.y,
                    plan.rect.w,plan.rect.h))return 0;
    stats->copy_pixels=plan.rect.w*plan.rect.h;
    return emit_passes(gpu,l,a,cur,&plan.rect,stats);
}
