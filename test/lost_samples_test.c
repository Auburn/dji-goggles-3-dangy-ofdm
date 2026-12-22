/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Receiver v4 keeps its place over samples that never came, when it is told how many they are (ofdm_frontend_lost): the
 * pictures all come, every cell that was received is where it was sent, and the others are the picture before's, doubted.
 * cc -O2 -ffast-math -std=gnu11 -D_GNU_SOURCE -Iview -Igen -o t test/lost_samples_test.c view/ofdm_fft.c view/ofdm_tables.c view/ofdm_channel.c view/ofdm_datalink.c view/ofdm_blocks.c view/ofdm_pair.c view/ofdm_resample.c -lm -lpthread && ./t */
#include "../view/ofdm_frontend.c"
#include <stdio.h>

#define PICS   12
#define AT     8                /* the picture something is lost of: by then the long one of the seven is known */
#define CELLS  334800           /* 720p60 */
#define SYMS   (PICS * 426 + 40)
#define BLOCK  21148u           /* samples in a block of the radio */
#define MARKED 0x10             /* ofdm_frontend_set_doubt 2 */
static int fails;
#define CHECK(x) do { if (!(x)) { printf("%d: %s\n", __LINE__, #x); fails++; } } while (0)

static uint8_t sent[PICS][CELLS];
static uint64_t start[PICS];                    /* a picture's first symbol */
static ofdm_cf_t air[(size_t)SYMS * OFDM_T];
static uint32_t rnd = 1;
static uint32_t rn(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return rnd; }

/* ---- a transmitter ---- */
/* Luma as an encoder could have coded it (ofdm_cells_odd), colour of any kind */
static void draw(uint8_t *c) {
    for (int u = 0; u < CELLS / 62; u++, c += 62) {
        for (int j = 0; j < 2; j++)
            do { for (int i = 0; i < 22; i++) c[22 * j + i] = rn() & 15; } while (ofdm_luma_odd(&OFDM_MODE_720P60, c + 22 * j));
        for (int i = 44; i < 62; i++) c[i] = rn() & 15;
    }
}

/* A symbol from its carriers' points, x[j] for carrier j - 513 */
static void on_air(const ofdm_cf_t *x, ofdm_cf_t *to) {
    float re[OFDM_N], im[OFDM_N], tr[OFDM_N], ti[OFDM_N];
    for (int j = 0; j < OFDM_N; j++) { re[CARRIER(j) & (OFDM_N - 1)] = x[j].re; im[CARRIER(j) & (OFDM_N - 1)] = -x[j].im; }     /* turned round: backwards */
    ofdm_fft1024(re, im, tr, ti);
    for (int n = 0; n < OFDM_T; n++) {
        const int i = (n + OFDM_N - OFDM_CP) & (OFDM_N - 1);
        const float k = 0.1f / 32.0f, noise = 0.004f / 2147483648.0f;
        to[n].re = k * tr[i] + noise * (float)(int32_t)rn();
        to[n].im = -k * ti[i] + noise * (float)(int32_t)rn();
    }
}

