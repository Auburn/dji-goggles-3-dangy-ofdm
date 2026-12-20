<!-- SPDX-License-Identifier: AGPL-3.0-or-later -->
# 4-antenna firmware of the DSP engine, upstream's newer version unchanged

For the setting **Reception engine: DSP 4 antennas (upstream)**, to compare it on the goggles with `DSP 4 antennas`
(`../ant4/`). Everything here comes unchanged from
[earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), branch
`phase-d/4ant-mrc-preflight`, commit `1d34efe` (full hash in `COMMIT`; AGPL-3.0-or-later, files marked so are MIT).

| Here | From that commit |
|---|---|
| `../assets/ap_ofdm4u.bin` | `assets/ap_ofdm.bin`, byte for byte (git blob `14029f99`) |
| `../assets/cp_ofdm4u.bin` | `assets/cp_ofdm.bin`, byte for byte (git blob `e12009c7`) |
| `hook/l1c_ofdm.c`, `hook/l1c_ofdm.ld`, `hook/l1c/*`, `hook/s2/*` | the same files; the package builds `l1c_ofdm4u.bin` from them, as it builds `l1c_ofdm4.bin` from `../ant4/` |

The DSP image of that commit is the one of `8d7c166` (`../assets/dsp_rpc4.bin`), and `dsp_boot.bin` is the same for all.
`hook/s2/s2_usb_proto.h` is only here to show the packets: they are the ones of `../ant4/`, except that his AP fills
the spare word with figures per antenna, which the view does not read.

What the view does differently for this engine, and only for it (`s2_radio_set_upstream_cal`, as his `view/s2_radio.c`):
the RC code of each RFIC is measured instead of 16 for both, the goggles' factory gain trims are read from
`/cali/sdr/nvram/amt.bin` (read only) and sent, and the analog DC offset is calibrated after the start.
`OFDM_NO_RC_CAL=1`, `OFDM_NO_AMT_TRIM=1` and `OFDM_NO_DCOC=1` leave a step out. His other view changes (17 MS/s narrow
band, the HUD bars per antenna) are not taken: the engine receives the wide band only, as `DSP 4 antennas`.

Tests: `../test/upstream_cal_test.c` and `../test/upstream_tune_test.c`. Never run on the radio here.
