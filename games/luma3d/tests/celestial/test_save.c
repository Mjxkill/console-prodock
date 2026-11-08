/*
 * Adversarial save-format tests for the V8 astrolabe tail.
 *
 * These tests use the real game, progress and astrolabe implementations. The
 * world is a deliberately minimal flat rectangle with four stable collectible
 * IDs; no renderer, platform code or hardware is involved. Fixture CRC updates
 * are allowed so structurally valid adversarial files can reach the nested
 * astrolabe decoder instead of being rejected by the outer checksum first.
 *
 * Every rejected load is checked against a byte-for-byte snapshot of the whole
 * L3Game so a partial mutation cannot be hidden by the error return.
 */
#include "luma3d_progress.h"
#include "luma3d_garden.h"
#include "l3_astrolabe.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    TEST_CAMPAIGN = 0x56384131u, /* arbitrary nonzero campaign ID */
    TEST_COUNT = 4,
    TEST_HEADER = 24,
    TEST_STATE_WORDS = 20,
    TEST_RECORD_BYTES = 8,
    TEST_EXT_BYTES = 96,
    TEST_GARDEN_BYTES = 12
};

static unsigned failures;

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        ++failures; \
    } \
} while (0)

static float flat_height(void *context, float x, float z)
{
    (void)context;
    (void)x;
    (void)z;
    return 0.0f;
}

static const L3Vec3 test_route[] = {
    {28.0f, 0.0f, 126.0f},
    {40.0f, 0.0f, 110.0f},
    {60.0f, 0.0f, 96.0f}
};

static const L3Vec3 test_collectibles[] = {
    {31.0f, 0.0f, 121.0f},
    {35.0f, 0.0f, 117.0f},
    {39.0f, 0.0f, 113.0f},
    {43.0f, 0.0f, 109.0f}
};

static const uint32_t test_ids[TEST_COUNT] = {
    0x1001u, 0x1002u, 0x1003u, 0x1004u
};

static L3World make_world(void)
{
    L3World w;
    memset(&w, 0, sizeof w);
    w.context = NULL;
    w.height = flat_height;
    w.min_x = 0.0f;
    w.max_x = 160.0f;
    w.min_z = 0.0f;
    w.max_z = 160.0f;
    w.spawn = (L3Vec3){28.0f, 0.0f, 126.0f};
    w.spawn_yaw = 0.0f;
    w.route = test_route;
    w.route_count = (uint32_t)(sizeof test_route / sizeof *test_route);
    w.collectibles = test_collectibles;
    w.collectible_count = TEST_COUNT;
    w.goal = (L3Vec3){150.0f, 0.0f, 10.0f};
    w.goal_radius = 2.5f;
    return w;
}

static L3ProgressSchema make_schema(unsigned version)
{
    L3ProgressSchema s;
    s.campaign_id = TEST_CAMPAIGN;
    s.version = version;
    s.count = TEST_COUNT;
    s.collectible_ids = test_ids;
    return s;
}

static void make_game(L3Game *g)
{
    L3World w = make_world();
    memset(g, 0, sizeof *g);
    CHECK(l3_game_init(g, &w, 0) == 1);
    CHECK(g->valid == 1);
    CHECK(g->world.collectible_count == TEST_COUNT);
}

static int encode_version(const L3Game *g, unsigned version,
                          unsigned char *out, size_t cap, size_t *size)
{
    L3ProgressSchema s = make_schema(version);
    *size = 0;
    return l3_progress_encode(g, &s, out, cap, size);
}

