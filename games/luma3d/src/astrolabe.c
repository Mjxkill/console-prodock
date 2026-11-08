/*
 * L3 astrolabe: pure, deterministic quest state machine and 16-byte codec.
 *
 * This file deliberately has no game, clock, heap, or filesystem coupling.
 * All state lives in the caller-supplied L3Astrolabe object.
 */
#include "l3_astrolabe.h"

#include <string.h>

/* Codec layout: exactly four little-endian 32-bit words.
 *
 *   offset 0   magic word, bytes "AST1" in LE order
 *   offset 4   flags word: bit0 invited, bits1..3 clue bits, bit4 claimed
 *   offset 8   rotations word: bits0..1 lens0, bits2..3 lens1, bits4..5 lens2
 *   offset 12  failed_claims word
 *
 * Every bit above the documented fields in the flags and rotations words is
 * reserved and must be zero. The magic word is compared as a whole so that
 * any change to its four bytes is rejected.
 */
enum {
    L3_FLAGS_OFFSET = 4,
    L3_ROTATION_OFFSET = 8,
    L3_FAILED_OFFSET = 12,
    L3_WORD_BYTES = 4,
    L3_MAGIC = 0x31545341u, /* "AST1" as little-endian bytes. */

    L3_FLAG_INVITED = 0x01u,
    L3_FLAG_CLAIMED = 0x10u,
    L3_FLAG_MASK = 0x1Fu,
    L3_ALL_CLUES = 0x07u,

    L3_ROTATION_MASK = 0x3Fu,
    L3_LENS_MASK = 0x03u
};

