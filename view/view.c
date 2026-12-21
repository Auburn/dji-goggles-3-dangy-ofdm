/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * open_ofdm_view — OpenOFDM 5.8 GHz digital FPV receiver & band scanner for DJI Goggles 3 (tinkerglass).
 *
 * Modes:
 *   open_ofdm_view -f <mhz> [--band narrow|wide] [--gain <db>] [--osd 0|1]
 *       Opens a full-screen VIDEO0 display immediately, loads the Sparrow2 receive hook,
 *       tunes to <mhz>, streams 20.48 MS/s IQ44, decodes OpenOFDM OFDM to NV12, and listens
 *       to BACK (exit) and UP/DOWN (step OpenOFDM channels live).
 *   open_ofdm_view scan [--gain <db>] [--out <scan-results.txt>]
 *       Sweeps every OpenOFDM channel the Sparrow2 can tune (ofdm_channels.h), measures RF power & OpenOFDM
 *       OFDM cyclic-prefix correlation, and writes scan-results.txt.
 *   open_ofdm_view --replay <file.cs16 | OFDM_DUMP file> [--rate <hz>] [--band narrow|wide] [--offset <hz>] [--ppm <out.ppm>]
 *       A file of the radio's frames (OFDM_DUMP=<file> on a live run, or test_ofdm_e2e's) goes the live path.
 *   open_ofdm_view load <hook.bin> | stock
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sched.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#if defined(__aarch64__)
#include <sys/auxv.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "tg_contract.h"
#include "tg_open_ofdm_contract.h"
#include "../paths.h"
#include "tg_status.h"

#include "ofdm_blocks.h"
#include "ofdm_channels.h"
#include "rec_switch.h"
#include "ofdm_frontend.h"
#include "ofdm_hud.h"
#include "ofdm_iq.h"
#include "ofdm_nv12_qa.h"
#include "hud.h"
#include "later.h"
#include "cpu_account.h"
#include "load.h"
#include "radio.h"
#include "s2_radio.h"
#include "screen.h"
#include "upscale.h"
#include "picstream.h"
#include "settings.h"
#include "../hook/dsp_offload.h"

static volatile int g_stop = 0;
static volatile int g_ch_delta = 0;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static int screen_wait_cb(void) {
    return g_stop ? 0 : 1;
}

/* ---- Input thread: BACK exits, UP/DOWN steps OpenOFDM channels ---- */
static pthread_t g_key_th;
static int g_key_started = 0;
static volatile int g_keys_quit = 0;   /* ends the key thread without stopping the receiver (fallback path) */

/* Ignore key presses while DJI menus, system panels, or a tinkerglass popup hold focus. */
static int buttons_taken(void) {
    const char *root = getenv("TG_RUN_ROOT");
    char p[256];
    if (!root || !*root) root = TG_PATH_RUN;
    snprintf(p, sizeof p, "%s/%s", root, TG_FILE_UI_BUSY);
    if (access(p, F_OK) == 0) return 1;
    snprintf(p, sizeof p, "%s/%s", root, TG_FILE_POPUP_LOCK);
    int fd = open(p, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int held = flock(fd, LOCK_SH | LOCK_NB) != 0;
    close(fd);
    return held;
}

static int g_rec_key = -1;                                /* N3: the OK key's record toggle (key thread; -1 not pressed yet), in the status file's record= */
static int g_rec_dirty;                                   /* the key changed it: the status file now */
static void *key_thread(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "oo_key");
    char dev_b[64], dev_u[64];
    snprintf(dev_b, sizeof dev_b, "/dev/input/%s", TG_KEY_BACK_DEV);
    snprintf(dev_u, sizeof dev_u, "/dev/input/%s", TG_KEY_UP_DEV);
    int fd_b = open(dev_b, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    int fd_u = (strcmp(dev_b, dev_u) == 0) ? fd_b : open(dev_u, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    struct pollfd pfds[2];
    int nfds = 0;
    if (fd_b >= 0) { pfds[nfds].fd = fd_b; pfds[nfds].events = POLLIN; nfds++; }
    if (fd_u >= 0 && fd_u != fd_b) { pfds[nfds].fd = fd_u; pfds[nfds].events = POLLIN; nfds++; }

    while (!g_stop && !g_keys_quit && nfds > 0) {
        if (poll(pfds, (nfds_t)nfds, 150) <= 0) continue;
        for (int k = 0; k < nfds; k++) {
            if (!(pfds[k].revents & POLLIN)) continue;
            struct input_event ev[16];
            ssize_t n = read(pfds[k].fd, ev, sizeof ev);
            for (ssize_t i = 0; i < n / (ssize_t)sizeof ev[0]; i++) {
                if (ev[i].type != EV_KEY || ev[i].value != 1) continue;
                if (buttons_taken()) continue;
                if (ev[i].code == TG_KEY_BACK_CODE) { g_stop = 1; break; }
#if TG_CAPS_CP      /* the N3 has no Record button: OK starts and stops the goggles' recorder (the lease claims the key) */
                if (ev[i].code == TG_KEY_OK_CODE) {
                    const int now_on = __atomic_load_n(&g_rec_key, __ATOMIC_RELAXED) != 1;
                    __atomic_store_n(&g_rec_key, now_on, __ATOMIC_RELAXED);
                    __atomic_store_n(&g_rec_dirty, 1, __ATOMIC_RELAXED);
                    fprintf(stderr, "open_ofdm: OK key: record %s\n", now_on ? "start" : "stop");
                }
#endif
                if (ev[i].code == TG_KEY_UP_CODE)   __atomic_fetch_add(&g_ch_delta, -1, __ATOMIC_RELAXED);
                if (ev[i].code == TG_KEY_DOWN_CODE) __atomic_fetch_add(&g_ch_delta, +1, __ATOMIC_RELAXED);
            }
        }
    }
    if (fd_u >= 0 && fd_u != fd_b) close(fd_u);
    if (fd_b >= 0) close(fd_b);
    return NULL;
}

static void keys_start(void) {
    if (!g_key_started) g_key_started = (pthread_create(&g_key_th, NULL, key_thread, NULL) == 0);
}

static void keys_stop(void) {
    if (g_key_started) { g_keys_quit = 1; pthread_join(g_key_th, NULL); g_key_started = 0; g_keys_quit = 0; }
}

/* ---- Status file for tinkerglass console Home ---- */
static int g_rec_by_osd;                                  /* the setting: anybody's picture could carry the sign */
static rec_switch_t g_rec_switch = { -1, -1, 0 };          /* main thread: the pilot's record switch (entry.c reads it) */

static void write_home_status(const char *tone, const char *value, const char *detail,
                              const char *short_word, int level) {
    const char *run_dir = getenv("TG_RUN_DIR");
    if (!run_dir || !run_dir[0]) return;
    char path[256], body[512], self[64];
    snprintf(path, sizeof path, "%s/status", run_dir);
    tg_status_self(self, sizeof self);
    snprintf(body, sizeof body,
             "%stone=%s\nvalue=%s\ndetail=%s\nshort=%s\nlevel=%d\npill=signal %s - %d\nhud_battery=%d\nrecord=%d\n",
             self, tone, value, detail, short_word, level, tone, level, hud_battery_known(),
             __atomic_load_n(&g_rec_key, __ATOMIC_RELAXED) >= 0 ? __atomic_load_n(&g_rec_key, __ATOMIC_RELAXED) : g_rec_switch.is);
    if (g_later.running) later(LATER_STATUS, path, body);
    else tg_status_store(path, body);
}

/* ---- Live screen helper ---- */
typedef struct {
    int      screen_w, screen_h;
    int      screen_ok;
    pthread_mutex_t screen_mu;
    int      freq_mhz;
    ofdm_band_t band;
    ofdm_frontend_t *fe;             /* of the current tune; on_live_frame runs on its worker */
    uint64_t shown_frames;
    uint64_t last_frame_us;
    uint64_t tuned_us;
} live_ctx_t;

/* What the status screen shows besides its headline; NULL before the stream runs */
typedef struct {
    int      gain_db;
    uint32_t peak;
    int      sync, locked, video; /* acquisition steps reached */
    double   evm_db, cp;
} live_info_t;

static int link_bars(double evm_db) {
    return evm_db < -16.5 ? 4 : evm_db < -13.5 ? 3 : evm_db < -10.5 ? 2 : 1;
}

/* Rough input level: same scale as the scan's estimate */
static int est_dbm(uint32_t peak, int gain_db) {
    return (int)(-95.0 + 20.0 * log10(peak > 1u ? (double)peak : 1.0) - (double)gain_db);
}

/* Lock-free snapshot read every 200 ms by the HUD overlay thread (single writer: run_live loop). */
static uint64_t g_hud_word;   /* peak (0..15) | (gain+128)<<16 | ant<<24 | locked<<26 | mode_id<<28 */
static int      g_hud_evm10;
static int      g_hud_ch_idx = -1;
static uint32_t g_hud_ant_pwr[4];
static int g_hud_combined;      /* four antennas combined: all of them in use */
static int      g_show_osd = 1;
static int      g_diversity = 1;
static int      g_aspect = 0;      /* 0 = 16:9 fullscreen (1920x1080), 1 = native 1:1 */
static int      g_early = 1;       /* hand pictures to the display before their last rows are written */
static int      g_hide = 0;        /* show blocks received badly as they were in the picture before */
static int      g_div_changed = 0;

static int hud_mode_id(const ofdm_mode_t *mode) {
    if (!mode || !mode->name) return 0;
    if (!strncmp(mode->name, "720", 3)) return 2;
    if (!strncmp(mode->name, "540", 3)) return 1;
    if (!strncmp(mode->name, "1080", 4)) return 3;
    return 0;
}

static const char *hud_mode_tag(int id) {
    static const char *const T[4] = { "OFDM", "540P", "720P", "1080" };
    return T[id & 3];
}

static void hud_update_state(uint32_t peak, int gain_db, int ant, int locked, const ofdm_mode_t *mode,
                             double evm_db, int ch_idx) {
    const uint32_t pk = peak > 0xffffu ? 0xffffu : peak;
    int g = gain_db + 128;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    const uint64_t w = (uint64_t)pk
                     | ((uint64_t)(uint32_t)g << 16)
                     | ((uint64_t)((unsigned)ant & 3u) << 24)
                     | ((uint64_t)(locked ? 1u : 0u) << 26)
                     | ((uint64_t)(unsigned)hud_mode_id(mode) << 28);
    __atomic_store_n(&g_hud_evm10, (int)lrint(evm_db * 10.0), __ATOMIC_RELAXED);
    __atomic_store_n(&g_hud_ch_idx, ch_idx, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hud_word, w, __ATOMIC_RELEASE);
}

static void hud_sample(hud_in_t *in) {
    const uint64_t w = __atomic_load_n(&g_hud_word, __ATOMIC_ACQUIRE);
    const uint32_t peak = (uint32_t)(w & 0xffffu);
    const int gain = (int)((w >> 16) & 0xffu) - 128;
    const unsigned ant = (unsigned)((w >> 24) & 3u);
    const int locked = (int)((w >> 26) & 1u);
    const int mode_id = (int)((w >> 28) & 3u);
    const int ch = __atomic_load_n(&g_hud_ch_idx, __ATOMIC_RELAXED);
    memset(in, 0, sizeof *in);
    in->ants = __atomic_load_n(&g_hud_combined, __ATOMIC_RELAXED) ? 0x0fu : 1u << ant;
    for (int a = 0; a < 4; a++) in->ant_pwr[a] = __atomic_load_n(&g_hud_ant_pwr[a], __ATOMIC_RELAXED);
    in->locked = locked;
    in->video = locked;
    in->signal_db = est_dbm(peak, gain);
    in->evm_db_x10 = __atomic_load_n(&g_hud_evm10, __ATOMIC_RELAXED);
    snprintf(in->channel, sizeof in->channel, "%s", ch >= 0 && ch < OFDM_NUM_CH ? OFDM_CH[ch].label : "--");
    snprintf(in->mode_tag, sizeof in->mode_tag, "%s", locked ? hud_mode_tag(mode_id) : "OFDM");
}

static void on_hud_settings(const ofdm_settings_t *set) {
    __atomic_store_n(&g_show_osd, set->osd, __ATOMIC_RELAXED);
    const int old = __atomic_exchange_n(&g_diversity, set->diversity, __ATOMIC_RELAXED);
    __atomic_store_n(&g_aspect, set->aspect, __ATOMIC_RELAXED);
    __atomic_store_n(&g_early, set->early, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hide, set->hide, __ATOMIC_RELAXED);
    __atomic_store_n(&g_rec_by_osd, set->rec_switch, __ATOMIC_RELAXED);
    if (old != set->diversity) __atomic_store_n(&g_div_changed, 1, __ATOMIC_RELAXED);
}

/* Caller must hold ctx->screen_mu. */
static void ensure_screen(live_ctx_t *ctx, int w, int h) {
    if (ctx->screen_ok && ctx->screen_w == w && ctx->screen_h == h) return;
    if (ctx->screen_ok) {
        if (screen_resize(w, h) == 0) {
            ctx->screen_w = w;
            ctx->screen_h = h;
        }
        return;
    }
    if (screen_open(w, h, screen_wait_cb) == 0) {
        ctx->screen_ok = 1;
        ctx->screen_w = w;
        ctx->screen_h = h;
    } else {
        ctx->screen_ok = 0;
    }
}

/* Laid out like the OpenOFDM goggles' own menu: a dark status bar, a grey panel with red rules left and right, and its
 * scan page's white progress bar with a green fill (here: how far the receiver got, RF -> SYNC -> LOCK -> VIDEO). */
static void draw_status_screen(live_ctx_t *ctx, const char *headline, hud_color_t tone,
                               const char *subline, const live_info_t *in) {
    pthread_mutex_lock(&ctx->screen_mu);
    if (!ctx->screen_ok) {
        const int dw = (ctx->band == OFDM_BAND_NARROW) ? 720 : 1280;
        const int dh = (ctx->band == OFDM_BAND_NARROW) ? 536 : 720;
        ensure_screen(ctx, dw, dh);
    }
    if (!ctx->screen_ok) { pthread_mutex_unlock(&ctx->screen_mu); return; }
    screen_buf_t *b = screen_get();
    if (!b) { pthread_mutex_unlock(&ctx->screen_mu); return; }
    const int W = ctx->screen_w, H = ctx->screen_h, S = b->stride;
    uint8_t *Y = b->y, *UV = b->uv;
    const int ch = ofdm_ch_index(ctx->freq_mhz);
    const char *label = ch < 0 ? "CH" : OFDM_CH[ch].label;
    const int px = 24, pw = W - 2 * px, ix = px + 30, iw = pw - 60;
    char t[96];

    hud_fill(Y, UV, W, H, S, 0, 0, W, H, HUD_BG);

    /* status bar */
    hud_fill(Y, UV, W, H, S, 0, 0, W, 40, HUD_BAR);
    hud_text(Y, W, H, S, 14, 10, 3, "OPENOFDM", 235);
    snprintf(t, sizeof t, "RF: OPENOFDM %s", label);
    hud_text(Y, W, H, S, 184, 13, 2, t, 235);
    snprintf(t, sizeof t, "%s", ctx->band == OFDM_BAND_NARROW ? "540P60 NARROW" : "WIDE 27M");
    hud_text(Y, W, H, S, W - 14 - hud_text_w(t, 2), 13, 2, t, 235);

    /* panel and its cyan accent rules */
    hud_fill(Y, UV, W, H, S, px, 40, pw, H - 40, HUD_PANEL);
    hud_fill(Y, UV, W, H, S, px, 40, 2, H - 40, HUD_CYAN);
    hud_fill(Y, UV, W, H, S, px + pw - 2, 40, 2, H - 40, HUD_CYAN);

    /* the channel and its frequency */
    hud_text(Y, W, H, S, ix, 66, 8, label, 235);
    snprintf(t, sizeof t, "%d MHZ", ctx->freq_mhz);
    hud_text(Y, W, H, S, ix + hud_text_w(label, 8) + 28, 74, 3, t, 235);
    if (ch >= 0) hud_text(Y, W, H, S, ix + hud_text_w(label, 8) + 28, 108, 2, OFDM_CH[ch].band, 150);

    /* the progress bar, then the headline and what to do */
    int steps = 0;
    if (in) {
        const int rf = est_dbm(in->peak, in->gain_db) > -85;
        steps = in->video ? 4 : in->locked ? 3 : in->sync ? 2 : rf ? 1 : 0;
    }
    hud_fill(Y, UV, W, H, S, ix, 150, iw, 20, HUD_WHITE);
    if (steps) hud_fill(Y, UV, W, H, S, ix, 150, iw * steps / 4, 20, steps == 4 ? HUD_GREEN : HUD_DGREEN);
    static const char *const names[4] = { "RF", "SYNC", "LOCK", "VIDEO" };
    for (int i = 0; i < 4; i++) {
        const int sx = ix + iw * (i + 1) / 4;
        hud_text(Y, W, H, S, sx - hud_text_w(names[i], 2) - 6, 180, 2, names[i], i < steps ? 235 : 90);
    }
    hud_text_c(Y, UV, W, H, S, ix, 222, 3, headline, tone);
    if (subline) hud_text(Y, W, H, S, ix, 260, 2, subline, 235);

    if (in) {
        /* signal: the goggles' bars, and the numbers */
        const int dbm = est_dbm(in->peak, in->gain_db);
        const int lvl = dbm > -45 ? 5 : dbm > -55 ? 4 : dbm > -65 ? 3 : dbm > -75 ? 2 : dbm > -85 ? 1 : 0;
        hud_text(Y, W, H, S, ix, 318, 2, "SIGNAL", 150);
        for (int i = 0; i < 5; i++) {
            const int bh = 10 + i * 7;
            hud_fill(Y, UV, W, H, S, ix + 100 + i * 14, 340 - bh, 9, bh, i < lvl ? HUD_GREEN : HUD_LINE);
        }
        snprintf(t, sizeof t, "%d DBM", dbm);
        hud_text(Y, W, H, S, ix + 190, 318, 2, t, 235);

        if (in->locked) snprintf(t, sizeof t, "GAIN %d DB   EVM %.1f DB   CP %.2f", in->gain_db, in->evm_db, in->cp);
        else snprintf(t, sizeof t, "GAIN %d DB   CP %.2f", in->gain_db, in->cp);
        hud_text(Y, W, H, S, ix, 364, 2, t, 150);
    }

    /* the key line, at the panel's foot */
    hud_fill(Y, UV, W, H, S, ix, H - 58, iw, 2, HUD_LINE);
    hud_text(Y, W, H, S, ix, H - 40, 2, "UP/DOWN  CHANNEL      BACK  EXIT", 150);
    screen_push(b);
    pthread_mutex_unlock(&ctx->screen_mu);
}

/* The flight controller's OSD (MSP DisplayPort) in the 5x7 font: letters, digits and the few signs it has;
 * Betaflight's own symbols (arrows, battery, ...) are left out. */
static int osd_shows(uint16_t v) {
    return (v >= '0' && v <= '9') || (v >= 'A' && v <= 'Z') || (v && v < 128 && strchr(".:-/%()+=", (int)v));
}

/* Only rows top..top+n of a w x h picture, y = the first of them; y NULL: is there anything to draw? */
static int draw_osd_rows(uint8_t *y, int stride, int w, int h, const ofdm_osd_t *o, int top, int n) {
    if (o->cols <= 0 || o->rows <= 0) return 0;
    const int cw = w / o->cols, chh = h / o->rows;
    int scale = cw / 6 < chh / 8 ? cw / 6 : chh / 8;
    if (scale < 1) scale = 1;
    for (int r = 0; r < o->rows && r < OFDM_OSD_ROWS; r++) {
        const int y0 = r * chh + (chh - 7 * scale) / 2 - top;
        if (y0 + 7 * scale + 1 <= 0 || y0 - 1 >= n) continue;
        for (int c = 0; c < o->cols && c < OFDM_OSD_COLS; c++) {
            const uint16_t v = o->cell[r][c];
            if (!osd_shows(v) || (c && __atomic_load_n(&g_rec_by_osd, __ATOMIC_RELAXED) && rec_switch_at(o, r, c - 1))) continue;
            if (!y) return 1;
            const char s[2] = { (char)v, 0 };
            hud_text_rim(y, w, n, stride, c * cw + (cw - 5 * scale) / 2, y0, scale, s, 235);
        }
    }
    return 0;
}

/* Picture decoding on its own threads, see picstream.h */
typedef struct {
    pic_stream_t  ps;
    live_ctx_t   *lctx;
    pthread_mutex_t mu;                                        /* the counters below, since the last log line */
    uint32_t      n_pic, us_tail, us_tail_max, us_push, us_cpu, n_early, n_late, n_sync;
    int64_t       us_sync;                                     /* whole picture received -> the sync that shows it */
} pic_worker_t;

static void first_in_line(int prio);

/* A copy of this program's log on the SD card (OPENOFDM/open_ofdm.log), next to DCIM: readable from a computer through the
 * goggles' USB drive or a card reader, without ADB. stderr goes through a pipe; a thread writes each piece to the log file
 * and to the card, flushed to the card every 2 s, the card's copy at most 8 MB. Only the card's absence turns it off. */
#define SD_LOG_DIR "/mnt/media_rw/sdcard0/OPENOFDM"
/* Tests chosen on the card, no new build: OPENOFDM/test.txt, lines "key=value" (2026-12-20). cp=0: no second core
 * (one antenna at 30.72 MS/s); ant=0..3 (R0 R1 A3 A2): that antenna alone; ant_test=1: each antenna alone in turn
 * after 20 s, 12 s each, then the choice again; filter_ab=1: stock filter first, wide after 20 s */
static struct { int cp_off, ant, ant_test, filter_ab, cpmode, cal; } g_test = { 0, -1, 0, 0, 0, 1 };   /* without test.txt: all four combined (N3: on its second core) */
static void test_read(void) {
    FILE *f = fopen(SD_LOG_DIR "/test.txt", "r");
    if (!f) { fprintf(stderr, "open_ofdm: tests: none (" SD_LOG_DIR "/test.txt absent)\n"); return; }
    char ln[96];
    while (fgets(ln, sizeof ln, f)) {
        int v;
        if (sscanf(ln, " cp = %d", &v) == 1) g_test.cp_off = !v;
        else if (sscanf(ln, " ant_test = %d", &v) == 1) g_test.ant_test = !!v;
        else if (sscanf(ln, " ant = %d", &v) == 1) g_test.ant = v >= 0 && v < 4 ? v : -1;
        else if (sscanf(ln, " filter_ab = %d", &v) == 1) g_test.filter_ab = !!v;
        else if (sscanf(ln, " cpmode = %d", &v) == 1) g_test.cpmode = v & 63;
        else if (sscanf(ln, " cal = %d", &v) == 1) g_test.cal = !!v;
    }
    fclose(f);
    if (g_test.ant >= 0 || g_test.ant_test) g_test.cp_off = 1;     /* one antenna: not through the combining */
    fprintf(stderr, "open_ofdm: tests: cp=%d ant=%d ant_test=%d filter_ab=%d cpmode=%d cal=%d\n", !g_test.cp_off,
            g_test.ant, g_test.ant_test, g_test.filter_ab, g_test.cpmode, g_test.cal);
}
static const char *g_filter_tag = "stock";    /* the receive filter now, for the spectrum line */
#define SD_LOG_MAX (8u << 20)
static struct { int in, out, sd; off_t sd_len; } g_tee = { -1, -1, -1, 0 };
static void *tee_thread(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "oo_tee");
    char buf[4096];
    uint64_t synced = now_us();
    for (;;) {
        const ssize_t n = read(g_tee.in, buf, sizeof buf);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; break; }
        if (g_tee.out >= 0 && write(g_tee.out, buf, (size_t)n) < 0) { }
        if (g_tee.sd >= 0 && g_tee.sd_len + n <= (off_t)SD_LOG_MAX) {
            if (write(g_tee.sd, buf, (size_t)n) == n) g_tee.sd_len += n;
            if (now_us() - synced >= 2000000u) { fdatasync(g_tee.sd); synced = now_us(); }
        }
    }
    return NULL;
}
static void sd_log_tee(void) {
    if (g_tee.in >= 0 || access("/mnt/media_rw/sdcard0", W_OK) != 0) return;
    mkdir(SD_LOG_DIR, 0775);
    const int sd = open(SD_LOG_DIR "/open_ofdm.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0664);
    if (sd < 0) return;
    int p[2];
    if (pipe(p) < 0) { close(sd); return; }
    fflush(stderr);
    const int out = dup(STDERR_FILENO);         /* the log as it was: the run directory's file */
    if (out < 0 || dup2(p[1], STDERR_FILENO) < 0) { close(sd); close(p[0]); close(p[1]); if (out >= 0) close(out); return; }
    close(p[1]);
    g_tee.in = p[0]; g_tee.out = out; g_tee.sd = sd; g_tee.sd_len = lseek(sd, 0, SEEK_END);
    pthread_t th;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &a, tee_thread, NULL) != 0) {
        dup2(out, STDERR_FILENO);
        close(g_tee.in); close(out); close(sd);
        g_tee.in = g_tee.out = g_tee.sd = -1;
    }
    pthread_attr_destroy(&a);
    time_t tt = time(NULL);
    fprintf(stderr, "\n==== open_ofdm %s", ctime(&tt));
}

