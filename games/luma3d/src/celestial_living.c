#include "l3_celestial_living.h"
#include <math.h>

/* Deterministic presentation motion.  Every value is a bounded sum of sines
 * of elapsed seconds: there is no RNG, state, integration, table lookup or
 * modulo wrap, so animation is continuous and repeatable over elapsed game time.  The golden-angle phase keeps the eight fireflies and
 * nine ferns from pulsing or bending in lockstep. */
#define L3_CELESTIAL_GOLDEN 2.39996323f

L3CelestialWind l3_celestial_wind(float seconds, unsigned plant) {
    const float phase = (float)plant * L3_CELESTIAL_GOLDEN;
    L3CelestialWind wind;
    /* Horizontal displacement per metre of local height.  The sum of the
     * absolute amplitudes is 0.21 on X and 0.20 on Z, inside the 0.22
     * contract. The renderer applies displacement relative to the authored
     * root at local Y=.05, keeping that row fixed while leaf tips sway. */
    wind.x = 0.16f * sinf(seconds * 0.65f + phase)
           + 0.05f * sinf(seconds * 1.30f + phase * 1.7f + 0.7f);
    wind.z = 0.15f * sinf(seconds * 0.57f + phase * 1.3f + 2.1f)
           + 0.05f * sinf(seconds * 1.21f + phase * 0.7f + 4.0f);
    return wind;
}

L3CelestialFirefly l3_celestial_firefly(float seconds, unsigned index) {
    /* Eight distinct bases on/near the looped visible paths.  Each drift
     * term below is under half a metre, so all sampled positions stay inside
     * X 255..270 and Z 6..24 while remaining separated and near a path. */
    static const float base[L3_CELESTIAL_FIREFLIES][2] = {
        {257.5f, 12.0f}, {258.5f, 8.0f}, {261.0f, 7.0f}, {263.8f, 9.0f},
        {266.0f, 12.5f}, {267.5f, 16.0f}, {266.0f, 21.0f}, {262.5f, 22.6f}
    };
    const float phase = (float)index * L3_CELESTIAL_GOLDEN;
    L3CelestialFirefly fly;

    /* Different rates per index spread the phases further over time.  The
     * drift amplitude is <=0.47 m, the pure horizontal rate is <=0.34 m/s,
     * and the terrain-relative vertical rate is <=0.34 m/s; sampled 3D speed
     * stays far below the 2 m/s limit. */
    fly.x = base[index][0]
          + 0.37f * sinf(seconds * (0.30f + 0.012f * (float)index) + phase)
          + 0.10f * sinf(seconds * (0.70f + 0.016f * (float)index) + phase * 1.9f + 1.1f);
    fly.z = base[index][1]
          + 0.37f * sinf(seconds * (0.27f + 0.014f * (float)index) + phase * 1.3f + 2.4f)
          + 0.10f * sinf(seconds * (0.64f + 0.018f * (float)index) + phase * 0.7f + 4.2f);

    /* Y is metres ABOVE the queried terrain, not sea level.  The 0.45 m
     * travel keeps every sample inside 0.6..2.2 m above the ground. */
    fly.y = 1.35f
          + 0.36f * sinf(seconds * (0.50f + 0.009f * (float)index) + phase * 1.7f + 0.3f)
          + 0.09f * sinf(seconds * (1.00f + 0.014f * (float)index) + phase * 0.6f + 2.8f);

    /* Radius is the half-width of the additive camera-facing quad.  The
     * 0.065 m swing is inside 0.10..0.28 m and changes at <0.10 m/s. */
    fly.radius = 0.19f
               + 0.050f * sinf(seconds * (0.90f + 0.020f * (float)index) + phase * 1.6f + 0.9f)
               + 0.015f * sinf(seconds * (1.80f + 0.030f * (float)index) + phase * 0.5f + 3.7f);

    /* Keep the glow as one continuous float until the single final
     * quantization.  The 82-unit swing stays inside 48..224 and its maximum
     * rate is about 90 units/s, well under the 160/s contract. */
    const float glow = 136.0f
                     + 74.0f * sinf(seconds * (0.80f + 0.028f * (float)index) + phase * 1.1f + 0.2f)
                     + 8.0f * sinf(seconds * (1.90f + 0.020f * (float)index) + phase * 0.6f + 2.2f);
    fly.alpha = (unsigned)(glow + 0.5f);
    return fly;
}
