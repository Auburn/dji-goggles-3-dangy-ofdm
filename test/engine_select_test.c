/* SPDX-License-Identifier: AGPL-3.0-or-later */
/* Which engine starts: the command line before the settings, E3T whenever nothing clear is said.
 * cc -Wall -Wextra -Iview -o t test/engine_select_test.c view/settings.c && ./t */
#include <stdio.h>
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
    s = with("engine=E3T\n");
    CHECK(ofdm_engine_pick(-1, 0, &s) == E3T && ofdm_engine_pick(DSP, 0, &s) == DSP);
    printf(fails ? "%d FAILED\n" : "engine_select: ok\n", fails);
    return fails != 0;
}
