/* Independent regressions for normalized settled state and bad page history.
 * Captures actual V1 commands; no device writes or hidden model stubs. */
#include "l3_puzzle_gpu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static gpu_command commands[2048];
static unsigned count;
static void emit(const gpu_command *command)
{
    assert(count < 2048);
    commands[count++] = *command;
}

static void assets(const L3PuzzleLayout *layout, L3PuzzleGpuAssets *a)
{
    memset(a, 0, sizeof(*a));
    unsigned stride = (layout->window_width*2+31)&~31u;
    a->background = (gpu_target){0x1600000,0,layout->window_width,
                                layout->window_height,stride,stride};
    a->body_width = a->body_height = layout->cell;
    a->bodies = (gpu_texture_level){0x1680000,512,512,1024,GPU_RGB565,0,0,0};
    a->shadow = (gpu_texture_level){0x16f0000,128,128,256,GPU_ARGB4444,0,0,0};
    for(unsigned i=0;i<16;i++) {
        a->uv_x[i] = (i%4)*128;
        a->uv_y[i] = (i/4)*128;
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    for(unsigned wide=0;wide<2;wide++) {
        L3PuzzleLayout layout;
        assert(l3_puzzle_gpu_layout(wide?1280:800,wide?720:480,
                                    L3_MINI_MERGE1024,&layout));
        L3PuzzleGpuAssets a;
        assets(&layout,&a);
        L3MotionFrame current={0}, previous={0};
        current.logical.kind=previous.logical.kind=L3_MINI_MERGE1024;
        current.logical.width=previous.logical.width=4;
        current.logical.height=previous.logical.height=4;
        current.count=previous.count=1;
        current.poses[0]=(L3MotionPose){0,0,2,256,256,0,L3_MOTION_KEEP,0,0};
        previous.poses[0]=(L3MotionPose){65536,0,8,256,256,0,L3_MOTION_KEEP,0,0};
        gpu_v1_context gpu;
        gpu_v1_init(&gpu,emit);
        L3PuzzleGpuStats stats;
        count=0;
        if(!strcmp(argv[1],"settled")) {
            current.settled=1;
            current.logical.cells[0].kind=L3_MINI_CELL_NUMBER;
            current.logical.cells[0].value=2;
            assert(l3_puzzle_gpu_draw_delta(&gpu,&layout,&a,&current,&previous,
                       0x800000,0xc00000,layout.native_width*2,&stats));
            assert(stats.copy_pixels==layout.window_width*layout.window_height);
        } else {
            assert(!strcmp(argv[1],"metadata"));
            previous.logical.kind=999;
            assert(!l3_puzzle_gpu_draw_delta(&gpu,&layout,&a,&current,&previous,
                        0x800000,0xc00000,layout.native_width*2,&stats));
            assert(count==0);
            previous.logical.kind=L3_MINI_MERGE1024;
            previous.logical.width=5;
            assert(!l3_puzzle_gpu_draw_delta(&gpu,&layout,&a,&current,&previous,
                        0x800000,0xc00000,layout.native_width*2,&stats));
            assert(count==0);
        }
    }
    printf("PASS supervisor %s, both profiles\n",argv[1]);
    return 0;
}
