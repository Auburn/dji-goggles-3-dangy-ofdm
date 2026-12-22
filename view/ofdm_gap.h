/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Receiver v4: where the symbols that come after a gap in a picture belong (ofdm_frontend_lost).
 *
 * How many symbols were lost is known, but not how many cells: a few symbols of a picture bring none (where the sender had none
 * ready; 1080p30 22 in a picture, the 540p90s 4 to 6, 720p60 1 or 2 besides its first two), at places that change from picture
 * to picture. Taken for one with cells, such a symbol moves every later cell by a symbol: coloured noise from there down. The
 * coding tells: out of their place 22 to 45 % of the luma blocks are impossible ones, in it 0 to 4 % (ofdm_cells_odd; recordings
 * of four modes). So the symbols after a gap are held back until one place for them stands out. */
#ifndef OFDM_GAP_H
#define OFDM_GAP_H
#include "ofdm_blocks.h"

#define GAP_CELLS    824     /* what a symbol has in one of the four pilot phases, the long ones; the others have one less */
#define GAP_ASK      2       /* symbols held back at the least before the first question */
#define GAP_MOST     6       /* and at the most: then the place is not to be told */
#define GAP_BLOCKS   26      /* luma blocks that a place is judged by at the least: a symbol's */
#define GAP_ODD      0.12f   /* the share of impossible ones at the right place at the most, */
#define GAP_MORE     0.08f   /* and how much more it has to be at every other place */
#define GAP_EMPTY(n) (3 + (n) / 50)     /* so many of n symbols in a row may be without cells */

/* before: the picture's cells up to the gap; lost: the symbols in it, `lost_long` of them of the long kind; cells: the n cells
 * that came after it. Returns the first one's place in the picture, or -1: it cannot be told from these.
 * Places that are whole units apart read the same. In 1080p30 four symbols without cells, two of them long, are 61 units: then it
 * is the place with the fewest of them (four in a gap were seen in 100 symbols once in 95000 places, in 80 never). */
static inline long ofdm_gap_place(const ofdm_mode_t *m, size_t before, int lost, int lost_long, const uint8_t *cells, size_t n) {
    const size_t end = ofdm_mode_stream(m), unit = (size_t)ofdm_unit_cells(m->unit);
    const size_t all = before + (size_t)(lost * (GAP_CELLS - 1) + lost_long);
    float odd = 1.0f, next = 1.0f;      /* at the best place and at the second best */
    long place = -1;
    for (int empty = 0; empty <= GAP_EMPTY(lost) && empty <= lost; empty++)
        for (int l = 0; l <= empty && l <= lost_long; l++) {        /* the long ones of them */
            const size_t at = all - (size_t)(empty * (GAP_CELLS - 1) + l);
            if (empty - l > lost - lost_long || at >= end) continue;
            if (place >= 0 && ((size_t)place - at) % unit == 0u) continue;
            int blocks;
            const float o = ofdm_cells_odd(m, cells, n < end - at ? n : end - at, at, &blocks);
            if (blocks < GAP_BLOCKS) continue;                      /* (the picture's last symbol) */
            if (o < odd) { next = odd; odd = o; place = (long)at; } else if (o < next) next = o;
        }
    return odd <= GAP_ODD && next >= odd + GAP_MORE ? place : -1;
}
#endif
