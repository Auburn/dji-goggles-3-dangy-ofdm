/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Comb pilot channel estimation & interpolation (ported from fpvDROID native/dsp/hdz/channel.cpp). */
#include "ofdm_channel.h"
#include "ofdm_tables.h"
#include <math.h>
#include <string.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

typedef struct { float r, i; } turn_t;

/* The channel between and on the comb carriers: each carrier from the 8 comb carriers around it, the channel's mean
 * delay taken out of them, by the least squares fit to a channel whose echoes lie within FIT_DELAY of that mean (in
 * turn a comb carrier: 0.85 is 17 samples, the prefix has 32) and whose estimates carry noise of FIT_NOISE of its power.
 * Interpolating angle and size apart from one comb carrier to the next, as before, followed every carrier's own noise
 * and cut the corner where an echo turns the channel through a notch. */
#define FIT_DELAY 0.85
#define FIT_NOISE 0.02
#define FIT_MID   3             /* the comb carrier of the 8 a carrier lies behind, but at the band's ends */
#define HOLE_COMB 55            /* k = -4: the transmitter sends nothing there */
#if defined(__aarch64__)
#define OFDM_FP16 __attribute__((target("fullfp16")))
static float16_t g_fit[8][8][8];        /* [place of the carrier's comb among the 8][comb][carrier behind it] */
#else
static float g_fit[8][8][8];
#endif

static double fit_corr(double d) { d *= FIT_DELAY; return fabs(d) < 1e-9 ? 1.0 : sin(d) / d; }

void ofdm_channel_init(void) {
    static int ready;
    if (ready) return;
    for (int o = 0; o < 8; o++) for (int p = 0; p < 8; p++) {
        double a[8][9], sum = 0.0;
        for (int i = 0; i < 8; i++) {
            for (int j = 0; j < 8; j++) a[i][j] = fit_corr(i - j) + (i == j ? FIT_NOISE : 0.0);
            a[i][8] = fit_corr(i - (o + p / 8.0));
        }
        for (int i = 0; i < 8; i++) {           /* (positive definite: no pivoting) */
            for (int j = 8; j >= i; j--) a[i][j] /= a[i][i];
            for (int r = 0; r < 8; r++) {
                if (r == i) continue;
                for (int j = 8; j >= i; j--) a[r][j] -= a[r][i] * a[i][j];
            }
        }
        for (int i = 0; i < 8; i++) sum += a[i][8];
        for (int i = 0; i < 8; i++) g_fit[o][i][p] = (float)(a[i][8] / sum);
    }
    ready = 1;
}

static int dc_comb(float dc) {
    int n = (int)lroundf((dc + 444.0f) / 8.0f);
    return (n > 0 && n < 111 && fabsf((float)(-444 + 8 * n) - dc) <= 1.5f) ? n : -1;
}

static turn_t mean_turn(const float *ur, const float *ui) {
    float sr = 0.0f, si = 0.0f;
    for (int n = 16; n < 95; n++) {
        float ar = ur[n + 1] * ur[n] + ui[n + 1] * ui[n];
        float ai = ui[n + 1] * ur[n] - ur[n + 1] * ui[n];
        sr += ar * ar - ai * ai;
        si += 2.0f * ar * ai;
    }
    float m = sqrtf(sr * sr + si * si);
    float c = m > 0.0f ? sr / m : 1.0f;
    float p = (1.0f + c) * 0.5f, q = (1.0f - c) * 0.5f;
    turn_t t = { sqrtf(p > 0.0f ? p : 0.0f), copysignf(sqrtf(q > 0.0f ? q : 0.0f), si) };
    return t;
}

/* mean_turn knows the turn but for half a turn, 64 samples of delay: the continual pilots an odd number of comb
 * carriers apart tell which, averaged over some 80 symbols (a notch between two of them turns their sign too). */
