/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PRODOCK_TEXT_MODEL_H
#define PRODOCK_TEXT_MODEL_H
#include "prodock-uapi.h"
#define PD_TEXT_BASE (PRODOCK_GPU_BASE + PRODOCK_GPU_BYTES)
#define PD_ATLAS_BYTES (8192 * 64)
#define PD_MAP_BYTES (128 * 64 * 2)
#define PD_MAP_OFFSET 0x100000U
#define PD_MAP_BANK_BYTES (4 * PD_MAP_BYTES)
static inline __u16 pd_text_cell(__u16 cell, int cursor)
{
    if (cursor) cell = (cell & 255) | ((cell & 0x0f00) << 4) | ((cell & 0xf000) >> 4);
    if (!(cell & 255)) cell |= 32;
    return cell;
}
static inline __u32 pd_text_pair(__u16 a, __u16 b, unsigned half, unsigned front)
{
    unsigned lo,hi;
    if (front) {
        lo = ((a >> 8) & 15) * 512 + (a & 255) * 2 + half;
        hi = ((b >> 8) & 15) * 512 + (b & 255) * 2 + half;
    } else { lo = (a >> 12) * 512 + half; hi = (b >> 12) * 512 + half; }
    return lo | (hi << 16);
}
/* 256 glyphs, two 8x8 halves, 16 foreground colours. Index zero is
 * transparent; palette 240..255 is owned by the terminal. Glyph 0 is solid
 * and supplies the independent background plane, including black. */
static inline void pd_text_atlas(__u8 *atlas, const __u8 *font)
{
    unsigned c, ch, y, x;
    for (c = 0; c < 16; ++c)
        for (ch = 0; ch < 256; ++ch)
            for (y = 0; y < 16; ++y)
                for (x = 0; x < 8; ++x)
                    atlas[c * 32768 + ch * 128 + y * 8 + x] =
                        !ch || (font[ch * 16 + y] & (128 >> x)) ? 240 + c : 0;
}
/* map_height bounds the physical rows, including a partial final character.
 * A linear backdrop needs the glyph map only; back may be NULL. */
static inline void pd_text_map_sized(__u16 *back, __u16 *front, const __u16 *cells,
                               unsigned columns, unsigned rows, int cursor,
                               unsigned stride, unsigned map_width, unsigned map_height)
{
    unsigned y, x, half;
    for (y = 0; y < map_height; ++y)
        for (x = 0; x < map_width; ++x) {
            if (back) back[y * map_width + x] = 0;
            front[y * map_width + x] = 32 * 2;
        }
    for (y = 0; y < rows; ++y)
        for (x = 0; x < columns; ++x) {
            __u16 cell = cells[y * stride + x];
            unsigned ch = cell & 255, fg = (cell >> 8) & 15, bg = cell >> 12;
            if ((int)(y * stride + x) == cursor) { unsigned swap = fg; fg = bg; bg = swap; }
            if (!ch) ch = 32;
            for (half = 0; half < 2 && 2 * y + half < map_height; ++half) {
                if (back) back[(y * 2 + half) * map_width + x] = bg * 512 + half;
                front[(y * 2 + half) * map_width + x] = fg * 512 + ch * 2 + half;
            }
        }
}
static inline void pd_text_layer_sized(__u32 *l, unsigned map_bank, unsigned plane,
                                  unsigned atlas_bank, unsigned x, unsigned y,
                                  unsigned width, unsigned height, unsigned map_w_log2, unsigned map_h_log2)
{
    unsigned map_bytes = 2U << (map_w_log2 + map_h_log2);
    l[0] = PD_TEXT_BASE + PD_MAP_OFFSET + (map_bank * 4 + plane) * map_bytes;
    l[1] = PD_TEXT_BASE + atlas_bank * PD_ATLAS_BYTES;
    l[2] = (y << 16) | x; l[3] = (height << 16) | width;
    l[4] = 0; l[5] = map_w_log2 | (map_h_log2 << 4); /* 128 x 64 tiles, 8x8 */
    l[6] = 5 | ((plane & 1) ? 2 : 0); l[7] = 0;
}
/* ---- Configuration: where one map bank keeps its text surfaces.
 * Offsets and sizes are BYTES from the start of a map bank; a bank starts at
 * PD_MAP_OFFSET + bank * bank_bytes inside the 2 MiB display window. Map
 * entries are 16 bit, tiles 8x8 pixels, one text cell is two stacked tiles.
 * Neo 1280x720 packs each of its two 512 KiB banks as (see banks.py):
 *   split     top back 11520 | top front 11520 | bottom front 23040 |
 *             bottom back INDEX8 1280x360, pitch 1280 = 460800; end 506880
 *   terminal  back 46080 | front 46080 (256 entries x 90 map rows each)
 * Bytes from 506880 to the end of a bank are permanent slack, never written. */