/* Debugging: while shot.req exists, the next picture is written as it goes to the panel (NV12, w x h in the name). */
#define SHOT_DIR "%s/open_ofdm/"     /* in ofdm_run_root() */
static int g_shot = 0;

static void shot_write(const screen_buf_t *b, int w, int h) {
    char path[96];
    snprintf(path, sizeof path, SHOT_DIR "shot_%dx%d.nv12", ofdm_run_root(), w, h);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    for (int y = 0; y < h; y++) fwrite(b->y + (size_t)y * (size_t)b->stride, 1, (size_t)w, f);
    for (int y = 0; y < h / 2; y++) fwrite(b->uv + (size_t)y * (size_t)b->stride, 1, (size_t)w, f);
    fclose(f);
}

static void finish_picture(live_ctx_t *ctx, screen_buf_t *b, const ofdm_mode_t *mode,
                           const ofdm_osd_t *osd) {
    if (osd && __atomic_load_n(&g_show_osd, __ATOMIC_RELAXED))     /* NULL: it is in the picture already */
        draw_osd_rows(b->y, b->stride, mode->w, mode->h, osd, 0, mode->h);
    if (mode && __atomic_exchange_n(&g_shot, 0, __ATOMIC_RELAXED)) shot_write(b, mode->w, mode->h);
    pthread_mutex_lock(&ctx->screen_mu);
    screen_push(b);
    __atomic_fetch_add(&ctx->shown_frames, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&ctx->last_frame_us, now_us(), __ATOMIC_RELEASE);
    pthread_mutex_unlock(&ctx->screen_mu);
}

static void pin_core(int core) {
    const long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n < 4) return;
    cpu_set_t cs;
    CPU_ZERO(&cs);
    if (core >= 0 && core < n) {
        CPU_SET(core, &cs);
    } else {
        for (long c = 0; c < n && c < CPU_SETSIZE; c++) CPU_SET((int)c, &cs);
    }
    sched_setaffinity(0, sizeof cs, &cs);
}

static screen_buf_t *pic_screen(live_ctx_t *ctx, int w, int h) {
    screen_buf_t *b = NULL;
    for (int i = 0; i < 8 && !b; i++) {                        /* all in use: one comes back with the next refresh */
        if (i) usleep(500);
        pthread_mutex_lock(&ctx->screen_mu);
        ensure_screen(ctx, w, h);
        const int ok = ctx->screen_ok && ctx->screen_w == w && ctx->screen_h == h;
        if (ok) b = screen_get();
        pthread_mutex_unlock(&ctx->screen_mu);
        if (!ok) break;
    }
    return b;
}

/* The OSD as of the last picture: this one's is complete only at its end */
typedef struct { ofdm_osd_t osd; int w, h, on; } pic_osd_t;

static int pic_osd_rows(void *ctx, uint8_t *y, int stride, int top, int n) {
    const pic_osd_t *o = (const pic_osd_t *)ctx;
    return o->on ? draw_osd_rows(y, stride, o->w, o->h, &o->osd, top, n) : 0;
}

/* Hands the picture over as soon as the panel cannot catch up with the rows still to be written */
typedef struct {
    live_ctx_t   *ctx;
    screen_buf_t *b;
    int           on, rows, lh, row_us, pushed;
    uint64_t      sync;                                        /* with pushed: when the panel starts to read it */
} pic_early_t;

static void pic_row_done(void *vctx, int row) {
    pic_early_t *e = (pic_early_t *)vctx;
    if (!e->on) return;
    if (e->pushed) { screen_rows(e->b, row * e->lh, (row + 1) * e->lh); return; }
    const uint64_t now = now_us();
    beam_t bm;
    screen_beam(&bm);
    if (!beam_go(&bm, now, now + (uint64_t)((e->rows - 1 - row) * e->row_us))) return;
    e->sync = beam_next(&bm, now);
    e->pushed = 1;
    finish_picture(e->ctx, e->b, NULL, NULL);
}

static void *pic_worker_fn(void *arg) {
    pic_worker_t *w = (pic_worker_t *)arg;
    pthread_setname_np(pthread_self(), "oo_pic");
    pin_core(-1);                                           /* any core, whatever the caller was pinned to */
    /* As the analog mod's scaler: ahead of the goggles' ordinary programs, below the radio and decoder threads (5..10).
     * It takes ~10 ms of one core per 16.7 ms picture and sleeps between rows, so it needs no second thread then. */
    first_in_line(4);
    struct sched_param sp;
    int pol = SCHED_OTHER;
    pthread_getschedparam(pthread_self(), &pol, &sp);
    if (pol != SCHED_FIFO) fprintf(stderr, "open_ofdm: picture thread is not real-time, using two\n");
    const int sc_stride = (OFDM_MAX_W + 255) & ~255;        /* sizes that do not stretch in bands go through here */
    uint8_t *sc_y = NULL, *sc_uv = NULL;
    pic_job_t job;
    pic_job_start(&job, pol != SCHED_FIFO);
    static pic_osd_t po;
    memset(&po, 0, sizeof po);
    job.over = pic_osd_rows;
    job.over_ctx = &po;
    pic_early_t early = { .ctx = w->lctx };
    job.row_done = pic_row_done;
    job.row_ctx = &early;
    ofdm_hide_t hide;
    const int can_hide = ofdm_hide_init(&hide) == 0;

    pic_slot_t *s;
    while ((s = ps_claim(&w->ps)) != NULL) {
        const ofdm_mode_t *mode = s->mode;
        int fill = __atomic_load_n(&g_aspect, __ATOMIC_RELAXED) == 0;
        const int bands = !fill || bands_ok(mode);
        if (!bands && !sc_y) {
            sc_y  = (uint8_t *)malloc((size_t)sc_stride * (size_t)OFDM_MAX_H);
            sc_uv = (uint8_t *)malloc((size_t)sc_stride * (size_t)(OFDM_MAX_H / 2));
            if (!sc_y || !sc_uv) { free(sc_y); free(sc_uv); sc_y = sc_uv = NULL; }
        }
        if (!bands && !sc_y) fill = 0;
        ofdm_mode_t shown_mode = *mode;                     /* what is on the panel: mode, or mode stretched to 16:9 */
        if (fill) { shown_mode.w = 1920; shown_mode.h = 1080; }

        int ok = 0;
        uint32_t cpu = 0;
        screen_buf_t *cur = NULL;
        if (ps_wait(s, 0)) {                                /* no screen for a beginning that turns out to be nothing */
            cur = pic_screen(w->lctx, shown_mode.w, shown_mode.h);
            po.w = shown_mode.w; po.h = shown_mode.h;
            po.on = __atomic_load_n(&g_show_osd, __ATOMIC_RELAXED);
            early.b = cur;
            early.pushed = 0;
            early.rows = mode->rows;
            early.lh = 8 * 1080 / mode->h;
            early.row_us = (mode->frame - mode->picture_from) * (mode->band == OFDM_BAND_WIDE ? 40 : 63) / mode->rows + 1;
            early.on = fill && __atomic_load_n(&g_early, __ATOMIC_RELAXED) && !__atomic_load_n(&g_shot, __ATOMIC_RELAXED);
            job.hide = can_hide && __atomic_load_n(&g_hide, __ATOMIC_RELAXED) ? &hide : NULL;
            if (!job.hide) hide.units = 0;                  /* turned on again: nothing remembered from before */
            if (cur && (bands || !fill)) {
                ok = pic_job_run(&job, s, cur->y, cur->uv, cur->stride, fill);
                cpu = __atomic_load_n(&job.cpu_us, __ATOMIC_RELAXED);
            } else if (cur && (ps_wait(s, 0xffff) & PS_DONE)) {
                ofdm_decode_frame_nv12(mode, s->cells, s->n_cells, sc_y, sc_uv, sc_stride);
                nv12_upscale(sc_y, sc_uv, sc_stride, mode->w, mode->h, cur->y, cur->uv, cur->stride, 1920, 1080);
                ok = 1;
            }
        }
        if (ok) {
            const uint64_t t_end = s->t_done, t_drawn = now_us();
            const int was_early = early.pushed && bands;
            if (!was_early) {
                beam_t bm;
                finish_picture(w->lctx, cur, &shown_mode, (bands || !fill) ? NULL : &s->osd);
                screen_beam(&bm);
                early.sync = beam_next(&bm, now_us());
            }
            const uint64_t t = now_us();
            const uint32_t tail = t > t_end ? (uint32_t)(t - t_end) : 0u;
            pthread_mutex_lock(&w->mu);
            w->n_pic++;
            w->n_early += (uint32_t)was_early;
            w->n_late += was_early && t_drawn > early.sync + BEAM_LAST;
            if (early.sync) { w->n_sync++; w->us_sync += (int64_t)early.sync - (int64_t)t_end; }
            w->us_tail += tail;
            w->us_push += (uint32_t)(t - t_drawn);
            w->us_cpu += cpu;
            if (tail > w->us_tail_max) w->us_tail_max = tail;
            pthread_mutex_unlock(&w->mu);
            po.osd = s->osd;
        } else if (cur && !(early.on && early.pushed)) {       /* handed over already: the display gives it back */
            pthread_mutex_lock(&w->lctx->screen_mu);
            screen_put_back(cur);
            pthread_mutex_unlock(&w->lctx->screen_mu);
        }
        ps_release(&w->ps, !ok);
    }
    pic_job_stop(&job);
    ofdm_hide_free(&hide);
    free(sc_y);
    free(sc_uv);
    return NULL;
}

/* tail: from the whole picture received to handed to the display, push (OSD and hand-over) included;
 * cpu: decoding and stretching; sync: from the whole picture received to the refresh that shows it (negative: it began
 * before the end); early: handed over before the last row; late: of those, with a row written after the panel read it */
static void pic_times(pic_worker_t *w, char *out, size_t n) {
    pthread_mutex_lock(&w->mu);
    const double k = w->n_pic ? 1e-3 / w->n_pic : 0.0;
    snprintf(out, n, "pic/2s=%u tail=%.1f max=%.1f push=%.1f cpu=%.1fms ab=%llu", w->n_pic, w->us_tail * k,
             w->us_tail_max * 1e-3, w->us_push * k, w->us_cpu * k, (unsigned long long)w->ps.aborted);
    w->n_pic = w->us_tail = w->us_tail_max = w->us_push = w->us_cpu = 0;
    screen_stats_t ss;
    screen_stats(&ss);                       /* flip: from a push to the display letting go of the picture before it */
    size_t at = strlen(out);
    beam_t bm;
    screen_beam(&bm);
    snprintf(out + at, n - at, " sync=%.1fms early=%u late=%u beam=%d/%.0f", w->n_sync ? (double)w->us_sync * 1e-3 / w->n_sync : 0.0,
             w->n_early, w->n_late, bm.steady, bm.period);
    w->n_sync = w->n_early = w->n_late = 0;
    w->us_sync = 0;
    at = strlen(out);
    snprintf(out + at, n - at, " flip=%.1f/%.1f/%.1fms", ss.flip_min * 1e-3, ss.flips ? ss.flip_sum * 1e-3 / ss.flips : 0.0,
             ss.flip_max * 1e-3);
    pthread_mutex_unlock(&w->mu);
}

/* both on the decoder's thread: the cells are only valid during the call */
static void on_live_row(void *vctx, int row, const uint8_t *cells, size_t n, const ofdm_mode_t *mode) {
    pic_worker_t *w = (pic_worker_t *)vctx;
    if (row < 0) ps_begin(&w->ps, mode);
    else ps_row(&w->ps, row, cells, n, mode);
}

static void on_live_frame(void *vctx, const uint8_t *cells, size_t n_cells, const ofdm_mode_t *mode) {
    pic_worker_t *w = (pic_worker_t *)vctx;
    if (mode) ps_end(&w->ps, cells, n_cells, mode, ofdm_frontend_osd(w->lctx->fe));
}

/* ---- Replay ---- */
typedef struct {
    const char *ppm_path;
    int ppm_written;
    int save_at;
    int bench_nv12;
    int do_qa;
    int do_video0;
    int screen_ok;
    int screen_w, screen_h;
    ofdm_nv12_qa_t qa;
    uint64_t frames;
    uint64_t idct_us;
    uint8_t *rgbx;
    uint8_t *nv12_y;
    uint8_t *nv12_uv;
    int nv12_stride;
} replay_ctx_t;

