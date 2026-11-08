#ifndef L3_MEMORY_ART_H
#define L3_MEMORY_ART_H
#include <stdint.h>
extern const uint32_t memory_faces[60688];
static const char *memory_names[]={"LYRE","DRAGON","LOTUS","PHENIX","NAVIRE","COMETE","COURONNE","AILES","CRISTAL","SPIRALE","PONT","RIVIERE","LANTERNE","AURORE","ORBITE"};
#endif

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error packed assets require a little-endian target
#endif
_Static_assert(sizeof(uint32_t)==4,"packed uint32_t layout");