static int decode_version(L3Game *g, unsigned version,
                          const unsigned char *in, size_t size)
{
    L3ProgressSchema s = make_schema(version);
    return l3_progress_decode(g, &s, in, size);
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(unsigned char *p, uint32_t value)
{
    unsigned i;
    for (i = 0; i < 4; ++i)
        p[i] = (unsigned char)(value >> (8u * i));
}

static uint32_t crc32_bytes(const unsigned char *p, size_t n)
{
    uint32_t c = ~0u;
    size_t i;
    for (i = 0; i < n; ++i) {
        unsigned b;
        c ^= p[i];
        for (b = 0; b < 8; ++b)
            c = (c >> 1) ^ (0xedb88320u & (uint32_t)-(int32_t)(c & 1u));
    }
    return ~c;
}

/* Recompute the outer CRC after a fixture deliberately changes saved fields.
 * This forces the load path past the checksum and into the nested validator. */
static void refresh_outer_crc(unsigned char *b, size_t n)
{
    if (n >= TEST_HEADER)
        put32(b + 20, crc32_bytes(b + TEST_HEADER, n - TEST_HEADER));
}

static size_t state_base(void)
{
    return (size_t)TEST_HEADER + (size_t)TEST_STATE_WORDS * 4u +
           (size_t)TEST_COUNT * TEST_RECORD_BYTES;
}

/* V8 layout: extension header, activity codec, 12-byte garden tail, astrolabe. */
static size_t v8_tail_offset(const unsigned char *b, size_t n)
{
    size_t base = state_base();
    size_t codec = get32(b + base + 4u);
    size_t tail = base + TEST_EXT_BYTES + codec;
    CHECK(tail + TEST_GARDEN_BYTES + L3_ASTRO_SAVE_BYTES == n);
    return tail;
}

static size_t v7_tail_offset(const unsigned char *b, size_t n)
{
    size_t base = state_base();
    size_t codec = get32(b + base + 4u);
    size_t tail = base + TEST_EXT_BYTES + codec;
    CHECK(tail + TEST_GARDEN_BYTES == n);
    return tail;
}

static void check_astro_fresh(const L3Astrolabe *a)
{
    CHECK(a->invited == 0u);
    CHECK(a->clues == 0u);
    CHECK(a->lens[0] == 0u);
    CHECK(a->lens[1] == 0u);
    CHECK(a->lens[2] == 0u);
    CHECK(a->claimed == 0u);
    CHECK(a->failed_claims == 0u);
    CHECK(l3_astrolabe_valid(a) == 1);
}

static void check_astro_equal(const L3Astrolabe *a, const L3Astrolabe *b)
{
    CHECK(a->invited == b->invited);
    CHECK(a->clues == b->clues);
    CHECK(a->lens[0] == b->lens[0]);
    CHECK(a->lens[1] == b->lens[1]);
    CHECK(a->lens[2] == b->lens[2]);
    CHECK(a->claimed == b->claimed);
    CHECK(a->failed_claims == b->failed_claims);
}

/* A valid, reachable, non-completed state: invited, all clues and one turn,
 * followed by three refused claims. Its lenses are [1,1,0], not aligned. */
static void make_partial_state(L3Game *g)
{
    l3_astrolabe_reset(&g->celestial);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_INVITE) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLUE0) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLUE1) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLUE2) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_TURN0) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLAIM) ==
          (L3_ASTRO_DENIED | L3_ASTRO_CHANGED));
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLAIM) ==
          (L3_ASTRO_DENIED | L3_ASTRO_CHANGED));
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLAIM) ==
          (L3_ASTRO_DENIED | L3_ASTRO_CHANGED));
    CHECK(g->celestial.failed_claims == 3u);
    CHECK(l3_astrolabe_valid(&g->celestial) == 1);
    CHECK(l3_astrolabe_aligned(&g->celestial) == 0);
}

/* A valid, reachable completed state with two refused claims, aligned lenses
 * and a successful claim. This exercises every bit of the V8 tail word. */
static void make_completed_state(L3Game *g)
{
    l3_astrolabe_reset(&g->celestial);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_INVITE) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLUE0) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLUE1) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLUE2) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLAIM) ==
          (L3_ASTRO_DENIED | L3_ASTRO_CHANGED));
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLAIM) ==
          (L3_ASTRO_DENIED | L3_ASTRO_CHANGED));
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_TURN1) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_TURN1) ==
          L3_ASTRO_CHANGED);
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_TURN2) ==
          (L3_ASTRO_CHANGED | L3_ASTRO_SOLVED));
    CHECK(l3_astrolabe_apply(&g->celestial, L3_ASTRO_CLAIM) ==
          (L3_ASTRO_CHANGED | L3_ASTRO_REWARD));
    CHECK(g->celestial.failed_claims == 2u);
    CHECK(g->celestial.claimed == 1u);
    CHECK(l3_astrolabe_valid(&g->celestial) == 1);
    CHECK(l3_astrolabe_aligned(&g->celestial) == 1);
}