static void on_replay_frame(void *vctx, const uint8_t *cells, size_t n_cells, const ofdm_mode_t *mode) {
    replay_ctx_t *ctx = (replay_ctx_t *)vctx;
    const uint64_t fidx = ctx->frames++;
    if ((ctx->bench_nv12 || ctx->do_qa || ctx->do_video0) && mode) {
        if (ctx->do_video0) {
            if (!ctx->screen_ok) {
                if (screen_open(mode->w, mode->h, screen_wait_cb) == 0) {
                    ctx->screen_ok = 1;
                    ctx->screen_w = mode->w;
                    ctx->screen_h = mode->h;
                }
            } else if (ctx->screen_w != mode->w || ctx->screen_h != mode->h) {
                if (screen_resize(mode->w, mode->h) == 0) {
                    ctx->screen_w = mode->w;
                    ctx->screen_h = mode->h;
                }
            }
        }
        screen_buf_t *sb = (ctx->do_video0 && ctx->screen_ok) ? screen_get() : NULL;
        if (sb) {
            const uint64_t t0 = now_us();
            ofdm_decode_frame_nv12(mode, cells, n_cells, sb->y, sb->uv, sb->stride);
            ctx->idct_us += now_us() - t0;
            if (ctx->do_qa) {
                ofdm_nv12_qa_push(&ctx->qa, sb->y, sb->uv, (uint32_t)mode->w, (uint32_t)mode->h, (uint32_t)sb->stride);
            }
            screen_push(sb);
        } else {
            if (!ctx->nv12_y) {
                ctx->nv12_stride = (OFDM_MAX_W + 255) & ~255;
                ctx->nv12_y = (uint8_t *)malloc((size_t)ctx->nv12_stride * (size_t)OFDM_MAX_H);
                ctx->nv12_uv = (uint8_t *)malloc((size_t)ctx->nv12_stride * (size_t)(OFDM_MAX_H / 2));
            }
            if (ctx->nv12_y && ctx->nv12_uv) {
                const uint64_t t0 = now_us();
                ofdm_decode_frame_nv12(mode, cells, n_cells, ctx->nv12_y, ctx->nv12_uv, ctx->nv12_stride);
                ctx->idct_us += now_us() - t0;
                if (ctx->do_qa) {
                    ofdm_nv12_qa_push(&ctx->qa, ctx->nv12_y, ctx->nv12_uv,
                                      (uint32_t)mode->w, (uint32_t)mode->h, (uint32_t)ctx->nv12_stride);
                }
            }
        }
    }
    if (ctx->ppm_path && !ctx->ppm_written && (int)fidx >= ctx->save_at && mode) {
        if (!ctx->rgbx) ctx->rgbx = (uint8_t *)malloc((size_t)OFDM_MAX_W * (size_t)OFDM_MAX_H * 4u);
        if (!ctx->rgbx) return;
        ofdm_decode_frame_rgbx(mode, cells, n_cells, ctx->rgbx);
        FILE *f = fopen(ctx->ppm_path, "wb");
        if (f) {
            uint8_t row[OFDM_MAX_W * 3u];
            fprintf(f, "P6\n%d %d\n255\n", mode->w, mode->h);
            for (int y = 0; y < mode->h; y++) {
                const uint8_t *src = ctx->rgbx + (size_t)y * (size_t)mode->w * 4u;
                for (int x = 0; x < mode->w; x++) {
                    row[3 * x]     = src[4 * x];
                    row[3 * x + 1] = src[4 * x + 1];
                    row[3 * x + 2] = src[4 * x + 2];
                }
                fwrite(row, 1, (size_t)mode->w * 3u, f);
            }
            fclose(f);
            ctx->ppm_written = 1;
        }
    }
}

/* ---- Band Scanner & Auto-Band Detector: cyclic-prefix correlation ---- */
static double cp_corr_score(const int16_t *iq, size_t pairs, double fs_mhz, int msps) {
    /* Delay = round(1024 * fs_mhz / msps): e.g. 1234 for 17 MS/s @ 20.48, 1165 for 27 MS/s @ 30.72 */
    size_t delay = (size_t)((1024.0 * fs_mhz) / (double)msps + 0.5);
    if (pairs <= delay + 2048u) return 0.0;
    double step = 3.0 * 64.0 * (double)msps / (1056.0 * fs_mhz);
    double re[64] = {0}, im[64] = {0}, pw[64] = {0}, sc[64] = {0};
    double ph = 0.0;
    for (size_t i = 0; i + delay < pairs; i += 3) {
        int b = (int)ph;
        double xr = iq[2 * i], xi = iq[2 * i + 1];
        double ur = iq[2 * (i + delay)], ui = iq[2 * (i + delay) + 1];
        re[b] += xr * ur + xi * ui;
        im[b] += xr * ui - xi * ur;
        pw[b] += xr * xr + xi * xi + ur * ur + ui * ui;
        ph += step;
        if (ph >= 64.0) ph -= 64.0;
    }
    for (int b = 0; b < 64; b++) if (pw[b] > 0.0) sc[b] = 2.0 * hypot(re[b], im[b]) / pw[b];
    for (int i = 1; i < 64; i++) {
        double v = sc[i]; int j = i - 1;
        while (j >= 0 && sc[j] > v) { sc[j + 1] = sc[j]; j--; }
        sc[j + 1] = v;
    }
    return sc[63] - sc[32];
}

static void print_qa_summary(ofdm_nv12_qa_t *qa) {
    ofdm_nv12_qa_summary_t qs;
    ofdm_nv12_qa_finish(qa, &qs);
    if (qs.best_idx >= 0) {
        fprintf(stderr, "[video-qa] best=frame#%d score=%+.3f y_std=%.1f spat_r=%.3f uv_jit=%.2f\n",
                qs.best_idx, qs.best_score, qs.best_ys, qs.best_sr, qs.best_uv);
    }
    if (qs.worst_idx >= 0) {
        fprintf(stderr, "[video-qa] worst=frame#%d score=%+.3f y_std=%.1f spat_r=%.3f uv_jit=%.2f\n",
                qs.worst_idx, qs.worst_score, qs.worst_ys, qs.worst_sr, qs.worst_uv);
    }
    fprintf(stderr,
            "[video-qa] frames=%d splash=%d y_std=%.2f spat_r=%.3f uv_jit=%.2f "
            "inter_med=%.2f inter_mean=%.2f bad_vis=%d frozen=%d\n",
            qs.frames, qs.splash, qs.y_std, qs.spat_r, qs.uv_jit,
            qs.inter_med, qs.inter_mean, qs.bad_vis, qs.frozen);
}

static int run_replay(const char *path, uint32_t in_hz, int band_sel, double offset_hz,
                      const char *ppm_path, const char *best_ppm, const char *worst_ppm,
                      int save_at, int bench_nv12, int do_qa, int do_video0) {
    const int is_stdin = (strcmp(path, "-") == 0);
    FILE *f = is_stdin ? stdin : fopen(path, "rb");
    if (!f) { fprintf(stderr, "open_ofdm: cannot open %s: %s\n", path, strerror(errno)); return 1; }
    replay_ctx_t rctx;
    memset(&rctx, 0, sizeof rctx);
    rctx.ppm_path   = ppm_path;
    rctx.save_at    = save_at;
    rctx.bench_nv12 = bench_nv12;
    rctx.do_qa      = do_qa;
    rctx.do_video0  = do_video0;
    ofdm_nv12_qa_init(&rctx.qa, 0);
    ofdm_nv12_qa_set_save_paths(&rctx.qa, best_ppm, worst_ppm);

    uint32_t magic = 0;
    if (is_stdin || (fread(&magic, sizeof magic, 1, f) == 1 && (uint16_t)(magic & 0xffffu) == S2_OFDM_SYM_PKT_MAGIC)) {
        /* Phase C Sparrow2 demodulated symbol stream (.s2sym: 480 B/sym `struct s2_ofdm_sym_pkt`) */
        if (!is_stdin) rewind(f);
        ofdm_band_t band = (band_sel >= 0) ? (ofdm_band_t)band_sel : OFDM_BAND_WIDE;
        const uint32_t rate = (band == OFDM_BAND_NARROW) ? 17000000u : RADIO_RATE_OFDM27;
        ofdm_frontend_t *fe = ofdm_frontend_create(rate, 0.0, 8, band);
        if (!fe) { ofdm_nv12_qa_free(&rctx.qa); if (!is_stdin) fclose(f); return 1; }
        struct s2_ofdm_sym_pkt pkts[32];
        uint64_t syms = 0u;
        const uint64_t t0 = now_us();
        for (;;) {
            size_t got = fread(pkts, sizeof pkts[0], 32u, f);
            if (got == 0u) break;
            for (size_t i = 0; i < got; i++) {
                if (pkts[i].magic != S2_OFDM_SYM_PKT_MAGIC) continue;
                ofdm_frontend_push_s2_pkt(fe, pkts[i].sym_idx, pkts[i].ph, pkts[i].flags,
                                         pkts[i].inner_q15, pkts[i].evm_q15, pkts[i].band_pwr,
                                         pkts[i].dl_iq, pkts[i].nib, on_replay_frame, &rctx);
                syms++;
            }
        }
        const double secs = (double)(now_us() - t0) / 1e6;
        const double sig = (double)syms * 1056.0 / (double)rate;
        ofdm_status_t st;
        ofdm_frontend_status(fe, &st);
        const ofdm_osd_t *osd = ofdm_frontend_osd(fe);
        fprintf(stderr, "open_ofdm replay (s2sym): %llu syms (%.2f s) in %.3f s (%.1f%% RT, idct=%.2fs -> %.1f fps)\n",
                (unsigned long long)syms, sig, secs, 100.0 * secs / (sig + 1e-9),
                (double)rctx.idct_us / 1e6, (double)st.frames / (secs + 1e-9));
        fprintf(stderr, "open_ofdm replay (s2sym): frames=%llu dropped=%llu locked=%d mode=%s evm=%.2fdB osd_pkts=%llu osd_bad=%llu status=0x%02x\n",
                (unsigned long long)st.frames, (unsigned long long)st.dropped, st.locked,
                st.mode ? st.mode->name : "?", st.evm_db,
                (unsigned long long)osd->packets, (unsigned long long)osd->bad,
                osd->have_status ? osd->status[0] : 0u);
        if (do_qa) print_qa_summary(&rctx.qa);
        if (rctx.screen_ok) screen_close();
        ofdm_nv12_qa_free(&rctx.qa);
        free(rctx.rgbx); free(rctx.nv12_y); free(rctx.nv12_uv); ofdm_frontend_destroy(fe);
        if (!is_stdin) fclose(f);
        return st.frames > 0 ? 0 : 2;
    }
    rewind(f);
    if (fread(&magic, sizeof magic, 1, f) == 1 && magic == IQP_MAGIC) {
        /* the radio's frames as OFDM_DUMP wrote them: the live path, frame by frame (resampler with each frame's
         * shift, the equalizer on its own thread), timed against the samples' own time */
        struct iqp_frame_hdr first_h;
        rewind(f);
        uint32_t rate = RADIO_RATE_OFDM20;
        if (fread(&first_h, sizeof first_h, 1, f) == 1) {
            const uint8_t ff = first_h.fmt & IQP_FMT_MASK;
            if (ff == IQP_FMT_IQ44_30M) rate = RADIO_RATE_OFDM30;
            else if (ff == IQP_FMT_IQ44_27M || ff == IQP_FMT_IQ66_27M || ff == IQP_FMT_IQ88_27M) rate = RADIO_RATE_OFDM27;
        }
        rewind(f);
        ofdm_band_t band = (band_sel >= 0) ? (ofdm_band_t)band_sel : OFDM_BAND_WIDE;
        if (band_sel < 0) {
            const size_t cap = 65536u;
            int16_t *iq = (int16_t *)malloc(cap * 2u * sizeof *iq);
            uint8_t *tmp = (uint8_t *)malloc(RADIO_FRAME_MAX);
            struct iqp_frame_hdr h;
            size_t got = 0, plen;
            while (iq && tmp && got < cap && fread(&h, sizeof h, 1, f) == 1 && h.magic == IQP_MAGIC &&
                   (plen = iqp_payload_bytes(h.fmt, h.n)) <= RADIO_FRAME_MAX - sizeof h &&
                   fread(tmp, 1, plen, f) == plen) {
                const uint8_t fmt = h.fmt & IQP_FMT_MASK;
                size_t take = (got + h.n <= cap) ? h.n : (cap - got);
                if (fmt == IQP_FMT_IQ66_27M && take < h.n) take &= ~1u;
                if (take > 0) {
                    if (fmt == IQP_FMT_IQ88_27M)      ofdm_unpack_iq88(tmp, take, h.shift, iq + 2u * got);
                    else if (fmt == IQP_FMT_IQ66_27M) ofdm_unpack_iq66(tmp, take, h.shift, iq + 2u * got);
                    else                              ofdm_unpack_iq44(tmp, take, h.shift, iq + 2u * got);
                    got += take;
                }
            }
            if (iq && got > 4096u) {
                double cp17 = cp_corr_score(iq, got, (double)rate / 1e6, 17);
                double cp27 = cp_corr_score(iq, got, (double)rate / 1e6, 27);
                band = (cp27 >= cp17) ? OFDM_BAND_WIDE : OFDM_BAND_NARROW;
                fprintf(stderr, "open_ofdm replay: auto-band -> %s (cp17=%.2f cp27=%.2f)\n",
                        ofdm_band_name(band), cp17, cp27);
            }
            free(iq); free(tmp);
            rewind(f);
        }
        ofdm_frontend_t *fe = ofdm_frontend_create(in_hz, offset_hz, 8, band);
        ofdm_resampler_t rs;
        if (!fe || ofdm_resampler_init(&rs, rate, offset_hz, band) < 0 || ofdm_frontend_start_thread(fe) < 0) {
            if (fe) ofdm_frontend_destroy(fe);
            fclose(f);
            return 1;
        }
        pin_core(1);
        radio_frame_t *fr = (radio_frame_t *)malloc(sizeof *fr);
        ofdm_cf_t *y = (ofdm_cf_t *)malloc(ofdm_resampler_capacity(&rs, RADIO_FRAME_MAX) * sizeof *y);
        uint64_t pairs = 0, frames = 0, lock_at = 0, rs_us = 0, fe_us = 0;
        const uint64_t t0 = now_us();
        size_t plen;
        while (fr && y && fread(&fr->u.h, sizeof fr->u.h, 1, f) == 1 && fr->u.h.magic == IQP_MAGIC &&
               (plen = iqp_payload_bytes(fr->u.h.fmt, fr->u.h.n)) <= RADIO_FRAME_MAX - sizeof fr->u.h &&
               fread(fr->u.bytes + sizeof fr->u.h, 1, plen, f) == plen) {
            const uint8_t fmt = fr->u.h.fmt & IQP_FMT_MASK;
            uint64_t ta = now_us(), tb;
            if (rs.up == 1 && rs.down == 1 && rs.cycles_per_sample == 0.0) {
                if (fmt == IQP_FMT_IQ88_27M)
                    ofdm_frontend_push_iq88_direct(fe, &rs, fr->u.bytes + sizeof fr->u.h, fr->u.h.n, fr->u.h.shift, on_replay_frame, &rctx);
                else if (fmt == IQP_FMT_IQ66_27M)
                    ofdm_frontend_push_iq66_direct(fe, &rs, fr->u.bytes + sizeof fr->u.h, fr->u.h.n, fr->u.h.shift, on_replay_frame, &rctx);
                else
                    ofdm_frontend_push_iq44_direct(fe, &rs, fr->u.bytes + sizeof fr->u.h, fr->u.h.n, fr->u.h.shift, on_replay_frame, &rctx);
                tb = ta;
            } else {
                size_t n = (fmt == IQP_FMT_IQ88_27M)
                         ? ofdm_resampler_process_iq88(&rs, fr->u.bytes + sizeof fr->u.h, fr->u.h.n, fr->u.h.shift, y)
                         : (fmt == IQP_FMT_IQ66_27M)
                         ? ofdm_resampler_process_iq66(&rs, fr->u.bytes + sizeof fr->u.h, fr->u.h.n, fr->u.h.shift, y)
                         : ofdm_resampler_process_iq44(&rs, fr->u.bytes + sizeof fr->u.h, fr->u.h.n, fr->u.h.shift, y);
                tb = now_us();
                ofdm_frontend_push_resampled(fe, y, n, on_replay_frame, &rctx);
            }
            uint64_t tc = now_us();
            rs_us += tb - ta;
            fe_us += tc - tb;
            pairs += fr->u.h.n;
            if (!lock_at && (++frames & 63) == 0) {
                ofdm_status_t s1;
                ofdm_frontend_status(fe, &s1);
                if (s1.locked) lock_at = pairs;
            }
        }
        uint64_t td0 = now_us();
        ofdm_frontend_drain(fe);
        fe_us += now_us() - td0;
        const double secs = (double)(now_us() - t0) / 1e6, sig = (double)pairs / (double)rate;
        free(fr); free(y);
        ofdm_resampler_free(&rs);
        ofdm_status_t st;
        ofdm_frontend_status(fe, &st);
        fprintf(stderr, "open_ofdm replay: %.2f s of radio frames in %.2f s (%.0f %% of real time; rs=%.2fs fe=%.2fs track=%.2fs rot=%.2fs eq=%.2fs wait=%.2fs idct=%.2fs -> %.1f fps), locked after %.0f ms\n",
                sig, secs, 100.0 * secs / (sig + 1e-9), (double)rs_us / 1e6, (double)fe_us / 1e6,
                (double)st.track_us / 1e6, (double)st.rot_us / 1e6, (double)st.eq_us / 1e6, (double)st.wait_us / 1e6,
                (double)rctx.idct_us / 1e6, (double)st.frames / (secs + 1e-9),
                lock_at ? 1e3 * (double)lock_at / (double)rate : -1.0);
        const ofdm_osd_t *osd = ofdm_frontend_osd(fe);
        fprintf(stderr, "open_ofdm replay: frames=%llu dropped=%llu locked=%d mode=%s evm=%.1fdB cp=%.2f hr=%.2f pil=%.2f osd_pkts=%llu status=0x%02x\n",
                (unsigned long long)st.frames, (unsigned long long)st.dropped, st.locked,
                st.mode ? st.mode->name : "?", st.evm_db, st.acq_cp, st.acq_hole, st.acq_pil,
                (unsigned long long)osd->packets, osd->have_status ? osd->status[0] : 0u);
        if (do_qa) print_qa_summary(&rctx.qa);
        if (rctx.screen_ok) screen_close();
        ofdm_nv12_qa_free(&rctx.qa);
        free(rctx.rgbx); free(rctx.nv12_y); free(rctx.nv12_uv); ofdm_frontend_destroy(fe); fclose(f);
        return st.frames > 0 ? 0 : 2;
    }
    rewind(f);
    ofdm_band_t band = (band_sel >= 0) ? (ofdm_band_t)band_sel : OFDM_BAND_WIDE;
    ofdm_frontend_t *fe = ofdm_frontend_create(in_hz, offset_hz, 8, band);
    if (!fe) { ofdm_nv12_qa_free(&rctx.qa); fclose(f); return 1; }
    int16_t *buf = (int16_t *)malloc(65536u * 2u * sizeof(int16_t));
    if (!buf) { ofdm_frontend_destroy(fe); ofdm_nv12_qa_free(&rctx.qa); fclose(f); return 1; }
    for (;;) {
        size_t got = fread(buf, 2u * sizeof(int16_t), 65536u, f);
        if (got == 0) break;
        ofdm_frontend_push(fe, buf, got, on_replay_frame, &rctx);
    }
    ofdm_status_t st;
    ofdm_frontend_status(fe, &st);
    fprintf(stderr, "open_ofdm replay: frames=%llu dropped=%llu locked=%d mode=%s evm=%.1fdB\n",
            (unsigned long long)st.frames, (unsigned long long)st.dropped, st.locked,
            st.mode ? st.mode->name : "?", st.evm_db);
    if (do_qa) print_qa_summary(&rctx.qa);
    if (rctx.screen_ok) screen_close();
    ofdm_nv12_qa_free(&rctx.qa);
    free(buf); free(rctx.rgbx); free(rctx.nv12_y); free(rctx.nv12_uv); ofdm_frontend_destroy(fe); fclose(f);
    return st.frames > 0 ? 0 : 2;
}