#define PD_NEO_BANK_BYTES 0x80000U
#define PD_NEO_TOP_BYTES (128 * 45 * 2)   /* 640x360 plane, 128-entry stride */
#define PD_NEO_WIDE_BYTES (256 * 45 * 2)  /* 1280x360 plane, 256-entry stride */
struct pd_text_surface {
    __u32 back, front; /* bank offsets of the background and glyph planes */
    __u32 w_log2, h_log2; /* announced map size in entries, as log2 */
    __u32 tile_rows;   /* allocated map rows; rows at or past it are not stored */
    __u32 pitch;       /* 0: tiled back. Else INDEX8 back, bytes per scanline */
};
struct pd_text_plan {
    __u32 bank_bytes;   /* distance between the two map banks */
    __u32 upload_bytes; /* leading bank bytes a full upload copies from staging */
    __u32 parts;        /* surfaces stored: 1 console only, 2 console + debug */
    __u32 packed;       /* Neo packing: skip writes of an unchanged plane */
    struct pd_text_surface part[2]; /* [0] console, [1] debug dashboard */
};
/* Four INDEX8 pixels of a cell's effective background: 240 + colour, never 0. */
static inline __u32 pd_text_fill(__u16 cell)
{
    return (240U + (cell >> 12)) * 0x01010101U;
}
/* neo: Neo board at 1280x720. terminal: full-screen console layout (split and
 * game share the split packing). Other boards keep four nominal maps of
 * 2 << (map_w_log2 + map_h_log2) bytes per bank, exactly as before. */
static inline void pd_text_plan_for(struct pd_text_plan *plan, int neo, int terminal,
                                    unsigned map_w_log2, unsigned map_h_log2)
{
    unsigned map_bytes = 2U << (map_w_log2 + map_h_log2), n;
    if (neo && terminal) {
        *plan = (struct pd_text_plan){ .bank_bytes = PD_NEO_BANK_BYTES,
            .upload_bytes = 4 * PD_NEO_WIDE_BYTES, .parts = 1, .packed = 1,
            .part = { { .front = 2 * PD_NEO_WIDE_BYTES, .w_log2 = 8, .h_log2 = 7, .tile_rows = 90 } } };
    } else if (neo) {
        *plan = (struct pd_text_plan){ .bank_bytes = PD_NEO_BANK_BYTES,
            .upload_bytes = 2 * PD_NEO_TOP_BYTES + PD_NEO_WIDE_BYTES, .parts = 2, .packed = 1,
            .part = { { .front = PD_NEO_TOP_BYTES, .w_log2 = 7, .h_log2 = 6, .tile_rows = 45 },
                      { .back = 2 * PD_NEO_TOP_BYTES + PD_NEO_WIDE_BYTES,
                        .front = 2 * PD_NEO_TOP_BYTES, .w_log2 = 8, .h_log2 = 6,
                        .tile_rows = 45, .pitch = 1280 } } };
    } else {
        *plan = (struct pd_text_plan){ .bank_bytes = 4 * map_bytes,
            .upload_bytes = 4 * map_bytes, .parts = 2 };
        for (n = 0; n < 2; ++n)
            plan->part[n] = (struct pd_text_surface){ .back = 2 * n * map_bytes,
                .front = (2 * n + 1) * map_bytes,
                .w_log2 = map_w_log2, .h_log2 = map_h_log2, .tile_rows = 1U << map_h_log2 };
    }
}
/* Descriptor of overlay plane 0..3 (console back/front, debug back/front) in
 * map bank `bank`. x, y, width, height are screen pixels. */
static inline void pd_text_layer_planned(__u32 *l, const struct pd_text_plan *plan,
                                         unsigned bank, unsigned plane, unsigned atlas_bank,
                                         unsigned x, unsigned y, unsigned width, unsigned height)
{
    const struct pd_text_surface *t = &plan->part[plane / 2];
    pd_text_layer_sized(l, 0, plane, atlas_bank, x, y, width, height, t->w_log2, t->h_log2);
    l[0] = PD_TEXT_BASE + PD_MAP_OFFSET + bank * plan->bank_bytes + ((plane & 1) ? t->front : t->back);
    if (!(plane & 1) && t->pitch) { /* linear INDEX8: size word, pitch, enable only */
        l[1] = (height << 16) | width; l[5] = t->pitch; l[6] = 1;
    }
}
/* Legacy helpers retain their original 800x480 geometry for existing clients. */
static inline void pd_text_map(__u16 *back, __u16 *front, const __u16 *cells,
                               unsigned columns, unsigned rows, int cursor)
{
    pd_text_map_sized(back, front, cells, columns, rows, cursor, 100, 128, 64);
}
static inline void pd_text_layer(__u32 *l, unsigned bank, unsigned plane, unsigned atlas,
                                  unsigned x, unsigned y, unsigned width, unsigned height)
{
    pd_text_layer_sized(l, bank, plane, atlas, x, y, width, height, 7, 6);
}
#endif
