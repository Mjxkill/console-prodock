/* Generated from the immutable art3 native packed vertices/faces. */
typedef struct {float x,z,y,ux,uz,vx,vz,dyu,dyv;} SurfaceTriangle;
typedef struct {float x0,z0,x1,z1;unsigned valid;} SurfaceBounds;
extern const SurfaceTriangle surface_triangles[3434];
extern const SurfaceTriangle bridge_triangles[20];
extern const uint32_t surface_offsets[6401];
extern const uint16_t surface_indices[30176];
extern const SurfaceBounds surface_bounds[32];

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error packed assets require a little-endian target
#endif
_Static_assert(sizeof(SurfaceTriangle)==36,"packed SurfaceTriangle layout");
_Static_assert(sizeof(uint32_t)==4,"packed uint32_t layout");
_Static_assert(sizeof(uint16_t)==2,"packed uint16_t layout");
_Static_assert(sizeof(SurfaceBounds)==20,"packed SurfaceBounds layout");
