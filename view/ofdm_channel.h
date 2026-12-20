/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Comb pilot channel estimation & interpolation (ported from fpvDROID native/dsp/hdz/channel.cpp). */
#ifndef OFDM_CHANNEL_H
#define OFDM_CHANNEL_H

#include "ofdm_mode.h"

#if defined(__aarch64__)
#include <arm_neon.h>
#define OFDM_GAIN_T float16_t
#else
#define OFDM_GAIN_T float
#endif

void ofdm_channel_init(void);
/* The gains of the 896 carriers from -444 on, and with a2 their channel's power; amp, ur, ui: the channel on the comb, its
 * angles signed as last time unless from_pilots. sure: 0 at first, then kept between calls. Returns by how many samples
 * the channel's mean delay lies behind the place the symbols are taken from (-64 to 64). */
float ofdm_channel_gain(const float *h2r, const float *h2i, const float *cnt,
                       const float *pil_r, const float *pil_i, int from_pilots, float *sure,
                       float dc, float noise_pw, float *amp, float *ur, float *ui,
                       OFDM_GAIN_T *g_re, OFDM_GAIN_T *g_im, float *a2);

#endif /* OFDM_CHANNEL_H */