static void transmit(void) {
    static const float LEVEL[2] = { 0.4472f, 0.8944f };
    float comb[112];
    uint8_t s[896];             /* the scattered pilots' signs (ofdm_channel.c) */
    for (int n = 0; n < 11; n++) s[n] = (0x2b1u >> (10 - n)) & 1u;
    for (int n = 11; n < 896; n++) s[n] = s[n - 2] ^ s[n - 11];
    for (int n = 0; n < 112; n++) comb[n] = s[8 * n] ? -4.0f / 3.0f : 4.0f / 3.0f;
    uint64_t sym = 0;
    int ph = 0, at = 0;
    for (int p = 0; sym < SYMS; p++) {
        const int len = 426 + (p % 7 == 6);
        /* symbols without cells in the picture, one more in a long one; what is then left goes into the next one's symbol 2 */
        const int none[4] = { 30 + (int)(rn() % 90), 180 + (int)(rn() % 60), 300 + (int)(rn() % 100), len == 427 ? 424 : 0 };
        int before = at;
        at = 0;
        if (p < PICS) { start[p] = sym; draw(sent[p]); }
        for (int k = 0; k < len && sym < SYMS; k++, sym++, ph = (ph + 3) & 3) {
            const int pic = k >= 17 && k != none[0] && k != none[1] && k != none[2] && k != none[3], q = k == 3 ? SEQ_SYNC : SEQ_FILL;
            uint8_t code[OFDM_N];
            ofdm_cf_t x[OFDM_N];
            memset(x, 0, sizeof x);
            for (int j = 0; j < OFDM_N; j++) code[j] = rn() & 15;
            if (pic || k == 2) {
                const int of = pic ? p : p - 1;
                int *n = pic ? &at : &before;
                for (int i = 0; of >= 0 && of < PICS && i < g_lay.n_cell[ph] && *n < CELLS; i++, (*n)++)
                    code[g_lay.cell[ph][i]] = sent[of][*n] ^ g_lay.gx_cell[ph][i];
            }
            for (int j = B0; j < END_BIN; j++) {
                if (CARRIER(j) >= -8 && CARRIER(j) <= 3) continue;         /* the empty middle */
                if (pic || k == 2) x[j] = (ofdm_cf_t){ (code[j] & 1 ? 1.0f : -1.0f) * LEVEL[code[j] >> 2 & 1], (code[j] & 2 ? 1.0f : -1.0f) * LEVEL[code[j] >> 3] };
                else x[j].re = (SEQ_NEG[q][(j - B0) >> 5] >> ((j - B0) & 31)) & 1u ? -1.14f : 1.14f;
            }
            for (int i = ph; i < 112; i += 4) x[g_lay.comb[i]] = (ofdm_cf_t){ comb[i], 0.0f };
            for (int i = 0; i < 24; i++) x[g_lay.pil[i]] = (ofdm_cf_t){ 4.0f / 3.0f * (float)OFDM_PILOT_SIGNS[i], 0.0f };
            on_air(x, &air[sym * OFDM_T]);
        }
    }
}

/* ---- what the receiver makes of it ---- */
typedef struct { int pics, wrong, marked, strange, extra; } got_t;      /* wrong: cells that are not marked; strange: marked, and not of the picture before either */

static void on_frame(void *ctx, const uint8_t *c, size_t n, const ofdm_mode_t *m) {
    got_t *g = ctx;
    int best = -1, most = 0;
    for (int p = 0; p < PICS && n == CELLS && m == &OFDM_MODE_720P60; p++) {
        int same = 0;
        for (int i = 0; i < CELLS; i += 97) same += (c[i] & 15) == sent[p][i];
        if (same > most) { most = same; best = p; }
    }
    if (best < 0 || most < CELLS / 97 / 3) { g->extra++; return; }
    g->pics++;
    for (int i = 0; i < CELLS; i++) {
        const int is = (c[i] & 15) == sent[best][i];
        if (!(c[i] & MARKED)) g->wrong += !is;
        else { g->marked++; g->strange += !is && !(best > 0 && (c[i] & 15) == sent[best - 1][i]); }
    }
}

typedef struct { uint64_t from; size_t n; } hole_t;

/* The recording with holes in it; told: with ofdm_frontend_lost for each */
static got_t receive(const hole_t *h, int holes, int told, int threads) {
    got_t g = { 0, 0, 0, 0, 0 };
    ofdm_frontend_t *fe = ofdm_frontend_create(27000000u, 0.0, 8, OFDM_BAND_WIDE);
    ofdm_frontend_set_doubt(fe, 2);
    if (threads) CHECK(ofdm_frontend_start_thread(fe) == 0);
    for (uint64_t at = 0; at < (uint64_t)SYMS * OFDM_T;) {
        if (holes && at == h->from) {
            if (told) ofdm_frontend_lost(fe, h->n);
            at += h->n; h++; holes--;
            continue;
        }
        uint64_t to = (at / BLOCK + 1u) * BLOCK;
        if (to > (uint64_t)SYMS * OFDM_T) to = (uint64_t)SYMS * OFDM_T;
        if (holes && to > h->from) to = h->from;
        ofdm_frontend_push_resampled(fe, air + at, (size_t)(to - at), on_frame, &g);
        at = to;
    }
    ofdm_frontend_drain(fe);
    ofdm_frontend_destroy(fe);
    return g;
}

