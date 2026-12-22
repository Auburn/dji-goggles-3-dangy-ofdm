/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Where the symbols after a gap belong in the picture (view/ofdm_gap.h), for gaps of 1 to 100 symbols anywhere in pictures of all
 * six modes, some of the lost symbols without cells: the right place or none, never a wrong one.
 * cc -Wall -Wextra -O2 -std=gnu11 -Iview -o t test/gap_place_test.c view/ofdm_blocks.c view/ofdm_tables.c -lm && ./t */
#include "../view/ofdm_gap.h"
#include <stdio.h>
#include <string.h>

#define TRIES 1500
static int fails;
#define CHECK(x) do { if (!(x)) { printf("%d: %s\n", __LINE__, #x); fails++; } } while (0)

static uint8_t pic[OFDM_MAX_STREAM];
static uint32_t rnd = 1;
static uint32_t rn(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }

/* A picture as an encoder could have coded it */
static void draw(const ofdm_mode_t *m) {
    const size_t unit = (size_t)ofdm_unit_cells(m->unit);
    int blocks;
    for (size_t u = 0; u < ofdm_mode_stream(m); u += unit)
        do { for (size_t i = 0; i < unit; i++) pic[u + i] = rn() & 15; } while (ofdm_cells_odd(m, pic + u, unit, 0, &blocks) > 0.0f);
}

typedef struct { int right, later, none, wrong, alike; } count_t;

/* noise: one cell of so many is another one; 0: none is */
static count_t tries(const ofdm_mode_t *m, unsigned noise) {
    const size_t end = ofdm_mode_stream(m), unit = (size_t)ofdm_unit_cells(m->unit);
    count_t c = { 0, 0, 0, 0, 0 };
    for (int t = 0; t < TRIES; t++) {
        const int lost = 1 + (int)(rn() % 100u), first = (int)(rn() & 3u);          /* one symbol in four is a long one */
        const size_t before = rn() % (end - (size_t)(lost + GAP_MOST) * GAP_CELLS);
        int empty = (int)(rn() % (unsigned)(GAP_EMPTY(lost) + 1)), lost_long = 0, l = 0, left = lost;
        if (empty > lost) empty = lost;
        size_t place = before;
        for (int k = 0, e = empty; k < lost; k++, left--) {
            const int is_long = ((first + k) & 3) == 3, is_empty = (int)(rn() % (unsigned)left) < e;
            lost_long += is_long;
            if (is_empty) { e--; l += is_long; }
            else place += (size_t)(GAP_CELLS - 1 + is_long);
        }
        /* whole units off with fewer symbols without cells: reads the same, and is what it says then */
        size_t says = place;
        for (int e = 0; e < empty; e++)
            for (int f = 0; f <= e && f <= lost_long; f++) {
                const size_t off = (size_t)((empty - e) * (GAP_CELLS - 1) + l - f);
                if (e - f <= lost - lost_long && off % unit == 0u) { says = place + off; e = empty; break; }
            }
        static uint8_t after[GAP_MOST * GAP_CELLS];
        size_t n = 0;
        long is = -1;
        int syms = 0;
        while (is < 0 && syms < GAP_MOST) {
            const size_t more = (size_t)(GAP_CELLS - 1 + (((first + lost + syms) & 3) == 3));
            memcpy(after + n, pic + place + n, more);
            for (size_t i = n; noise && i < n + more; i++) if (rn() % noise == 0u) after[i] = rn() & 15;
            n += more;
            if (++syms >= GAP_ASK) is = ofdm_gap_place(m, before, lost, lost_long, after, n);
        }
        if (is < 0) c.none++;
        else if ((size_t)is == place) { c.right++; c.later += syms > GAP_ASK; }
        else if ((size_t)is == says) c.alike++;
        else c.wrong++;
    }
    return c;
}

int main(void) {
    ofdm_blocks_init();
    for (int i = 0; i < OFDM_NUM_MODES; i++) {
        const ofdm_mode_t *const m = OFDM_MODES[i];
        draw(m);
        const count_t a = tries(m, 0), b = tries(m, 50);
        printf("%-12s %d gaps: %d right (%d not at once), %d undecided, %d wrong, %d whole units off; 2 %% of the cells wrong: %d right (%d), %d undecided, %d wrong, %d whole units off\n",
               m->name, TRIES, a.right, a.later, a.none, a.wrong, a.alike, b.right, b.later, b.none, b.wrong, b.alike);
        CHECK(a.wrong == 0 && b.wrong == 0);
        CHECK(a.none < TRIES / 50 && b.none < TRIES / 12);
        CHECK(a.alike + b.alike < (m == &OFDM_MODE_1080P30 ? TRIES / 10 : TRIES / 100));        /* (61 of its units are four symbols) */
        /* not from this picture, and too little of it: no answer */
        static uint8_t other[GAP_MOST * GAP_CELLS];
        for (size_t k = 0; k < sizeof other; k++) other[k] = rn() & 15;
        CHECK(ofdm_gap_place(m, 10000, 40, 10, other, sizeof other) < 0);
        CHECK(ofdm_gap_place(m, ofdm_mode_stream(m) - 5u * GAP_CELLS, 5, 5, pic + ofdm_mode_stream(m) - 200u, 200u) < 0);
    }
    puts(fails ? "FAILED" : "ok");
    return fails != 0;
}
