<!-- SPDX-License-Identifier: AGPL-3.0-or-later -->
# 4-antenna firmware of the DSP engine

`assets/` and `dsp/` are unchanged copies, `hook/` is a changed one, from
[earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), branch
`phase-d/4ant-mrc-preflight`, commit `8d7c166` (AGPL-3.0-or-later; files marked so are MIT). That branch is not finished.
Only the files that the 4-antenna firmware is built from are here. To see what was changed, compare `hook/` with that commit.

## Changed here

**Weights that follow.** In motion the reflections change all the time, and differently for every carrier. With this change
the CP corrects the channel of every antenna with each bank of 4 symbols, instead of building the weights anew from time to
time, and publishes new weights about every third bank.

| File | Change |
|---|---|
| `hook/s2/s2_cp_follow.h` | new: the channel at the 112 comb places, its forecast, and weights from it |
| `hook/cp_ofdm.c` | copies a bank at once, works on it afterwards, publishes into the buffer nobody reads |
| `hook/ap_ofdm.c` | hands every bank to the CP instead of asking for builds; keeps the pilot reference over a gain step; overruns switch back to the full build |
| `hook/s2/s2_ofdm_demod.h` | while following: slicing level from the pilots of the symbol itself |
| `hook/s2/s2_track_guard.h`, `s2_usb_proto.h` | which bits are given up on overruns; the name of the bit |
| `follow/ap_ofdm.bin`, `follow/cp_ofdm.bin` | built from these sources with the NDK compiler (`--toolchain ndk`) |

The setting **Weights that follow** (off by default) picks `follow/`; otherwise upstream's own two images in `assets/` run, byte for byte. With the images of `follow/`, `--track 15` (the default) follows and `--track 11` is upstream's way. No new registers, nothing in `dsp/` is changed.
Experimental: simulated, and flown once. Test: `../test/cp_follow_test.c`.

**Faster weights that follow.** The same with another estimate, meant for fast flying: every comb place keeps a quick, a
middle and a slow average, and how they are mixed into the forecast is measured all the time, by what would have told the
last banks best. In noise that is a long average, in motion a line through the last few banks.

| File | Change |
|---|---|
| `hook/s2/s2_cp_follow2.h` | new: the averages, the measured mix, weights from it |
| `hook/cp_ofdm.c` | `S2_CP_FOLLOW_FAST` picks it; without it the image is the same byte for byte |
| `hook/build_ap_ofdm.py` | target `cp-fast` |
| `follow/cp_ofdm_fast.bin` | built with `--toolchain ndk --target cp-fast`; runs with `follow/ap_ofdm.bin` |

The setting of that name (off by default) works only together with **Weights that follow**. The processor on the radio chip
needs about a tenth less time than with the other image (instructions counted in QEMU, not measured on the radio); what
the other processors do is unchanged, and so is the way back to the full build on overruns. Only simulated, never run on
the radio. Test: `../test/cp_follow_test.c` with `-DS2_CP_FOLLOW_FAST=1`.

### Correct after combining

`follow/ap_ofdm_refine.bin` is the AP image with `-DS2_AP_REFINE=1` (target `ap-refine`, writes to `follow/` itself). The weights
are three to five banks old when they are used. After combining, each bank of four symbols is measured by its own 24 continual and
28 scattered pilots a symbol, a size and phase for every 32 carriers (`hook/s2/s2_ofdm_refine.h`), and the DSP turns it back before
it slices. What noise alone would give is not used, so standing still nothing is lost. DSP and CP images are unchanged; the added
work is commands the DSP already knows (GATHER, CMUL_CONJ). It is on only while the weights follow, so running out of time turns
both off. Only simulated, never run on the radio. Cost, counted and not measured on the radio: 52 us of DSP time a chunk and some
4000 instructions of the AP a bank. Tests: `../test/refine_test.c`, `../test/refine_dsp_test.py`.

## Keeping it apart

The files are kept apart from `../hook`, `../dsp` and `../assets`, which the 2-antenna firmware is built from, so that each can be
replaced by itself. `../view` uses `hook/s2/s2_usb_proto.h`, `s2_cp_mrc.h` and
`s2_l1c_amt_lite.h` from here for both.

`python3 ant4/dsp/build_dsp.py` rebuilds `assets/dsp_*.bin`. `python3 ant4/hook/build_ap_ofdm.py --toolchain ndk` builds the images that belong
into `follow/`, but writes them to `assets/`: move them and restore upstream's.

The package knows file names only, no directories, so it takes the copies `../assets/ap_ofdm4.bin`, `cp_ofdm4.bin` and
`dsp_rpc4.bin` (the same as `assets/` here), `ap_ofdm4f.bin`, `cp_ofdm4f.bin` and `cp_ofdm4g.bin` (the same as `ap_ofdm.bin`,
`cp_ofdm.bin` and `cp_ofdm_fast.bin` in `follow/`), and `ap_ofdm4h.bin` (`ap_ofdm_refine.bin` there). `dsp_boot.bin` is the same file for both.