/* Assert one rejected load and that it left every byte of the game untouched. */
static void expect_reject(const L3Game *pristine, const L3ProgressSchema *s,
                          const unsigned char *b, size_t n, const char *what)
{
    L3Game work = *pristine;
    int r = l3_progress_decode(&work, s, b, n);
    if (r != L3_PROGRESS_INVALID) {
        fprintf(stderr, "FAIL %s (len %zu): decode returned %d, expected %d\n",
                what, n, r, L3_PROGRESS_INVALID);
        ++failures;
    }
    if (memcmp(&work, pristine, sizeof work) != 0) {
        fprintf(stderr, "FAIL %s (len %zu): rejected load mutated L3Game\n",
                what, n);
        ++failures;
    }
}

static void expect_reject_version(const L3Game *pristine, unsigned version,
                                  const unsigned char *b, size_t n,
                                  const char *what)
{
    L3ProgressSchema s = make_schema(version);
    expect_reject(pristine, &s, b, n, what);
}

/* Direct astrolabe words are the four words copied into the V8 save tail at
 * tail+12/tail+16/tail+20/tail+24 (or 0/4/8/12 relative to the astrolabe). */
static void test_astrolabe_word_offsets(void)
{
    L3Astrolabe a;
    unsigned char words[L3_ASTRO_SAVE_BYTES];
    size_t z;

    l3_astrolabe_reset(&a);
    a.invited = 1u;
    a.clues = 7u;
    a.lens[0] = 1u;
    a.lens[1] = 2u;
    a.lens[2] = 3u;
    a.claimed = 1u;
    a.failed_claims = 0x01020304u;
    CHECK(l3_astrolabe_valid(&a) == 1);
    memset(words, 0xA5, sizeof words);
    z = l3_astrolabe_encode(&a, words, sizeof words);
    CHECK(z == L3_ASTRO_SAVE_BYTES);
    CHECK(get32(words + 0) == 0x31545341u); /* "AST1" */
    CHECK(get32(words + 4) == 0x1Fu);       /* invited, clues, claimed */
    CHECK(get32(words + 8) == 0x39u);       /* lenses 1,2,3 */
    CHECK(get32(words + 12) == 0x01020304u);/* failed_claims */
}

/* Fresh V8 must round-trip and expose the complete V7 garden tail followed by
 * the V8 astrolabe tail at the documented word offsets. */
static void test_fresh_v8_round_trip_and_tail(void)
{
    L3Game g, decoded;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    unsigned char b2[L3_PROGRESS_MAX_BYTES];
    size_t n = 0, n2 = 0, tail;

    make_game(&g);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    CHECK(n > 0 && n <= L3_PROGRESS_MAX_BYTES);
    CHECK(get32(b + 8) == (uint32_t)n);
    CHECK(get32(b + 16) == 8u);
    CHECK(get32(b + 20) == crc32_bytes(b + TEST_HEADER, n - TEST_HEADER));

    tail = v8_tail_offset(b, n);
    CHECK(get32(b + tail + 0) == 0x37445247u); /* garden record "GRD7" */
    CHECK(get32(b + tail + 4) == 0u);          /* fresh garden flags */
    CHECK(get32(b + tail + 8) == 0u);          /* reserved garden word */
    CHECK(get32(b + tail + 12) == 0x31545341u);/* astrolabe record "AST1" */
    CHECK(get32(b + tail + 16) == 0u);         /* fresh astrolabe flags */
    CHECK(get32(b + tail + 20) == 0u);         /* fresh rotations */
    CHECK(get32(b + tail + 24) == 0u);         /* failed_claims */

    make_game(&decoded);
    CHECK(decode_version(&decoded, 8, b, n) == L3_PROGRESS_OK);
    check_astro_fresh(&decoded.celestial);

    /* A fresh V8 loaded and re-encoded must produce exactly the same file. */
    CHECK(encode_version(&decoded, 8, b2, sizeof b2, &n2) == L3_PROGRESS_OK);
    CHECK(n2 == n);
    CHECK(memcmp(b, b2, n) == 0);
}

/* A fresh V7 file has no astrolabe bytes. Loading it with the V8 schema must
 * succeed, clear any stale astrolabe in the destination, and re-encode as a
 * V8 file with a canonical fresh astrolabe tail. */
