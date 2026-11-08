#ifndef L3_CELESTIAL_RENDER_H
#define L3_CELESTIAL_RENDER_H
#include "luma3d_render.h"
/* Opaque meshes first, additive halos last. Resources are immutable after
 * upload; only transforms/materials change each frame on the real GPU. */
int l3_celestial_prepare(L3Render *,const L3Game *);
int l3_celestial_terrain_prepare(L3Render *);
int l3_celestial_render(L3Render *,const L3Game *,int transparent);
void l3_celestial_render_close(L3Render *);
#endif
