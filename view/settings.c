// SPDX-License-Identifier: AGPL-3.0-or-later
#include "settings.h"
#include <stdio.h>
#include <string.h>

static int on_flag(const char *v, int dflt) {
    return v[0] == '1' ? 1 : v[0] == '0' ? 0 : dflt;
}

static int choice(const char *v, const char *const *labels, int dflt) {
    for (int i = 0; labels[i]; i++) {
        if (!strcmp(v, labels[i])) return i;
    }
    return dflt;
}

static const char *const HUD_SIDE[] = { "Off", "Left", "Right", "Center", NULL };
static const char *const HUD_VPOS[] = { "Bottom", "Middle", "Top", NULL };
static const char *const HUD_SIZE[] = { "Small", "Medium", "Large", "Extra large", NULL };
static const char *const ENGINE[] = { "E3T", "DSP", "DSP 4 antennas", "DSP 4 antennas (upstream)", NULL };
static const char *const RX[] = { "Flown", "v3", "v4", NULL };
static const char *const OSD_FONT[] = { "Letters only", "With symbols", "Betaflight font", NULL };
static const char *const WARNINGS[] = { "Off", "Signal and battery", "Recording too", NULL };
static const char *const CELLS[] = { "Off", "Both", "Lossless only", NULL };
static const char *const C2D[] = { "Off", "4 strips", "9 strips", "15 strips", NULL };
static const int C2D_STRIPS[] = { 0, 4, 9, 15 };
static const char *const ASPECT[] = { "16:9 Fullscreen", "Native (1:1)", "Camera shape", NULL };
static const char *const WEIGHTS[] = { "Off", "On", "Faster", "On + corrected", "Faster + corrected", "Steadier", "Steadier + corrected", NULL };
static const char *const BROKEN[] = { "Show", "Soften", "Hide", "Soften + hide", "Hide rows", NULL };