static void test_fresh_v7_through_v8_schema(void)
{
    L3Game g, target, decoded;
    unsigned char b7[L3_PROGRESS_MAX_BYTES];
    unsigned char b8[L3_PROGRESS_MAX_BYTES];
    unsigned char b8_fresh[L3_PROGRESS_MAX_BYTES];
    size_t n7 = 0, n8 = 0, nfresh = 0, tail7, tail8;

    make_game(&g);
    CHECK(encode_version(&g, 7, b7, sizeof b7, &n7) == L3_PROGRESS_OK);
    CHECK(get32(b7 + 16) == 7u);
    tail7 = v7_tail_offset(b7, n7);
    CHECK(get32(b7 + tail7 + 0) == 0x37445247u);
    CHECK(get32(b7 + tail7 + 4) == 0u);
    CHECK(get32(b7 + tail7 + 8) == 0u);

    /* Poison the destination with a valid nonempty quest. V7 has no astrolabe
     * record, so the V8 reader must reset it rather than preserve stale state. */
    make_game(&target);
    make_partial_state(&target);
    CHECK(decode_version(&target, 8, b7, n7) == L3_PROGRESS_OK);
    check_astro_fresh(&target.celestial);

    CHECK(encode_version(&target, 8, b8, sizeof b8, &n8) == L3_PROGRESS_OK);
    CHECK(n8 == n7 + L3_ASTRO_SAVE_BYTES);
    tail8 = v8_tail_offset(b8, n8);
    CHECK(get32(b8 + tail8 + 12) == 0x31545341u);
    CHECK(get32(b8 + tail8 + 16) == 0u);
    CHECK(get32(b8 + tail8 + 20) == 0u);
    CHECK(get32(b8 + tail8 + 24) == 0u);

    /* The V7-derived V8 file is byte-identical to a directly fresh V8 file. */
    make_game(&g);
    CHECK(encode_version(&g, 8, b8_fresh, sizeof b8_fresh, &nfresh) ==
          L3_PROGRESS_OK);
    CHECK(nfresh == n8);
    CHECK(memcmp(b8, b8_fresh, n8) == 0);

    make_game(&decoded);
    CHECK(decode_version(&decoded, 8, b8, n8) == L3_PROGRESS_OK);
    check_astro_fresh(&decoded.celestial);
}

/* Partial and completed astrolabe states must survive the complete save path
 * with every field, including lens rotations and failed_claims, intact. */
static void test_partial_and_completed_round_trip(void)
{
    L3Game g, decoded;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    size_t n, tail;

    make_game(&g);
    make_partial_state(&g);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    tail = v8_tail_offset(b, n);
    CHECK(get32(b + tail + 12) == 0x31545341u);
    CHECK(get32(b + tail + 16) == 0x0Fu); /* invited + all clues */
    CHECK(get32(b + tail + 20) == 0x05u); /* lenses [1,1,0] */
    CHECK(get32(b + tail + 24) == 3u);    /* three refused claims */
    make_game(&decoded);
    CHECK(decode_version(&decoded, 8, b, n) == L3_PROGRESS_OK);
    check_astro_equal(&g.celestial, &decoded.celestial);
    CHECK(decoded.celestial.claimed == 0u);
    CHECK(l3_astrolabe_aligned(&decoded.celestial) == 0);

    make_game(&g);
    make_completed_state(&g);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    tail = v8_tail_offset(b, n);
    CHECK(get32(b + tail + 12) == 0x31545341u);
    CHECK(get32(b + tail + 16) == 0x1Fu); /* invited, clues and claimed */
    CHECK(get32(b + tail + 20) == 0x39u); /* lenses [1,2,3] */
    CHECK(get32(b + tail + 24) == 2u);    /* refused claims before success */
    make_game(&decoded);
    CHECK(decode_version(&decoded, 8, b, n) == L3_PROGRESS_OK);
    check_astro_equal(&g.celestial, &decoded.celestial);
    CHECK(decoded.celestial.claimed == 1u);
    CHECK(l3_astrolabe_aligned(&decoded.celestial) == 1);
}

/* The failed_claims word must be retained exactly for every 32-bit value,
 * including the saturation value UINT32_MAX. Both a non-completed and a
 * completed quest are used so the counter is independent of the other flags. */
