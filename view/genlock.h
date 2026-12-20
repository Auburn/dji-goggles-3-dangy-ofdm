/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* The panel at the camera's rate. At its own 100 Hz the panel reads a picture in 9.6 ms that took 16 ms to arrive, and its
 * refreshes fall anywhere within the 16.7 ms of a picture: a row waits 3 to 17 ms, and pictures stay for 10 or 20 ms in turn. At
 * the camera's 60 Hz the panel goes down its rows about as fast as they come in, so every row waits the same 3 ms.
 *
 * As the Analog mod's pace.h (where all this was measured on the goggles), but for whole buffers: a picture is handed over
 * when its first row is written, not written into the one on the panel. The panel's timing cannot be changed without
 * stopping it, which can be seen. So the camera is watched for some seconds, then the panel is set once, to its rate
 * within a few millionths and the sync just after a picture's first rows. All times in us of the goggles' clock; the
 * panel's clock is the same (pace.h: to a millionth). Plain arithmetic, tested on a computer: test/genlock_test.c. */
#ifndef OFDM_GENLOCK_H
#define OFDM_GENLOCK_H
#include <math.h>
#include <string.h>
#include "beam.h"

#define GL_BLANK    16          /* rows from the sync to the first one shown */
#define GL_V_MIN    1112
#define GL_V_MAX    1320
#define GL_SECONDS  32          /* the line through the pictures' beginnings goes over so many */
#define GL_FIRST    20          /* so many before the panel is set: the rate is good to about 1 ppm then */
#define GL_MIN      30          /* pictures a second, else that second does not count */
#define GL_MOST     80
#define GL_AHEAD    800.0       /* added to what nine in ten pictures need */
#define GL_HAND     1800.0      /* from the first row written to the sync: BEAM_LATCH and a little */
#define GL_SLOWER   2e-6        /* rather a little slow: the sync then comes later, not too early */
#define GL_STRAY    1000.0      /* a beginning this much before the line is not one of this camera's; after it: twice that */
#define GL_JUMP     300.0       /* nor are GL_BAD seconds this far off it */
#define GL_STRAYS   90          /* so many in a row: another camera, or this one switched off and on */
#define GL_EARLY    (-600.0)    /* the sync against the wanted one: set it again beyond these */
#define GL_FAR      5000.0
#define GL_BAD      3           /* seconds in a row */
#define GL_SETS     3           /* then the panel gets its 100 Hz back: one that blinks is worse */
#define GL_LONG     300         /* good seconds: what comes after is a new matter */

typedef struct {
    double T0;                              /* a picture's nominal length; 0: no camera */
    double t0, last; double k;              /* the first beginning; the last one and its number */
    double late[GL_MOST], need[GL_MOST]; int n, nn; double from;   /* this second's */
    double lk[GL_SECONDS], ly[GL_SECONDS], lr[GL_SECONDS]; int m;  /* per second: number, lateness, need after the line */
    double a, b, req;                       /* the line: t0 + k T0 + a + b k; a sync is wanted `req` after it */
    int strays, jumps, set, due, bad, sets, good, off;
    double slack;                           /* of the last second, with `set` */
    int h, v;
} genlock_t;

static inline void gl_camera(genlock_t *g, double T0) {     /* from the beginning, but not how often it was set */
    const int sets = g->sets, off = g->off, h = g->h, v = g->v;
    memset(g, 0, sizeof *g);
    g->T0 = T0; g->sets = sets; g->off = off; g->h = h; g->v = v;
}

static inline double gl_at(const genlock_t *g, double k) { return g->t0 + k * g->T0 + g->a + g->b * k; }
static inline double gl_period(const genlock_t *g) { return g->T0 + g->b; }
static inline double gl_ppm(const genlock_t *g) { return g->T0 > 0.0 ? g->b / g->T0 * 1e6 : 0.0; }

static inline void gl_sort(double *x, int n) {
    for (int i = 1; i < n; i++) {
        const double t = x[i]; int k = i;
        for (; k > 0 && x[k - 1] > t; k--) x[k] = x[k - 1];
        x[k] = t;
    }
}

/* The panel's timing for that rate: a refresh at most a few ppm longer than a picture, rows about as fast as they come
 * in (`in` us a row). One ppm too many adds up to as much as 150 us of mean wait in five minutes. */
static inline void gl_timing(double T, double in, int *h, int *v) {
    const double want = T * BEAM_PIXELS * (1.0 + GL_SLOWER);
    double best = 1e18;
    *h = 0; *v = 0;
    for (int i = GL_V_MIN; i <= GL_V_MAX; i++) {
        const double k = ceil(want / i);
        const double cost = (k * i / want - 1.0) * 150e6 + fabs(k / BEAM_PIXELS - in) * 1080.0 / 2.0;
        if (cost < best) { best = cost; *h = (int)k; *v = i; }
    }
}

