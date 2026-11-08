/* Imported static ComfyUI materials: stone, wood, sandstone, copper. */
#ifndef L3_ACTIVITY_ART_H
#define L3_ACTIVITY_ART_H
#include <stdint.h>
extern const uint16_t l3_activity_texture[65536];
#endif

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error packed assets require a little-endian target
#endif
_Static_assert(sizeof(uint16_t)==2,"packed uint16_t layout");
