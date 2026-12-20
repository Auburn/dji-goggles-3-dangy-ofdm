/* SPDX-License-Identifier: AGPL-3.0-or-later */
/*
 * rec_times — DJI's files of a recording of ours get the time they really took.
 *
 * The panel runs at 100 Hz and DJI's recorder takes every second refresh. The muxer puts each frame on a grid of 20 ms by
 * its gap to the one before; a gap rounds up more often than down, and the file plays 8 to 11 % slow. 20 ms a frame would
 * be wrong as well: while we decode, 2 to 20 % of the frames get lost. So the frames are spread over the time the
 * recording took; where the file has a gap of three slots or more, frames really are missing, and it keeps it. The
 * missing pictures themselves do not come back: a file has 41 to 49 frames a second.
 *
 * Only the times are written, in place (movtime.c), and only after the stop. After the Analog mod (record.c, MacieGx and
 * others).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "movtime.h"
#include "rec_times.h"

#define DCIM         "/mnt/media_rw/sdcard0/DCIM"
#define FILES_MAX    8
#define NAME         24                 /* "101MEDIA/DJI_0101.MOV" */
#define CLOSED_NS    1000000000LL       /* the recorder has been idle for this long: DJI is done with the file */
#define SETTLE_NS    20000000000LL      /* no file until then: given up */
#define FRAMES_MIN   150
#define PERIOD_MAX   0.030              /* s; more than a third lost: something else is wrong */
#define SLACK        0.5                /* s the frames may come short of 20 ms each */
#define FIRST        0.2                /* s from the file's whole second of its making to its first frame, on average */
#define MAC_EPOCH    2082844800LL       /* 1904 to 1970 */

static const tg_host *H;
static const char *g_dcim = DCIM;

/* Written by the thread of a press and the worker: one word each */
static struct {
    int armed, seen;                    /* a recording of ours whose files are still to be done; it was RECORDING */
    int64_t t0, t1, real0;              /* ns: start and stop, t1 0: not stopped by us; the start on the real clock */
} F;
#define F_GET(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define F_SET(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static int64_t now_ns(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec; }

double ofdm_rec_period(double wall, unsigned frames, double hole_s, int *holes)
{
    const double slot = MOVTIME_SLOT;   /* they cannot come faster */
    *holes = 1;
    if (frames < FRAMES_MIN || !(wall > 0)) return 0;
    double p = (wall - hole_s) / frames;
    if (p < slot && hole_s > 0) { *holes = 0; p = wall / frames; }
    if (p > PERIOD_MAX || frames * slot - wall > SLACK) return 0;
    return p < slot ? slot : p;
}

void ofdm_times_began(int64_t t0)
{
    /* a start that never began recording is replaced; one whose files wait for their times is not */
    if (F_GET(F.armed) && (F_GET(F.seen) || F_GET(F.t1))) return;
    F_SET(F.seen, 0); F_SET(F.t1, 0); F_SET(F.t0, t0);
    F_SET(F.real0, now_ns(CLOCK_REALTIME) - (now_ns(CLOCK_MONOTONIC) - t0));
    F_SET(F.armed, 1);
}

void ofdm_times_stopped(void) { if (F_GET(F.armed) && !F_GET(F.t1)) F_SET(F.t1, now_ns(CLOCK_MONOTONIC)); }

static int is_movie(const char *dir, const char *f)
{
    const size_t l = strlen(f);
    return dir[0] != '.' && l > 8 && l <= 14 && strlen(dir) <= 8 && !strncmp(f, "DJI_", 4) && !strcmp(f + l - 4, ".MOV");
}

/* The newest movies by name, newest first: DJI counts on. How many of `max` */
static int newest(char names[][NAME], int max)
{
    int n = 0;
    DIR *top = opendir(g_dcim);
    struct dirent *d, *e;
    while (top && (d = readdir(top))) {
        char dir[300];
        snprintf(dir, sizeof dir, "%.200s/%.80s", g_dcim, d->d_name);
        DIR *sub = d->d_name[0] == '.' ? NULL : opendir(dir);
        while (sub && (e = readdir(sub))) {
            if (!is_movie(d->d_name, e->d_name)) continue;
            char name[NAME];
            snprintf(name, sizeof name, "%.8s/%.14s", d->d_name, e->d_name);
            int i = n < max ? n++ : max;
            while (i > 0 && strcmp(names[i - 1], name) < 0) { if (i < max) memcpy(names[i], names[i - 1], NAME); i--; }
            if (i < max) memcpy(names[i], name, NAME);
        }
        if (sub) closedir(sub);
    }
    if (top) closedir(top);
    return n;
}

