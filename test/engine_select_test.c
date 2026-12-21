/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Which engine starts: the command line before the settings, E3T whenever nothing clear is said.
 * cc -Wall -Wextra -Iview -o t test/engine_select_test.c view/settings.c && ./t */
#include <stdio.h>
#include <string.h>
#include "../view/settings.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static ofdm_settings_t with(const char *text) {
    const char *p = "engine_select_test.conf";
    ofdm_settings_t s;
    FILE *f = fopen(p, "w");
    if (f) { fputs(text, f); fclose(f); }
    ofdm_settings_read(p, &s);
    remove(p);
    return s;
}

int main(void) {
    enum { E3T = OFDM_ENGINE_E3T, DSP = OFDM_ENGINE_DSP, DSP4 = OFDM_ENGINE_DSP4, DSP4U = OFDM_ENGINE_DSP4U };
    ofdm_settings_t s;
    ofdm_settings_read("there/is/no/such.conf", &s);
    CHECK(!s.read && ofdm_engine_pick(-1, 0, &s) == E3T);
    s = with("osd=1\n");                    CHECK(s.read && s.engine == E3T);       /* saved by an older version */
    s = with("engine=E3T\n");               CHECK(s.engine == E3T);
    s = with("engine=\n");                  CHECK(s.engine == E3T);
    s = with("engine=auto\n");              CHECK(s.engine == E3T);
    s = with("engine=dsp2\n");              CHECK(s.engine == E3T);
    s = with("rx=v4\nengine=DSP\nosd=0\n"); CHECK(s.engine == DSP && s.rx == 2 && s.osd == 0);
    CHECK(ofdm_engine_pick(-1, 0, &s) == DSP);
    CHECK(ofdm_engine_pick(E3T, 0, &s) == E3T);         /* --engine hook */
    CHECK(ofdm_engine_pick(-1, 1, &s) == E3T);          /* --bw 27 */
    CHECK(ofdm_engine_pick(DSP, 1, &s) == DSP);         /* --engine s2 --bw 27 */
    s = with("engine=DSP 4 antennas\n");    CHECK(s.engine == DSP4);
    CHECK(ofdm_engine_pick(-1, 0, &s) == DSP4 && ofdm_engine_pick(DSP, 0, &s) == DSP && ofdm_engine_pick(-1, 1, &s) == E3T);
    s = with("engine=DSP 3 antennas\n");    CHECK(s.engine == E3T);
    s = with("engine=DSP 4 antennas (upstream)\n"); CHECK(s.engine == DSP4U && !s.follow);
    CHECK(ofdm_engine_pick(-1, 0, &s) == DSP4U && ofdm_engine_pick(-1, 1, &s) == E3T && ofdm_engine_pick(DSP4, 0, &s) == DSP4);
    s = with("engine=DSP 4 antennas (upstream\n"); CHECK(s.engine == E3T);
    s = with("engine=DSP 4 antennas\n");    CHECK(s.engine == DSP4);          /* the old one stays what it was */
    CHECK(!s.follow);                                   /* never by itself */
    s = with("follow=1\nengine=DSP 4 antennas\n"); CHECK(s.follow == 1 && s.engine == DSP4);
    s = with("follow=0\n");                CHECK(s.follow == 0 && s.engine == E3T);
    s = with("follow=yes\n");              CHECK(s.follow == 0);
    CHECK(!s.follow_fast);                              /* nor that */
    s = with("follow=1\nfollow_fast=1\n");             CHECK(s.follow == 1 && s.follow_fast == 1);
    s = with("follow=1\n");                            CHECK(s.follow == 1 && s.follow_fast == 0 && s.rx_log == 0);
    s = with("follow=1\nrx_log=1\n");                  CHECK(s.follow == 1 && s.rx_log == 1);
    CHECK(!s.steady);                                   /* nor that */
    s = with("steady=1\n");                            CHECK(s.steady == 1 && s.follow == 0 && s.follow_fast == 0);
    s = with("steady=yes\n");                          CHECK(s.steady == 0);
    s = with("follow=1\nfollow_fix=1\n");              CHECK(s.follow == 1 && s.follow_fast == 0 && s.follow_fix == 1);
    /* every combination gets an AP and a CP image that belong together */
    static const struct { const char *in, *ap, *cp; } k_img[] = {
        { "", 0, 0 },                                   { "follow_fast=1\nsteady=0\n", 0, 0 },
        { "follow_fix=1\nrx_log=1\n", 0, 0 },           /* nothing without following */
        { "follow=1\n", "ap_ofdm4f2.bin", "cp_ofdm4f2.bin" },
        { "follow=1\nfollow_fast=1\n", "ap_ofdm4f2.bin", "cp_ofdm4g2.bin" },
        { "follow=1\nrx_log=1\n", "ap_ofdm4fl2.bin", "cp_ofdm4f2.bin" },
        { "follow=1\nfollow_fix=1\n", "ap_ofdm4h2.bin", "cp_ofdm4f2.bin" },
        { "follow=1\nfollow_fix=1\nfollow_fast=1\nrx_log=1\n", "ap_ofdm4hl2.bin", "cp_ofdm4g2.bin" },
        { "steady=1\n", "ap_ofdm4s2.bin", "cp_ofdm4s2.bin" },
        { "steady=1\nfollow=1\nfollow_fast=1\n", "ap_ofdm4s2.bin", "cp_ofdm4s2.bin" },
        { "steady=1\nrx_log=1\n", "ap_ofdm4sl2.bin", "cp_ofdm4s2.bin" },
        { "steady=1\nfollow_fix=1\n", "ap_ofdm4sh2.bin", "cp_ofdm4s2.bin" },
        { "steady=1\nfollow_fix=1\nrx_log=1\n", "ap_ofdm4shl2.bin", "cp_ofdm4s2.bin" },
        /* the menu's choice, which wins over the switches of before */
        { "weights=Off\nfollow=1\n", NULL, NULL },
        { "weights=On\n", "ap_ofdm4f2.bin", "cp_ofdm4f2.bin" },
        { "weights=Faster\n", "ap_ofdm4f2.bin", "cp_ofdm4g2.bin" },
        { "weights=On + corrected\n", "ap_ofdm4h2.bin", "cp_ofdm4f2.bin" },
        { "weights=Faster + corrected\nrx_log=1\n", "ap_ofdm4hl2.bin", "cp_ofdm4g2.bin" },
        { "follow=1\nweights=Steadier\n", "ap_ofdm4s2.bin", "cp_ofdm4s2.bin" },
        { "weights=Steadier + corrected\n", "ap_ofdm4sh2.bin", "cp_ofdm4s2.bin" },
        { "weights=nonsense\n", NULL, NULL },
    };
    for (unsigned i = 0; i < sizeof k_img / sizeof k_img[0]; i++) {
        const char *ap = "x", *cp = "x";
        s = with(k_img[i].in);
        const int fol = ofdm_dsp4_images(&s, &ap, &cp);
        if (!k_img[i].ap) { CHECK(!fol && !ap && !cp); continue; }
        CHECK(fol && ap && cp && !strcmp(ap, k_img[i].ap) && !strcmp(cp, k_img[i].cp));
    }
    s = with("broken=Show\nhide=1\nconceal=1\n"); CHECK(!s.hide && !s.conceal);
    s = with("broken=Soften\n");          CHECK(s.hide && !s.conceal);
    s = with("broken=Hide\n");            CHECK(!s.hide && s.conceal == 1);
    s = with("broken=Soften + hide\n");   CHECK(s.hide && s.conceal == 1);
    s = with("broken=Hide rows\n");       CHECK(!s.hide && s.conceal == 2);
    s = with("hide=1\n");                 CHECK(s.hide && !s.conceal);   /* a file of before */
    s = with("engine=E3T\n");
    CHECK(ofdm_engine_pick(-1, 0, &s) == E3T && ofdm_engine_pick(DSP, 0, &s) == DSP);
    printf(fails ? "%d FAILED\n" : "engine_select: ok\n", fails);
    return fails != 0;
}