static int same(got_t a, got_t b) { return a.pics == b.pics && a.wrong == b.wrong && a.marked == b.marked && a.strange == b.strange && a.extra == b.extra; }

int main(void) {
    layout_init();
    ofdm_fft_init();
    transmit();
    const got_t all = receive(NULL, 0, 0, 0);
    printf("nothing lost: %d pictures, %d cells wrong, %d marked\n", all.pics, all.wrong, all.marked);
    CHECK(all.pics >= PICS - 1 && all.wrong == 0 && all.extra == 0);     /* (arm64 doubts a few symbols after each that has no cells) */

    static const struct { const char *what; int sym, off; size_t n; } ONE[] = {
        { "a block of the radio's",                200, 300, BLOCK },
        { "the radio's ring once round",           100, 0,   40500 },
        { "four blocks",                           60,  77,  4 * BLOCK },
        { "a picture's end and the next one's header", 414, 500, BLOCK },
        { "a header",                              2,   0,   14 * OFDM_T },
        { "a header and the picture's first symbols", 5, 0,  BLOCK },
        { "one sample",                            250, 600, 1 },
        { "a hundred symbols, the most there may be", 210, 0, OFDM_LOST_MOST },
    };
    for (size_t i = 0; i < sizeof ONE / sizeof ONE[0]; i++) {
        const hole_t h = { (start[AT] + (uint64_t)ONE[i].sym) * OFDM_T + (uint64_t)ONE[i].off, ONE[i].n };
        const got_t a = receive(&h, 1, 0, 0), b = receive(&h, 1, 1, 0);
        printf("%-44s %6zu samples: %2d pictures, %d cells wrong; told of it %2d, %d wrong, %d marked\n", ONE[i].what, h.n, a.pics, a.wrong, b.pics, b.wrong, b.marked);
        CHECK(b.pics == all.pics && b.wrong == 0 && b.extra == 0);
        CHECK(b.strange <= all.strange);
        CHECK(b.marked <= all.marked + (int)(h.n / OFDM_T + 2u + GAP_MOST) * GAP_CELLS);
        CHECK(a.pics < all.pics || a.wrong > 0 || h.n == 1u);           /* what it is for */
        CHECK(same(receive(&h, 1, 1, 1), b));
    }
    {   /* more than it stands in for: as untold */
        const hole_t h = { (start[AT] + 100u) * OFDM_T, OFDM_LOST_MOST + 1u };
        CHECK(same(receive(&h, 1, 0, 0), receive(&h, 1, 1, 0)));
    }
    for (int k = 0; k < 40; k++) {      /* anywhere, of any length: three in every run, from the second picture on */
        hole_t h[3];
        uint64_t at = start[1];
        for (int i = 0; i < 3; i++) {
            h[i].from = at + rn() % (3u * 426u * OFDM_T - 200u * OFDM_T);
            h[i].n = 1u + rn() % 60000u;
            at += 3u * 426u * OFDM_T;
        }
        const got_t b = receive(h, 3, 1, 0);
        if (b.pics < all.pics - 1 || b.wrong || b.extra) printf("holes of %zu, %zu, %zu: %d pictures, %d cells wrong, %d marked, %d extra\n", h[0].n, h[1].n, h[2].n, b.pics, b.wrong, b.marked, b.extra);
        CHECK(b.pics >= all.pics - 1 && b.wrong == 0 && b.extra == 0);  /* (a header lost before the long picture is known costs one) */
    }
    puts(fails ? "FAILED" : "ok");
    return fails != 0;
}
