/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The way from the air to the panel, simulated with the real beam.h and genlock.h:
 *   cc -O2 -Iview test/genlock_test.c -lm -o /tmp/genlock_test && /tmp/genlock_test
 * Rows come as measured in a recording (first row 256 us after the beginning, 177.85 us each), in USB blocks of 783 us;
 * decoding 122 us a row (11 ms a picture in the goggles' log), now and then held up. Wait: from a row complete on the air
 * to the panel's first pass over it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "genlock.h"

#define ROWS 90
#define PIC_US   (2983.0 * 1056 / 27 / 7)
static unsigned long long rs = 1;
static double rnd(void) { rs = rs * 6364136223846793005ULL + 1442695040888963407ULL; return (double)(rs >> 33) / 2147483648.0; }
static double ex(double m) { return -m * log(1.0 - rnd() * 0.999999); }
static int fails;
static int direct;                /* rows go into the picture on the panel */
static int hold_on;               /* the panel is not set again but after a long gap: gl_hold */
static double jump = 8000;        /* where the camera's pictures begin after it was off */
static double often = 0.0003;     /* hold-ups a row */
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int cmp(const void *a, const void *b) { const double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
typedef struct { double mean, p99, top, mid, bot, sync, tail, late, rep, set_s, slack, ppm; int sets, off, hz100, held; } res_t;

/* lock: 0 the panel's 100 Hz, 1 genlock; margin: for 100 Hz; ppm, warm: the camera's clock, and how much it slows down with
 * a time constant of 60 s; cut: the camera is switched off at this second for 3 s; hold: mean of the hold-ups, us */
static res_t run(int lock, int margin, double ppm, double warm, double cut, double hold, int secs, unsigned seed) {
    rs = seed * 7919ULL + 1; for (int i = 0; i < 8; i++) rnd();
    res_t R = { 0 };
    genlock_t g; memset(&g, 0, sizeof g);
    int gap = 0;
    beam_t bm; memset(&bm, 0, sizeof bm);
    double vs = rnd() * 10000, per = 9991.92, row = 8.986, shown_from = 0;
    const double grid = 21152 / 27.0, gridp = rnd() * grid;
    double busy = 0, air = 20000 + rnd() * 16667, last_sync = 0, watch = 0;
    long n = 0, tears = 0, reps = 0, np = 0; double sum = 0, st = 0, sm = 0, sb = 0, ssync = 0, stail = 0;
    static double *all; static long cap; if (!all) all = malloc((cap = 8000000) * sizeof *all);
    for (long pic = 0; air < secs * 1e6; pic++) {
        const double t = air * 1e-6;
        const double Tc = PIC_US * (1 + (ppm + warm * (1 - exp(-t / 60))) * 1e-6);
        air += Tc;
        if (cut > 0 && t > cut) { air += (hold_on ? 600 : 180) * Tc + jump; cut = 0; gap = 1; }
        /* up to the worker: end of the radio's block, hook and USB 1000, unpack and tracking 300, equalizer 590 behind */
        double av[ROWS], done[ROWS], late_by = 0;
        const double pipe = 1000 + 300 + 590;
#define ON_AIR(r)  (air + (17 + 4.544 * ((r) + 1)) * 39.11)
#define BLOCK(t)   (ceil(((t) - gridp) / grid) * grid + gridp)
        const double b = BLOCK(ON_AIR(0) - 256 + pipe) + ex(40);
        for (int r = 0; r < ROWS; r++) av[r] = BLOCK(ON_AIR(r) + pipe) + 60;
        for (int r = 0; r < ROWS; r++) {
            const int w = lock && r == 0 ? 0 : (r | 3) < ROWS ? (r | 3) : ROWS - 1;         /* woken by the first and every fourth row */
            double s = av[r] > busy ? av[w] : busy;
            if (rnd() < often) late_by = ex(hold); else late_by = 0;
            done[r] = busy = s + 122 + ex(6) + late_by;
        }
        /* the panel until then */
        while (vs + per < b) { vs += per; }
        double sync = 0; int early = 0;
        const int is_lock = lock && g.set && bm.own > 0;
        const double row1 = lock ? g.T0 > 0 && g.h ? g.h / BEAM_PIXELS : 14.58 : row;
        if (lock) { gl_begin(&g, PIC_US, b); if (!g.set) { int h, v; gl_timing(gl_period(&g) > 0 ? gl_period(&g) : PIC_US, 177.85 / 12, &h, &v); g.h = h; g.v = v; } }
        double need = -1e18, t_push = 0;
        for (int r = 0; r < ROWS; r++) {
            const double w = direct ? gl_row_direct(r, 12, row1, done[r]) : gl_row(r, 12, row1, done[r]);
            if (w > need) need = w;
            if (!early) {
                const uint64_t now = (uint64_t)done[r], end = now + (uint64_t)((ROWS - 1 - r) * 182);
                const uint64_t v = beam_sync(&bm, now, 0);
                if (bm.own > 0 || (v && end + margin <= v + BEAM_LAST)) { early = 1; t_push = done[r]; }
            }
        }
        if (!early) t_push = done[ROWS - 1];
        if (lock) gl_need(&g, need);
        sync = vs; while (sync < t_push + 1200) sync += per;
        if (direct) { sync = vs; while (sync + GL_BLANK * row < done[0]) sync += per; }       /* a row is seen when the panel comes by next */
        if (pic > 30 && last_sync > 0) {
            const double want = sync - last_sync;
            if (lock && g.set && want > 1.5 * per) reps++;
        }
        /* a picture that the next one overtakes is not seen; its rows do not count */
        if (pic > 60 && (!lock || is_lock) && sync > last_sync) {
            int tore = 0;
            for (int r = 0; r < ROWS; r++) {
                double at = sync + (GL_BLANK + r * 12) * row;
                while (done[r] > at) { tore = 1; at += per; }
                const double w = at - ON_AIR(r);
                if (n < cap) all[n] = w;
                n++; sum += w;
                if (r == 0) st += w; if (r == 44) sm += w; if (r == 89) sb += w;
            }
            tears += tore; np++; ssync += sync - av[ROWS - 1]; stail += done[ROWS - 1] - av[ROWS - 1];
        }
        last_sync = sync;
        /* the display lets go of the one before at that sync */
        beam_seen(&bm, (uint64_t)(sync + 30 + ex(40)));
        (void)shown_from;
        if (!lock) continue;
        if (b - watch > 1e6) {
            watch = b;
            gl_watch(&g, &bm);
            if (g.set && g.good > 30) gap = 0;
            if (hold_on && bm.own > 0 && gl_hold(&g, &bm, gap)) R.held++;
            if (g.off && bm.own > 0) { per = 9991.92; row = 8.986; memset(&bm, 0, sizeof bm); R.hz100 = 1; }
        }
        if (g.due && !g.off) {                                        /* view.c: panel_set */
            g.due = 0; g.set = 1; g.sets++; gap = 0;
            per = (double)g.h * g.v / BEAM_PIXELS; row = g.h / BEAM_PIXELS;
            double at = gl_sync(&g) + (-400 + rnd() * 1300);           /* what pace_again lets through */
            while (at < b + 600000) at += per;
            vs = at - 60 * per; while (vs + per < b) vs += per;
            memset(&bm, 0, sizeof bm); bm.own = per;
            if (!R.set_s) R.set_s = b * 1e-6;
            last_sync = 0;
        }
    }
    const long m = n < cap ? n : cap;
    qsort(all, (size_t)m, sizeof *all, cmp);
    R.mean = sum / n / 1e3; R.p99 = all[(long)(m * 0.999)] / 1e3;
    R.top = st / np / 1e3; R.mid = sm / np / 1e3; R.bot = sb / np / 1e3; R.sync = ssync / np / 1e3; R.tail = stail / np / 1e3;
    R.late = 100.0 * tears / np; R.rep = 100.0 * reps / np; R.sets = g.sets; R.off = g.off; R.slack = g.slack / 1e3; R.ppm = gl_ppm(&g);
    return R;
}
static void show(const char *s, res_t r) {
    printf("%-34s mean %5.2f top %5.2f mid %5.2f bottom %5.2f p99.9 %5.2f  sync %5.2f tail %4.2f late %.2f%% repeated %.2f%% sets %d off %d slack %.1f ppm %.1f\n",
           s, r.mean, r.top, r.mid, r.bot, r.p99, r.sync, r.tail, r.late, r.rep, r.sets, r.off, r.slack, r.ppm);
}

int main(int ac, char **av) {
    const double hold = ac > 1 ? atof(av[1]) : 900;
    if (ac > 2) often = atof(av[2]);
    res_t a = run(0, 2500, 5, 0, 0, hold, 300, 1), b = run(0, 1500, 5, 0, 0, hold, 300, 1), c = run(0, 800, 5, 0, 0, hold, 300, 1);
    show("100 Hz, margin 2500 (as flown)", a); show("100 Hz, margin 1500", b); show("100 Hz, margin 800", c);
    res_t d = run(1, 0, 5, 0, 0, hold, 300, 1);
    show("genlock", d);
    CHECK(d.sets == 1 && !d.off, "a steady camera: set once"); CHECK(d.mean < a.mean - 5.0, "genlock gains");
    CHECK(fabs(d.ppm - 5) < 1.5, "rate"); CHECK(d.rep < 0.5 && d.late < 1.0, "stutter or tears");
    for (int s = 0; s < 4; s++) { res_t e = run(1, 0, s & 1 ? -30 : 30, s & 2 ? 15 : 8, 0, hold, 300, 10u + s); show("genlock, camera warms up", e); CHECK((s & 2) || (!e.off && e.sets <= 2), "warm"); CHECK(e.mean < a.mean - 3.5, "warm gains"); }
    res_t f = run(1, 0, 5, 0, 100, hold, 300, 3); show("genlock, camera off and on", f); CHECK(!f.off && f.sets == 2, "cut");
    for (jump = 700; jump < 16000; jump += 1700) { res_t e = run(1, 0, 5, 0, 100, hold, 300, 4); CHECK(!e.off && e.sets <= 2 && fabs(e.ppm - 5) < 1.5 && e.mean < 8.0, "cut, %.0f us: sets %d, %.1f ppm, %.2f ms", jump, e.sets, e.ppm, e.mean); }
    hold_on = 1;
    for (int s = 0; s < 4; s++) {
        res_t e = run(1, 0, s & 1 ? -30 : 30, s & 2 ? 15 : 8, 0, hold, 300, 10u + s); show("held, camera warms up", e);
        CHECK(e.sets == 1 && !e.off, "held: the panel goes black once only, %d", e.sets);
    }
    { res_t e = run(1, 0, 5, 0, 100, hold, 300, 4); show("held, camera off for 10 s", e); CHECK(!e.off && e.sets <= 2 && e.mean < 8.0, "held, cut"); }
    direct = 1;
    res_t x = run(0, 0, 5, 0, 0, hold, 300, 1); show("100 Hz, direct", x);
    CHECK(x.mean < b.mean - 3.5, "direct gains at 100 Hz");
    res_t y = run(1, 0, 5, 0, 0, hold, 300, 1); show("genlock, direct", y);
    CHECK(y.mean < d.mean - 0.8 && y.late < 2.0 && y.sets == 1, "direct gains with genlock");
    for (int s = 0; s < 4; s++) { res_t e = run(1, 0, s & 1 ? -30 : 30, s & 2 ? 15 : 8, 0, hold, 300, 10u + s); show("genlock, direct, camera warms up", e); CHECK(e.sets == 1 && !e.off, "direct, warm"); }
    direct = hold_on = 0;
    int worst = 0; double mx = 0; for (unsigned s = 0; s < 40; s++) { res_t e = run(1, 0, rnd() * 80 - 40, rnd() * 10, 0, hold, 120, 100u + s); if (e.sets > worst) worst = e.sets; if (e.mean > mx) mx = e.mean; CHECK(!e.off, "seed %u", s); }
    printf("40 cameras: at most %d sets, worst mean %.2f ms\n", worst, mx);
    int h, v; gl_timing(PIC_US, 14.82, &h, &v); printf("nominal timing %dx%d: %.2f ppm long\n", h, v, (h * (double)v / BEAM_PIXELS / PIC_US - 1) * 1e6);
    printf(fails ? "FAIL %d\n" : "ok\n", fails);
    return fails != 0;
}