static int open_movie(const char *name, int flags)
{
    char path[300];
    snprintf(path, sizeof path, "%s/%s", g_dcim, name);
    return open(path, flags | O_CLOEXEC);
}

/* 1: done with them (retimed or left as they are), 0: not yet readable */
static int retime(void)
{
    char names[FILES_MAX + 1][NAME];
    movtime_t m[FILES_MAX + 1];
    const int n = newest(names, FILES_MAX + 1);
    const double start = (double)F_GET(F.real0) * 1e-9, stop = start + (double)(F_GET(F.t1) - F_GET(F.t0)) * 1e-9;
    unsigned frames = 0;
    double hole_s = 0, first = 0;
    int k = 0, holes;
    for (; k < n; k++) {
        const int fd = open_movie(names[k], O_RDONLY), bad = fd < 0 || movtime_read(fd, &m[k]);
        if (fd >= 0) close(fd);
        if (bad && k) break;            /* DJI closes one file before it begins the next: this is an old one */
        if (bad) return 0;
        /* By the time in the file, which is this clock's: ours is made 0.3 to 2.3 s after the start */
        const double made = (double)((int64_t)m[k].created - MAC_EPOCH);
        if (made < start - 1.5 || made > stop + 5) break;
        frames += m[k].frames; hole_s += m[k].holes; first = made + FIRST;
    }
    if (!k) return 0;
    const double wall = stop - (first > start ? first : start), period = k > FILES_MAX ? 0 : ofdm_rec_period(wall, frames, hole_s, &holes);
    if (!period) TG_LOG(H, TG_INFO, "recording: %d files, %u frames in %.1f s: times left as they are", k, frames, wall);
    while (period > 0 && k-- > 0) {
        movtime_t is;
        const int fd = open_movie(names[k], O_RDWR), r = fd < 0 ? -1 : movtime_retime(fd, period, holes, &is);
        if (fd >= 0) close(fd);
        if (r) TG_LOG(H, TG_WARN, "recording: %s not retimed (%d)%s", names[k], r, r == -3 ? ": its times are mixed" : "");
        else TG_LOG(H, TG_INFO, "recording: %s, %u frames: %.2f s, was %.2f (%.2f ms a frame, holes %.2f s)", names[k], is.frames,
                    is.seconds, m[k].seconds, period * 1e3, is.holes);
    }
    return 1;
}

void ofdm_times_step(const tg_host *host, int idle, int recording)
{
    static int64_t t_idle;              /* since when, 0: it is not */
    if (!F_GET(F.armed)) { t_idle = 0; return; }
    H = host;
    const int64_t t = now_ns(CLOCK_MONOTONIC), t1 = F_GET(F.t1);
    if (recording && F_GET(F.seen) && (t_idle || (t1 && t - t1 > CLOSED_NS))) {    /* whose files are whose is not clear any more */
        TG_LOG(H, TG_INFO, "recording: a new one began first: times left as they are");
        F_SET(F.armed, 0);
        return;
    }
    if (recording) F_SET(F.seen, 1);
    if (!idle) { t_idle = 0; return; }
    if (!t_idle) t_idle = t;
    if (!F_GET(F.seen)) { if (t - F_GET(F.t0) > SETTLE_NS) F_SET(F.armed, 0); return; }     /* it never began */
    if (!t1) F_SET(F.t1, t);            /* DJI stopped it: a full card */
    if (t - t_idle < CLOSED_NS) return;
    char on[4] = "1";
    H->cfg_get(NULL, "rec_times", on, sizeof on);
    if (on[0] == '0' || retime()) F_SET(F.armed, 0);
    else if (t - t_idle > SETTLE_NS) {
        TG_LOG(H, TG_WARN, "recording: no file of it to read: times left as they are");
        F_SET(F.armed, 0);
    }
}
