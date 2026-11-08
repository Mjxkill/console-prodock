#include <stdint.h>
extern const uint16_t sky_texture[131072];
extern const uint32_t sky_vertices[448];
extern const uint32_t sky_faces[224];
#define SKY_VERTEX_COUNT 56
#define SKY_FACE_COUNT 28

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error packed assets require a little-endian target
#endif
_Static_assert(sizeof(uint16_t)==2,"packed uint16_t layout");
_Static_assert(sizeof(uint32_t)==4,"packed uint32_t layout");
