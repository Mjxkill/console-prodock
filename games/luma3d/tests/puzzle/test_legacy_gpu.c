#include "l3_puzzle_gpu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
static gpu_command captured[4096];static unsigned count,checks;
#define CHECK(x) do{checks++;assert(x);}while(0)
static void emit(const gpu_command *c){CHECK(count<4096);captured[count++]=*c;}
static void init_assets(const L3PuzzleLayout *l,L3PuzzleGpuAssets *a)
{
    memset(a,0,sizeof(*a));unsigned stride=(l->window_width*2+31)&~31u;
    a->background=(gpu_target){0x800000+(14u<<20),0,l->window_width,l->window_height,stride,stride};
    unsigned slot=l->cell>64?128:64,aw=slot*4,ah=slot*(l->cell>64?3:4),offset=0x1600000+stride*l->window_height;
    a->bodies=(gpu_texture_level){offset,aw,ah,aw*2,GPU_RGB565,0,0,0};
    a->shadow=(gpu_texture_level){offset+aw*ah*2,128,128,256,GPU_ARGB4444,0,0,0};
    a->body_width=a->body_height=l->cell;
    for(unsigned i=0;i<16;i++){a->uv_x[i]=i%4*slot;a->uv_y[i]=i/4*slot;}
}
static void frame(L3MotionFrame *f,unsigned kind)
{
    memset(f,0,sizeof(*f));f->logical.kind=kind;f->logical.width=kind==L3_MINI_BLOCKS?8:4;f->logical.height=kind==L3_MINI_BLOCKS?14:4;f->count=16;
    for(unsigned i=0;i<f->count;i++)f->poses[i]=(L3MotionPose){(int32_t)(i%4)*65536,(int32_t)(i/4)*65536,2,256,256,i%8,L3_MOTION_KEEP,0,0};
}
int main(void)
{
    for(unsigned wide=0;wide<2;wide++)for(unsigned blocks=0;blocks<2;blocks++){
        unsigned width=wide?1280:800,height=wide?720:480,slot=(wide?2u:1u)<<20;
        L3PuzzleLayout l;CHECK(l3_puzzle_gpu_layout(width,height,blocks?L3_MINI_BLOCKS:L3_MINI_MERGE1024,&l));
        CHECK(l.window_width<=1024 && l.window_height<=512 && !(l.window_x&15));
        if(!blocks)CHECK(l.board_width==(wide?488:324));
        L3PuzzleGpuAssets a;init_assets(&l,&a);L3MotionFrame f;frame(&f,blocks?L3_MINI_BLOCKS:L3_MINI_MERGE1024);
        for(unsigned page=0;page<2;page++){
            gpu_v1_context gpu;gpu_v1_init(&gpu,emit);count=0;L3PuzzleGpuStats st;
            CHECK(l3_puzzle_gpu_draw(&gpu,&l,&a,&f,0x800000+page*slot,0x800000+2*slot,width*2,&st));
            CHECK(count==199 && st.quads==32 && !st.cpu_uploaded_bytes);
            CHECK(captured[0].words[1]==0x800000+page*slot+l.window_y*width*2+l.window_x*2);
            CHECK(captured[0].words[3]==((l.window_width<<16)|l.window_height));
            CHECK(captured[0].words[4]==((width*2<<16)|width*2));
            CHECK(captured[1].words[2]==((l.window_width<<16)|l.window_height));
            unsigned shadow=0,body=0,tri=0;
            for(unsigned i=0;i<count;i++){
                const uint32_t *w=captured[i].words;
                if(w[0]>>24==25){if(w[1]==1 && w[2]==112)shadow++;if(w[1]==9 && w[2]==256)body++;}
                if(w[0]>>24==27)tri++;
            }
            CHECK(shadow==1 && body==1 && tri==64);
            printf("GPU_COMMANDS %ux%u kind%u page%u commands%u\n",width,height,f.logical.kind,page,count);
        }
        for(unsigned bad=0;bad<17;bad++){
            gpu_v1_context gpu;gpu_v1_init(&gpu,emit);count=0;L3PuzzleGpuAssets aa=a;L3MotionFrame ff=f;L3PuzzleLayout ll=l;
            uint32_t page=0x800000,depth=0x800000+2*slot;unsigned pitch=width*2;L3PuzzleGpuStats st;
            switch(bad){
            case 0:page=0;break;case 1:page=0x800000+(14u<<20);break;case 2:depth=page;break;
            case 3:page++;break;case 4:pitch++;break;case 5:aa.background.color=0x800000;break;
            case 6:aa.bodies.base=0x800000+(18u<<20);break;case 7:aa.shadow.base++;break;
            case 8:aa.background.stride++;break;case 9:aa.bodies.stride=0;break;case 10:aa.uv_x[0]=UINT_MAX;break;
            case 11:ff.poses[0].scale_q8=0;break;case 12:ff.poses[0].alpha_q8=257;break;
            case 13:ff.count=L3_MOTION_POSES+1;break;case 14:ll.window_width++;break;case 15:gpu.emit=0;break;
            case 16:aa.bodies.width=1;break;
            }
            CHECK(!l3_puzzle_gpu_draw(&gpu,&ll,&aa,&ff,page,depth,pitch,&st));CHECK(count==0);
        }
        gpu_v1_context gpu;gpu_v1_init(&gpu,emit);L3PuzzleGpuStats st;count=0;f.count=0;
        CHECK(l3_puzzle_gpu_draw(&gpu,&l,&a,&f,0x800000,0x800000+2*slot,width*2,&st));CHECK(count==5 && !st.quads);
        frame(&f,blocks?L3_MINI_BLOCKS:L3_MINI_MERGE1024);for(unsigned i=0;i<f.count;i++)f.poses[i].alpha_q8=0;
        count=0;CHECK(l3_puzzle_gpu_draw(&gpu,&l,&a,&f,0x800000,0x800000+2*slot,width*2,&st));CHECK(count==5 && !st.quads);
    }
    printf("PASS GPU_COMMAND_CONTRACT checks=%u negatives=68\n",checks);return 0;
}
