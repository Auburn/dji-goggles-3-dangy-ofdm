/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * hud_warn — warnings beside the reception HUD (setting "Warnings"), for the two things a pilot cannot see in time:
 *   WEAK SIGNAL          the picture is breaking up. (No signal at all: the HUD says so.)
 *   NO REC, SD FULL ...  the recorder does not run though it should: the switch says so, or the quad is armed.
 * and for the goggles' battery. Decided every 200 ms by the HUD's thread; drawn only when it changes.
 */
#ifndef OFDM_HUD_WARN_H
#define OFDM_HUD_WARN_H

#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include "g3_analog_hud.h"
#include "ofdm_datalink.h"
#include "panel_first.h"

enum { WARN_SIGNAL = 1, WARN_NO_REC = 2, WARN_NO_CARD = 4, WARN_FULL = 8, WARN_NEARLY_FULL = 16, WARN_BATTERY = 32 };
/* From the REC_* that record.c tells (panel_first.h), -1: no word. A recording that only waits for the panel is no reason to warn. */
static inline int warn_rec(int word) { return word == REC_RUNS || word == REC_CELLS ? 1 : word == REC_OFF ? 0 : -1; }
enum { WARNINGS_OFF, WARNINGS_SIGNAL, WARNINGS_ALL };       /* the setting */

/* EVM is measured against the nearest point of 16QAM, so it stays near -10 dB however bad the signal is. Part of a 720p60
 * picture's cells that were wrong, a real recording with noise added, receiver v4:
 *     -17.9 dB 2 %,  -16.0 7 %,  -15.0 12 %,  -13.9 19 %,  -12.9 28 %,  -10.9 47 % */
#define WARN_EVM10      (-150)
#define WARN_EVM10_OK   (-160)
static inline int hud_link_bars(int evm10) { return evm10 < -180 ? 4 : evm10 < -160 ? 3 : evm10 < -140 ? 2 : 1; }

#define WARN_MB_FULL    200         /* the recorder stops by itself before the last of it */
#define WARN_MB_LOW     2000
#define WARN_BATTERY_AT 15

typedef struct {
    int level;                      /* WARNINGS_* */
    int locked, evm10;              /* 0: no picture measured yet */
    int armed;                      /* 1 armed, 0 not, -1 the OSD does not say */
    int rec_switch;                 /* 1 on, 0 off, -1 there is none */
    int rec;                        /* 1 the recorder runs, 0 not, -1 not known */
    long card_mb;                   /* free; -1 no card, -2 not known */
    int batt_pct, batt_charging;
} warn_in_t;
typedef struct { int weak, n_weak, n_rec; } warn_t;         /* all zero: nothing seen yet */

#define WARN_ROUNDS_WEAK 3          /* 0.6 s of it, and 1 s without */
#define WARN_ROUNDS_OK   5
#define WARN_ROUNDS_REC  20         /* 4 s: the recorder needs 1 to 2 s to start, the switch as long to arrive */

static inline unsigned warn_step(warn_t *s, const warn_in_t *in) {
    unsigned out = 0;
    if (in->level == WARNINGS_OFF) { memset(s, 0, sizeof *s); return 0; }
    if (!in->locked || in->evm10 == 0) s->weak = s->n_weak = 0;
    else if (s->weak ? in->evm10 < WARN_EVM10_OK : in->evm10 > WARN_EVM10) {
        if (++s->n_weak >= (s->weak ? WARN_ROUNDS_OK : WARN_ROUNDS_WEAK)) { s->weak = !s->weak; s->n_weak = 0; }
    } else s->n_weak = 0;
    if (s->weak) out |= WARN_SIGNAL;
    if (in->batt_pct >= 0 && in->batt_pct <= WARN_BATTERY_AT && !in->batt_charging) out |= WARN_BATTERY;
    if (in->level != WARNINGS_ALL) { s->n_rec = 0; return out; }

    const unsigned card = in->card_mb == -1 ? WARN_NO_CARD : in->card_mb >= 0 && in->card_mb < WARN_MB_FULL ? WARN_FULL :
                          in->card_mb >= 0 && in->card_mb < WARN_MB_LOW ? WARN_NEARLY_FULL : 0;
    /* a switch that is off is an answer; without one, whoever is in the air with this setting wants to record */
    const int wanted = in->rec_switch == 1 || (in->rec_switch < 0 && in->armed == 1);
    s->n_rec = in->rec == 0 && wanted ? s->n_rec + (s->n_rec < WARN_ROUNDS_REC) : 0;
    if (in->rec == 1) out |= card & (WARN_NEARLY_FULL | WARN_FULL) ? WARN_NEARLY_FULL : 0;
    else if (s->n_rec >= WARN_ROUNDS_REC) out |= card & (WARN_NO_CARD | WARN_FULL) ? card : WARN_NO_REC;
    else if (in->armed == 0) out |= card;                   /* on the ground there is still time to change the card */
    return out;
}

/* Is `t` anywhere on the flight controller's screen? */
static inline int osd_has(const ofdm_osd_t *o, const char *t) {
    const int n = (int)strlen(t);
    for (int r = 0; r < o->rows && r < OFDM_OSD_ROWS; r++)
        for (int c = 0; c + n <= o->cols && c + n <= OFDM_OSD_COLS; c++) {
            int k = 0;
            while (k < n && o->cell[r][c + k] == (uint16_t)t[k]) k++;
            if (k == n) return 1;
        }
    return 0;
}