static void test_failed_claims_retention(void)
{
    static const uint32_t values[] = {
        0u, 1u, 2u, 17u, 0x7fffffffu, 0x80000000u,
        UINT32_MAX - 1u, UINT32_MAX
    };
    size_t i;

    for (i = 0; i < sizeof values / sizeof *values; ++i) {
        L3Game g, decoded;
        unsigned char b[L3_PROGRESS_MAX_BYTES];
        size_t n, tail;

        make_game(&g);
        make_partial_state(&g);
        g.celestial.failed_claims = values[i];
        CHECK(l3_astrolabe_valid(&g.celestial) == 1);
        CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
        tail = v8_tail_offset(b, n);
        CHECK(get32(b + tail + 24) == values[i]);
        make_game(&decoded);
        CHECK(decode_version(&decoded, 8, b, n) == L3_PROGRESS_OK);
        CHECK(decoded.celestial.failed_claims == values[i]);
        check_astro_equal(&g.celestial, &decoded.celestial);

        make_game(&g);
        make_completed_state(&g);
        g.celestial.failed_claims = values[i];
        CHECK(l3_astrolabe_valid(&g.celestial) == 1);
        CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
        tail = v8_tail_offset(b, n);
        CHECK(get32(b + tail + 24) == values[i]);
        make_game(&decoded);
        CHECK(decode_version(&decoded, 8, b, n) == L3_PROGRESS_OK);
        CHECK(decoded.celestial.failed_claims == values[i]);
        check_astro_equal(&g.celestial, &decoded.celestial);
    }

    /* The engine saturates a refused claim at UINT32_MAX and the save keeps
     * that exact saturation value rather than wrapping to zero. */
    {
        L3Game g, decoded;
        unsigned char b[L3_PROGRESS_MAX_BYTES];
        size_t n, tail;

        make_game(&g);
        make_partial_state(&g);
        g.celestial.failed_claims = UINT32_MAX;
        CHECK(l3_astrolabe_apply(&g.celestial, L3_ASTRO_CLAIM) ==
              L3_ASTRO_DENIED);
        CHECK(g.celestial.failed_claims == UINT32_MAX);
        CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
        tail = v8_tail_offset(b, n);
        CHECK(get32(b + tail + 24) == UINT32_MAX);
        make_game(&decoded);
        CHECK(decode_version(&decoded, 8, b, n) == L3_PROGRESS_OK);
        CHECK(decoded.celestial.failed_claims == UINT32_MAX);
    }
}

/* A nonempty quest cannot be encoded as V7, and a V8 file containing one
 * cannot be read through a V7 schema. Fresh quests remain V7-compatible. */
static void test_downgrade_refusal(void)
{
    L3Game g, pristine;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    size_t n = 0;

    make_game(&g);
    make_partial_state(&g);
    CHECK(encode_version(&g, 7, b, sizeof b, &n) == L3_PROGRESS_INVALID);
    CHECK(encode_version(&g, 6, b, sizeof b, &n) == L3_PROGRESS_INVALID);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    pristine = g;
    expect_reject_version(&pristine, 7, b, n, "V8 partial loaded as V7");

    make_game(&g);
    make_completed_state(&g);
    CHECK(encode_version(&g, 7, b, sizeof b, &n) == L3_PROGRESS_INVALID);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    pristine = g;
    expect_reject_version(&pristine, 7, b, n, "V8 completed loaded as V7");

    /* A lone diagnostic counter still makes the quest nonempty. */
    make_game(&g);
    g.celestial.failed_claims = 1u;
    CHECK(encode_version(&g, 7, b, sizeof b, &n) == L3_PROGRESS_INVALID);

    /* The same rule for a merely invited, clue-free quest. */
    make_game(&g);
    CHECK(l3_astrolabe_apply(&g.celestial, L3_ASTRO_INVITE) ==
          L3_ASTRO_CHANGED);
    CHECK(encode_version(&g, 7, b, sizeof b, &n) == L3_PROGRESS_INVALID);
}

/* Unknown future versions must never be interpreted, even with a valid outer
 * CRC and a header size that exactly matches the supplied bytes. */
static void test_unknown_future_schema(void)
{
    L3Game g, pristine;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    unsigned char future[L3_PROGRESS_MAX_BYTES];
    size_t n = 0;

    make_game(&g);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);

    memcpy(future, b, n);
    put32(future + 16, 9u);
    refresh_outer_crc(future, n);
    pristine = g;
    expect_reject_version(&pristine, 8, future, n, "future version 9");

    memcpy(future, b, n);
    put32(future + 16, UINT32_MAX);
    refresh_outer_crc(future, n);
    expect_reject_version(&pristine, 8, future, n, "future version UINT32_MAX");

    /* The encoder also refuses a schema whose version is unknown. */
    CHECK(encode_version(&g, 9, future, sizeof future, &n) ==
          L3_PROGRESS_INVALID);
    CHECK(encode_version(&g, UINT32_MAX, future, sizeof future, &n) ==
          L3_PROGRESS_INVALID);
}