/* Load one little-endian 32-bit word. */
static uint32_t load_le32(const unsigned char *p)
{
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Store one little-endian 32-bit word. */
static void store_le32(unsigned char *p, uint32_t value)
{
    p[0] = (unsigned char)(value & 0xFFu);
    p[1] = (unsigned char)((value >> 8) & 0xFFu);
    p[2] = (unsigned char)((value >> 16) & 0xFFu);
    p[3] = (unsigned char)((value >> 24) & 0xFFu);
}

/* True when every lens sits at its desired position. This is the narrow
 * geometric test; callers also require the state to be valid. */
static int lens_aligned(const L3Astrolabe *state)
{
    return state->lens[0] == 1u && state->lens[1] == 2u &&
           state->lens[2] == 3u;
}

void l3_astrolabe_reset(L3Astrolabe *state)
{
    if (state == NULL) {
        return;
    }

    /* A fully zeroed object is the canonical fresh quest state. */
    memset(state, 0, sizeof *state);
}

int l3_astrolabe_valid(const L3Astrolabe *state)
{
    unsigned i;
    unsigned any_lens;

    if (state == NULL) {
        return 0;
    }
    if (state->invited > 1u || state->clues > L3_ALL_CLUES ||
        state->claimed > 1u) {
        return 0;
    }
    for (i = 0; i < 3u; ++i) {
        if (state->lens[i] > L3_LENS_MASK) {
            return 0;
        }
    }

    /* Reachable-state invariant: a nonzero rotations word requires both the
     * invitation and all three clues. No legal engine transition can leave a
     * rotated lens without those prerequisites, so such a state is invalid. */
    any_lens = state->lens[0] | state->lens[1] | state->lens[2];
    if (any_lens != 0u &&
        (state->invited == 0u || state->clues != L3_ALL_CLUES)) {
        return 0;
    }

    /* A claimed quest can only have been produced by a correct CLAIM, so it
     * must carry the invitation, all clues, and the aligned solution. */
    if (state->claimed != 0u) {
        if (state->invited == 0u || state->clues != L3_ALL_CLUES ||
            !lens_aligned(state)) {
            return 0;
        }
    }
    return 1;
}

int l3_astrolabe_aligned(const L3Astrolabe *state)
{
    /* Any invalid state, including a null header, is never aligned. */
    return state != NULL && l3_astrolabe_valid(state) && lens_aligned(state);
}

int l3_astrolabe_apply(L3Astrolabe *state, unsigned action)
{
    if (state == NULL || !l3_astrolabe_valid(state)) {
        return L3_ASTRO_INVALID;
    }
    if (action > (unsigned)L3_ASTRO_CLAIM) {
        return L3_ASTRO_INVALID;
    }

    /* Claiming completes the quest; every valid action is then a no-op. */
    if (state->claimed != 0u) {
        return 0;
    }

    switch (action) {
    case L3_ASTRO_INVITE:
        if (state->invited != 0u) {
            return 0;
        }
        state->invited = 1u;
        return L3_ASTRO_CHANGED;

    case L3_ASTRO_CLUE0:
    case L3_ASTRO_CLUE1:
    case L3_ASTRO_CLUE2: {
        unsigned bit = 1u << (action - (unsigned)L3_ASTRO_CLUE0);
        if ((state->clues & bit) != 0u) {
            return 0;
        }
        state->clues |= bit;
        return L3_ASTRO_CHANGED;
    }

    case L3_ASTRO_TURN0:
    case L3_ASTRO_TURN1:
    case L3_ASTRO_TURN2: {
        unsigned lens = action - (unsigned)L3_ASTRO_TURN0;
        unsigned next = (lens + 1u) % 3u;
        int was_aligned;
        int now_aligned;
        int result;

        /* Missing invitation or clues rejects the turn without any change. */
        if (state->invited == 0u || state->clues != L3_ALL_CLUES) {
            return L3_ASTRO_DENIED;
        }

        was_aligned = lens_aligned(state);
        state->lens[lens] = (state->lens[lens] + 1u) & L3_LENS_MASK;
        state->lens[next] = (state->lens[next] + 1u) & L3_LENS_MASK;
        now_aligned = lens_aligned(state);

        result = L3_ASTRO_CHANGED;
        if (!was_aligned && now_aligned) {
            result |= L3_ASTRO_SOLVED;
        }
        return result;
    }

    case L3_ASTRO_CLAIM:
        /* A correct claim is possible only with every prerequisite present. */
        if (state->invited != 0u && state->clues == L3_ALL_CLUES &&
            lens_aligned(state)) {
            state->claimed = 1u;
            return L3_ASTRO_CHANGED | L3_ASTRO_REWARD;
        }

        /* An incorrect claim saturates its diagnostic counter. */
        if (state->failed_claims != UINT32_MAX) {
            ++state->failed_claims;
            return L3_ASTRO_DENIED | L3_ASTRO_CHANGED;
        }
        return L3_ASTRO_DENIED;

    default:
        return L3_ASTRO_INVALID;
    }
}

size_t l3_astrolabe_encode(const L3Astrolabe *state, unsigned char *out,
                           size_t out_size)
{
    unsigned char bytes[L3_ASTRO_SAVE_BYTES];
    uint32_t flags;
    uint32_t rotation;

    if (state == NULL || out == NULL ||
        out_size < (size_t)L3_ASTRO_SAVE_BYTES ||
        !l3_astrolabe_valid(state)) {
        return 0;
    }

    flags = (uint32_t)(state->invited != 0u ? L3_FLAG_INVITED : 0u) |
            (uint32_t)((state->clues & L3_ALL_CLUES) << 1) |
            (uint32_t)(state->claimed != 0u ? L3_FLAG_CLAIMED : 0u);
    rotation = (uint32_t)(state->lens[0] & L3_LENS_MASK) |
               (uint32_t)((state->lens[1] & L3_LENS_MASK) << 2) |
               (uint32_t)((state->lens[2] & L3_LENS_MASK) << 4);

    store_le32(&bytes[0], (uint32_t)L3_MAGIC);
    store_le32(&bytes[L3_FLAGS_OFFSET], flags);
    store_le32(&bytes[L3_ROTATION_OFFSET], rotation);
    store_le32(&bytes[L3_FAILED_OFFSET], state->failed_claims);

    /* Commit only after every check and every byte has been prepared. */
    memcpy(out, bytes, L3_ASTRO_SAVE_BYTES);
    return (size_t)L3_ASTRO_SAVE_BYTES;
}

int l3_astrolabe_decode(L3Astrolabe *state, const unsigned char *in,
                        size_t in_size)
{
    L3Astrolabe decoded;
    uint32_t magic;
    uint32_t flags;
    uint32_t rotation;

    if (state == NULL || in == NULL ||
        in_size != (size_t)L3_ASTRO_SAVE_BYTES) {
        return 0;
    }

    magic = load_le32(&in[0]);
    if (magic != (uint32_t)L3_MAGIC) {
        return 0;
    }

    flags = load_le32(&in[L3_FLAGS_OFFSET]);
    rotation = load_le32(&in[L3_ROTATION_OFFSET]);
    /* Any nonzero upper bit of either word is an invalid encoding. */
    if ((flags & ~(uint32_t)L3_FLAG_MASK) != 0u ||
        (rotation & ~(uint32_t)L3_ROTATION_MASK) != 0u) {
        return 0;
    }

    decoded.invited = (flags & L3_FLAG_INVITED) != 0u ? 1u : 0u;
    decoded.clues = (flags >> 1) & L3_ALL_CLUES;
    decoded.claimed = (flags & L3_FLAG_CLAIMED) != 0u ? 1u : 0u;
    decoded.lens[0] = rotation & L3_LENS_MASK;
    decoded.lens[1] = (rotation >> 2) & L3_LENS_MASK;
    decoded.lens[2] = (rotation >> 4) & L3_LENS_MASK;
    decoded.failed_claims = load_le32(&in[L3_FAILED_OFFSET]);

    /* Reject impossible states before touching the caller's object. */
    if (!l3_astrolabe_valid(&decoded)) {
        return 0;
    }

    *state = decoded;
    return 1;
}