/* Armed: the OSD said DISARMED (or the statistics after a flight) on this channel and has not for 2 s, while its packets
 * come. -1 until it did: an OSD without that element says nothing. */
typedef struct { int freq, is; uint64_t since, packets; } armed_t;      /* all zero: nothing known */
static inline int armed_step(armed_t *a, const ofdm_osd_t *o, int freq, uint64_t now_us) {
    if (a->freq != freq) *a = (armed_t){ freq, -1, 0, 0 };
    if (o->packets == a->packets) { if (a->is == 0) a->since = now_us; return a->is; }      /* nothing new, nothing known */
    a->packets = o->packets;
    if (osd_has(o, "DISARMED") || osd_has(o, "STATS")) { a->is = 0; a->since = now_us; }
    else if (a->is == 0 && now_us - a->since >= 2000000u) a->is = 1;
    return a->is;
}

/* Free space of the recorder's card in MB, -1 no card, -2 not known. /mnt/media_rw/emulated is not a card. */
static inline long warn_card(const char *mounts) {
    FILE *f = fopen(mounts, "re");
    if (!f) return -2;
    char line[512], at[256] = "", mp[256];
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "%*s %255s", mp) == 1 && !strncmp(mp, "/mnt/media_rw/", 14) && strncmp(mp + 14, "emulated", 8)) memcpy(at, mp, sizeof at);
    fclose(f);
    struct statvfs v;
    if (!at[0]) return -1;
    return statvfs(at, &v) == 0 ? (long)((unsigned long long)v.f_bavail * v.f_frsize / 1000000u) : -2;
}

/* ---- the card: the HUD's strip and the warnings under it (over it when it is at the bottom) ---- */
#define WARN_TOP    126         /* below the OSD's second row, where DISARMED often is */
#define WARN_CARD_W 1200
#define WARN_CARD_H 200
typedef struct { const uint32_t *px; int x, y, w, h, valid, quiet; } hud_card_t;    /* quiet: may stay if it cannot be replaced */

static inline hud_card_t warn_card_draw(const g3h_cache_t *c, unsigned warn) {
    static const struct { unsigned bit; const char *text; uint32_t rgb, ink; } T[] = {
        { WARN_SIGNAL,      "WEAK SIGNAL",         0xd81e1eu, 0xffffffu }, { WARN_NO_REC,  "NO REC",     0xd81e1eu, 0xffffffu },
        { WARN_NO_CARD,     "NO SD CARD",          0xd81e1eu, 0xffffffu }, { WARN_FULL,    "SD FULL",    0xd81e1eu, 0xffffffu },
        { WARN_NEARLY_FULL, "SD NEARLY FULL",      0xffb000u, 0x101010u }, { WARN_BATTERY, "GOGGLES BATTERY", 0xffb000u, 0x101010u },
    };
    static uint32_t px[WARN_CARD_W * WARN_CARD_H];
    const int strip = c->main_valid;
    if (!warn) return (hud_card_t){ c->main_px, c->main_x, c->main_y, c->main_w, c->main_h, strip, strip && c->last_main.cvbs_ok };
    const int ph = 48, gap = 12, pad = 22;
    const float th = 21.0f;
    int pw = -gap;
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (warn & T[i].bit) pw += (int)(g3h_measure_text(T[i].text, th) + 0.5f) + 2 * pad + gap;
    const int under = !strip || c->main_y + c->main_h / 2 < 540;
    const int mid = strip ? c->main_x + c->main_w / 2 : 960;
    int x = mid - pw / 2, y = !strip ? WARN_TOP : under ? c->main_y + c->main_h : c->main_y - ph;
    if (under && y < WARN_TOP) y = WARN_TOP;
    x = x < 8 ? 8 : x + pw > 1912 ? 1912 - pw : x;
    const int x0 = strip && c->main_x < x ? c->main_x : x, x1 = strip && c->main_x + c->main_w > x + pw ? c->main_x + c->main_w : x + pw;
    const int y0 = strip && c->main_y < y ? c->main_y : y, y1 = strip && c->main_y + c->main_h > y + ph ? c->main_y + c->main_h : y + ph;
    const int W = x1 - x0, H = y1 - y0;
    if (W > WARN_CARD_W || H > WARN_CARD_H) return warn_card_draw(c, 0);
    memset(px, 0, (size_t)W * (size_t)H * 4u);
    for (int r = 0; strip && r < c->main_h; r++)
        memcpy(px + (size_t)(c->main_y - y0 + r) * (size_t)W + (c->main_x - x0), c->main_px + (size_t)r * (size_t)c->main_w, (size_t)c->main_w * 4u);
    float at = (float)(x - x0);
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        if (!(warn & T[i].bit)) continue;
        const float w = (float)((int)(g3h_measure_text(T[i].text, th) + 0.5f) + 2 * pad), top = (float)(y - y0);
        g3h_draw_rot_rrect(px, W, H, at + w * 0.5f, top + (float)ph * 0.5f, w * 0.5f - 2.0f, (float)ph * 0.5f - 3.0f, 10.0f, 1.0f, 0.0f, T[i].rgb, 0.90f);
        g3h_draw_text(px, W, H, at + (float)pad - 1.0f, top + ((float)ph - th) * 0.5f, T[i].text, th, 2.0f, T[i].ink, 1.0f);
        at += w + (float)gap;
    }
    return (hud_card_t){ px, x0, y0, W, H, 1, 0 };
}
#endif /* OFDM_HUD_WARN_H */
