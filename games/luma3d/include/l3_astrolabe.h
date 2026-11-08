#ifndef L3_ASTROLABE_H
#define L3_ASTROLABE_H
#include <stddef.h>
#include <stdint.h>
/* Pure quest state: no game, clock, graphics, heap or filesystem dependency. */
typedef struct {
    unsigned invited, clues, lens[3], claimed;
    uint32_t failed_claims;
} L3Astrolabe;
enum { L3_ASTRO_INVITE, L3_ASTRO_CLUE0, L3_ASTRO_CLUE1, L3_ASTRO_CLUE2,
       L3_ASTRO_TURN0, L3_ASTRO_TURN1, L3_ASTRO_TURN2, L3_ASTRO_CLAIM };
enum { L3_ASTRO_CHANGED=1, L3_ASTRO_SOLVED=2, L3_ASTRO_REWARD=4,
       L3_ASTRO_DENIED=8, L3_ASTRO_INVALID=-1, L3_ASTRO_SAVE_BYTES=16 };
/* Null reset is a no-op; all other null/invalid inputs fail without mutation. */
void l3_astrolabe_reset(L3Astrolabe *);
/* Nonzero lenses also require invitation and all clues (reachable-state invariant). */
int l3_astrolabe_valid(const L3Astrolabe *);
/* Desired lens positions are [1,2,3], modulo four. A lens advances itself and
 * the next cyclic lens. Reading clues and inviting are idempotent. */
int l3_astrolabe_aligned(const L3Astrolabe *);
/* INVITE and CLUE actions may happen in any order. TURN actions require
 * invitation and all three clues. Once claimed, all valid actions are no-ops.
 * An incorrect CLAIM increments failed_claims, saturating at UINT32_MAX;
 * it returns DENIED plus CHANGED iff that counter changed. A correct CLAIM
 * requires invitation, all clues, and alignment, and grants reward once.
 * SOLVED is emitted only on a TURN transition from unaligned to aligned. */
int l3_astrolabe_apply(L3Astrolabe *,unsigned action);
/* Exact 16-byte LE codec: magic AST1, flags(invited bit0, clues bits1..3,
 * claimed bit4), lens rotations at bits0..5 (2 per lens), failed_claims.
 * These are four 32-bit words at offsets 0, 4, 8, 12 respectively.
 * Other flag/rotation bits must be zero. Caller owns integrity/authentication.
 * Encode returns 16 or 0 and does not write on failure; decode is transactional.
 * Decode requires exactly 16 bytes. Existing outer game-save CRC protects it. */
size_t l3_astrolabe_encode(const L3Astrolabe *,unsigned char *,size_t);
int l3_astrolabe_decode(L3Astrolabe *,const unsigned char *,size_t);
#endif
