/* Continuous world-space presentation; bounds are contract limits, not a
 * duplicate of the sine implementation. Host UBSan, not hardware FPS. */
#include "l3_celestial_living.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
int main(void) {
  float moved=0,lit=0;
  for(unsigned i=0;i<8;i++)for(unsigned k=0;k<3600;k++) {
    float t=k/60.f; L3CelestialFirefly a=l3_celestial_firefly(t,i);
    L3CelestialFirefly b=l3_celestial_firefly(t+1.f/60,i);
    L3CelestialFirefly repeat=l3_celestial_firefly(t,i);
    assert(a.x==repeat.x&&a.y==repeat.y&&a.z==repeat.z&&a.radius==repeat.radius&&a.alpha==repeat.alpha);
    assert(isfinite(a.x)&&isfinite(a.y)&&isfinite(a.z)&&isfinite(a.radius));
    assert(a.x>=255&&a.x<=270&&a.z>=6&&a.z<=24&&a.y>=.6f&&a.y<=2.2f);
    assert(a.radius>=.1f&&a.radius<=.28f&&a.alpha>=48&&a.alpha<=224);
    float d=hypotf(hypotf(a.x-b.x,a.z-b.z),a.y-b.y);
    assert(d<2.f/60+.0001f); assert(fabsf(a.radius-b.radius)<.3f/60+.0001f);
    assert(abs((int)a.alpha-(int)b.alpha)<=4); moved+=d;lit+=a.alpha!=b.alpha;
  }
  /* All nine plants are independent of the eight-firefly array contract. */
  for(unsigned i=0;i<9;i++)for(unsigned k=0;k<3600;k++) {
    L3CelestialWind w=l3_celestial_wind(k/60.f,i);
    assert(isfinite(w.x)&&isfinite(w.z)&&fabsf(w.x)<=.22f&&fabsf(w.z)<=.22f);
  }
  assert(moved>1&&lit>100);puts("motion bounds and continuity PASS");return 0;
}