static turn_t whole_turn(turn_t t, const float *pr, const float *pi, float *sure) {
    float s = 0.0f, pw = 1e-30f;
    for (int i = 0; i < 24; i++) pw += pr[i] * pr[i] + pi[i] * pi[i];
    for (int i = 0; i < 23; i++) {
        const int gap = OFDM_PILOTS[i + 1] - OFDM_PILOTS[i];
        if (gap % 16 != 8 || gap > 40) continue;
        float r = t.r, q = t.i;
        for (int k = 8; k < gap; k += 8) { const float x = r * t.r - q * t.i; q = r * t.i + q * t.r; r = x; }
        s += (pr[i + 1] * pr[i] + pi[i + 1] * pi[i]) * r + (pi[i + 1] * pr[i] - pr[i + 1] * pi[i]) * q;
    }
    *sure += (s / pw - *sure) * 0.1f;
    if (*sure < 0.0f) { t.r = -t.r; t.i = -t.i; }
    return t;
}

static void fill_from_neighbours(int n, turn_t t, float *amp, float *ur, float *ui) {
    int a = n - 1, b = n + 1;
    float tr = t.r, ti = t.i;
    float t2r = tr * tr - ti * ti, t2i = 2.0f * tr * ti;
    float dot = ur[b] * (ur[a] * t2r - ui[a] * t2i) + ui[b] * (ur[a] * t2i + ui[a] * t2r);
    float s = dot < 0.0f ? -1.0f : 1.0f;
    float rr = ur[a] * tr - ui[a] * ti + s * (ur[b] * tr + ui[b] * ti);
    float ri = ur[a] * ti + ui[a] * tr + s * (ui[b] * tr - ur[b] * ti);
    float m = sqrtf(rr * rr + ri * ri);
    if (m > 0.0f) { ur[n] = rr / m; ui[n] = ri / m; }
    amp[n] = (amp[a] + amp[b]) * 0.5f;
}

#define PIL_NEIGHBOUR 2.0f   /* what a strong neighbour's agreement counts against a pilot's */
/* The roots' signs over the whole comb by the most likely path (two states a carrier): a comb carrier agrees with the
 * one before it turned on by t, as far as both are strong, and with the continual pilots next to it, whose signs are
 * known and whose mean over the window is coherent. In a notch of the channel, where the phase turns by half a turn
 * and noise picks the root, the neighbours say little and the pilots beyond it say which: before, every carrier from a
 * wrong root to the end of its half of the band was turned by 180 degrees. */
static void unwrap_pilots(const float *amp, float *ur, float *ui, turn_t t, const float *pil_r, const float *pil_i) {
    float ev[112], mean = 0.0f;
    memset(ev, 0, sizeof ev);
    for (int n = 0; n < 112; n++) mean += amp[n];
    mean = mean * (1.0f / 112.0f) + 1e-30f;
    const float inv = 1.0f / mean, inv2 = inv * inv;
    for (int i = 0; i < 24; i++) {
        const int at = OFDM_PILOTS[i] + 444, n = at >> 3;      /* 0 or 4 of the 8 carriers on from comb n */
        ev[n] += (ur[n] * pil_r[i] + ui[n] * pil_i[i]) * amp[n] * inv2;
        if (at & 7) {
            ev[n + 1] += (ur[n + 1] * pil_r[i] + ui[n + 1] * pil_i[i]) * amp[n + 1] * inv2;
        }
    }
    uint8_t from[112];          /* bit 0: where + came from (1: from -), bit 1: where - came from */
    float p = ev[0], m = -ev[0];
    for (int n = 1; n < 112; n++) {
        const float w = amp[n] < amp[n - 1] ? amp[n] : amp[n - 1];
        const float d = PIL_NEIGHBOUR * w * inv * ((ur[n] * ur[n - 1] + ui[n] * ui[n - 1]) * t.r + (ui[n] * ur[n - 1] - ur[n] * ui[n - 1]) * t.i);
        const float pp = p + d, pm = m - d, mp = p - d, mm = m + d;
        from[n] = (uint8_t)((pm > pp) | ((mm > mp) << 1));
        p = (pm > pp ? pm : pp) + ev[n];
        m = (mm > mp ? mm : mp) - ev[n];
    }
    int neg = m > p;
    for (int n = 111; n >= 0; n--) {
        if (neg) { ur[n] = -ur[n]; ui[n] = -ui[n]; }
        if (n) neg = (from[n] >> neg) & 1;
    }
}