void ofdm_settings_read(const char *path, ofdm_settings_t *s) {
    s->engine = OFDM_ENGINE_E3T;
    s->osd = 1;
    s->osd_font = 0;
    s->warnings = 0;
    s->hud_side = 3;    /* Center */
    s->hud_vpos = 2;    /* Top */
    s->hud_size = 1;    /* Medium */
    s->diversity = 1;   /* Quad (4 antennas) */
    s->aspect = 0;      /* 16:9 Fullscreen */
    s->early = 1;
    s->match = 0;
    s->direct = 0;
    s->panel_rows = 0;
    s->match_first = 0;
    s->lost = 0;
    s->hide = 0;
    s->conceal = 0;
    s->c2d = 0;
    s->rec_switch = 0;
    s->cells = 0;
    s->rx = 0;          /* Flown (as mod.json: a setting never changed is not in the file) */
    s->dc_frame = 1;
    s->pair = 0;
    s->ant_fast = 0;
    s->look_short = 0;
    s->follow = 0;
    s->follow_fast = 0;
    s->rx_log = 0;
    s->steady = 0;
    s->follow_fix = 0;
    s->read = 0;
    if (!path || !*path) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    s->read = 1;
    char line[128];
    int weights = -1, broken = -1;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *v = strchr(line, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(line, "osd")) s->osd = on_flag(v, 1);
        else if (!strcmp(line, "osd_font")) s->osd_font = choice(v, OSD_FONT, 0);
        else if (!strcmp(line, "warnings")) s->warnings = choice(v, WARNINGS, 0);
        else if (!strcmp(line, "hud_side")) s->hud_side = choice(v, HUD_SIDE, 3);
        else if (!strcmp(line, "hud_vpos")) s->hud_vpos = choice(v, HUD_VPOS, 2);
        else if (!strcmp(line, "hud_size")) s->hud_size = choice(v, HUD_SIZE, 1);
        else if (!strcmp(line, "diversity")) s->diversity = !strncmp(v, "Single", 6) ? 0 : 1;
        else if (!strcmp(line, "early")) s->early = on_flag(v, 1);
        else if (!strcmp(line, "match")) s->match = on_flag(v, 0);
        else if (!strcmp(line, "direct")) s->direct = on_flag(v, 0);
        else if (!strcmp(line, "panel_rows")) s->panel_rows = on_flag(v, 0);
        else if (!strcmp(line, "match_first")) s->match_first = on_flag(v, 0);
        else if (!strcmp(line, "lost")) s->lost = on_flag(v, 0);
        else if (!strcmp(line, "c2d")) s->c2d = C2D_STRIPS[choice(v, C2D, 0)];
        else if (!strcmp(line, "hide")) s->hide = on_flag(v, 0);
        else if (!strcmp(line, "conceal")) s->conceal = on_flag(v, 0);
        else if (!strcmp(line, "rec_switch")) s->rec_switch = on_flag(v, s->rec_switch);
        else if (!strcmp(line, "engine")) s->engine = choice(v, ENGINE, OFDM_ENGINE_E3T);
        else if (!strcmp(line, "cells")) s->cells = choice(v, CELLS, 0);
        else if (!strcmp(line, "rx")) s->rx = choice(v, RX, 0);
        else if (!strcmp(line, "dc_frame")) s->dc_frame = on_flag(v, 1);
        else if (!strcmp(line, "pair")) s->pair = on_flag(v, 0);
        else if (!strcmp(line, "ant_fast")) s->ant_fast = on_flag(v, 0);
        else if (!strcmp(line, "look_short")) s->look_short = on_flag(v, 0);
        else if (!strcmp(line, "follow")) s->follow = on_flag(v, 0);
        else if (!strcmp(line, "follow_fast")) s->follow_fast = on_flag(v, 0);
        else if (!strcmp(line, "rx_log")) s->rx_log = on_flag(v, 0);
        else if (!strcmp(line, "steady")) s->steady = on_flag(v, 0);
        else if (!strcmp(line, "follow_fix")) s->follow_fix = on_flag(v, 0);
        else if (!strcmp(line, "aspect")) s->aspect = choice(v, ASPECT, 0);
        else if (!strcmp(line, "weights")) weights = choice(v, WEIGHTS, 0);
        else if (!strcmp(line, "broken")) broken = choice(v, BROKEN, 0);
    }
    fclose(f);
    /* The menu's two choices stand for the switches of before, which a file of before still sets */
    if (weights >= 0) {
        s->follow = weights >= 1 && weights <= 4;
        s->follow_fast = weights == 2 || weights == 4;
        s->follow_fix = weights == 3 || weights == 4 || weights == 6;
        s->steady = weights >= 5;
    }
    if (broken >= 0) {
        s->hide = broken == 1 || broken == 3;
        s->conceal = broken == 4 ? 2 : broken >= 2;
    }
}

int ofdm_engine_pick(int cli, int raw_bw, const ofdm_settings_t *s) {
    return cli >= 0 ? cli : raw_bw ? OFDM_ENGINE_E3T : s->engine;
}

int ofdm_dsp4_images(const ofdm_settings_t *s, const char **ap, const char **cp) {
    /* by steady, follow_fix, rx_log */
    static const char *const k_ap[8] = { "ap_ofdm4f2.bin", "ap_ofdm4fl2.bin", "ap_ofdm4h2.bin", "ap_ofdm4hl2.bin",
                                         "ap_ofdm4s2.bin", "ap_ofdm4sl2.bin", "ap_ofdm4sh2.bin", "ap_ofdm4shl2.bin" };
    *ap = *cp = 0;
    if (!s->follow && !s->steady) return 0;
    *ap = k_ap[(s->steady ? 4 : 0) | (s->follow_fix ? 2 : 0) | (s->rx_log ? 1 : 0)];
    *cp = s->steady ? "cp_ofdm4s2.bin" : s->follow_fast ? "cp_ofdm4g2.bin" : "cp_ofdm4f2.bin";
    return 1;
}
