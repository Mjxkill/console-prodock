#ifndef L3_SIMON_ART_H
#define L3_SIMON_ART_H
#include <stdint.h>
/* Generated RGB565/ARGB4444 RLE: upper16=count,lower16=exact texel. */
extern const uint32_t l3_simon_background_800[127459];
extern const uint32_t l3_simon_background_1280[174452];
extern const uint32_t l3_simon_keys[33333];
extern const uint32_t l3_simon_halo[2461];
extern const uint32_t l3_simon_shadow[3001];
#endif

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error packed assets require a little-endian target
#endif
_Static_assert(sizeof(uint32_t)==4,"packed uint32_t layout");
