#ifndef L3_POLISH_SKY_BACKGROUND_H
#define L3_POLISH_SKY_BACKGROUND_H
#include "luma3d_render.h"
/* Populate the existing angle-independent background cache for this profile.
 * Immutable artwork only: no world projection, movement or collision change. */
int l3_cloud_background(L3Render *renderer);
#endif
