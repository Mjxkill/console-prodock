#include "l3_celestial_render.h"
#include "l3_celestial_art.h"
#include "generated.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The two existing 16x16 m terrain groups get one 384-square atlas each.
 * This yields 23.94 texels/m instead of 12.75. Moss detail is sampled at
 * 24 texels/m; clamp addressing allows non-power-of-two texture dimensions.
 * Two 384-square atlases fit alongside both village and Amber resources.
 * Vertex positions, normals, indices and collision geometry are unchanged.
 * Textures/UVs are prepared once. Unselected groups retain their original
 * texture descriptor and face memory; there is no per-frame publication. */
enum { ATLAS_SIZE=384, ATLAS_EDGE=ATLAS_SIZE-1, MOSS_DENSITY=24 };

static unsigned old_coordinate(float world,float origin) {
    /* Match the old integer UV endpoints within each four-metre cell. */
    float cell=floorf((world-origin)/4),fraction=(world-origin-cell*4)/4;
    unsigned a=(unsigned)lroundf(cell*4*255/40);
    unsigned b=(unsigned)lroundf((cell+1)*4*255/40);
    return (unsigned)fminf(255,fmaxf(0,a+(b-a)*fraction));
}
static void bake(uint16_t *dst,const uint16_t *old,float start_z) {
    for(unsigned v=0;v<ATLAS_SIZE;v++)for(unsigned u=0;u<ATLAS_SIZE;u++) {
        float x=256+u*(16.f/ATLAS_EDGE),z=start_z+v*(16.f/ATLAS_EDGE);
        float nx=(x-263)/7.0f,nz=(z-15)/11.5f;
        float alpha=fminf(1,fmaxf(0,(1-nx*nx-nz*nz)*4));
        unsigned base=old[old_coordinate(z,0)*256+old_coordinate(x,232)];
        if(alpha==0){dst[v*ATLAS_SIZE+u]=(uint16_t)base;continue;}
        unsigned leaf=l3_celestial_moss[((unsigned)(z*MOSS_DENSITY)&127)*128+((unsigned)(x*MOSS_DENSITY)&127)];
        unsigned r=(unsigned)((base>>11)*(1-alpha)+(leaf>>11)*alpha);
        unsigned g=(unsigned)(((base>>5)&63)*(1-alpha)+((leaf>>5)&63)*alpha);
        unsigned b=(unsigned)((base&31)*(1-alpha)+(leaf&31)*alpha);
        dst[v*ATLAS_SIZE+u]=(uint16_t)(r<<11|g<<5|b);
    }
}
int l3_celestial_terrain_prepare(L3Render *r) {
    unsigned ti=~0u,groups[2]={~0u,~0u};
    for(unsigned i=0;i<l3_asset_texture_count;i++)
        if(!strcmp(l3_asset_textures[i].name,"amber_ground_1_0"))ti=i;
    if(ti==~0u||l3_asset_textures[ti].width!=256||l3_asset_textures[ti].height!=256)return 0;
    for(unsigned k=0;k<l3_asset_group_count;k++) {
        const L3AssetGroup *a=&l3_asset_groups[k];
        if(l3_asset_materials[a->material].texture_index!=ti)continue;
        float min_x=1e6f,max_x=-1e6f,min_z=1e6f,max_z=-1e6f;
        for(unsigned i=0;i<a->nv;i++) {
            float x=(int32_t)a->vertices[i*8]/65536.f,z=(int32_t)a->vertices[i*8+2]/65536.f;
            min_x=fminf(min_x,x);max_x=fmaxf(max_x,x);min_z=fminf(min_z,z);max_z=fmaxf(max_z,z);
        }
        if(min_x!=256||max_x!=272)continue;
        unsigned slot=min_z==0&&max_z==16?0:min_z==16&&max_z==32?1:2;
        if(slot==2)continue;
        if(groups[slot]!=~0u||r->mesh_textures[k].base)return 0;
        for(unsigned f=0;f<a->nf;f++)for(unsigned j=0;j<3;j++) {
            unsigned index=(a->faces[f*8]>>(j*8))&255;
            float x=(int32_t)a->vertices[index*8]/65536.f,z=(int32_t)a->vertices[index*8+2]/65536.f;
            int u=(int16_t)(a->faces[f*8+j+1]>>16),v=(int16_t)a->faces[f*8+j+1];
            if(fabsf(u-(x-232)*255/40)>1.01f||fabsf(v-z*255/40)>1.01f)return 0;
        }
        groups[slot]=k;
    }
    if(groups[0]==~0u||groups[1]==~0u)return 0;
    uint16_t *pixels=malloc(ATLAS_SIZE*ATLAS_SIZE*sizeof *pixels);if(!pixels)return 0;
    for(unsigned slot=0;slot<2;slot++) {
        unsigned k=groups[slot];const L3AssetGroup *a=&l3_asset_groups[k];
        bake(pixels,l3_asset_textures[ti].pixels,slot*16.f);
        uint32_t address=l3_render_upload(r,pixels,ATLAS_SIZE*ATLAS_SIZE*sizeof *pixels);
        if(!address){free(pixels);return 0;}
        uint32_t *faces=(uint32_t *)(r->memory+r->meshes[k].faces-PRODOCK_GPU_BASE);
        for(unsigned f=0;f<a->nf;f++)for(unsigned j=0;j<3;j++) {
            unsigned index=(a->faces[f*8]>>(j*8))&255;
            float x=(int32_t)a->vertices[index*8]/65536.f,z=(int32_t)a->vertices[index*8+2]/65536.f;
            unsigned u=(unsigned)lroundf((x-256)*ATLAS_EDGE/16),v=(unsigned)lroundf((z-slot*16.f)*ATLAS_EDGE/16);
            faces[f*8+j+1]=(u<<16)|v;
        }
        r->mesh_textures[k]=(gpu_texture_level){address,ATLAS_SIZE,ATLAS_SIZE,ATLAS_SIZE*2,GPU_RGB565,2,2,0};
    }
    free(pixels);return 1;
}