/* Every proper prefix of a valid record must be rejected transactionally.
 * Trailing bytes are rejected both raw and with a matching size field and
 * recomputed CRC, proving the parser is not merely relying on size mismatch. */
static void test_truncation_and_trailing(void)
{
    L3Game g, pristine;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    unsigned char b7[L3_PROGRESS_MAX_BYTES];
    unsigned char mut[L3_PROGRESS_MAX_BYTES + 2];
    size_t n = 0, n7 = 0, len;

    make_game(&g);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    pristine = g;
    for (len = 0; len < n; ++len)
        expect_reject_version(&pristine, 8, b, len, "V8 truncation");

    CHECK(encode_version(&g, 7, b7, sizeof b7, &n7) == L3_PROGRESS_OK);
    for (len = 0; len < n7; ++len)
        expect_reject_version(&pristine, 8, b7, len, "V7 truncation");

    /* Raw trailing byte: header size no longer matches the read length. */
    memcpy(mut, b, n);
    mut[n] = 0u;
    expect_reject_version(&pristine, 8, mut, n + 1u, "raw trailing byte");

    /* CRC-consistent trailing byte: the header size follows the longer read,
     * so only the exact nested record-length checks can reject it. */
    memcpy(mut, b, n);
    mut[n] = 0u;
    put32(mut + 8, (uint32_t)(n + 1u));
    refresh_outer_crc(mut, n + 1u);
    expect_reject_version(&pristine, 8, mut, n + 1u,
                          "CRC-consistent trailing byte");

    /* CRC-consistent short record: the declared size also shrinks. */
    memcpy(mut, b, n - 1u);
    put32(mut + 8, (uint32_t)(n - 1u));
    refresh_outer_crc(mut, n - 1u);
    expect_reject_version(&pristine, 8, mut, n - 1u,
                          "CRC-consistent short record");

    /* Declared size disagrees with the supplied length in both directions,
     * even though the checksum covers exactly the supplied bytes. */
    memcpy(mut, b, n);
    put32(mut + 8, (uint32_t)(n - 1u));
    refresh_outer_crc(mut, n);
    expect_reject_version(&pristine, 8, mut, n, "declared short size");

    memcpy(mut, b, n);
    put32(mut + 8, (uint32_t)(n + 1u));
    refresh_outer_crc(mut, n);
    expect_reject_version(&pristine, 8, mut, n, "declared long size");
}

/* Mutate the nested astrolabe with a correctly recomputed outer CRC. Each
 * case must be rejected by the nested decoder/validator, not by the checksum. */
