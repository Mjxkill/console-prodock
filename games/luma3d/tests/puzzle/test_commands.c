/* Independent command-contract tests: actual emitted COPY area, no-op,
 * invalidation and refusal before any GPU command. Pixels are tested by replay. */
#include "l3_puzzle_gpu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned count, copy_pixels;
static void emit(const gpu_command *c)
{
    count++;
    if(c->words[0]>>24 == GPU_V1_COPY)
        copy_pixels += (c->words[6]>>16)*(c->words[6]&65535);
}

static void make_assets(const L3PuzzleLayout *l,L3PuzzleGpuAssets *a)
{
    memset(a,0,sizeof(*a));
    unsigned stride=(l->window_width*2+31)&~31u;
    unsigned slot=l->cell>64?128:64,aw=slot*4,ah=slot*(l->cell>64?3:4);
    unsigned offset=0x1600000+stride*l->window_height;
    a->background=(gpu_target){0x1600000,0,l->window_width,l->window_height,stride,stride};
    a->bodies=(gpu_texture_level){offset,aw,ah,aw*2,GPU_RGB565,0,0,0};
    a->shadow=(gpu_texture_level){offset+aw*ah*2,128,128,256,GPU_ARGB4444,0,0,0};
    a->body_width=a->body_height=l->cell;
    for(unsigned i=0;i<16;i++){a->uv_x[i]=i%4*slot;a->uv_y[i]=i/4*slot;}
}

static int draw(const L3PuzzleLayout *l,const L3PuzzleGpuAssets *a,
                const L3MotionFrame *f,const L3MotionFrame *old,unsigned page,
                unsigned slot,L3PuzzleGpuStats *stats)
{
    gpu_v1_context gpu;
    gpu_v1_init(&gpu,emit);
    count=copy_pixels=0;
    int ok=l3_puzzle_gpu_draw_delta(&gpu,l,a,f,old,0x800000+page*slot,
                                     0x800000+2*slot,l->native_width*2,stats);
    if(ok)assert(copy_pixels==stats->copy_pixels && stats->cpu_uploaded_bytes==0);
    return ok;
}

int main(void)
{
    for(unsigned wide=0;wide<2;wide++)for(unsigned blocks=0;blocks<2;blocks++){
        unsigned kind=blocks?L3_MINI_BLOCKS:L3_MINI_MERGE1024;
        unsigned slot=(wide?2u:1u)<<20;
        L3PuzzleLayout l;
        assert(l3_puzzle_gpu_layout(wide?1280:800,wide?720:480,kind,&l));
        L3PuzzleGpuAssets a;
        make_assets(&l,&a);
        L3MotionFrame f={0},history[2];
        f.logical.kind=kind;
        f.logical.width=blocks?8:4;f.logical.height=blocks?14:4;
        f.count=3;
        f.poses[0]=(L3MotionPose){0,0,2,256,256,1,L3_MOTION_KEEP,0,0};
        f.poses[1]=(L3MotionPose){32768,32768,4,180,256,2,L3_MOTION_KEEP,0,0};
        f.poses[2]=(L3MotionPose){3*65536,3*65536,8,80,256,3,L3_MOTION_GHOST,0,0};
        L3PuzzleGpuStats stats;
        for(unsigned page=0;page<2;page++){
            assert(draw(&l,&a,&f,NULL,page,slot,&stats));
            assert(copy_pixels==l.window_width*l.window_height);
            history[page]=f;
        }
        f.poses[0].x_q16+=8192;
        for(unsigned page=0;page<2;page++){
            L3MotionFrame unchanged=history[page];
            assert(draw(&l,&a,&f,&history[page],page,slot,&stats));
            assert(copy_pixels>0 && copy_pixels<l.window_width*l.window_height);
            /* The overlapping unchanged neighbor is needed for exact alpha;
             * the far ghost is outside the scissor and needs no command. */
            assert(stats.body_quads==2 && stats.shadow_quads==2);
            assert(!memcmp(&unchanged,&history[page],sizeof(unchanged)));
            history[page]=f;
        }
        assert(draw(&l,&a,&f,&history[0],0,slot,&stats));
        assert(!count && !copy_pixels && !stats.quads);
        assert(draw(&l,&a,&f,NULL,0,slot,&stats));
        assert(copy_pixels==l.window_width*l.window_height);
        for(unsigned failure=0;failure<7;failure++){
            L3MotionFrame bad=f;
            switch(failure){
            case 0:bad.count=L3_MOTION_POSES+1;break;
            case 1:bad.poses[0].alpha_q8=257;break;
            case 2:bad.poses[0].scale_q8=0;break;
            case 3:bad.poses[0].x_q16=-1;break;
            case 4:bad.poses[0].y_q16=20*65536+1;break;
            case 5:bad.logical.kind=999;break;
            case 6:bad.logical.width++;break;
            }
            assert(!draw(&l,&a,&f,&bad,0,slot,&stats));
            assert(!count);
        }
        printf("PASS delta commands %ux%u kind%u: pages, neighbors, no-op, 7refusals\n",
               l.native_width,l.native_height,kind);
    }
    return 0;
}
