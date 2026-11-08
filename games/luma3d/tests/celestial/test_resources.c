/* Resource lifetime: one preparation and immutable additions across rendered
 * frames. Host memory/commands only; no FPGA timing claim. */
#include "luma3d_celestial.h"
#include "l3_celestial_render.h"
#include "luma3d_render.h"
#include "generated.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc,char **argv) {
    unsigned wide=0,village_first=0;
    for(int i=1;i<argc;i++) {
        if(!strcmp(argv[i],"--720p"))wide=1;
        else if(!strcmp(argv[i],"--village-first"))village_first=1;
        else {fprintf(stderr,"Unknown test argument: %s\n",argv[i]);return 2;}
    }
    L3World world;L3Game game;L3CelestialDemo tour;L3Render render;
    l3_world_init(&world);assert(l3_game_init(&game,&world,0));
    assert(l3_render_open(&render,1,wide));
    L3Game village_game=game;
    unsigned startup=render.uploaded;
    if(village_first) {
        assert(l3_presentation_clock(&render,game.time,1));
        assert(l3_render_frame(&render,&game)&&render.village_ready);
        assert(render.uploaded-startup==267648);
    }
    unsigned initial=render.uploaded;
    assert(l3_celestial_prepare(&render,&game));
    assert(!render.celestial&&render.uploaded==initial);
    assert(l3_celestial_demo_begin(&game,&tour));
    assert(l3_celestial_prepare(&render,&game));
    assert(render.celestial&&render.uploaded>initial);
    unsigned end=render.uploaded,bytes=end-initial;
    unsigned char *saved=malloc(bytes);assert(saved);
    memcpy(saved,render.memory+initial,bytes);
    assert(l3_celestial_prepare(&render,&game)&&render.uploaded==end);
    unsigned texture=0;
    while(texture<l3_asset_texture_count&&strcmp(l3_asset_textures[texture].name,"amber_ground_1_0"))texture++;
    assert(texture<l3_asset_texture_count);
    /* The shared original atlas is still present, byte-for-byte. Only two
     * existing geometry groups receive local descriptors. */
    const uint16_t *old=l3_asset_textures[texture].pixels;
    const uint16_t *resident=(const uint16_t *)(render.memory+render.textures[texture]-PRODOCK_GPU_BASE);
    assert(!memcmp(old,resident,256*256*2));
    unsigned overrides=0,unchanged_groups=0,uv_changes=0;
    for(unsigned k=0;k<l3_asset_group_count;k++) {
        const L3AssetGroup *a=&l3_asset_groups[k];
        const uint32_t *faces=(const uint32_t *)(render.memory+render.meshes[k].faces-PRODOCK_GPU_BASE);
        assert(!memcmp(a->vertices,render.memory+render.meshes[k].vertices-PRODOCK_GPU_BASE,a->nv*32));
        if(!render.mesh_textures[k].base) {
            assert(!memcmp(a->faces,faces,a->nf*32));unchanged_groups++;continue;
        }
        overrides++;
        assert(l3_asset_materials[a->material].texture_index==texture);
        gpu_texture_level d=render.mesh_textures[k];
        assert(d.width==384&&d.height==384&&d.stride==768&&d.u_mode==2&&d.v_mode==2&&d.format==GPU_RGB565);
        assert(a->nv==25&&a->nf==32);
        float min_z=1e6f;
        for(unsigned v=0;v<a->nv;v++)min_z=fminf(min_z,(int32_t)a->vertices[v*8+2]/65536.f);
        assert(min_z==0||min_z==16);
        for(unsigned f=0;f<a->nf;f++)for(unsigned j=0;j<8;j++) {
            unsigned original=a->faces[f*8+j],current=faces[f*8+j];
            if(j>=1&&j<=3) {
                unsigned index=(a->faces[f*8]>>((j-1)*8))&255;
                double x=(int32_t)a->vertices[index*8]/65536.0,z=(int32_t)a->vertices[index*8+2]/65536.0;
                assert(fabs((current>>16)-(x-256)*383/16)<=.5);
                assert(fabs((current&65535)-(z-min_z)*383/16)<=.5);
                uv_changes+=current!=original;
            }else assert(current==original);
        }
    }
    assert(overrides==2&&unchanged_groups+overrides==l3_asset_group_count&&uv_changes>100);
    assert(bytes==655616+65536&&end<=(14U<<20));
    /* The first frame also prepares the pre-existing Amber garden resources.
     * Establish the steady arena only after that documented lazy preparation. */
    assert(l3_presentation_clock(&render,game.time,1));
    assert(l3_render_frame(&render,&game)&&render.garden_ready);
    unsigned steady_end=render.uploaded;
    assert(steady_end>=end&&steady_end<=(14U<<20));
    /* Advance actual input and render every frame, including rotating lenses.
     * Assets remain resident; animated transforms belong to commands. */
    for(unsigned step=0;step<1690;step++) {
        L3Input in={0};
        if(l3_celestial_demo_input(&game,&tour,&in,1.f/60))l3_game_step(&game,&in,1.f/60);
        assert(!tour.failed);
        assert(l3_presentation_clock(&render,game.time,1));
        assert(l3_render_frame(&render,&game));
        assert(!memcmp(saved,render.memory+initial,bytes));
        assert(render.uploaded==steady_end);
    }
    assert(game.celestial.claimed&&!tour.active);
    printf("MIXED REGION RENDER PASS frames=1690 added_bytes=%u local_groups=%u unchanged_groups=%u arena_remaining=%u existing_lazy_bytes=%u\n",bytes,overrides,unchanged_groups,(14U<<20)-steady_end,steady_end-end);
    /* Backtracking reuses both resident environments without any new upload. */
    L3Game garden_game=game;
    village_game.time=game.time; /* Returning does not rewind the simulation clock. */
    game=village_game;
    assert(l3_presentation_clock(&render,game.time,1)&&l3_render_frame(&render,&game));
    /* A direct tour allocates the original village on this first return.
     * A village-first tour must reuse its existing allocation. */
    unsigned after_return=steady_end+(village_first?0:267648);
    assert(render.uploaded==after_return&&!memcmp(saved,render.memory+initial,bytes));
    game=garden_game;
    assert(l3_presentation_clock(&render,game.time,1)&&l3_render_frame(&render,&game));
    assert(render.uploaded==after_return&&!memcmp(saved,render.memory+initial,bytes));
    assert((14U<<20)-after_return==300224);
    printf("BACKTRACK PASS village_first=%u remaining=%u, repeated visits retain all resident assets\n",village_first,(14U<<20)-after_return);
    free(saved);assert(l3_render_close(&render));return 0;
}