static int run_scan(int gain_db, const char *hook_path, const char *out_path) {
    int loaded_here = 0;
    if (!radio_hooked()) {
        if (radio_load(hook_path, &g_stop) < 0) return 1;
        loaded_here = 1;
        if (radio_park(8000, &g_stop) < 0) { radio_stock(1); return 1; }
    }
    if (radio_open() < 0) { if (loaded_here) radio_stock(1); return 1; }
    radio_gain(gain_db);

    const size_t cap = 65536u;
    int16_t *iq = (int16_t *)malloc(cap * 2u * sizeof(int16_t));
    if (!iq) { radio_close(); if (loaded_here) radio_stock(1); return 1; }

    char tmp[300];
    snprintf(tmp, sizeof tmp, "%s.tmp", out_path);
    FILE *f = fopen(tmp, "w");

    for (int i = 0; i < OFDM_NUM_CH && !g_stop; i++) {
        if (radio_tune(OFDM_CH[i].freq_mhz) < 0) continue;
        if (radio_start(RADIO_ALL, RADIO_FLAGS_OFDM20) < 0) continue;

        size_t got = 0;
        uint32_t peak_sum = 0, peak_n = 0;
        uint64_t t_start = now_us(), t_first = 0;
        while (!g_stop && got < cap) {
            uint64_t now = now_us();
            if (t_first == 0 && now - t_start > 1500000u) break;
            if (t_first != 0 && now - t_first > 250000u) break;
            radio_frame_t *fr = radio_next(200);
            if (!fr) continue;
            if (t_first == 0) t_first = now_us();
            uint16_t n = fr->u.h.n;
            uint8_t sh = fr->u.h.shift;
            peak_sum += fr->u.h.peak;
            peak_n++;
            size_t take = (got + n <= cap) ? n : (cap - got);
            if (take > 0) {
                ofdm_unpack_iq44(fr->u.bytes + sizeof(struct iqp_frame_hdr), take, sh, iq + 2 * got);
                got += take;
            }
            radio_done();
        }
        radio_stop();

        double avg_pk = peak_n ? (double)peak_sum / (double)peak_n : 1.0;
        int est_dbm = (int)(-95.0 + 20.0 * log10(avg_pk > 1.0 ? avg_pk : 1.0) - (double)gain_db);
        double cp17 = cp_corr_score(iq, got, 20.48, 17);
        double cp27 = cp_corr_score(iq, got, 20.48, 27);
        int hit = (cp17 >= 0.18) ? 1 : (cp27 >= 0.18) ? 2 : 0;
        fprintf(stderr, "scan: %s %dMHz pk=%.0f est=%ddBm cp17=%.2f cp27=%.2f hit=%d\n",
                OFDM_CH[i].label, OFDM_CH[i].freq_mhz, avg_pk, est_dbm, cp17, cp27, hit);
        if (f) { fprintf(f, "%s %d %d %.2f %.2f %d\n", OFDM_CH[i].label, OFDM_CH[i].freq_mhz, est_dbm, cp17, cp27, hit); fflush(f); }  /* the picker shows it as it goes */
    }

    if (f) { fclose(f); rename(tmp, out_path); }
    free(iq);
    radio_close();
    if (loaded_here) radio_stock(1);
    return 0;
}

/* The antenna the radio picks as the strongest, over its first frames on this channel (the header's antenna, IQP_FMT
 * high nibble), or 2 (the hook's default). The stream then stays on it: with every antenna (RADIO_ALL) the hook
 * changes over as often as every millisecond, and each change is a step in the channel and in the receiver's DC that
 * the equalizer and the resampler's running mean are wrong about for milliseconds (fpvDROID dsp/hdz/select.h): the
 * prefix was found but the pilots never agreed and the empty centre carriers were full. */
/* Probe strongest antenna and optionally auto-detect Wide (27M) vs Narrow (17M) from cyclic prefix. */
static void probe_channel(int mhz, int auto_band, ofdm_band_t fallback_band, int *out_ant, ofdm_band_t *out_band) {
    int votes[4] = { 0 }, best = 2;
    const size_t cap = 65536u;
    int16_t *iq = auto_band ? (int16_t *)malloc(cap * 2u * sizeof *iq) : NULL;
    size_t got = 0;
    if (radio_start(RADIO_ALL, RADIO_FLAGS_OFDM20) >= 0) {
        for (int i = 0; i < 120 && !g_stop; i++) {
            radio_frame_t *f = radio_next(200);
            if (!f) break;
            if (i >= 20) votes[(f->u.h.fmt >> 4) & 3]++; /* the first frames: its pick is still settling */
            if (iq && i >= 10 && got < cap) {
                size_t take = (got + f->u.h.n <= cap) ? f->u.h.n : (cap - got);
                if (take > 0) {
                    ofdm_unpack_iq44(f->u.bytes + sizeof(struct iqp_frame_hdr), take, f->u.h.shift, iq + 2u * got);
                    got += take;
                }
            }
            radio_done();
        }
        radio_stop();
    }
    for (int a = 0; a < 4; a++) if (votes[a] > votes[best]) best = a;
    *out_ant = best;
    ofdm_band_t det = fallback_band;
    if (auto_band && iq && got > 4096u) {
        double cp17 = cp_corr_score(iq, got, 20.48, 17);
        double cp27 = cp_corr_score(iq, got, 20.48, 27);
        if (cp27 >= 0.18 && cp27 >= cp17) det = OFDM_BAND_WIDE;
        else if (cp17 >= 0.18 && cp17 > cp27) det = OFDM_BAND_NARROW;
        fprintf(stderr, "open_ofdm: probe %d MHz ant=%d cp17=%.2f cp27=%.2f -> %s\n",
                mhz, best, cp17, cp27, ofdm_band_name(det));
    }
    *out_band = det;
    free(iq);
    radio_tune(mhz);
}

/* ---- Multi-threaded resampler -> OFDM frontend queue ---- */
/* 64 frames, 34 ms at 30.72 MS/s: the decoder falls behind by more than 16 (8.5 ms) a few times a second at 60
 * pictures a second on the N3, and each frame dropped for it is 0.53 ms of samples missing from a picture, noise in a
 * band of it (2026-12-21: qdrop 3.9/s, the queue full in 30 of 50 lines). A power of two: rd, wr wrap with it */
#define FE_Q_SLOTS 64
typedef struct {
    ofdm_cf_t       *buf[FE_Q_SLOTS];
#if defined(__aarch64__)
    ofdm_cf16_t     *buf_f16[FE_Q_SLOTS];
    int             use_f16;
#endif
    uint8_t        *iq_buf[FE_Q_SLOTS];
    uint8_t         iq_shift[FE_Q_SLOTS];
    uint8_t         ant_changed[FE_Q_SLOTS];
    size_t          len[FE_Q_SLOTS];
    size_t          cap;
    int             direct_iq44;
    uint8_t         iq_fmt;
    ofdm_resampler_t *rs;
    _Alignas(64) uint32_t wr;
    _Alignas(64) uint32_t rd;
    _Alignas(64) int      fe_waits;
    int             stop;
    uint32_t        drops;
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    ofdm_frontend_t *fe;
    pic_worker_t   *pic;
} fe_worker_t;

/* Ahead of the goggles' other programs, as in the analog mod, below the radio's reader (10, radio.c): resampler 7,
 * tracker 6, equalizer 5, together about two cores at 540p60 (2026-12-12). The picture thread stays at normal
 * priority: when the cores are short it shows fewer frames instead of the decoder losing samples. */
static void first_in_line(int prio) {
    const struct sched_param sp = { .sched_priority = prio };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) setpriority(PRIO_PROCESS, 0, -10);
}

static void *fe_worker_fn(void *arg) {
    fe_worker_t *w = (fe_worker_t *)arg;
    pthread_setname_np(pthread_self(), "oo_track");
    first_in_line(5);
    if (ofdm_frontend_start_thread(w->fe) < 0) fprintf(stderr, "open_ofdm: no equalizer thread, decoding on one\n");
    pin_core(1);
    first_in_line(6);           /* the equalizer thread keeps the 6 it pinned with */
    for (;;) {
        uint32_t wr = __atomic_load_n(&w->wr, __ATOMIC_ACQUIRE);
        if (w->rd == wr) {
            pthread_mutex_lock(&w->mu);
            __atomic_store_n(&w->fe_waits, 1, __ATOMIC_SEQ_CST);
            while (w->rd == (wr = __atomic_load_n(&w->wr, __ATOMIC_SEQ_CST)) && !w->stop)
                pthread_cond_wait(&w->cv, &w->mu);
            __atomic_store_n(&w->fe_waits, 0, __ATOMIC_RELEASE);
            const int stop = w->stop && w->rd == wr;
            pthread_mutex_unlock(&w->mu);
            if (stop) break;
            continue;
        }
        while (w->rd != wr) {
            unsigned idx = w->rd % FE_Q_SLOTS;
            ofdm_cf_t *data = w->buf[idx];
            uint8_t *iq_data = w->iq_buf[idx];
            unsigned iq_sh = w->iq_shift[idx];
            uint8_t ant_sw = w->ant_changed[idx];
            size_t n = w->len[idx];

            if (ant_sw) ofdm_frontend_antenna_changed(w->fe);
            if (w->direct_iq44) {
                if (w->iq_fmt == IQP_FMT_IQ88_27M)      ofdm_frontend_push_iq88_direct(w->fe, w->rs, iq_data, n, iq_sh, on_live_frame, w->pic);
                else if (w->iq_fmt == IQP_FMT_IQ66_27M) ofdm_frontend_push_iq66_direct(w->fe, w->rs, iq_data, n, iq_sh, on_live_frame, w->pic);
                else                                    ofdm_frontend_push_iq44_direct(w->fe, w->rs, iq_data, n, iq_sh, on_live_frame, w->pic);
#if defined(__aarch64__)
            } else if (w->use_f16) {
                ofdm_frontend_push_resampled_f16(w->fe, w->buf_f16[idx], n, on_live_frame, w->pic);
#endif
            } else {
                ofdm_frontend_push_resampled(w->fe, data, n, on_live_frame, w->pic);
            }

            __atomic_store_n(&w->rd, w->rd + 1u, __ATOMIC_RELEASE);
        }
    }
    return NULL;
}

