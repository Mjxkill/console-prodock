#ifndef L3_FESTIVAL_ART_H
#define L3_FESTIVAL_ART_H
#include <stdint.h>
extern const uint32_t festival_classic[28558];
extern const uint32_t festival_chroma[78450];
extern const uint32_t festival_table_800[204874];
extern const uint32_t festival_table_1280[477182];
#endif

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error packed assets require a little-endian target
#endif
_Static_assert(sizeof(uint32_t)==4,"packed uint32_t layout");
