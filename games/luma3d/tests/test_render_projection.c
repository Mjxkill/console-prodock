/* Test fixture for the real public renderer API; synthetic immutable mesh.
 * Compile render.c separately and link the real GPU command encoders.
 * Wrapped sqrtf counts operations, not elapsed time or target FPS. */
#include "luma3d_render.h"
#include "generated.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint32_t vertices[24] = {0}, faces[8] = {0};
const L3AssetGroup l3_asset_groups[] = {{vertices,faces,3,1,0,0}};
const unsigned l3_asset_group_count = 1;
const L3AssetMesh l3_asset_meshes[] = {{"probe",l3_asset_groups,1,0,{0,0,0},1}};
const unsigned l3_asset_mesh_count = 1;
const L3AssetTexture l3_asset_textures[] = {{"probe",NULL,128,128}};
const unsigned l3_asset_texture_count = 1;
const L3AssetMaterial l3_asset_materials[] = {{"probe",0,255,255,255,0}};
const unsigned l3_asset_material_count = 1;
const L3Vec3 l3_asset_light_direction = {0,-1,0};
const float l3_asset_ambient = .5f, l3_asset_fog_start = 40, l3_asset_fog_end = 120;
const uint8_t l3_asset_fog_color[3] = {1,2,3};
/* Link-only fixture data: custom hero branch is disabled in every case. */
const uint32_t l3_hero_polish_0_v[192]={0}, l3_hero_polish_0_f[272]={0};
const uint32_t l3_hero_polish_1_v[192]={0}, l3_hero_polish_1_f[272]={0};
const uint32_t l3_hero_polish_2_v[1264]={0}, l3_hero_polish_2_f[1320]={0};
const uint32_t l3_hero_polish_3_v[224]={0}, l3_hero_polish_3_f[336]={0};
const uint32_t l3_hero_polish_4_v[224]={0}, l3_hero_polish_4_f[336]={0};
const uint32_t l3_hero_polish_5_v[120]={0}, l3_hero_polish_5_f[256]={0};

static unsigned roots, commands;
static FILE *stream;
static gpu_command captured[16];
float __real_sqrtf(float);
float __wrap_sqrtf(float value) { roots++; return __real_sqrtf(value); }
static void capture(const gpu_command *command) {
    assert(commands<sizeof captured/sizeof *captured);
    captured[commands]=*command;
    commands++;
    assert(fwrite(command,sizeof(*command),1,stream)==1);
}

/* Compare a reused renderer against an independently initialized renderer
 * with the same public projection fields. No cache internals are inspected. */
static void projection_change(L3Render *warm,const L3Render *initial,L3Game *g,
                              unsigned width,unsigned height,float focal,L3Vec3 position) {
    L3Render cold=*initial;
    warm->width=cold.width=width;warm->height=cold.height=height;
    warm->focal=cold.focal=focal;
    warm->draws=warm->culled=warm->triangles=0;
    cold.draws=cold.culled=cold.triangles=0;
    gpu_v1_init(&warm->gpu,capture);gpu_v1_init(&cold.gpu,capture);
    roots=commands=0;
    assert(l3_render_world_mesh(warm,g,0,position,(L3Vec3){1,1,1},0));
    unsigned n=commands;gpu_command expected[16];memcpy(expected,captured,n*sizeof *captured);
    roots=commands=0;
    assert(l3_render_world_mesh(&cold,g,0,position,(L3Vec3){1,1,1},0));
    assert(commands==n&&!memcmp(expected,captured,n*sizeof *captured));
    assert(warm->draws==cold.draws&&warm->culled==cold.culled&&warm->triangles==cold.triangles);
}

int main(int argc, char **argv) {
    assert(argc==4);
    unsigned wide=(unsigned)atoi(argv[2]), enforce=(unsigned)atoi(argv[3]);
    stream=fopen(argv[1],"wb");assert(stream);
    static const L3Vec3 positions[] = {
        {0,0,10},{0,0,-10},{0,0,250},{100,0,10},{0,100,10},
        {0,0,.5f},{0,0,209},{6,0,10},{-6,0,10},{0,4,10},{0,-4,10}
    };
    unsigned budget_failed=0;
    for(unsigned i=0;i<sizeof positions/sizeof *positions;i++) {
        L3Render r={0}; L3Game g={0};
        gpu_geom_mesh mesh={0x11000000,0x11001000,3,1};
        gpu_texture_level descriptor={0};
        uint32_t texture=0x11002000,water_faces=0;uint8_t water_kind=0;
        r.width=wide?640:400;r.height=wide?360:240;
        r.focal=r.width*.82f;r.near_z=.5f;r.far_z=210;
        r.right=(L3Vec3){1,0,0};r.down=(L3Vec3){0,1,0};r.forward=(L3Vec3){0,0,1};
        r.npc_character=r.hero_part=-1;
        r.meshes=&mesh;r.textures=&texture;r.mesh_textures=&descriptor;
        r.water_kind=&water_kind;r.water_faces[0]=r.water_faces[1]=&water_faces;
        r.tint[0]=r.tint[1]=r.tint[2]=256;
        gpu_v1_init(&r.gpu,capture);
        L3Render cold=r;
        /* Warm the same projection, then measure a second real public draw. */
        assert(l3_render_world_mesh(&r,&g,0,(L3Vec3){0,0,10},(L3Vec3){1,1,1},0));
        roots=commands=0;
        int ok=l3_render_world_mesh(&r,&g,0,positions[i],(L3Vec3){1,1,1},i*.17f);
        printf("CASE %u ok=%d roots=%u commands=%u draws=%u culled=%u triangles=%u\n",
               i,ok,roots,commands,r.draws,r.culled,r.triangles);
        assert(ok);
        /* After warming, only the light norm belongs in this repeated draw. */
        if(i==0&&roots>1)budget_failed=1;
        if(i==0) {
            unsigned width=r.width,height=r.height;float focal=r.focal;
            projection_change(&r,&cold,&g,width,height,focal*3,(L3Vec3){6,0,10});
            projection_change(&r,&cold,&g,width,height,focal,(L3Vec3){6,0,10});
            projection_change(&r,&cold,&g,width/2,height,focal,(L3Vec3){6,0,10});
            projection_change(&r,&cold,&g,width,height,focal,(L3Vec3){6,0,10});
            projection_change(&r,&cold,&g,width,height/2,focal,(L3Vec3){0,4,10});
            projection_change(&r,&cold,&g,width,height,focal,(L3Vec3){6,0,10});
            g.camera.eye=(L3Vec3){0,0,-2};
            projection_change(&r,&cold,&g,width,height,focal,(L3Vec3){6,0,10});
        }
    }
    assert(!fclose(stream));
    if(enforce&&budget_failed) {
        fputs("FAIL repeated frustum plane norms exceeded warm sqrt budget\n",stderr);return 3;
    }
    return 0;
}