static void test_adversarial_nested_payloads(void)
{
    L3Game g, pristine;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    unsigned char mut[L3_PROGRESS_MAX_BYTES];
    size_t n = 0, tail, astro;

    make_game(&g);
    make_completed_state(&g);
    g.celestial.failed_claims = 9u;
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    pristine = g;
    tail = v8_tail_offset(b, n);
    astro = tail + TEST_GARDEN_BYTES;

#define REJECT_MUTATION(setup, label) do { \
    memcpy(mut, b, n); \
    setup; \
    refresh_outer_crc(mut, n); \
    expect_reject_version(&pristine, 8, mut, n, label); \
} while (0)

    /* Illegal nested astrolabe magic. */
    REJECT_MUTATION(put32(mut + astro, 0x31545342u), "astrolabe bad magic");
    REJECT_MUTATION(put32(mut + astro, 0u), "astrolabe zero magic");

    /* Reserved flag bits. */
    REJECT_MUTATION(put32(mut + astro + 4,
                          get32(mut + astro + 4) | 0x20u),
                    "astrolabe reserved flag bit 5");
    REJECT_MUTATION(put32(mut + astro + 4,
                          get32(mut + astro + 4) | 0x80000000u),
                    "astrolabe reserved flag high bit");

    /* Reserved rotation bits. */
    REJECT_MUTATION(put32(mut + astro + 8,
                          get32(mut + astro + 8) | 0x40u),
                    "astrolabe reserved rotation bit 6");
    REJECT_MUTATION(put32(mut + astro + 8,
                          get32(mut + astro + 8) | 0x80000000u),
                    "astrolabe reserved rotation high bit");

    /* Unreachable prerequisite combinations. */
    REJECT_MUTATION(put32(mut + astro + 4, 0u);
                    put32(mut + astro + 8, 1u),
                    "lens rotation without invitation or clues");
    REJECT_MUTATION(put32(mut + astro + 4, 0x07u << 1);
                    put32(mut + astro + 8, 0x39u),
                    "aligned lenses with clues but no invitation");
    REJECT_MUTATION(put32(mut + astro + 4, 0x01u);
                    put32(mut + astro + 8, 0x39u),
                    "aligned lenses with invitation but missing clues");
    REJECT_MUTATION(put32(mut + astro + 4, (0x07u << 1) | 0x10u);
                    put32(mut + astro + 8, 0x39u),
                    "claimed without invitation");
    REJECT_MUTATION(put32(mut + astro + 4, 0x01u | 0x10u);
                    put32(mut + astro + 8, 0x39u),
                    "claimed without all clues");
    REJECT_MUTATION(put32(mut + astro + 4, 0x01u | (0x07u << 1) | 0x10u);
                    put32(mut + astro + 8, 0u),
                    "claimed without aligned lenses");

    /* The surrounding garden tail is part of the V8 integration too. */
    REJECT_MUTATION(put32(mut + tail, 0x37445248u),
                    "garden tail bad magic");
    REJECT_MUTATION(put32(mut + tail + 4,
                          get32(mut + tail + 4) | 0x20u),
                    "garden tail reserved flag");
    REJECT_MUTATION(put32(mut + tail + 8, 1u),
                    "garden tail reserved word");

    /* The outer CRC itself must also reject a changed payload. */
    memcpy(mut, b, n);
    put32(mut + astro + 8, get32(mut + astro + 8) ^ 0x01u);
    expect_reject_version(&pristine, 8, mut, n, "stale outer CRC");

    /* The encoder refuses an invalid astrolabe prerequisite as well. */
    make_game(&g);
    g.celestial.lens[0] = 1u; /* nonzero lens without invitation/clues */
    CHECK(l3_astrolabe_valid(&g.celestial) == 0);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_INVALID);

#undef REJECT_MUTATION
}

/* Verify the complete V8 tail word layout with nonzero garden and astrolabe
 * fields. Relative astrolabe offsets 0/4/8/12 must equal save tail +12..+24. */
static void test_tail_word_layout(void)
{
    L3Game g;
    L3Astrolabe copy;
    unsigned char b[L3_PROGRESS_MAX_BYTES];
    unsigned char astro[L3_ASTRO_SAVE_BYTES];
    size_t n = 0, tail;

    make_game(&g);
    make_completed_state(&g);
    g.celestial.failed_claims = 0x01020304u;
    g.garden_invited = 1u; /* valid garden state: invited, no seeds/reward */
    CHECK(l3_garden_state_ok(&g) == 1);
    CHECK(encode_version(&g, 8, b, sizeof b, &n) == L3_PROGRESS_OK);
    tail = v8_tail_offset(b, n);

    CHECK(get32(b + tail + 0) == 0x37445247u);
    CHECK(get32(b + tail + 4) == 1u);
    CHECK(get32(b + tail + 8) == 0u);
    CHECK(get32(b + tail + 12) == 0x31545341u);
    CHECK(get32(b + tail + 16) == 0x1Fu);
    CHECK(get32(b + tail + 20) == 0x39u);
    CHECK(get32(b + tail + 24) == 0x01020304u);
    CHECK(tail + TEST_GARDEN_BYTES + L3_ASTRO_SAVE_BYTES == n);

    copy = g.celestial;
    CHECK(l3_astrolabe_encode(&copy, astro, sizeof astro) ==
          L3_ASTRO_SAVE_BYTES);
    CHECK(get32(b + tail + 12) == get32(astro + 0));
    CHECK(get32(b + tail + 16) == get32(astro + 4));
    CHECK(get32(b + tail + 20) == get32(astro + 8));
    CHECK(get32(b + tail + 24) == get32(astro + 12));
}

int main(void)
{
    test_astrolabe_word_offsets();
    test_fresh_v8_round_trip_and_tail();
    test_fresh_v7_through_v8_schema();
    test_partial_and_completed_round_trip();
    test_failed_claims_retention();
    test_downgrade_refusal();
    test_unknown_future_schema();
    test_truncation_and_trailing();
    test_adversarial_nested_payloads();
    test_tail_word_layout();

    if (failures) {
        fprintf(stderr, "test_progress: %u failure(s)\n", failures);
        return 1;
    }
    printf("test_progress: all astrolabe save checks passed\n");
    return 0;
}