#if defined(__aarch64__)
static inline float32x4_t neon_rcp1(float32x4_t x) {
    float32x4_t r = vrecpeq_f32(x);
    return vmulq_f32(r, vrecpsq_f32(x, r));
}
static inline float32x4_t neon_div1(float32x4_t a, float32x4_t b) {
    return vmulq_f32(a, neon_rcp1(b));
}
static inline float32x4_t neon_sqrt1(float32x4_t x) {
    const uint32x4_t nz = vcgtq_f32(x, vdupq_n_f32(0.0f));
    float32x4_t r = vrsqrteq_f32(x);
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(x, r), r));
    return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(vmulq_f32(x, r)), nz));
}
#endif

#if defined(__aarch64__)
OFDM_FP16
#endif
float ofdm_channel_gain(const float *h2r, const float *h2i, const float *cnt,
                       const float *pil_r, const float *pil_i, int from_pilots, float *sure,
                       float dc, float noise_pw, float *amp, float *ur, float *ui,
                       OFDM_GAIN_T *g_re, OFDM_GAIN_T *g_im, float *a2) {
    float was_r[112], was_i[112];
    memcpy(was_r, ur, sizeof was_r);
    memcpy(was_i, ui, sizeof was_i);
#if defined(__aarch64__)
    const float32x4_t zero = vdupq_n_f32(0.0f), one = vdupq_n_f32(1.0f), half = vdupq_n_f32(0.5f);
    const uint32x4_t sgn_mask = vdupq_n_u32(0x80000000u);
    for (int n = 0; n < 112; n += 4) {
        const float32x4_t cv = vld1q_f32(cnt + n);
        const uint32x4_t pos = vcgtq_f32(cv, zero);
        const float32x4_t inv_c = neon_rcp1(vbslq_f32(pos, cv, one));
        const float32x4_t hrv = vld1q_f32(h2r + n), hiv = vld1q_f32(h2i + n);
        const float32x4_t hr = vbslq_f32(pos, vmulq_f32(hrv, inv_c), one);
        const float32x4_t hi = vbslq_f32(pos, vmulq_f32(hiv, inv_c), zero);
        const float32x4_t m2 = vfmaq_f32(vmulq_f32(hr, hr), hi, hi);
        const float32x4_t m = neon_sqrt1(m2);
        const float32x4_t c = vbslq_f32(vcgtq_f32(m, zero), neon_div1(hr, m), one);
        vst1q_f32(amp + n, neon_sqrt1(m));
        const float32x4_t p = vmaxq_f32(vmulq_f32(vaddq_f32(one, c), half), zero);
        const float32x4_t q = vmaxq_f32(vmulq_f32(vsubq_f32(one, c), half), zero);
        vst1q_f32(ur + n, neon_sqrt1(p));
        const uint32x4_t qsqrt = vreinterpretq_u32_f32(neon_sqrt1(q));
        vst1q_f32(ui + n, vreinterpretq_f32_u32(vorrq_u32(vbicq_u32(qsqrt, sgn_mask),
                                                          vandq_u32(vreinterpretq_u32_f32(hi), sgn_mask))));
    }
#else
    for (int n = 0; n < 112; n++) {
        float hr = cnt[n] > 0.0f ? h2r[n] / cnt[n] : 1.0f;
        float hi = cnt[n] > 0.0f ? h2i[n] / cnt[n] : 0.0f;
        float m = sqrtf(hr * hr + hi * hi);
        float c = m > 0.0f ? hr / m : 1.0f;
        amp[n] = sqrtf(m);
        float p = (1.0f + c) * 0.5f, q = (1.0f - c) * 0.5f;
        ur[n] = sqrtf(p > 0.0f ? p : 0.0f);
        ui[n] = copysignf(sqrtf(q > 0.0f ? q : 0.0f), hi);
    }
#endif

    const int fill = dc_comb(dc);
    const turn_t turn = whole_turn(mean_turn(ur, ui), pil_r, pil_i, sure);
    if (fill >= 0) fill_from_neighbours(fill, turn, amp, ur, ui);
    amp[112] = amp[111];
    if (from_pilots) {
        unwrap_pilots(amp, ur, ui, turn, pil_r, pil_i);
    } else {        /* the channel has turned by far less than a quarter since the last gains: the roots next to those */
        for (int n = 0; n < 112; n++) {
            const float s = copysignf(1.0f, ur[n] * was_r[n] + ui[n] * was_i[n]);
            ur[n] *= s; ui[n] *= s;
        }
    }

    float sum_a = 0.0f;
    for (int n = 16; n < 96; n++) sum_a += amp[n];
    const float inv_mean = 80.0f / (sum_a + 1e-30f);
    /* The cells are decided point by point, so with a clean signal the carriers are only divided by the channel: the mean
     * square error's denominator pulls a weak carrier's outer points over the line. In noise it keeps the notches from
     * spoiling what the symbols are told apart by. */
    float reg = 0.5f * noise_pw * inv_mean * inv_mean;
    reg = reg < 1e-3f ? 1e-3f : reg > 0.0225f ? 0.0225f : reg;

    /* the channel on the comb, its mean delay taken out, at a mean size of 1 */
    const float late = atan2f(turn.i, turn.r);
    float tr[113], ti[113], fr[8], fi[8];
    tr[0] = 1.0f; ti[0] = 0.0f;
    for (int n = 0; n < 112; n++) {
        tr[n + 1] = tr[n] * turn.r - ti[n] * turn.i;
        ti[n + 1] = tr[n] * turn.i + ti[n] * turn.r;
    }
    const float cs = cosf(late * 0.125f), sn = sinf(late * 0.125f);
    fr[0] = inv_mean; fi[0] = 0.0f;
    for (int p = 0; p < 7; p++) { fr[p + 1] = fr[p] * cs - fi[p] * sn; fi[p + 1] = fr[p] * sn + fi[p] * cs; }
    OFDM_GAIN_T hr[112], hi[112];
#if defined(__aarch64__)
    const float32x4_t im4 = vdupq_n_f32(inv_mean);
    for (int n = 0; n < 112; n += 4) {
        const float32x4_t a = vmulq_f32(vld1q_f32(amp + n), im4), r = vld1q_f32(ur + n), q = vld1q_f32(ui + n);
        const float32x4_t c = vld1q_f32(tr + n), d = vld1q_f32(ti + n);
        vst1_f16(hr + n, vcvt_f16_f32(vmulq_f32(a, vfmaq_f32(vmulq_f32(r, c), q, d))));
        vst1_f16(hi + n, vcvt_f16_f32(vmulq_f32(a, vfmsq_f32(vmulq_f32(q, c), r, d))));
    }
#else
    for (int n = 0; n < 112; n++) {
        const float a = amp[n] * inv_mean;
        hr[n] = a * (ur[n] * tr[n] + ui[n] * ti[n]);
        hi[n] = a * (ui[n] * tr[n] - ur[n] * ti[n]);
    }
#endif
    {
        const int n = HOLE_COMB;
        hr[n] = ((hr[n - 1] + hr[n + 1]) * 4.0f - hr[n - 2] - hr[n + 2]) * (1.0f / 6.0f);
        hi[n] = ((hi[n - 1] + hi[n + 1]) * 4.0f - hi[n - 2] - hi[n + 2]) * (1.0f / 6.0f);
    }

#if defined(__aarch64__)
    const float16x8_t frv = vcombine_f16(vcvt_f16_f32(vld1q_f32(fr)), vcvt_f16_f32(vld1q_f32(fr + 4)));
    const float16x8_t fiv = vcombine_f16(vcvt_f16_f32(vld1q_f32(fi)), vcvt_f16_f32(vld1q_f32(fi + 4)));
    const float16x8_t flo = vdupq_n_f16((float16_t)reg);
    const float32x4_t size2 = vdupq_n_f32(1.0f / (inv_mean * inv_mean));
    for (int n = 0; n < 112; n++) {
        const int at = n < FIT_MID ? 0 : n > 104 + FIT_MID ? 104 : n - FIT_MID;
        const float16_t (*const f)[8] = g_fit[n - at];
        const float16x8_t vr = vld1q_f16(hr + at), vi = vld1q_f16(hi + at);
        const float16x8_t f0 = vld1q_f16(f[0]), f1 = vld1q_f16(f[1]), f2 = vld1q_f16(f[2]), f3 = vld1q_f16(f[3]);
        const float16x8_t f4 = vld1q_f16(f[4]), f5 = vld1q_f16(f[5]), f6 = vld1q_f16(f[6]), f7 = vld1q_f16(f[7]);
        float16x8_t r0 = vmulq_laneq_f16(f0, vr, 0), i0 = vmulq_laneq_f16(f0, vi, 0);
        float16x8_t r1 = vmulq_laneq_f16(f1, vr, 1), i1 = vmulq_laneq_f16(f1, vi, 1);
        r0 = vfmaq_laneq_f16(r0, f2, vr, 2); i0 = vfmaq_laneq_f16(i0, f2, vi, 2);
        r1 = vfmaq_laneq_f16(r1, f3, vr, 3); i1 = vfmaq_laneq_f16(i1, f3, vi, 3);
        r0 = vfmaq_laneq_f16(r0, f4, vr, 4); i0 = vfmaq_laneq_f16(i0, f4, vi, 4);
        r1 = vfmaq_laneq_f16(r1, f5, vr, 5); i1 = vfmaq_laneq_f16(i1, f5, vi, 5);
        r0 = vfmaq_laneq_f16(r0, f6, vr, 6); i0 = vfmaq_laneq_f16(i0, f6, vi, 6);
        r1 = vfmaq_laneq_f16(r1, f7, vr, 7); i1 = vfmaq_laneq_f16(i1, f7, vi, 7);
        const float16x8_t r = vaddq_f16(r0, r1), q = vaddq_f16(i0, i1);
        const float16x8_t m2 = vfmaq_f16(vmulq_f16(r, r), q, q), d = vaddq_f16(m2, flo);
        float16x8_t iv = vrecpeq_f16(d);
        iv = vmulq_f16(iv, vrecpsq_f16(d, iv));
        const float16_t c = (float16_t)tr[n], s = (float16_t)ti[n];
        const float16x8_t wr = vfmsq_n_f16(vmulq_n_f16(frv, c), fiv, s), wi = vfmaq_n_f16(vmulq_n_f16(frv, s), fiv, c);
        vst1q_f16(&g_re[8 * n], vmulq_f16(iv, vfmsq_f16(vmulq_f16(r, wr), q, wi)));
        vst1q_f16(&g_im[8 * n], vnegq_f16(vmulq_f16(iv, vfmaq_f16(vmulq_f16(r, wi), q, wr))));
        if (a2) {
            vst1q_f32(&a2[8 * n],     vmulq_f32(vcvt_f32_f16(vget_low_f16(m2)), size2));
            vst1q_f32(&a2[8 * n + 4], vmulq_f32(vcvt_f32_f16(vget_high_f16(m2)), size2));
        }
    }
#else
    const float size2 = 1.0f / (inv_mean * inv_mean);
    for (int n = 0; n < 112; n++) {
        const int at = n < FIT_MID ? 0 : n > 104 + FIT_MID ? 104 : n - FIT_MID;
        for (int p = 0; p < 8; p++) {
            float r = 0.0f, q = 0.0f;
            for (int i = 0; i < 8; i++) { r += g_fit[n - at][i][p] * hr[at + i]; q += g_fit[n - at][i][p] * hi[at + i]; }
            const float m2 = r * r + q * q, iv = 1.0f / (m2 + reg);
            const float wr = fr[p] * tr[n] - fi[p] * ti[n], wi = fr[p] * ti[n] + fi[p] * tr[n];
            g_re[8 * n + p] = iv * (r * wr - q * wi);
            g_im[8 * n + p] = -iv * (r * wi + q * wr);
            if (a2) a2[8 * n + p] = m2 * size2;
        }
    }
#endif
    return late * (float)(-OFDM_N / (8.0 * 2.0 * 3.14159265358979323846));
}