static inline void gl_second(genlock_t *g) {
    const int n = g->n, nn = g->nn;
    g->n = g->nn = 0;
    if (n < GL_MIN || nn < GL_MIN) return;
    gl_sort(g->late, n); gl_sort(g->need, nn);
    const double off = g->late[2] - g->a - g->b * g->k;
    g->jumps = g->m > 4 && fabs(off) > GL_JUMP ? g->jumps + 1 : 0;
    if (g->jumps) { if (g->jumps >= GL_BAD) gl_camera(g, g->T0); return; }
    if (g->m == GL_SECONDS) {
        memmove(g->lk, g->lk + 1, (GL_SECONDS - 1) * sizeof *g->lk);
        memmove(g->ly, g->ly + 1, (GL_SECONDS - 1) * sizeof *g->ly);
        memmove(g->lr, g->lr + 1, (GL_SECONDS - 1) * sizeof *g->lr);
        g->m--;
    }
    /* messages come late, never early: the earliest count (the third, for a false one). Needs: what is enough for nine in ten */
    g->lk[g->m] = g->k; g->ly[g->m] = g->late[2]; g->lr[g->m] = g->need[nn * 9 / 10]; g->m++;
    double x = 0, y = 0, xx = 0, xy = 0;
    for (int i = 0; i < g->m; i++) { x += g->lk[i]; y += g->ly[i]; }
    x /= g->m; y /= g->m;
    for (int i = 0; i < g->m; i++) { const double d = g->lk[i] - x; xx += d * d; xy += d * (g->ly[i] - y); }
    g->b = g->m > 2 && xx > 0.0 ? xy / xx : 0.0;
    g->a = y - g->b * x;
    /* needs were noted as lateness too: against t0 + k T0 */
    double r[GL_SECONDS];
    for (int i = 0; i < g->m; i++) r[i] = g->lr[i] - g->a - g->b * g->lk[i];
    gl_sort(r, g->m);
    if (!g->set) g->req = r[(g->m * 3) / 4] + GL_AHEAD;
    if (!g->set && !g->off && g->m >= GL_FIRST) g->due = 1;
}

/* A picture begins */
static inline void gl_begin(genlock_t *g, double T0, double t) {
    if (T0 != g->T0) gl_camera(g, T0);
    if (g->t0 == 0.0) { g->t0 = g->last = g->from = t; g->k = 0; }
    const double k = g->k + floor((t - g->last) / (T0 + g->b) + 0.5), late = t - g->t0 - k * T0;
    const double off = late - g->a - g->b * k;
    if (g->m >= 2 && (off < -GL_STRAY || off > 2 * GL_STRAY)) {
        if (++g->strays > GL_STRAYS) gl_camera(g, T0);
        return;
    }
    g->strays = 0;
    g->k = k; g->last = t;
    if (g->n < GL_MOST) g->late[g->n++] = late;
    if (t - g->from >= 1e6) {
        gl_second(g);
        if (g->t0 == 0.0) { g->t0 = g->last = t; g->k = 0; }       /* another camera */
        g->from = t;
    }
}

/* The earliest sync that the picture which began last could have been shown at: gl_row over its rows */
static inline double gl_row(int row, int lines, double row_us, double t) {
    const double w = t - (GL_BLANK + row * lines) * row_us;
    return row == 0 && t + GL_HAND > w ? t + GL_HAND : w;
}
/* The same when the rows go into the picture that is on the panel: nothing is handed over, so nothing waits for that */
static inline double gl_row_direct(int row, int lines, double row_us, double t) { return t - (GL_BLANK + row * lines) * row_us; }
static inline void gl_need(genlock_t *g, double sync) {
    if (g->t0 > 0.0 && g->nn < GL_MOST && !g->strays) g->need[g->nn++] = sync - g->t0 - g->k * g->T0;
}

/* A wanted sync, any one */
static inline double gl_sync(const genlock_t *g) { return gl_at(g, g->k) + g->req; }

/* The panel's sync against the wanted one */
static inline double gl_slack(const genlock_t *g, const beam_t *b) {
    const double T = beam_nominal(b);
    double x = fmod(b->at - gl_sync(g), T);
    if (x < -0.3 * T) x += T;
    if (x > 0.7 * T) x -= T;
    return x;
}

/* The panel runs with our timing already and is due again, or given up. A panel that goes black in flight is worse than
 * one that is late or tears, so that is only for a camera that was away for long (`gap`: changed, or its battery was).
 * 1: go on with the timing it has */
static inline int gl_hold(genlock_t *g, const beam_t *b, int gap) {
    if (!g->due && !g->off) return 0;
    const double x = b->steady >= BEAM_STEADY && g->m > 0 && g->req != 0.0 ? gl_slack(g, b) : 0.0;
    if (gap && (x < GL_EARLY || x > GL_FAR)) return 0;
    g->slack = x;
    g->due = g->off = g->bad = 0;
    g->set = 1;
    return 1;
}

/* Once a second, with the panel's rhythm. 1: out of bounds for too long, it is due again or given up */
static inline int gl_watch(genlock_t *g, const beam_t *b) {
    if (!g->set || b->steady < BEAM_STEADY || g->m < 1) return 0;
    const double T = beam_nominal(b);
    double x = fmod(b->at - gl_sync(g), T);
    if (x < -0.3 * T) x += T;
    if (x > 0.7 * T) x -= T;
    g->slack = x;
    if (x >= GL_EARLY && x <= GL_FAR) { g->bad = 0; if (++g->good > GL_LONG) g->sets = 1; return 0; }
    g->good = 0;
    if (++g->bad < GL_BAD) return 0;
    g->bad = g->set = 0;
    if (g->sets >= GL_SETS) { g->off = 1; g->due = 0; } else g->due = g->m >= GL_FIRST;
    return 1;
}
#endif /* OFDM_GENLOCK_H */
