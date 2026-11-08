#ifndef LUMA3D_CELESTIAL_H
#define LUMA3D_CELESTIAL_H
#include "luma3d_game.h"
/* The new district lives inside Amber's existing physical heightfield. All
 * sites below are shared by interaction, collision and hardware rendering. */
enum { L3_CELESTIAL_FIRST=100, L3_CELESTIAL_SITES=8 };
extern const float l3_celestial_trees[3][3]; /* x,z,uniform scale */
L3Vec3 l3_celestial_site(const L3Game *,unsigned);
int l3_celestial_in_zone(const L3Game *);
int l3_celestial_nearest(const L3Game *,float *distance);
int l3_celestial_interact(L3Game *,unsigned);
int l3_celestial_blocked(const L3Game *,float,float,float,float,float);
const char *l3_celestial_objective(const L3Game *);
const char *l3_celestial_prompt(const L3Game *,unsigned);
/* A separate fresh demo checkpoint, never a save-game mutation. Following
 * inputs use normal l3_game_step movement; no runtime teleport/path overrides. */
typedef struct { unsigned active, stage, presses, failed; float pause, elapsed; } L3CelestialDemo;
int l3_celestial_demo_begin(L3Game *,L3CelestialDemo *);
int l3_celestial_demo_input(const L3Game *,L3CelestialDemo *,L3Input *,float);
#endif