/* ---- Live receiver ---- */
static int run_live(int freq_mhz, int band_sel, int rf_bw, int use_nco, int gain_db, int show_osd, const char *hook_path) {
    const int auto_band = (band_sel < 0);
    ofdm_band_t band = auto_band ? OFDM_BAND_WIDE : (ofdm_band_t)band_sel;
    const char *run_dir = getenv("TG_RUN_DIR");
    if (run_dir && run_dir[0] && !isatty(STDERR_FILENO)) {
        char logp[256];
        snprintf(logp, sizeof logp, "%s/%s", run_dir, TG_OPEN_OFDM_LOG_FILE);
        if (freopen(logp, "a", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
    }
    sd_log_tee();
    test_read();

    char lockp[256];
    snprintf(lockp, sizeof lockp, "%s/view.lock", (run_dir && run_dir[0]) ? run_dir : "/tmp");
    int lock_fd = open(lockp, O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
        fprintf(stderr, "open_ofdm: another instance is already running\n");
        close(lock_fd);
        return 1;
    }

    ofdm_settings_t set;
    const char *cfg_path = TG_PATH_CONFIG "/" OFDM_SETTINGS_FILE;
    ofdm_settings_read(cfg_path, &set);
    __atomic_store_n(&g_show_osd, access(cfg_path, F_OK) == 0 ? set.osd : show_osd, __ATOMIC_RELAXED);
    __atomic_store_n(&g_diversity, access(cfg_path, F_OK) == 0 ? set.diversity : 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_aspect, access(cfg_path, F_OK) == 0 ? set.aspect : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_early, access(cfg_path, F_OK) == 0 ? set.early : 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hide, set.hide, __ATOMIC_RELAXED);
    __atomic_store_n(&g_rec_by_osd, set.rec_switch, __ATOMIC_RELAXED);

    live_ctx_t lctx = { .freq_mhz = freq_mhz, .band = band };
    pthread_mutex_init(&lctx.screen_mu, NULL);
    keys_start();
    later_start();
    cpu_account_start();
    first_in_line(7);
    draw_status_screen(&lctx, "STARTING", HUD_WHITE, "LOADING THE SPARROW2 RECEIVE HOOK", NULL);
    if (!lctx.screen_ok) {
        fprintf(stderr, "open_ofdm: failed to open display\n");
        goto out_screen;
    }
    hud_start(hud_sample, cfg_path, on_hud_settings);
    pin_core(3);

    char detail[96];
    snprintf(detail, sizeof detail, "%s %d MHz (%s)", ofdm_ch_label(freq_mhz), freq_mhz, ofdm_band_name(band));
    write_home_status("amber", "Starting", detail, "Start", 0);

    int loaded_here = 0;
    if (!radio_hooked()) {
        fprintf(stderr, "open_ofdm: loading Sparrow2 receive hook from %s\n", hook_path);
        if (radio_load(hook_path, &g_stop) < 0) {
            fprintf(stderr, "open_ofdm: failed to load radio hook\n");
            draw_status_screen(&lctx, "RADIO HOOK FAILED", HUD_RED, "SEE OPENOFDM LOG", NULL);
            usleep(2000000);
            goto out_screen;
        }
        loaded_here = 1;
        draw_status_screen(&lctx, "STARTING", HUD_WHITE, "PARKING THE O4 RADIO", NULL);
        if (radio_park(8000, &g_stop) < 0) {
            fprintf(stderr, "open_ofdm: radio park timed out\n");
            draw_status_screen(&lctx, "RADIO DID NOT START", HUD_RED, "SEE OPENOFDM LOG", NULL);
            usleep(2000000);
            radio_stock(1);
            goto out_screen;
        }
    }

    if (radio_open() < 0) {
        fprintf(stderr, "open_ofdm: radio_open failed\n");
        draw_status_screen(&lctx, "NO RADIO", HUD_RED, "SEE OPENOFDM LOG", NULL);
        usleep(2000000);
        if (loaded_here) radio_stock(1);
        goto out_screen;
    }
    /* Goggles N3, the wide filter (about +/-16.5 MHz, channel FIR off; stock +/-10 MHz cuts the 23.4 MHz signal's
     * edges): found and checked now, the stock one first; FILTER_AB_US into the first stream it is switched to the
     * wide one and the stream starts again, so one run logs both (spectrum, evm). Narrowband keeps the stock one */
    int filter_ab = 0;      /* 0 off, 1 waiting, 2 switch now, 3 switched */
    /* Goggles N3: L1C's 27 MS/s resampler and NCO (radio_n3_hw27): 6-bit I/Q at 27 MS/s instead of 4-bit at 30.72, only
     * with the band set to wide (narrowband and the band search use 30.72). n3_mode: bit 0 the rate, bit 1 the NCO.
     * A mode that does not stream gives way to the next of N3_MODES (both, the rate alone, the NCO alone, neither), set at the
     * next tune (n3_next); n3_kept: the USB kept up. 2026-12-20 16:0x: rate and NCO, no answer to the stream at all
     * (the hook did not take it, or the USB did not keep up), 2 = done */
    static const int N3_MODES[] = { 3, 1, 2, 0 };
    int n3_mode = 0, n3_try = 0, n3_next = -1, n3_kept = 0;
    /* Goggles N3, a test of its inner receivers (R0, R1), which the hook keeps out of the choice (no I/Q calibration from
     * the stock radio: cal 0 and 1 read taps 0, iq 2048/0). After N3_ANT_TEST_US with diversity: R0 alone, then R1 alone,
     * N3_ANT_TEST_STEP_US each, then back to diversity; the evm-by-antenna line and apwr (now all four meters) say how
     * each does. ant_force: the antenna forced, -1 none */
#define N3_ANT_TEST       (g_test.ant_test)     /* OPENOFDM/test.txt */
#define N3_ANT_TEST_US    20000000u
#define N3_ANT_TEST_STEP_US 12000000u
    int ant_test = 0, ant_force = g_test.ant;
    /* Goggles N3 with its second core (caps.cp): all four antennas combined (MRC4, none left out: hook.c AP_MRC4_SKIP),
     * 4-bit I/Q at 30.72 MS/s, the frame split between the two cores. n3_cp_off: back to the hook's choice of one
     * antenna at 30.72 MS/s (test.txt cp=0, the stream did not start, or the USB did not keep up) */
    int n3_cp_off = TG_CAPS_CP && g_test.cp_off;
    /* Goggles N3, one antenna (no combining): an antenna that decodes 3 dB worse than another, measured, counts 12 dB less
     * in the hook's choice (IQP_F_DOUBT), whichever it is: its meter may read it strong while it hears mostly noise */
    int n3_doubt = -1;
#define FILTER_AB_US 20000000u
#if TG_TUNE_LAYOUT == 2 && !TG_CAPS_WIDE
    {
        /* Wide from the start (15:38 and 15:44 runs: the edge pieces -22 dB -> -4, a third of the drops). The first tune
         * comes from the park channel, a new one, which commits it. FILTER_AB_ON 1: stock first, wide after 20 s */
#define FILTER_AB_ON (g_test.filter_ab)
        const int wide = band_sel != OFDM_BAND_NARROW;
        const int fr = radio_n3_filter(wide && !FILTER_AB_ON);
        if (fr >= 0 && wide) { if (FILTER_AB_ON) filter_ab = 1; else g_filter_tag = "wide"; }
        /* off: 2026-12-20 16:02, N3 fw 0900, the rate word at 27000000 made the hook refuse the stream (n3_clean: the radio
         * not on its channel), and after it L1C tuned nowhere (CMD_TUNE status e0000003, stuck at nf 2695) until the exit */
#define N3_HW27_ON 0
        if (N3_HW27_ON && fr >= 0 && wide && !FILTER_AB_ON && band_sel == OFDM_BAND_WIDE) n3_mode = radio_n3_hw27(N3_MODES[0]) == 0 ? N3_MODES[0] : 0;
        if (!n3_mode) n3_try = 3;
        fprintf(stderr, "open_ofdm: radio's 27 MS/s resampler and NCO %s\n", n3_mode ? "on" : !N3_HW27_ON ? "off (hangs the N3's tuning)" : band_sel == OFDM_BAND_WIDE ? "not found" : "off (band not wide)");
        fprintf(stderr, "open_ofdm: receive filter %s (%d)%s\n", fr < 0 ? "stock, the wide one not found (see radio: filter)" : g_filter_tag,
                fr, filter_ab ? ", the wide one in 20 s" : "");
    }
#endif

    int ch_idx = ofdm_ch_index(freq_mhz);
    if (ch_idx < 0) ch_idx = 0;
    int again = 0, retried_ring = 0;
    int cur_gain = gain_db; /* kept over a new antenna: the AGC took seconds to come back up */

    while (!g_stop) {
        lctx.freq_mhz = freq_mhz;
        lctx.tuned_us = now_us();
        hud_update_state(0u, cur_gain, 2, 0, NULL, 0.0, ch_idx);
        snprintf(detail, sizeof detail, "%s %d MHz (%s)", ofdm_ch_label(freq_mhz), freq_mhz, ofdm_band_name(band));
        if (!again) {
            draw_status_screen(&lctx, "TUNING", HUD_WHITE, NULL, NULL);
            cur_gain = gain_db;
        }
        again = 0;
#if TG_TUNE_LAYOUT == 2 && !TG_CAPS_WIDE
        if (n3_next >= 0) {
            int hr = radio_n3_hw27(n3_next);
            n3_mode = hr == 0 ? n3_next : 0;
            if (hr < 0 && n3_next) { hr = radio_n3_hw27(0); n3_try = 3; }
            n3_next = -1;
            n3_kept = 0;
            const int beside = freq_mhz + (freq_mhz <= 5900 ? 20 : -20);
            const int br = radio_tune(beside);
            fprintf(stderr, "open_ofdm: now rate %s, nco %s (%d), tuned beside at %d MHz: %d\n", (n3_mode & 1) ? "27 MS/s" : "30.72 MS/s",
                    (n3_mode & 2) ? "+500 kHz" : "stock", hr, beside, br);
            usleep(100000);
        }
        if (filter_ab == 2) {
            filter_ab = 3;
            const int fr = radio_n3_filter(1);
            g_filter_tag = fr >= 0 ? "wide" : "stock";
            /* a tune elsewhere first: the next one is a new channel, which commits the filter and the descriptors */
            const int beside = freq_mhz + (freq_mhz <= 5900 ? 20 : -20);
            const int br = fr >= 0 ? radio_tune(beside) : 0;
            fprintf(stderr, "open_ofdm: receive filter %s (%d), tuned beside at %d MHz: %d\n", g_filter_tag, fr, beside, br);
            usleep(100000);
        }
#endif
        radio_gain(cur_gain);
        if (radio_tune(freq_mhz) < 0) {
            fprintf(stderr, "open_ofdm: radio_tune(%d) failed\n", freq_mhz);
            draw_status_screen(&lctx, "TUNE FAILED", HUD_RED, "SEE OPENOFDM LOG", NULL);
            usleep(2000000);
            break;
        }
        const int cur_div = ant_force < 0 && __atomic_load_n(&g_diversity, __ATOMIC_RELAXED);
        __atomic_store_n(&g_div_changed, 0, __ATOMIC_RELAXED);
        int ant = 2;
        if (auto_band || (!cur_div && ant_force < 0)) probe_channel(freq_mhz, auto_band, band, &ant, &band);
        if (ant_force >= 0) { ant = ant_force; fprintf(stderr, "open_ofdm: antenna test: %s alone\n", (const char *[]){ "R0", "R1", "A3", "A2" }[ant & 3]); }
        lctx.band = band;
        snprintf(detail, sizeof detail, "%s %d MHz (%s)", ofdm_ch_label(freq_mhz), freq_mhz, ofdm_band_name(band));
        const int eff_bw = (rf_bw == 20 || rf_bw == 27 || rf_bw == 270 || rf_bw == 30) ? rf_bw
                         : (band == OFDM_BAND_WIDE ? (TG_CAPS_WIDE || (n3_mode & 1) ? 27 : (TG_CAPS_CP && !n3_cp_off) ? 270 : 30) : 20);
        uint32_t r_flags = (eff_bw == 20) ? RADIO_FLAGS_OFDM20 :
                           (eff_bw == 30) ? RADIO_FLAGS_OFDM30 :
                           (eff_bw == 270) ? RADIO_FLAGS_OFDM27_CP : RADIO_FLAGS_OFDM27_HW;
        if (!use_nco) r_flags &= ~IQP_F_NCO_500K;
        /* Wideband quad diversity uses MRC4 (IQP_F_FOUR) when CP is active, with IQP_F_ANT_SLOW as
         * graceful fallback if CP is absent and HW 27M runs on a single-antenna ring. */
        const uint32_t div_flag = (eff_bw == 20 || eff_bw == 30 || (!TG_CAPS_WIDE && !TG_CAPS_CP)) ? IQP_F_ANT_SLOW : (IQP_F_FOUR | IQP_F_ANT_SLOW);
#if TG_TUNE_LAYOUT == 2
        /* Goggles N3: each antenna's start-up calibration, group 2 (5.8 GHz), as the stream finds it: the word with the
         * path mode (low half 0 = calibrated), the delay taps, and the I/Q correction (+0x10: real part high, imaginary
         * low, Q11, 2048 = none). The hook's pk_cal_align resets one out of range; a radio start brings them back */
        /* cal=0 (test.txt): the hook's tune leaves out every antenna's I/Q correction, all four alike (hook.c
         * pk_cal_align), as the ones with one (A3, A2) decoded 3..7 dB worse (18:17, 18:19 runs) */
        if (radio_poke(0x611fff04u, g_test.cal ? 0u : 0x7e57ca10u)) fprintf(stderr, "open_ofdm: cal test not written\n");
        /* cpmode (test.txt) to the second core, read by it between jobs: 1 its interrupts held off in each job, 2 the ring
         * read without its cache window */
        if (TG_CAPS_CP && radio_poke(0x611fff00u, 0x7e570000u | (uint32_t)g_test.cpmode))
            fprintf(stderr, "open_ofdm: cpmode not written\n");
        for (unsigned a = 0; a < 4; a++) {
            const uint32_t at = (uint32_t)TG_CAL_MODE_G2 + a * 0x1cu;
            uint32_t w[5] = { 0 };
            int ok = 1;
            for (unsigned k = 0; k < 5 && ok; k++) ok = radio_peek(at + 4u * k, &w[k]) == 0;
            if (!ok) { fprintf(stderr, "open_ofdm: cal %u: unread\n", a); continue; }
            fprintf(stderr, "open_ofdm: cal %u: mode=%08x taps=%08x %08x %08x iq re=%d im=%d\n", a, w[0], w[1], w[2], w[3],
                    (int16_t)(w[4] >> 16), (int16_t)(w[4] & 0xffffu));
        }
#endif
        const uint32_t doubt_flag = (!TG_CAPS_WIDE && n3_doubt >= 0) ? IQP_F_DOUBT(n3_doubt) : 0u;
        radio_doubt(n3_doubt);
        if (radio_start(cur_div ? RADIO_ALL : (1 << ant), cur_div ? (r_flags | div_flag | doubt_flag) : r_flags) < 0) {
            fprintf(stderr, "open_ofdm: radio_start failed\n");
            draw_status_screen(&lctx, "STREAM FAILED", HUD_RED, "SEE OPENOFDM LOG", NULL);
            usleep(2000000);
            break;
        }

        radio_frame_t *first_f = NULL;
        for (int w = 0; w < 8 && !g_stop && !first_f; w++) {
            first_f = radio_next(250);
            if (!first_f) {
                radio_stats_t rst;
                radio_stats(&rst);
                if (rst.failed) break;
            }
        }
        if (!first_f) {
            radio_stop();
            if (g_stop) break;
            fprintf(stderr, "open_ofdm: radio stream failed before first frame\n");
#if TG_TUNE_LAYOUT == 2 && !TG_CAPS_WIDE
            if (TG_CAPS_CP && !n3_cp_off && eff_bw == 270 && !(n3_mode & 1)) {
                n3_cp_off = 1;
                fprintf(stderr, "open_ofdm: without the second core's combining: one antenna at 30.72 MS/s\n");
                again = 1;
                continue;
            }
            if (n3_try < 3) {
                n3_next = N3_MODES[++n3_try];
                fprintf(stderr, "open_ofdm: with rate %s and nco %s: trying mode %d\n", (n3_mode & 1) ? "27M" : "30.72M",
                        (n3_mode & 2) ? "+500k" : "stock", n3_next);
                again = 1;
                continue;
            }
#endif
            draw_status_screen(&lctx, "STREAM LOST", HUD_RED, "PRESS BACK AND START AGAIN", NULL);
            usleep(2000000);
            break;
        }
        const uint8_t first_fmt = first_f->u.h.fmt & IQP_FMT_MASK;
        radio_stats_t first_st;
        radio_stats(&first_st);
        const uint32_t r_rate = (first_fmt == IQP_FMT_IQ88_27M || first_fmt == IQP_FMT_IQ66_27M || first_fmt == IQP_FMT_IQ44_27M) ? RADIO_RATE_OFDM27 :
                                (first_fmt == IQP_FMT_IQ44_30M) ? RADIO_RATE_OFDM30 : RADIO_RATE_OFDM20;
        const int is_hw27 = (first_st.hw27 != 0u);
        /* Goggles N3: the four combined by the radio's two cores, 4 bits at 30.72 MS/s as one antenna's stream */
        const int is_mrc = !TG_CAPS_WIDE && first_st.mrc != 0u && first_fmt == IQP_FMT_IQ44_30M;
        if ((n3_mode & 1) && !(first_fmt == IQP_FMT_IQ66_27M && is_hw27)) {
            fprintf(stderr, "open_ofdm: the hook did not take 27 MS/s (fmt %u, hw27 %d): without it\n", first_fmt, is_hw27);
            radio_done();
            radio_stop();
            n3_next = n3_mode & 2; n3_try = n3_next ? 2 : 3; again = 1;
            continue;
        }
#if TG_TUNE_LAYOUT == 2 && !TG_CAPS_WIDE
        if (n3_try < 3 || n3_mode) n3_try = 3;  /* this one streams: no more trying, but for the USB below */
#endif
        const char *bw_tag = (first_fmt == IQP_FMT_IQ88_27M) ? "bw5-27M-cp88" :
                             (first_fmt == IQP_FMT_IQ66_27M && is_hw27) ? "bw5-27M-hw66" :
                             (first_fmt == IQP_FMT_IQ66_27M && cur_div) ? "bw5-27M-mrc4" :
                             (first_fmt == IQP_FMT_IQ66_27M) ? "bw5-27M-cp66" :
                             (first_fmt == IQP_FMT_IQ44_27M) ? (is_hw27 ? "bw5-27M-hw" : "bw5-27M-cp") :
                             (first_fmt == IQP_FMT_IQ44_30M) ? (is_mrc ? "bw5-30M-mrc4" : "bw5-30M") : "bw5-20M";
        const char *fmt_tag = (first_fmt == IQP_FMT_IQ88_27M) ? "IQ88" :
                              (first_fmt == IQP_FMT_IQ66_27M) ? "IQ66" : "IQ44";

        /* The radio tunes on a grid of X.5 MHz (nf 2284 = 5470.5 MHz), half a MHz over an OpenOFDM channel: the signal
         * comes at -500 kHz. The Goggles 3's radio moves it back with its NCO (IQP_F_NCO_500K); the N3's has none yet,
         * so the resampler does it (2026-12-20: without, the N3's picture had blocks in fixed places) */
        const double sw_off = (!TG_CAPS_WIDE && !(n3_mode & 2) && !(r_flags & IQP_F_NCO_500K)) ? -500000.0 : 0.0;
        ofdm_frontend_t *fe = ofdm_frontend_create(r_rate, sw_off, 8, band);
        ofdm_resampler_t rs;
        if (!fe || ofdm_resampler_init(&rs, r_rate, sw_off, band) < 0) {
            if (fe) ofdm_frontend_destroy(fe);
            radio_done();
            radio_stop();
            break;
        }
        lctx.fe = fe;
        __atomic_store_n(&lctx.last_frame_us, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&lctx.shown_frames, 0u, __ATOMIC_RELAXED);

        fe_worker_t wk;
        memset(&wk, 0, sizeof wk);
        pthread_mutex_init(&wk.mu, NULL);
        pthread_cond_init(&wk.cv, NULL);
        wk.cap = ofdm_resampler_capacity(&rs, RADIO_FRAME_MAX);
        pic_worker_t pic;
        memset(&pic, 0, sizeof pic);
        pthread_mutex_init(&pic.mu, NULL);
        pic.lctx = &lctx;
        ps_init(&pic.ps);
        pthread_t pic_th;
        pthread_create(&pic_th, NULL, pic_worker_fn, &pic);
        ofdm_frontend_set_row_cb(fe, on_live_row, &pic);
        ofdm_frontend_set_doubt(fe, __atomic_load_n(&g_hide, __ATOMIC_RELAXED));

        /* Run unpack/DC on run_live main thread (prio 7) so fe_worker_fn (prio 6) only runs fe_track. */
        const int direct_iq44 = 0;
        wk.direct_iq44 = direct_iq44;
        wk.iq_fmt = first_fmt;
        wk.rs = &rs;
        wk.fe = fe;
        wk.pic = &pic;
#if defined(__aarch64__)
        wk.use_f16 = (!direct_iq44 && rs.up == 1 && rs.down == 1 && rs.cycles_per_sample == 0.0);
#endif
        /* Goggles N3, wideband: 30.72 MS/s resampled to 27 here, where the Goggles 3's radio delivers 27. The decoder
         * still on its half-precision path (the resampler converts its output), the Goggles 3's at 720p60, when the CPU
         * has it; and this thread, which does the resampling, off core 3: there the radio's reader and the decoder's
         * rotation stage are, which it held up (2026-12-20, N3: 19 % of the frames dropped with the queue full) */
        const int resampling = !(rs.up == 1 && rs.down == 1 && rs.cycles_per_sample == 0.0);
        if (!TG_CAPS_WIDE && resampling) {
#if defined(__aarch64__)
            const unsigned long hw = getauxval(AT_HWCAP);
            wk.use_f16 = !direct_iq44 && (first_fmt == IQP_FMT_IQ44_30M || first_fmt == IQP_FMT_IQ66_27M) &&  /* 27 MS/s out */
                         (hw & (1ul << 9)) && (hw & (1ul << 10));                          /* HWCAP_FPHP, HWCAP_ASIMDHP */
#endif
            /* on any core: each pinning tried was worse (2026-12-21, N3). Cores 0 and 1: it held up the tracker,
             * drops 1.9/s. Core 0 alone: something above it there (interrupts, or DJI's own real-time threads) held it
             * up, lag 23-36 ms all through, samples lost at the radio and a picture in two seconds cut short. Where
             * the time goes is in the "cpu" lines (cpu_account.h) */
            pin_core(-1);
        } else {
            pin_core(3);
        }
        fprintf(stderr, "open_ofdm: decoder %s, resampling %s\n", wk.use_f16 ? "f16" : "f32", resampling ? "here" : "none");
        for (int s = 0; s < FE_Q_SLOTS; s++) {
            if (direct_iq44) wk.iq_buf[s] = (uint8_t *)malloc(RADIO_FRAME_MAX);
#if defined(__aarch64__)
            else if (wk.use_f16) wk.buf_f16[s] = (ofdm_cf16_t *)malloc(wk.cap * sizeof(ofdm_cf16_t));
#endif
            else wk.buf[s] = (ofdm_cf_t *)malloc(wk.cap * sizeof(ofdm_cf_t));
        }
        pthread_t fe_th;
        pthread_create(&fe_th, NULL, fe_worker_fn, &wk);

        uint64_t last_ui = 0, last_log = now_us(), last_agc = now_us(), last_hud = last_agc;
        uint32_t last_peak = 0, usb_frames = 0, prev_usb = 0;
        uint32_t lag_max = 0;       /* us, since the last log line */
        unsigned feq_max = 0;
        int checked_start = 0;
        write_home_status("amber", "Searching", detail, "Search", 0);
        uint64_t locked_us = now_us();
        static FILE *dump;
        static int dumped;
        static uint64_t dump_bytes, dump_limit;
        if (!dumped && getenv("OFDM_DUMP")) {
            dump = fopen(getenv("OFDM_DUMP"), "wb");
            dumped = 1;
            long mb = getenv("OFDM_DUMP_MB") ? atol(getenv("OFDM_DUMP_MB")) : 16L;
            if (mb < 1L) mb = 1L;
            if (mb > 512L) mb = 512L;
            dump_limit = (uint64_t)mb << 20;
        }
        int cur_ant = cur_div ? (int)((first_f->u.h.fmt >> 4) & 3u) : ant;
        /* the decoder's EVM by antenna, since the tune: from 0.5 s after a switch on (its average still has the other's) */
        double aevm_sum[4] = { 0 };
        unsigned aevm_n[4] = { 0 };
        float aevm_rs[4] = { 0 }, aevm_rn[4] = { 0 };      /* decaying sums: how each antenna decodes lately */
        uint64_t doubt_t0 = 0, doubt_chk = 0;
        uint64_t ant_since = now_us();
        ant = cur_ant;
        int pending_ant_sw = 0, div_restart = 0;
        const uint64_t stream_t0 = now_us();
        /* the 4-bit samples as they come (IQP_FMT_IQ44_*), every 31st: rms in steps (from the cell centres), how many at
         * -8 or +7 (clipped), and the radio's shift. For the 2 s line */
        double q44_ss = 0.0; uint64_t q44_n = 0, q44_clip = 0; unsigned q44_sh = 0, q44_pk = 0;
        __atomic_store_n(&g_hud_combined, (first_fmt == IQP_FMT_IQ66_27M && cur_div && !is_hw27) || is_mrc, __ATOMIC_RELAXED);
        /* Combined, the receivers' DC offsets come out weighted, and the weights change every 1.6 ms (and the level with the
         * shift, any frame): a DC average over 64 blocks (9.7 ms) lagged each step, and the decoder saw it as a carrier at
         * 0 Hz (2026-12-20 17:22, N3: up to 5 dB over the signal's carriers in the spectrum, at 24 dB gain). 4 blocks: 0.6 ms */
        rs.dc_k = __atomic_load_n(&g_hud_combined, __ATOMIC_RELAXED) ? 4 : 0;
        fprintf(stderr, "open_ofdm: tuned %d MHz (%s, %.2f MS/s %s, %s, nco=%d, sw shift %+.0f kHz, gain %d dB, %s antenna %d)\n",
                freq_mhz, ofdm_band_name(band), (double)r_rate / 1e6, fmt_tag, bw_tag,
                (r_flags & IQP_F_NCO_500K) ? 1 : 0, -sw_off / 1000.0, cur_gain,
                cur_div ? (is_hw27 || eff_bw == 20 || eff_bw == 30 ? "div" : "quad") : "single", ant);

        while (!g_stop) {
            int delta = __atomic_exchange_n(&g_ch_delta, 0, __ATOMIC_RELAXED);
            if (delta != 0) {
                ch_idx = ((ch_idx + delta) % OFDM_NUM_CH + OFDM_NUM_CH) % OFDM_NUM_CH;
                freq_mhz = OFDM_CH[ch_idx].freq_mhz;
                break; /* retune */
            }
            if (__atomic_exchange_n(&g_div_changed, 0, __ATOMIC_RELAXED)) { div_restart = 1; break; }
            if (((n3_mode & 1) || is_mrc || (!TG_CAPS_WIDE && first_fmt == IQP_FMT_IQ66_27M)) && !n3_kept && now_us() - stream_t0 >= 6000000u) {
                /* 6 s in: did the USB keep up with 40.5 MB/s? More than 1 % of the samples lost to the ring: back to 30.72 */
                radio_stats_t ust;
                radio_stats(&ust);
                const double lost = (double)(ust.ring_lost - first_st.ring_lost), want = (is_mrc ? 30.72e6 : 27e6) * (double)(now_us() - stream_t0) * 1e-6;
                fprintf(stderr, "open_ofdm: %s after 6 s: %.2f %% of the samples lost to the ring, %u overruns\n",
                        is_mrc ? "four combined" : "27 MS/s", 100.0 * lost / want, ust.overruns - first_st.overruns);
                if (lost > 0.01 * want) {
                    if (n3_mode & 1) n3_next = n3_mode & 2;
                    else { n3_cp_off = 1; fprintf(stderr, "open_ofdm: the radio did not keep up: one antenna at 30.72 MS/s\n"); }
                    div_restart = 1; break;
                }
                n3_kept = 1;
            }
            if (!TG_CAPS_WIDE && cur_div && !is_mrc && first_fmt != IQP_FMT_IQ66_27M && now_us() - doubt_chk >= 1000000u) {
                /* The choice of one antenna by how it decodes, all the time: the hook picks by level, and the antenna that
                 * decodes 3 dB worse than the best of the last ~30 reads counts 12 dB less, from the next request on (no
                 * restart). It is let off after 30 s, or when it has caught up to 1.5 dB, and tried again. */
                const uint64_t now = now_us();
                doubt_chk = now;
                int best = -1, worst = -1;
                for (int a = 0; a < 4; a++) {
                    if (aevm_rn[a] < 8.0f) continue;
                    const float e = aevm_rs[a] / aevm_rn[a];
                    if (best < 0 || e < aevm_rs[best] / aevm_rn[best]) best = a;
                    if (worst < 0 || e > aevm_rs[worst] / aevm_rn[worst]) worst = a;
                }
                const float gap = best >= 0 && worst != best ? aevm_rs[worst] / aevm_rn[worst] - aevm_rs[best] / aevm_rn[best] : 0.0f;
                if (n3_doubt >= 0 && (now - doubt_t0 > 30000000u || (best >= 0 && aevm_rn[n3_doubt] >= 8.0f &&
                        aevm_rs[n3_doubt] / aevm_rn[n3_doubt] - aevm_rs[best] / aevm_rn[best] < 1.5f))) {
                    fprintf(stderr, "open_ofdm: antenna %d counts fully in the choice again\n", n3_doubt);
                    aevm_rs[n3_doubt] = aevm_rn[n3_doubt] = 0.0f;
                    n3_doubt = -1;
                    radio_doubt(-1);
                } else if (gap > 3.0f && worst != n3_doubt) {
                    n3_doubt = worst;
                    doubt_t0 = now;
                    radio_doubt(worst);
                    fprintf(stderr, "open_ofdm: antenna %d decodes %.1f dB worse than %d lately: it counts 12 dB less in the choice\n",
                            worst, gap, best);
                }
            }
            if (N3_ANT_TEST && ant_test < 5 && now_us() - stream_t0 >= (ant_test ? N3_ANT_TEST_STEP_US : N3_ANT_TEST_US)) {
                ant_test++;
                ant_force = ant_test <= 4 ? ant_test - 1 : -1;
                if (ant_force < 0) fprintf(stderr, "open_ofdm: antenna test over: diversity again\n");
                again = 1; div_restart = 1; break;
            }
            if (filter_ab == 1 && now_us() - stream_t0 >= FILTER_AB_US) {
                fprintf(stderr, "open_ofdm: switching to the wide receive filter\n");
                filter_ab = 2; div_restart = 1; break;
            }
            radio_frame_t *f = first_f ? first_f : radio_next(250);
            first_f = NULL;
            if (f && (f->u.h.fmt & IQP_FMT_MASK) >= IQP_FMT_IQ44_20M && (f->u.h.fmt & IQP_FMT_MASK) <= IQP_FMT_IQ44_27M && f->body) {
                for (uint32_t k = 0; k < f->u.h.n; k += 31u) {
                    const int iv = (int8_t)(f->body[k] & 0xf0u) >> 4, qv = (int8_t)((f->body[k] & 0x0fu) << 4) >> 4;
                    q44_ss += (iv + 0.5) * (iv + 0.5) + (qv + 0.5) * (qv + 0.5);
                    q44_clip += (iv == -8 || iv == 7) + (qv == -8 || qv == 7);
                    q44_n += 2u;
                }
                q44_sh = f->u.h.shift; q44_pk = (unsigned)(f->u.h.peak >> f->u.h.shift);
            }
            if (f) {
                const uint64_t lag = now_us() - f->t_us;     /* how far behind the USB reader this thread is */
                if (lag > lag_max) lag_max = (uint32_t)lag;
                const unsigned q = wk.wr - __atomic_load_n(&wk.rd, __ATOMIC_ACQUIRE);
                if (q > feq_max) feq_max = q;
            }
            if (!f) {
                radio_stats_t rst;
                radio_stats(&rst);
                if (rst.failed) {
                    fprintf(stderr, "open_ofdm: radio stream failed (frames=%u restarts=%u)\n", rst.frames, rst.restarts);
                    draw_status_screen(&lctx, "STREAM LOST", HUD_RED, "PRESS BACK AND START AGAIN", NULL);
                    usleep(2000000);
                    break;
                }
                continue;
            }
            uint16_t n = f->u.h.n;
            last_peak = f->u.h.peak;
            usb_frames++;
            if (!checked_start && usb_frames == 256u) {
                checked_start = 1;
                radio_stats_t rst;
                radio_stats(&rst);
                if (!retried_ring && rst.packed && rst.ring_lost * 4u > rst.packed) {
                    fprintf(stderr, "open_ofdm: high initial ring loss (%.0f%%), restarting stream\n",
                            rst.ring_lost * 100.0 / (double)(rst.packed + rst.ring_lost));
                    again = 1;
                    retried_ring = 1;
                    radio_done();
                    break;
                }
            }
            const size_t plen = iqp_payload_bytes(f->u.h.fmt, n);
            if (cur_div) {
                const int new_ant = (int)((f->u.h.fmt >> 4) & 3u);
                if (new_ant != cur_ant) {
                    const int old_ant = cur_ant;
                    cur_ant = ant = new_ant;
                    ant_since = now_us();
                    if ((first_fmt != IQP_FMT_IQ66_27M || is_hw27) && !is_mrc) {
                        fprintf(stderr, "open_ofdm: antenna switch %d -> %d\n", old_ant, new_ant);
                        ofdm_resampler_reset_dc(&rs);
                        pending_ant_sw = 1;
                    }
                    ofdm_status_t ast_sw;
                    ofdm_frontend_status(fe, &ast_sw);
                    hud_update_state(last_peak, cur_gain, ant, ast_sw.locked, ast_sw.mode, ast_sw.evm_db, ch_idx);
                }
            }
            uint64_t now = now_us();
            if (dump && (dump_bytes > 0u ||
                         (now - lctx.tuned_us >= 800000u && f->u.h.peak >= 200u && f->u.h.peak <= 1350u) ||
                         (now - lctx.tuned_us >= 1500000u && f->u.h.peak >= 150u))) {
                const size_t wlen = sizeof(struct iqp_frame_hdr) + plen;
                if (fwrite(f->u.bytes, 1, wlen, dump) == wlen) dump_bytes += wlen;
                if (dump_bytes >= dump_limit) {
                    fclose(dump);
                    dump = NULL;
                    fprintf(stderr, "open_ofdm: dump done (%llu MiB)\n", (unsigned long long)(dump_bytes >> 20));
                }
            }

            int full = (wk.wr - __atomic_load_n(&wk.rd, __ATOMIC_ACQUIRE)) >= FE_Q_SLOTS;
            unsigned slot = wk.wr % FE_Q_SLOTS;
            if (!full) {
                wk.ant_changed[slot] = (uint8_t)pending_ant_sw;
                pending_ant_sw = 0;
                if (direct_iq44) {
                    memcpy(wk.iq_buf[slot], f->u.bytes + sizeof(struct iqp_frame_hdr), plen);
                    wk.len[slot] = n;
                    wk.iq_shift[slot] = f->u.h.shift;
#if defined(__aarch64__)
                } else if (wk.use_f16) {
                    const uint8_t sfmt = f->u.h.fmt & IQP_FMT_MASK;
                    wk.len[slot] = (sfmt == IQP_FMT_IQ88_27M)
                                 ? ofdm_resampler_process_iq88_f16(&rs, f->u.bytes + sizeof(struct iqp_frame_hdr), n, f->u.h.shift, wk.buf_f16[slot])
                                 : (sfmt == IQP_FMT_IQ66_27M)
                                 ? ofdm_resampler_process_iq66_f16(&rs, f->u.bytes + sizeof(struct iqp_frame_hdr), n, f->u.h.shift, wk.buf_f16[slot])
                                 : ofdm_resampler_process_iq44_f16(&rs, f->u.bytes + sizeof(struct iqp_frame_hdr), n, f->u.h.shift, wk.buf_f16[slot]);
#endif
                } else {
                    const uint8_t sfmt = f->u.h.fmt & IQP_FMT_MASK;
                    wk.len[slot] = (sfmt == IQP_FMT_IQ88_27M)
                                 ? ofdm_resampler_process_iq88(&rs, f->u.bytes + sizeof(struct iqp_frame_hdr), n, f->u.h.shift, wk.buf[slot])
                                 : (sfmt == IQP_FMT_IQ66_27M)
                                 ? ofdm_resampler_process_iq66(&rs, f->u.bytes + sizeof(struct iqp_frame_hdr), n, f->u.h.shift, wk.buf[slot])
                                 : ofdm_resampler_process_iq44(&rs, f->u.bytes + sizeof(struct iqp_frame_hdr), n, f->u.h.shift, wk.buf[slot]);
                }
                radio_done();
                __atomic_store_n(&wk.wr, wk.wr + 1u, __ATOMIC_SEQ_CST);
                if (__atomic_load_n(&wk.fe_waits, __ATOMIC_ACQUIRE)) {
                    pthread_mutex_lock(&wk.mu);
                    pthread_cond_signal(&wk.cv);
                    pthread_mutex_unlock(&wk.mu);
                }
            } else {
                radio_done();
                wk.drops++;
            }

            /* Periodic HUD snapshot (150 ms) and decoupled AGC (150 ms search / 1500 ms locked, 100 ms emergency clip). */
            ofdm_status_t ast;
            int have_ast = 0;
            if (now - last_hud >= 150000u) {
                last_hud = now;
                ofdm_frontend_set_doubt(fe, __atomic_load_n(&g_hide, __ATOMIC_RELAXED));
                ofdm_frontend_status(fe, &ast);
                have_ast = 1;
                radio_stats_t hrst;
                radio_stats(&hrst);
                for (int a = 0; a < 4; a++) __atomic_store_n(&g_hud_ant_pwr[a], hrst.ant_pwr[a], __ATOMIC_RELAXED);
                hud_update_state(last_peak, cur_gain, ant, ast.locked, ast.mode, ast.evm_db, ch_idx);
                if (ast.locked && ant >= 0 && ant < 4 && now - ant_since >= 500000u && ast.evm_db < 0.0f) {
                    aevm_sum[ant] += ast.evm_db;
                    aevm_n[ant]++;
                    aevm_rs[ant] = aevm_rs[ant] * 0.97f + ast.evm_db;       /* the recent, for the choice: about 30 reads */
                    aevm_rn[ant] = aevm_rn[ant] * 0.97f + 1.0f;
                }
                if (__atomic_exchange_n(&g_rec_dirty, 0, __ATOMIC_RELAXED)) last_log = 0;
                if (!__atomic_load_n(&g_rec_by_osd, __ATOMIC_RELAXED)) g_rec_switch = (rec_switch_t){ -1, -1, 0 };
                else if (ast.locked && rec_switch_step(&g_rec_switch, rec_switch_read(ofdm_frontend_osd(fe)), 3)) {
                    fprintf(stderr, "open_ofdm: record switch %s\n", g_rec_switch.is ? "on" : "off");
                    last_log = 0;       /* the status file now, not in 2 s */
                }
            }
            if (!have_ast && ((last_peak >= 1850u && now - last_agc >= 100000u) || now - last_agc >= 150000u)) {
                ofdm_frontend_status(fe, &ast);
                have_ast = 1;
            }
            if (have_ast) {
                const int locked = ast.locked;
                const uint64_t agc_period = locked ? 1500000u : 150000u;
                if ((last_peak >= 1850u && now - last_agc >= 100000u) || now - last_agc >= agc_period) {
                    last_agc = now;
                    int ng = cur_gain;
                    if (last_peak >= 1850u && cur_gain > RADIO_GAIN_MIN)
                        ng = cur_gain - 9;
                    else if (last_peak > (locked ? 1550u : 1200u) && cur_gain > RADIO_GAIN_MIN)
                        ng = cur_gain - 6;
                    else if (last_peak < (locked ? 250u : 200u) && cur_gain < 35)
                        ng = cur_gain + 6;
                    if (ng < RADIO_GAIN_MIN) ng = RADIO_GAIN_MIN;
                    if (ng > 35) ng = 35;
                    if (locked) locked_us = now;
                    else if (now - locked_us > 3000000u) { again = 1; break; }
                    if (ng != cur_gain) { cur_gain = ng; radio_gain(cur_gain); }
                }
            }
            const uint64_t now_ui = now_us();
            const uint64_t last_f = __atomic_load_n(&lctx.last_frame_us, __ATOMIC_ACQUIRE);
            const uint64_t shown_f = __atomic_load_n(&lctx.shown_frames, __ATOMIC_RELAXED);
            const uint64_t grace_us = shown_f ? 1500000u : 500000u;
            if (now_ui - last_ui >= 250000u && (last_f == 0u || (now_ui > last_f && now_ui - last_f >= grace_us))) {
                last_ui = now_ui;
                ofdm_status_t st;
                ofdm_frontend_status(fe, &st);
                live_info_t in = { .gain_db = cur_gain, .peak = last_peak, .sync = st.acq_cp >= 0.5f,
                                   .locked = st.locked, .video = 0, .evm_db = st.evm_db, .cp = st.acq_cp };
                const int waited = now_ui - lctx.tuned_us > 4000000u;
                const char *hint = st.locked ? "WAITING FOR A WHOLE FRAME"
                                 : !waited ? "LOOKING FOR AN OPENOFDM SIGNAL"
                                 : in.sync ? "SIGNAL SEEN, NO LOCK YET"
                                 : est_dbm(last_peak, cur_gain) > -85 ? (band == OFDM_BAND_WIDE ? "SIGNAL TOO WEAK OR UNSUPPORTED MODE" : "SET THE VTX TO 540P60 NARROWBAND")
                                 : "NO SIGNAL: CHECK VTX CHANNEL AND POWER";
                draw_status_screen(&lctx, shown_f ? "PICTURE LOST" : st.locked ? "LOCKED" : "SEARCHING",
                                   shown_f ? HUD_RED : st.locked ? HUD_GREEN : HUD_AMBER, hint, &in);
            }
            if (now - last_log >= 2000000u) {
                last_log = now;
                ofdm_status_t st;
                ofdm_frontend_status(fe, &st);
                radio_stats_t rst;
                radio_stats(&rst);
                uint32_t df = usb_frames - prev_usb; prev_usb = usb_frames;
                const uint64_t log_shown = __atomic_load_n(&lctx.shown_frames, __ATOMIC_RELAXED);
                /* cyc: the hook's packer, core cycles a sample; its budget at 620 MHz and 20.48 MS/s is about 30 */
                char logline[1600], pt[256];
                pic_times(&pic, pt, sizeof pt);
                snprintf(logline, sizeof logline,
                         "open_ofdm: %dMHz ant=%d usb/2s=%u ovr=%u rlost=%llu qdrop=%u cyc=%.1f ucyc=%.1f cpcyc=%.1f g=%ddB pk=%u locked=%d conj=%d cp=%.2f hr=%.2f pil=%.2f d=%d mode=%s frames=%llu shown=%llu rep=%llu evm=%.1fdB cf=%.0fkHz pauses=%u paused=%llu drop=%llu apwr=%u,%u,%u,%u %s lag=%.1fms feq=%u osd=%d/%llu/%llu st=%02x/%u\n",
                         freq_mhz, ant, df, rst.overruns, (unsigned long long)rst.ring_lost, wk.drops,
                         rst.packed ? (double)rst.pack_cycles / (double)rst.packed : 0.0,
                         rst.packed ? (double)rst.usb_cycles / (double)rst.packed : 0.0,
                         rst.packed ? (double)rst.cp_cycles / (double)rst.packed : 0.0,
                         cur_gain, last_peak, st.locked, st.conj, st.acq_cp, st.acq_hole, st.acq_pil, st.acq_d,
                         st.mode ? st.mode->name : "?",
                         (unsigned long long)st.frames, (unsigned long long)log_shown,
                         (unsigned long long)__atomic_load_n(&pic.ps.replaced, __ATOMIC_RELAXED), st.evm_db, st.carrier_hz / 1000.0,
                         rst.pauses, (unsigned long long)rst.paused, (unsigned long long)st.dropped,
                         rst.ant_pwr[0], rst.ant_pwr[1], rst.ant_pwr[2], rst.ant_pwr[3],
                         pt, lag_max * 1e-3, feq_max,
                         __atomic_load_n(&g_show_osd, __ATOMIC_RELAXED), (unsigned long long)ofdm_frontend_osd(fe)->packets,
                         (unsigned long long)ofdm_frontend_osd(fe)->bad, ofdm_frontend_osd(fe)->have_status ? ofdm_frontend_osd(fe)->status[0] : 0,
                         ofdm_frontend_osd(fe)->status_repeats);
                char shot_req[200];
                snprintf(shot_req, sizeof shot_req, SHOT_DIR "shot.req", ofdm_run_root());
                if (remove(shot_req) == 0) __atomic_store_n(&g_shot, 1, __ATOMIC_RELAXED);
                {   /* each decoder thread's share of the 2 s (wait: the tracker held up by the threads after it): which
                     * one is short of time when the queue fills (feq) */
                    static uint64_t p_tr, p_rot, p_eq, p_wait, p_fit, p_t;
                    const double dt = p_t ? (double)(now - p_t) * 1e-2 : 0.0;      /* us to percent */
                    if (dt > 0.0 && st.track_us >= p_tr && st.rot_us >= p_rot && st.eq_us >= p_eq && st.wait_us >= p_wait && st.fit_us >= p_fit)
                        fprintf(stderr, "open_ofdm: decoder load: track=%.0f%% rot=%.0f%% eq=%.0f%% (fit %.0f%%) track waits=%.0f%%\n",
                                (double)(st.track_us - p_tr) / dt, (double)(st.rot_us - p_rot) / dt,
                                (double)(st.eq_us - p_eq) / dt, (double)(st.fit_us - p_fit) / dt, (double)(st.wait_us - p_wait) / dt);
                    p_tr = st.track_us; p_rot = st.rot_us; p_eq = st.eq_us; p_wait = st.wait_us; p_fit = st.fit_us; p_t = now;
                }
                lag_max = 0; feq_max = 0;
                {   /* the last acquisition's spectrum, 16 pieces of 1.69 MHz from -13.5 MHz up, dB from the strongest:
                     * pieces 1 and 14 hold the signal's edge carriers, 0 and 15 lie outside it */
                    float sp[16];
                    const size_t used = strlen(logline);
                    size_t at = used;
                    if (ofdm_frontend_spectrum(fe, sp)) {
                        at += (size_t)snprintf(logline + at, sizeof logline - at, "open_ofdm: spectrum filter=%s:", g_filter_tag);
                        for (int k = 0; k < 16 && at < sizeof logline; k++)
                            at += (size_t)snprintf(logline + at, sizeof logline - at, " %.0f", (double)sp[k]);
#if TG_CP_LAYOUT == 2
                        if ((first_fmt == IQP_FMT_IQ66_27M || is_mrc) && at < sizeof logline)   /* combined: each antenna's weight */
                            at += (size_t)snprintf(logline + at, sizeof logline - at, "  mrc ap=%u%% clock=%uMHz budget=%.1f dc=%.2f,%.2f", (rst.align >> 24) * 100u / 256u,
                                                   rst.cycles_per_tick / 1000u, rst.cycles_per_tick / (is_mrc ? 30720.0 : 27000.0), rs.mean_i, rs.mean_q);
#endif
                        if (q44_n && at < sizeof logline)
                            at += (size_t)snprintf(logline + at, sizeof logline - at, "  q44 rms=%.2f clip=%.2f%% sh=%u peak=%u",
                                                   sqrt(q44_ss / (double)q44_n), 100.0 * (double)q44_clip / (double)q44_n, q44_sh, q44_pk);
                        q44_ss = 0.0; q44_n = q44_clip = 0;
                        if (at + 1 < sizeof logline) { logline[at] = '\n'; logline[at + 1] = 0; }
                        else logline[used] = 0;
                    }
                }
                if (cur_div) {      /* in the same message: the writer takes one at a time */
                    const size_t used = strlen(logline);
                    size_t at = used;
                    at += (size_t)snprintf(logline + at, sizeof logline - at, "open_ofdm: evm by antenna since tune:");
                    for (int a = 0; a < 4 && at < sizeof logline; a++)
                        at += aevm_n[a] ? (size_t)snprintf(logline + at, sizeof logline - at, " %.1f(%u)", aevm_sum[a] / aevm_n[a], aevm_n[a])
                                        : (size_t)snprintf(logline + at, sizeof logline - at, " -");
                    /* the goggles' temperatures (°C, the kernel's thermal zones), against the radio stopping after
                     * 8..90 s (2026-12-20) */
                    if (at < sizeof logline) at += (size_t)snprintf(logline + at, sizeof logline - at, "  temp");
                    for (int z = 0; z < 24 && at < sizeof logline; z++) {   /* zones, then hwmon sensors */
                        char tp[64];
                        if (z < 12) snprintf(tp, sizeof tp, "/sys/class/thermal/thermal_zone%d/temp", z);
                        else snprintf(tp, sizeof tp, "/sys/class/hwmon/hwmon%d/temp1_input", z - 12);
                        FILE *tf = fopen(tp, "r");
                        if (!tf) continue;
                        long mc = 0;
                        if (fscanf(tf, "%ld", &mc) == 1)
                            at += (size_t)snprintf(logline + at, sizeof logline - at, " %ld", mc > 1000 ? mc / 1000 : mc);
                        fclose(tf);
                    }
                    if (at + 1 < sizeof logline) { logline[at] = '\n'; logline[at + 1] = 0; }
                    else logline[used] = 0;
                }
#if TG_CP_LAYOUT == 2
                {   /* Each antenna's own I/Q balance after the radio's calibration, from the combination's blocks in the
                     * last 2 s (hook: ap_mrc4.h g_ap_iqs): DC (I,Q, in steps of the 8-bit samples), the I/Q gain (dB,
                     * I over Q) and phase error (degrees), and the mirror image this leaves, dB under the signal
                     * (-25 or less: no matter at the EVM we have). Asked 2026-12-20: is the calibration off, for A3? */
                    static double iq_prev[21];
                    double dq[21];
                    for (int i = 0; i < 21; i++) { dq[i] = rst.iqs[i] - iq_prev[i]; iq_prev[i] = rst.iqs[i]; }
                    if (dq[20] > 0.0) {
                        const size_t used = strlen(logline);
                        size_t at = used;
                        at += (size_t)snprintf(logline + at, sizeof logline - at, "open_ofdm: iq by antenna (%.0f):", dq[20]);
                        for (int a = 0; a < 4 && at < sizeof logline; a++) {
                            const double n = dq[20], mi = dq[a] / n, mq = dq[4 + a] / n;
                            const double pii = (dq[16 + a] + dq[8 + a]) / (2.0 * n) - mi * mi;
                            const double pqq = (dq[16 + a] - dq[8 + a]) / (2.0 * n) - mq * mq;
                            const double piq = dq[12 + a] / n - mi * mq;
                            if (pii <= 0.0 || pqq <= 0.0) { at += (size_t)snprintf(logline + at, sizeof logline - at, " -"); continue; }
                            const double r = piq / sqrt(pii * pqq);
                            const double e2 = sqrt((pii - pqq) * (pii - pqq) + 4.0 * piq * piq) / (2.0 * (pii + pqq));
                            at += (size_t)snprintf(logline + at, sizeof logline - at, " %s dc=%.2f,%.2f gain=%+.2fdB ph=%+.1f img=%.1fdB",
                                                   (const char *[]){ "R0", "R1", "A3", "A2" }[a], mi, mq, 10.0 * log10(pii / pqq),
                                                   asin(r < -1.0 ? -1.0 : r > 1.0 ? 1.0 : r) * 57.29578,
                                                   e2 > 1e-6 ? 20.0 * log10(e2) : -120.0);
                        }
                        if (at + 1 < sizeof logline) { logline[at] = '\n'; logline[at + 1] = 0; }
                        else logline[used] = 0;
                    }
                }
#endif
                {   /* every 10 s, what the pictures were like (why frames were given up, how many symbols took no cells, the channel around DC) */
                    static unsigned diag_n;
                    if (++diag_n % 5u == 0u) {
                        char dg[400];
                        ofdm_frontend_diag(fe, dg, sizeof dg);
                        const size_t at = strlen(logline);      /* (the log queue holds one line: it goes with the stat line) */
                        snprintf(logline + at, sizeof logline - at, "open_ofdm: pictures: %s\n", dg);
                    }
                }
                if (g_later.running) later_to(LATER_LOG, "", logline, 0);
                else fputs(logline, stderr);
                if (st.locked) {
                    char val[64];
                    snprintf(val, sizeof val, "%s %.0fdB", st.mode ? st.mode->name : "OFDM", -st.evm_db);
                    write_home_status("green", val, detail, "Live", link_bars(st.evm_db));
                } else {
                    write_home_status("amber", "Searching", detail, "Wait", 0);
                }
            }
        }
        hud_update_state(0u, cur_gain, ant, 0, NULL, 0.0, ch_idx);
        pthread_mutex_lock(&wk.mu);
        wk.stop = 1;
        pthread_cond_signal(&wk.cv);
        pthread_mutex_unlock(&wk.mu);
        pthread_join(fe_th, NULL);
        ofdm_frontend_destroy(fe);
        lctx.fe = NULL;
        ps_stop(&pic.ps);
        pthread_join(pic_th, NULL);
        ps_free(&pic.ps);
        pthread_mutex_destroy(&pic.mu);
        __atomic_store_n(&lctx.shown_frames, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&lctx.last_frame_us, 0u, __ATOMIC_RELEASE);
        for (int s = 0; s < FE_Q_SLOTS; s++) {
            free(wk.buf[s]);
#if defined(__aarch64__)
            free(wk.buf_f16[s]);
#endif
            free(wk.iq_buf[s]);
        }
        pthread_mutex_destroy(&wk.mu);
        pthread_cond_destroy(&wk.cv);
        ofdm_resampler_free(&rs);
        radio_stop();
        if (lctx.freq_mhz == freq_mhz && !again && !div_restart) break; /* exited due to stop or failure, not retune */
    }

    radio_close();
    if (loaded_here) {
        draw_status_screen(&lctx, "STOPPING", HUD_WHITE, "RESTORING THE O4 RADIO", NULL);
        fprintf(stderr, "open_ofdm: restoring stock O4 radio firmware\n");
        radio_stock(1);
    }

out_screen:
    hud_stop();
    if (lctx.screen_ok) screen_close();
    pthread_mutex_destroy(&lctx.screen_mu);
    keys_stop();
    later_stop();
    write_home_status("grey", "Off", "Stock O4 restored", "Off", 0);
    if (lock_fd >= 0) close(lock_fd);
    return 0;
}

/* Set when Phase C could not start (firmware boot or CP <-> L1C IPC / DSP bring-up failed) before any
 * streaming began; main() then falls back to the raw-IQ hook engine in auto mode. */
static int g_s2_start_failed = 0;

/* ---- Live receiver (Sparrow2 Phase C standalone demodulator: ap_ofdm + cp_ofdm + CEVA-XC DSP) ---- */
static int run_live_s2(int freq_mhz, int band_sel, int use_nco, int gain_db, int show_osd,
                       const char *ap_path, const char *cp_path, const char *l1c_path,
                       const char *boot_path, const char *rpc_path) {
    ofdm_band_t band = (band_sel == OFDM_BAND_NARROW) ? OFDM_BAND_NARROW : OFDM_BAND_WIDE;
    const char *run_dir = getenv("TG_RUN_DIR");
    if (run_dir && run_dir[0] && !isatty(STDERR_FILENO)) {
        char logp[256];
        snprintf(logp, sizeof logp, "%s/%s", run_dir, TG_OPEN_OFDM_LOG_FILE);
        if (freopen(logp, "a", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
    }
    sd_log_tee();

    char lockp[256];
    snprintf(lockp, sizeof lockp, "%s/view.lock", (run_dir && run_dir[0]) ? run_dir : "/tmp");
    int lock_fd = open(lockp, O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) < 0) {
        fprintf(stderr, "open_ofdm: another instance is already running\n");
        close(lock_fd);
        return 1;
    }

    ofdm_settings_t set;
    const char *cfg_path = TG_PATH_CONFIG "/" OFDM_SETTINGS_FILE;
    ofdm_settings_read(cfg_path, &set);
    __atomic_store_n(&g_show_osd, access(cfg_path, F_OK) == 0 ? set.osd : show_osd, __ATOMIC_RELAXED);
    __atomic_store_n(&g_diversity, access(cfg_path, F_OK) == 0 ? set.diversity : 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_aspect, access(cfg_path, F_OK) == 0 ? set.aspect : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_early, access(cfg_path, F_OK) == 0 ? set.early : 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_hide, set.hide, __ATOMIC_RELAXED);
    __atomic_store_n(&g_rec_by_osd, set.rec_switch, __ATOMIC_RELAXED);

    live_ctx_t lctx = { .freq_mhz = freq_mhz, .band = band };
    pthread_mutex_init(&lctx.screen_mu, NULL);
    keys_start();
    later_start();
    draw_status_screen(&lctx, "STARTING", HUD_WHITE, "BOOTING SPARROW2 PHASE C DEMODULATOR", NULL);
    if (!lctx.screen_ok) {
        fprintf(stderr, "open_ofdm: failed to open display\n");
        goto out_screen;
    }
    hud_start(hud_sample, cfg_path, on_hud_settings);

    char detail[96];
    snprintf(detail, sizeof detail, "%s %d MHz (%s S2)", ofdm_ch_label(freq_mhz), freq_mhz, ofdm_band_name(band));
    write_home_status("amber", "Starting", detail, "Start", 0);

    int loaded_here = 0;
    if (!s2_radio_present()) {
        int lrc;
        if (l1c_path) {
            fprintf(stderr, "open_ofdm: loading WIP standalone L1C AMT Lite firmware (%s, %s)\n", ap_path, l1c_path);
            lrc = radio_load_s2_lite(ap_path, l1c_path, &g_stop);
        } else {
            fprintf(stderr, "open_ofdm: loading standalone Sparrow2 Phase C firmware (%s, %s)\n", ap_path, cp_path);
            lrc = radio_load_s2(ap_path, cp_path, &g_stop);
        }
        if (lrc < 0) {
            fprintf(stderr, "open_ofdm: failed to boot standalone Sparrow2 firmware\n");
            draw_status_screen(&lctx, "RADIO BOOT FAILED", HUD_RED, "SEE OPENOFDM LOG", NULL);
            usleep(2000000);
            g_s2_start_failed = 1;
            goto out_screen;
        }
        loaded_here = 1;
    }

    draw_status_screen(&lctx, "STARTING", HUD_WHITE, "INITIALIZING IPC AND CEVA-XC DSP", NULL);
    if (s2_radio_open(boot_path, rpc_path) < 0) {
        fprintf(stderr, "open_ofdm: s2_radio_open failed\n");
        draw_status_screen(&lctx, "RADIO INIT FAILED", HUD_RED, "SEE OPENOFDM LOG", NULL);
        usleep(2000000);
        if (loaded_here) radio_stock(1);
        g_s2_start_failed = 1;
        goto out_screen;
    }

    int ch_idx = ofdm_ch_index(freq_mhz);
    if (ch_idx < 0) ch_idx = 0;

    while (!g_stop) {
        lctx.freq_mhz = freq_mhz;
        lctx.band = band;
        lctx.tuned_us = now_us();
        const int two_ant = __atomic_load_n(&g_diversity, __ATOMIC_RELAXED) ? 1 : 0;
        __atomic_store_n(&g_div_changed, 0, __ATOMIC_RELAXED);
        hud_update_state(0u, gain_db, 2, 0, NULL, 0.0, ch_idx);
        snprintf(detail, sizeof detail, "%s %d MHz (%s %d-ant S2)",
                 ofdm_ch_label(freq_mhz), freq_mhz, ofdm_band_name(band), two_ant ? 2 : 1);
        draw_status_screen(&lctx, "TUNING", HUD_WHITE, NULL, NULL);

        if (s2_radio_tune(freq_mhz, band == OFDM_BAND_NARROW, two_ant, gain_db, use_nco, 1) < 0 ||
            s2_radio_start(two_ant, 1) < 0) {
            fprintf(stderr, "open_ofdm: s2_radio tune/start failed at %d MHz\n", freq_mhz);
            draw_status_screen(&lctx, "TUNE FAILED", HUD_RED, "SEE OPENOFDM LOG", NULL);
            usleep(2000000);
            break;
        }

        const uint32_t rate = (band == OFDM_BAND_NARROW) ? 17000000u : RADIO_RATE_OFDM27;
        ofdm_frontend_t *fe = ofdm_frontend_create(rate, 0.0, 8, band);
        if (!fe) { s2_radio_stop(); break; }
        lctx.fe = fe;
        __atomic_store_n(&lctx.last_frame_us, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&lctx.shown_frames, 0u, __ATOMIC_RELAXED);

        pic_worker_t pic;
        memset(&pic, 0, sizeof pic);
        pthread_mutex_init(&pic.mu, NULL);
        pic.lctx = &lctx;
        ps_init(&pic.ps);
        pthread_t pic_th;
        pthread_create(&pic_th, NULL, pic_worker_fn, &pic);
        ofdm_frontend_set_row_cb(fe, on_live_row, &pic);
        ofdm_frontend_set_doubt(fe, __atomic_load_n(&g_hide, __ATOMIC_RELAXED));

        static FILE *s2_dump;
        static int s2_dumped;
        static uint64_t s2_dump_bytes, s2_dump_limit;
        if (!s2_dumped && getenv("OFDM_DUMP")) {
            s2_dump = fopen(getenv("OFDM_DUMP"), "wb");
            s2_dumped = 1;
            long mb = getenv("OFDM_DUMP_MB") ? atol(getenv("OFDM_DUMP_MB")) : 16L;
            if (mb < 1L) mb = 1L;
            if (mb > 512L) mb = 512L;
            s2_dump_limit = (uint64_t)mb << 20;
        }

        write_home_status("amber", "Searching", detail, "Search", 0);
        uint64_t last_ui = 0u, last_hud = now_us(), last_log = last_hud;
        uint64_t prev_chunks = 0u;
        float last_bpwr = 0.0f;
        int div_restart = 0;

        while (!g_stop) {
            int delta = __atomic_exchange_n(&g_ch_delta, 0, __ATOMIC_RELAXED);
            if (delta != 0) {
                ch_idx = ((ch_idx + delta) % OFDM_NUM_CH + OFDM_NUM_CH) % OFDM_NUM_CH;
                freq_mhz = OFDM_CH[ch_idx].freq_mhz;
                break;
            }
            if (__atomic_exchange_n(&g_div_changed, 0, __ATOMIC_RELAXED)) { div_restart = 1; break; }

            size_t cnt = 0u;
            const struct s2_ofdm_sym_pkt *pkts = s2_radio_next(200, &cnt);
            if (!pkts) {
                s2_radio_stats_t rst;
                s2_radio_stats(&rst);
                if (rst.failed) {
                    fprintf(stderr, "open_ofdm (s2): USB 3.0 stream lost\n");
                    draw_status_screen(&lctx, "STREAM LOST", HUD_RED, "PRESS BACK AND START AGAIN", NULL);
                    usleep(2000000);
                    break;
                }
                continue;
            }

            if (s2_dump && cnt > 0u) {
                size_t bytes = cnt * sizeof pkts[0];
                if (fwrite(pkts, 1, bytes, s2_dump) == bytes) s2_dump_bytes += bytes;
                if (s2_dump_bytes >= s2_dump_limit) {
                    fclose(s2_dump);
                    s2_dump = NULL;
                    fprintf(stderr, "open_ofdm (s2): dump done (%llu MiB)\n", (unsigned long long)(s2_dump_bytes >> 20));
                }
            }

            for (size_t i = 0; i < cnt; i++) {
                if (pkts[i].magic != S2_OFDM_SYM_PKT_MAGIC) continue;
                last_bpwr = pkts[i].band_pwr;
                ofdm_frontend_push_s2_pkt(fe, pkts[i].sym_idx, pkts[i].ph, pkts[i].flags,
                                         pkts[i].inner_q15, pkts[i].evm_q15, pkts[i].band_pwr,
                                         pkts[i].dl_iq, pkts[i].nib, on_live_frame, &pic);
            }
            s2_radio_done();

            const uint64_t now = now_us();
            if (now - last_hud >= 150000u) {
                last_hud = now;
                ofdm_status_t ast;
                ofdm_frontend_status(fe, &ast);
                uint32_t pk_est = (last_bpwr > 1.0f) ? (uint32_t)sqrtf(last_bpwr) : 0u;
                if (pk_est > 2048u) pk_est = 2048u;
                hud_update_state(pk_est, gain_db, 2, ast.locked, ast.mode, ast.evm_db, ch_idx);
            }

            const uint64_t last_f = __atomic_load_n(&lctx.last_frame_us, __ATOMIC_ACQUIRE);
            const uint64_t shown_f = __atomic_load_n(&lctx.shown_frames, __ATOMIC_RELAXED);
            const uint64_t grace_us = shown_f ? 1500000u : 500000u;
            if (now - last_ui >= 250000u && (last_f == 0u || (now > last_f && now - last_f >= grace_us))) {
                last_ui = now;
                ofdm_status_t st;
                ofdm_frontend_status(fe, &st);
                uint32_t pk_est = (last_bpwr > 1.0f) ? (uint32_t)sqrtf(last_bpwr) : 0u;
                if (pk_est > 2048u) pk_est = 2048u;
                live_info_t in = { .gain_db = gain_db, .peak = pk_est, .sync = st.locked,
                                   .locked = st.locked, .video = 0, .evm_db = st.evm_db, .cp = st.acq_cp };
                const char *hint = st.locked ? "WAITING FOR A WHOLE FRAME"
                                 : (now - lctx.tuned_us > 4000000u) ? "NO SIGNAL: CHECK VTX CHANNEL AND POWER"
                                 : "SPARROW2 PHASE C SEARCHING";
                draw_status_screen(&lctx, shown_f ? "PICTURE LOST" : st.locked ? "LOCKED" : "SEARCHING",
                                   shown_f ? HUD_RED : st.locked ? HUD_GREEN : HUD_AMBER, hint, &in);
            }

            if (now - last_log >= 2000000u) {
                last_log = now;
                ofdm_status_t st;
                ofdm_frontend_status(fe, &st);
                s2_radio_stats_t rst;
                s2_radio_stats(&rst);
                uint64_t dc = rst.chunks - prev_chunks;
                prev_chunks = rst.chunks;
                const uint64_t log_shown = __atomic_load_n(&lctx.shown_frames, __ATOMIC_RELAXED);
                char logline[384];
                snprintf(logline, sizeof logline,
                         "open_ofdm (s2): %dMHz %d-ant chunks/2s=%llu rdrop=%u locked=%d mode=%s frames=%llu shown=%llu rep=%llu drop=%llu evm=%.1fdB\n",
                         freq_mhz, two_ant ? 2 : 1, (unsigned long long)dc, rst.ring_drops,
                         st.locked, st.mode ? st.mode->name : "?",
                         (unsigned long long)st.frames, (unsigned long long)log_shown,
                         (unsigned long long)__atomic_load_n(&pic.ps.replaced, __ATOMIC_RELAXED),
                         (unsigned long long)st.dropped, st.evm_db);
                if (g_later.running) later_to(LATER_LOG, "", logline, 0);
                else fputs(logline, stderr);
                if (st.locked) {
                    char val[64];
                    snprintf(val, sizeof val, "%s %.0fdB", st.mode ? st.mode->name : "OFDM", -st.evm_db);
                    write_home_status("green", val, detail, "Live", link_bars(st.evm_db));
                } else {
                    write_home_status("amber", "Searching", detail, "Wait", 0);
                }
            }
        }

        hud_update_state(0u, gain_db, 2, 0, NULL, 0.0, ch_idx);
        s2_radio_stop();
        {
            s2_radio_stats_t fst;
            s2_radio_stats(&fst);
            fprintf(stderr, "open_ofdm (s2): stopped (chunks=%llu ap_ovr=%u ap_avg=%u us [dsp=%u ap=%u] max=%u us)\n",
                    (unsigned long long)fst.chunks, fst.ap_overruns, fst.ap_avg_proc_us,
                    fst.ap_avg_dsp_us, fst.ap_avg_ap_us, fst.ap_max_proc_us);
        }
        ps_stop(&pic.ps);
        pthread_join(pic_th, NULL);
        ps_free(&pic.ps);
        pthread_mutex_destroy(&pic.mu);
        ofdm_frontend_destroy(fe);
        lctx.fe = NULL;
        __atomic_store_n(&lctx.shown_frames, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&lctx.last_frame_us, 0u, __ATOMIC_RELEASE);
        if (lctx.freq_mhz == freq_mhz && !div_restart) break;
    }

    s2_radio_close();
    if (loaded_here) {
        draw_status_screen(&lctx, "STOPPING", HUD_WHITE, "RESTORING THE O4 RADIO", NULL);
        fprintf(stderr, "open_ofdm: restoring stock O4 radio firmware\n");
        radio_stock(1);
    }

out_screen:
    hud_stop();
    if (lctx.screen_ok) screen_close();
    pthread_mutex_destroy(&lctx.screen_mu);
    keys_stop();
    later_stop();
    write_home_status("grey", "Off", "Stock O4 restored", "Off", 0);
    if (lock_fd >= 0) close(lock_fd);
    return 0;
}

static int run_dsp_test(const char *hook_path, const char *boot_path, const char *rpc_path) {
    int loaded_here = 0, rc = 1;
    if (!radio_hooked()) {
        if (radio_load(hook_path, &g_stop) < 0) return 1;
        loaded_here = 1;
    }
    if (radio_open() < 0) { if (loaded_here) radio_stock(1); return 1; }

    uint32_t boot_cyc = 0u, noop_cyc = 0u, fft_cyc = 0u;
    if (radio_dsp_load(boot_path, rpc_path, &boot_cyc) < 0) goto out;
    if (radio_dsp_rpc(DSP_OP_NOOP, 0u, 0u, 0u, 0u, 0u, &noop_cyc, NULL) < 0) {
        fprintf(stderr, "dsp-test: OP_NOOP failed\n");
        goto out;
    }

    int16_t in_iq[1024 * 2], out_iq[1024 * 2];
    const int k0 = 37;
    for (int n = 0; n < 1024; n++) {
        const double ang = 2.0 * M_PI * (double)(k0 * n) / 1024.0;
        in_iq[2 * n]     = (int16_t)lrint(1536.0 * cos(ang));
        in_iq[2 * n + 1] = (int16_t)lrint(1536.0 * sin(ang));
    }
    if (radio_dsp_write(0x20000u, in_iq, sizeof in_iq) < 0 ||
        radio_dsp_rpc(DSP_OP_FFT1024, 0x20000u, 0x22000u, 0x24000u, 0u, 0u, &fft_cyc, NULL) < 0 ||
        radio_dsp_read(0x22000u, out_iq, sizeof out_iq) < 0) {
        fprintf(stderr, "dsp-test: OP_FFT1024 transfer/RPC failed\n");
        goto out;
    }
    int best_k = 0;
    double best_p = -1.0, max_spur = 0.0;
    for (int k = 0; k < 1024; k++) {
        const double re = (double)out_iq[2 * k], im = (double)out_iq[2 * k + 1];
        const double p = re * re + im * im;
        if (p > best_p) { best_p = p; best_k = k; }
    }
    for (int k = 0; k < 1024; k++) {
        if (k == best_k) continue;
        const double re = (double)out_iq[2 * k], im = (double)out_iq[2 * k + 1];
        const double p = re * re + im * im;
        if (p > max_spur) max_spur = p;
    }
    const double sfdr_db = 10.0 * log10(best_p / (max_spur > 1e-12 ? max_spur : 1e-12));
    const int pass = (best_k == k0 && sfdr_db >= 65.0);
    fprintf(stderr, "dsp-test: boot=%.1fus noop=%.2fus fft1024=%.2fus peak_bin=%d/%d sfdr=%.1fdB %s\n",
            (double)boot_cyc / 624.0, (double)noop_cyc / 624.0, (double)fft_cyc / 624.0,
            best_k, k0, sfdr_db, pass ? "PASS" : "FAIL");
    rc = pass ? 0 : 1;
out:
    (void)radio_dsp_halt();
    radio_close();
    if (loaded_here) radio_stock(1);
    return rc;
}

int main(int argc, char **argv) {
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    ofdm_blocks_init();

    static char hook_b[256], ap_b[256], cp_b[256], l1c_b[256], boot_b[256], rpc_b[256];
    const char *hook_path = ofdm_file(hook_b, sizeof hook_b, "assets/radio_hook.bin");
    const char *ap_path   = ofdm_file(ap_b, sizeof ap_b, "assets/ap_ofdm.bin");
    const char *cp_path   = ofdm_file(cp_b, sizeof cp_b, "assets/cp_ofdm.bin");
    const char *l1c_path  = ofdm_file(l1c_b, sizeof l1c_b, "assets/l1c_ofdm.bin");
    const char *boot_path = ofdm_file(boot_b, sizeof boot_b, "assets/dsp_boot.bin");
    const char *rpc_path  = ofdm_file(rpc_b, sizeof rpc_b, "assets/dsp_rpc.bin");
    if (argc >= 2 && strcmp(argv[1], "stock") == 0) return radio_stock(1) == 0 ? 0 : 1;
    if (argc >= 3 && strcmp(argv[1], "load") == 0) return radio_load(argv[2], &g_stop) == 0 ? 0 : 1;
    if (argc >= 4 && strcmp(argv[1], "load-s2") == 0) return radio_load_s2(argv[2], argv[3], &g_stop) == 0 ? 0 : 1;
    if (argc >= 4 && strcmp(argv[1], "load-s2-lite") == 0) return radio_load_s2_lite(argv[2], argv[3], &g_stop) == 0 ? 0 : 1;
    if (argc >= 2 && strcmp(argv[1], "demod-batch") == 0) {
        s2_demod_batch_cfg_t cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.ants      = 2;
        cfg.offset_hz = -487000.0;
        cfg.boot_path = boot_path;
        cfg.rpc_path  = rpc_path;
        int batch_l1c_lite = 0;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--ant1") == 0) cfg.ants = 1;
            else if (strcmp(argv[i], "--ant2") == 0) cfg.ants = 2;
            else if (strcmp(argv[i], "--wrap") == 0) cfg.wrap_test = 1;
            else if (strcmp(argv[i], "--live-fe") == 0) cfg.live_fe = 1;
            else if (strcmp(argv[i], "--offset") == 0 && i + 1 < argc) cfg.offset_hz = atof(argv[++i]);
            else if (strcmp(argv[i], "--max-syms") == 0 && i + 1 < argc) cfg.max_syms = (uint32_t)strtoul(argv[++i], NULL, 0);
            else if (strcmp(argv[i], "--loop-syms") == 0 && i + 1 < argc) cfg.loop_syms = (uint32_t)strtoul(argv[++i], NULL, 0);
            else if (strcmp(argv[i], "--sec") == 0 && i + 1 < argc) cfg.dur_sec = atof(argv[++i]);
            else if (strcmp(argv[i], "--loop-sec") == 0 && i + 1 < argc) cfg.loop_sec = atof(argv[++i]);
            else if (strcmp(argv[i], "--cfo-hz") == 0 && i + 1 < argc) cfg.inj_cfo_hz = atof(argv[++i]);
            else if (strcmp(argv[i], "--drift-hz-s") == 0 && i + 1 < argc) cfg.drift_hz_s = atof(argv[++i]);
            else if (strcmp(argv[i], "--cp-off") == 0 && i + 1 < argc) cfg.cp_off = atoi(argv[++i]);
            else if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--out") == 0) && i + 1 < argc) cfg.out_path = argv[++i];
            else if (strcmp(argv[i], "--ap") == 0 && i + 1 < argc) ap_path = argv[++i];
            else if (strcmp(argv[i], "--cp") == 0 && i + 1 < argc) cp_path = argv[++i];
            else if (strcmp(argv[i], "--l1c") == 0 && i + 1 < argc) { l1c_path = argv[++i]; batch_l1c_lite = 1; }
            else if (strcmp(argv[i], "--l1c-lite") == 0) batch_l1c_lite = 1;
            else if (strcmp(argv[i], "--boot") == 0 && i + 1 < argc) cfg.boot_path = argv[++i];
            else if (strcmp(argv[i], "--rpc") == 0 && i + 1 < argc) cfg.rpc_path = argv[++i];
            else if (argv[i][0] != '-') cfg.iq_path = argv[i];
            else { fprintf(stderr, "[demod-batch] unknown arg: %s\n", argv[i]); return 1; }
        }
        if (!cfg.iq_path || !cfg.out_path) {
            fprintf(stderr, "Usage: open_ofdm_view demod-batch <file.iq> [--ant1|--ant2] [--offset HZ] [--live-fe] "
                            "[--loop-syms N] [--sec S|--max-syms N] [--cfo-hz HZ] [--drift-hz-s HZ/S] "
                            "[--cp-off SAMPS] [--l1c-lite] -o <out.s2sym|->\n");
            return 1;
        }
        int loaded_here = 0;
        if (!s2_radio_present()) {
            int lrc = batch_l1c_lite ? radio_load_s2_lite(ap_path, l1c_path, &g_stop)
                                     : radio_load_s2(ap_path, cp_path, &g_stop);
            if (lrc < 0) return 1;
            loaded_here = 1;
        }
        int rc = s2_radio_demod_batch(&cfg);
        if (loaded_here) radio_stock(1);
        return rc == 0 ? 0 : 1;
    }
    if (argc >= 2 && strcmp(argv[1], "dsp-test") == 0) {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--hook") == 0 && i + 1 < argc) hook_path = argv[++i];
            else if (strcmp(argv[i], "--boot") == 0 && i + 1 < argc) boot_path = argv[++i];
            else if (strcmp(argv[i], "--rpc") == 0 && i + 1 < argc) rpc_path = argv[++i];
        }
        return run_dsp_test(hook_path, boot_path, rpc_path);
    }

    if (argc >= 2 && strcmp(argv[1], "scan") == 0) {
        int gain_db = 12;
        const char *out_path = NULL;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--gain") == 0 && i + 1 < argc) gain_db = atoi(argv[++i]);
            else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc) out_path = argv[++i];
            else if (strcmp(argv[i], "--hook") == 0 && i + 1 < argc) hook_path = argv[++i];
        }
        char def_out[256];
        if (!out_path) {
            const char *dd = getenv("TG_DATA_DIR");
            snprintf(def_out, sizeof def_out, "%s/scan-results.txt", dd && *dd ? dd : "/tmp");
            out_path = def_out;
        }
        return run_scan(gain_db, hook_path, out_path);
    }

    int freq_mhz = TG_OPEN_OFDM_DEFAULT_FREQ;
    int gain_db = 12, show_osd = 1, rf_bw = 0, use_nco = 1;
    int band_sel = -1;
    int engine_sel = 0; /* 0=auto (prefer s2 when Phase C assets present), 1=s2, 2=hook */
    int use_l1c_lite = 0; /* WIP opt-in: standalone l1c_ofdm.bin instead of stock l1c.img + cp_ofdm.bin */
    const char *replay_path = NULL, *ppm_path = NULL, *best_ppm = NULL, *worst_ppm = NULL;
    int bench_nv12 = 0, do_qa = 0, do_video0 = 0, save_at = 0;
    uint32_t replay_rate = 40000000u;
    double offset_hz = 0.0;

    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--freq") == 0) && i + 1 < argc) freq_mhz = atoi(argv[++i]);
        else if (strcmp(argv[i], "--band") == 0 && i + 1 < argc) {
            const char *b = argv[++i];
            band_sel = (strcmp(b, "wide") == 0) ? OFDM_BAND_WIDE : (strcmp(b, "narrow") == 0) ? OFDM_BAND_NARROW : -1;
        }
        else if (strcmp(argv[i], "--engine") == 0 && i + 1 < argc) {
            const char *e = argv[++i];
            engine_sel = (strcmp(e, "s2") == 0) ? 1 : (strcmp(e, "hook") == 0) ? 2 : 0;
        }
        else if (strcmp(argv[i], "--bw") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            rf_bw = (strcmp(v, "27cp") == 0) ? 270 : atoi(v);
        }
        else if (strcmp(argv[i], "--nco") == 0 && i + 1 < argc) use_nco = atoi(argv[++i]) ? 1 : 0;
        else if (strcmp(argv[i], "--gain") == 0 && i + 1 < argc) gain_db = atoi(argv[++i]);
        else if (strcmp(argv[i], "--osd") == 0 && i + 1 < argc) show_osd = atoi(argv[++i]);
        else if (strcmp(argv[i], "--hook") == 0 && i + 1 < argc) hook_path = argv[++i];
        else if (strcmp(argv[i], "--ap") == 0 && i + 1 < argc) ap_path = argv[++i];
        else if (strcmp(argv[i], "--cp") == 0 && i + 1 < argc) cp_path = argv[++i];
        else if (strcmp(argv[i], "--l1c") == 0 && i + 1 < argc) { l1c_path = argv[++i]; use_l1c_lite = 1; }
        else if (strcmp(argv[i], "--l1c-lite") == 0) use_l1c_lite = 1;
        else if (strcmp(argv[i], "--boot") == 0 && i + 1 < argc) boot_path = argv[++i];
        else if (strcmp(argv[i], "--rpc") == 0 && i + 1 < argc) rpc_path = argv[++i];
        else if (strcmp(argv[i], "--replay") == 0 && i + 1 < argc) replay_path = argv[++i];
        else if (strcmp(argv[i], "--rate") == 0 && i + 1 < argc) replay_rate = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (strcmp(argv[i], "--offset") == 0 && i + 1 < argc) offset_hz = atof(argv[++i]);
        else if (strcmp(argv[i], "--ppm") == 0 && i + 1 < argc) ppm_path = argv[++i];
        else if (strcmp(argv[i], "--save-best") == 0 && i + 1 < argc) { best_ppm = argv[++i]; do_qa = 1; }
        else if (strcmp(argv[i], "--save-worst") == 0 && i + 1 < argc) { worst_ppm = argv[++i]; do_qa = 1; }
        else if (strcmp(argv[i], "--save-at") == 0 && i + 1 < argc) save_at = atoi(argv[++i]);
        else if (strcmp(argv[i], "--bench-nv12") == 0) bench_nv12 = 1;
        else if (strcmp(argv[i], "--qa") == 0) do_qa = 1;
        else if (strcmp(argv[i], "--video0") == 0) do_video0 = 1;
    }

    if (replay_path) return run_replay(replay_path, replay_rate, band_sel, offset_hz,
                                       ppm_path, best_ppm, worst_ppm, save_at, bench_nv12, do_qa, do_video0);
    if (rf_bw != 0 && rf_bw != 20 && rf_bw != 27 && rf_bw != 270 && rf_bw != 30) {
        fprintf(stderr, "open_ofdm: invalid --bw %d (expected 20, 27, 27cp, or 30)\n", rf_bw);
        return 1;
    }
    if (freq_mhz < TG_OPEN_OFDM_MIN_FREQ || freq_mhz > TG_OPEN_OFDM_MAX_FREQ) return 1;
    /* Goggles N3 (contract.json caps): the patches of the wideband path (L1C's filters, its 27 MS/s resampler and NCO) and
     * the on-chip engine are at the Goggles 3's addresses only. Wideband is received there as the raw 30.72 MS/s ring
     * through the stock 20 MHz filters (--bw 30), resampled to 27 MS/s here: the outer subcarriers come weaker. Narrowband
     * as on the Goggles 3. No NCO: the decoder's integer CFO search takes the offset */
    if (!TG_CAPS_WIDE) {
        if (rf_bw == 27 || rf_bw == 270) {
            fprintf(stderr, "open_ofdm: --bw %d needs the Goggles 3; wideband through the stock filters (--bw 30)\n", rf_bw);
            rf_bw = 30;
        }
        use_nco = 0;
    }
    if (!TG_CAPS_S2) engine_sel = 2;

    const int s2_assets_ok = (access(ap_path, R_OK) == 0 &&
                              access(use_l1c_lite ? l1c_path : cp_path, R_OK) == 0 &&
                              access(boot_path, R_OK) == 0 && access(rpc_path, R_OK) == 0);
    /* Phase C now starts on a real Goggles 3 (the CP is no longer kicked twice), but AP + DSP take ~4.2 ms for a chunk
     * that lasts 1.25 ms: ~400 of 1600 chunks per 2 s, so no picture. Until that is fixed, auto means the hook engine. */
    const int s2_fast_enough = 0;
    if (engine_sel == 0 && rf_bw == 0 && !s2_fast_enough) {
        if (s2_radio_present()) radio_stock(1);   /* a Phase C image left from an earlier run */
        rf_bw = 27;
    }
    if (engine_sel == 1 || (engine_sel == 0 && rf_bw == 0 && (s2_radio_present() || s2_assets_ok))) {
        const int rc = run_live_s2(freq_mhz, band_sel, use_nco, gain_db, show_osd,
                                   ap_path, cp_path, use_l1c_lite ? l1c_path : NULL, boot_path, rpc_path);
        /* Auto mode: Phase C could not start (e.g. "CP <-> L1C IPC not ready" on live Goggles 3) ->
         * fall back to the raw-IQ hook engine at native 27 MS/s, which has been seen locking 720p60
         * from a real VTX on fw 01.00.1600. */
        if (engine_sel == 0 && g_s2_start_failed && !g_stop) {
            fprintf(stderr, "open_ofdm: Phase C start failed; falling back to raw-IQ hook engine (--bw 27)\n");
            if (s2_radio_present()) radio_stock(1);   /* a Phase C image left from an earlier run */
            /* Re-exec instead of calling run_live() here: DJI's ion allocator refuses a second display
             * open in the same process ("ion: -1004", "open /dev/ion0 fail for state mismatch").
             * Later options win in the parser, so appending forces the hook engine. */
            char **nargv = calloc((size_t)argc + 5u, sizeof *nargv);
            if (nargv) {
                for (int i = 0; i < argc; i++) nargv[i] = argv[i];
                nargv[argc] = "--engine"; nargv[argc + 1] = "hook";
                nargv[argc + 2] = "--bw";  nargv[argc + 3] = "27";
                nargv[argc + 4] = NULL;
                fflush(NULL);
                execv("/proc/self/exe", nargv);
                fprintf(stderr, "open_ofdm: re-exec for hook fallback failed: %s\n", strerror(errno));
                free(nargv);
            }
            return 1;
        }
        return rc;
    }
    return run_live(freq_mhz, band_sel, rf_bw, use_nco, gain_db, show_osd, hook_path);
}
