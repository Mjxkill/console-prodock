#ifndef L3_CELESTIAL_LIVING_H
#define L3_CELESTIAL_LIVING_H
/* Presentation only. Time is finite elapsed seconds >= 0; plant is 0..8,
 * firefly is 0..7. Pure deterministic functions, no game state or allocation.
 * Wind is horizontal displacement per metre above the rooted plant base.
 * Firefly x/z are world metres; y is metres ABOVE queried terrain, not sea level.
 * Radius is half-width of an additive camera-facing quad in world metres.
 * Alpha uses the existing GPU 0..256 material range. */
#define L3_CELESTIAL_FIREFLIES 8U
typedef struct { float x, z; } L3CelestialWind;
typedef struct { float x, y, z, radius; unsigned alpha; } L3CelestialFirefly;
L3CelestialWind l3_celestial_wind(float seconds, unsigned plant);
L3CelestialFirefly l3_celestial_firefly(float seconds, unsigned index);
#endif
