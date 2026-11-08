/* Creative candidate: a static cloud material replaces the existing gradient
 * in its 6 MiB background cache. The normal GPU copy and all scene geometry
 * remain unchanged. Both profile resources are prepared offline; there is no
 * CPU scaling or new texture allocation per frame. */
#include "sky_background.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern const uint16_t l3_cloud_400[400 * 240];
extern const uint16_t l3_cloud_640[640 * 360];

int l3_cloud_background(L3Render *renderer) {
    if (!renderer || !renderer->memory) return 0;
    const uint16_t *source;
    if (renderer->width == 400 && renderer->height == 240 && renderer->pitch == 1600)
        source = l3_cloud_400;
    else if (renderer->width == 640 && renderer->height == 360 && renderer->pitch == 2560)
        source = l3_cloud_640;
    else {
        fprintf(stderr, "LUMA3D_CLOUD_PROFILE unsupported width=%u height=%u pitch=%u\n",
                renderer->width, renderer->height, renderer->pitch);
        return 0;
    }
    const unsigned cache = 6u << 20;
    unsigned row_bytes = renderer->width * sizeof(*source);
    /* The next reservation starts at 8 MiB. Bounds include the final row,
     * while preserving the unused padding in the existing GPU pitch. */
    if (cache + (renderer->height - 1) * renderer->pitch + row_bytes > (8u << 20)) return 0;
    for (unsigned row = 0; row < renderer->height; row++)
        memcpy(renderer->memory + cache + row * renderer->pitch,
               source + row * renderer->width, row_bytes);
    return 1;
}
