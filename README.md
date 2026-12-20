# DJI Goggles 3 Dangy OFDM

**Watch 5.8 GHz OFDM digital FPV video on DJI Goggles 3, with the goggles' own radio: no extra receiver, no soldering.** It is a mod for [tinkerglass](https://github.com/tinkerglass-org/tinkerglass); in the goggles' menus it is called **OpenOFDM** (`open_ofdm`).

[![Demo video: a flight seen through the goggles](media/demo.jpg)](media/demo.mp4)

*Demo video (click): first a look through the lens, then the goggles' own recording of a flight with a 65 mm whoop. The recorder skips frames, so the flight was edited to a steady 60 fps. Music: ZERTAL, "pyro - slowed" (not covered by this repository's license).*

> [!CAUTION]
> **DISCLAIMER — EXPERIMENTAL SOFTWARE, RECEIVE-ONLY, NO AFFILIATION**
>
> - **Experimental / Work in Progress (Alpha):** This repository contains early, unstable software provided **"as is" without warranty of any kind**. The picture can break up, freeze or disappear at any time: do **not** rely on it for flight. Live 720p60 reception was tried on **one** pair of Goggles 3 with few transmitters.
> - **Strictly Receive-Only & RAM-Only:** All firmware runs exclusively in volatile RAM with no persistent flash writes, and all transmit paths remain disabled. Exiting the mod or rebooting the goggles restores stock O4 operation. Even so, you are solely responsible for hardware safety and local RF compliance.
> - **Independent Research — No Affiliation:** This is an independent community research project and is **not affiliated with, endorsed by, or supported by DJI or any other manufacturer**. The names only say what it works with. All product names and trademarks belong to their respective owners.
> - **No firmware files of other makers:** the repository contains no firmware files, keys or artwork of DJI or of a video system's maker. Register addresses, register values and tables needed to work with the stock radio were found by studying it. Where the mod works with the stock `l1c.img`, it uses the one already on the user's own goggles, in RAM.

> [!NOTE]
> This is a **modified version** of [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), based on its commit `b24f479` and changed in December 2026. See [Changes in this version](#changes-in-this-version).

OpenOFDM 5.8 GHz digital FPV receiver for **DJI Goggles 3** (`fw 01.00.1600`), built on the **tinkerglass** mod platform (v0.4.0) using the goggles' onboard **Sparrow2 O4 radio** (no external receiver module).

```text
OpenOFDM VTX ))) Sparrow2 O4 radio (wideband 33 MHz RX LPF + ChFIR bypass + HW DCOC + HW +500 kHz NCO + HW IQMC)
                 ├─ [--engine s2: Phase C standalone] ap_ofdm.bin + cp_ofdm.bin (or WIP --l1c-lite l1c_ofdm.bin)
                 │    + clean-room CEVA-XC DSP (dsp_boot.bin, dsp_rpc.bin)
                 │    └─ 2-ant MRC FFT1024 + tracking + EQ + 16-QAM slicing on Sparrow2
                 │         └─ USB 3.0 (1209:5332, 12.27 MB/s, 480 B/sym) ─► open_ofdm_view (framing + OSD + NV12 IDCT) ─► VIDEO0
                 └─ [Default: --engine hook] radio_hook.bin + cp_hook.bin (IQ66/IQ44 raw stream ─► host OFDM)
```

Status: **alpha / WIP**. Live `720p60` from real transmitters works on physical Goggles 3 through the raw-IQ hook (`--engine hook --bw 27`, what `auto` takes). The other modes were only tested against `fpvDROID`'s synthetic transmitter. Phase C (`--engine s2`) does not give a picture yet: AP and DSP take about 4.2 ms for a chunk that lasts 1.25 ms.

## The `testing` branch

> [!WARNING]
> This branch is newer than `main` and has **not been flown**. Fly with `main`. Everything new that changes the picture is off until you turn it on in the mod's settings.

| Setting | What it does | State |
|---|---|---|
| **Receiver**: `Flown`, `v3`, `v4` | `Flown` (default) is the receiver of `main`. `v3` has a new gain control, a surer lock and finds picture starts deeper in noise. `v4` adds a better channel estimation and holds its lock through a fade. | `v4` ran on the bench with a real quad: steady 60 fps, no picture dropped, but with a strong signal. That it does better with a weak or moving one is so far only **simulated**. |
| **DC per radio frame** | For `v3` and `v4`: takes the receiver's own offset off every radio frame | On with `v3` and `v4`; its gain is simulated |
| **Panel at camera rate** | Runs the panel at 60 Hz, in step with the camera, instead of 100 Hz | Bench-tested: about 6 ms faster, see below |
| **Write into the shown picture** | Writes every row into the picture that is on the panel | Ran on the bench together with the one above, where no clear further gain was seen. Alone it was not measured. |
| **Soften broken blocks** | Draws badly received blocks soft instead of as coloured flashes; takes the place of *Hide broken blocks* | Not tried live |
| **Recordings at true speed** | Writes the true frame times into a finished recording | Hardly tested; it changes the file on the SD card |

Not settings, but also new: the radio is started again when its data stops or its boot loader does not come up, the band found last is remembered, and pictures are handed to the display about 1 ms later than before (probably the cause of some of the late pictures below).

### Latency on the bench

Goggles 3 only, `720p60`, receiver `v4`, 2026-12-20. A lamp in front of the quad's camera was switched by hand and one lens was filmed at 240 fps; [`tools/latency_spill.py`](tools/README.md) found the times.

| Panel at camera rate | Lamp switched off | Lamp switched on | Flashes (off / on) | Pictures shown late |
|---|---|---|---|---|
| Off | 37.8 ms (± 0.8) | 25.5 ms (± 0.9) | 79 / 79 | 1.2 % |
| **On** | **31.9 ms (± 0.6)** | **19.5 ms (± 0.5)** | 87 / 87 | 0.04 % |
| Difference | -5.8 ms (± 1.0) | -6.0 ms (± 1.1) | | |

- The ranges are the 95 % range of the mean. One pair of goggles, one quad, one evening.
- **The difference is the result to look at.** "On" is shorter because the lens is burnt out to white before the picture is complete; compare "off" with "off" only. The table in [How good is it?](#how-good-is-it) used "off".
- The late pictures are counted by the mod itself (`late` in `open_ofdm.log`), over 14,399 and 8,450 pictures.

**What it costs:** the panel goes black for a moment when it changes its rate, about 20 seconds after a clear picture, and the goggles' recorder gets only about 29 pictures a second instead of 48. **Not tested yet:** what happens when the signal is lost and comes back, and flying with it.

## Changes in this version

| Area | What |
|---|---|
| Reception | New weights and output level for the 4-antenna combiner (`hook/ap_mrc4.h`); timing that no longer locks tens of samples off after a gap in the signal |
| Speed | The host decoder keeps up with `720p60` at 27 MS/s (`view/ofdm_frontend.c`, `view/ofdm_blocks.c`) |
| Latency | Pictures are decoded while they arrive (`view/picstream.h`) and handed to the display ahead of the beam (`view/beam.h`, setting **Early display**) |
| Picture | 16:9 full screen (`view/upscale.c`, setting **Picture**) |
| Recording | The goggles' own recorder, by its Record button or a switch of the radio (`record.c`, `view/rec_switch.h`, setting **Record by radio switch**, off by default) |
| Start | The last channel opens by itself after power-on (setting **Open at power-on**, off by default) |

## How good is it?

Measured in December 2026 with **one** pair of Goggles 3 against the video system's own goggles. Small samples: take the numbers as a rough guide.

**Latency**, from the quad's camera to the display at `720p60`. A lamp was switched off, and one lens was filmed at 240 fps:

| Goggles | Latency | Measurements |
|---|---|---|
| Goggles 3 with this mod | about 38 ms (± 7) | 6 |
| The system's own goggles | about 25 ms (± 7) | 7 |

That is about 13 ms more (± 10). It includes the camera's wait for its next picture, so it cannot be compared with figures for the radio link alone.

**Reception.** Both goggles received and recorded the same flights at the same time. Share of the picture that was broken, estimated from the recordings:

| Flight | Goggles 3 with this mod | The system's own goggles |
|---|---|---|
| 3.5" quad, near | 6.6 % | 2.1 % |
| 3.5" quad, farther out | 18.6 % | 1.8 % |
| 65 mm whoop, near | 3.7 % | 4.6 % |
| 3.5" quad, long range | 22.2 % | 1.5 % |

Antennas and the place of the goggles count too and were not the same.

### Known limits

- **Range:** farther out the picture breaks up much earlier than in the system's own goggles.
- **Recordings:** the goggles' recorder takes about 50 pictures a second from a display that shows 60 fps video, and some more get lost. In five recordings 41 to 49 fps were left, and the files play 8 to 12 % too slow. [`tools/dvrfix.py`](tools/README.md) repairs both on a computer.

### Next

1. Better reception at a distance.
2. Recordings with true times, then without missing pictures.

## Recording with a switch of the radio

The goggles have no receiver for an ELRS backpack, so the switch comes over the video link: Betaflight's OSD element *AUX value* writes the channel's value behind a sign of one's choice, and the mod reads it and does not draw it.

```text
set osd_aux_channel = 7      # the AUX number of the switch (7 = channel 11)
set osd_aux_scale = 9        # "&0" off .. "&9" on
set osd_aux_symbol = 38      # '&'
set osd_aux_pos = 2145       # OSD profile 1, column 1, row 3: any place where nothing else is drawn
save
```

Make a backup (`diff all`) first, and turn on **Record by radio switch** in the mod's settings. It is off by default because the sign comes with the picture: a picture of somebody else could carry it too. A change of the switch starts or stops the recording; when the link is lost or the battery is changed, the recording goes on; leaving OpenOFDM stops it. Betaflight writes the value once a second, so it takes one to two seconds. The file is a normal `DJI_nnnn.MOV` on the SD card, with the OSD in it; see [Known limits](#known-limits) for its frame rate.

If nothing is recorded, look for `record switch on` / `off` in `open_ofdm.log`. If it is not there, the sign does not reach the goggles: something else may be drawn over its place.

## Architecture & How Reception Works

### 1. 1024-Point OFDM Physical Layer

Based on `Auburn/fpvDROID` and `gilankpam/kepyur`:

- **OFDM framing:** 1024-point OFDM (`N = 1024`, cyclic prefix `CP = 32`, symbol length `T = 1056`) over 889 active subcarriers (`K = -444..+444`, DC hole `-8..+3`), 24 continual pilots for timing/carrier PI tracking, 112 comb/scattered pilots for channel equalization, and 16-QAM data cells XOR-scrambled per 4-symbol pilot cycle.
- **Wideband (`720p60`, `960x720p60`, `540p90`, `540p90 crop`, `1080p30`):** **27 MS/s** OFDM sample rate (**23.41 MHz** occupied bandwidth).
- **Narrowband (`540p60`):** **17 MS/s** OFDM sample rate (**14.74 MHz** occupied bandwidth).
- **Data link & OSD:** 3 subcarriers (`K = -9..-11`) carry a rate-1/2 Viterbi-coded stream with CRC8 packets for VTX status (`0xFF`) and Betaflight MSP DisplayPort OSD (`50×18` / `53×20` grid).
- **Video coding:** Variable-length DCT macroblocks (`16×8` pixels: two `8×8` luma + two `8×8` chroma halves), decoded directly to **NV12** for the Goggles 3 `VIDEO0` display plane.

### 2. Sparrow2 Radio Front-End & Demodulation Engines

#### Phase C On-Chip Standalone Receiver (`--engine s2`)

Not fast enough for a live picture yet, so `auto` does not take it.

When `ap_ofdm.bin`, `cp_ofdm.bin` (or `l1c_ofdm.bin` with `--l1c-lite`), `dsp_boot.bin`, and `dsp_rpc.bin` are present, `open_ofdm_view` moves the entire OFDM front-end, pilot tracking, and 2-antenna MRC demodulation onto Sparrow2 — leaving the Goggles 3 Cortex-A55 host doing only lightweight frame assembly, Viterbi OSD, and NV12 IDCT:

- **Standalone bare-metal AP + CP firmware** (`hook/ap_ofdm.c`, `hook/cp_ofdm.c`, `hook/s2/*.h`): replaces stock `ap.img`, `cp.img`, and `dsp.img` in volatile RAM (strictly receive-only, zero flash writes, stock O4 cleanly restored on exit). Configures the wideband 33 MHz RX analog LPF, RXDFE Channel FIR bypass, hardware DCOC/IQMC, lock-free atomic `+500 kHz` RXDFE NCO, native 27.000 MS/s RXDFE rate, and Band 4 expansion (`5470.5–5969.5 MHz`).
- **2-bank overlapped AP + CEVA-XC DSP demodulator** (`hook/s2/s2_ofdm_demod.h`): runs fused 2-antenna `OP_OFDM_FFT1024_2ANT`, subcarrier gather, 16-wide Q15 MRC combining (`OP_OFDM_MRC_COMBINE`), and linear phase-slope derotation + 16-QAM slicing (`OP_OFDM_ROT_SLICE`) directly on Sparrow2's CEVA-XC DSP while AP concurrently executes pilot tracking, autonomous AGC/CP/NCO (`hook/s2/s2_auto_fe.h`), and incremental MRC weight updates.
- **Zero-copy USB 3.0 SuperSpeed streaming** (`hook/s2/s2_dwc3.h`, `view/s2_radio.c`, `1209:5332`): streams compact `480 B/symbol` `struct s2_ofdm_sym_pkt` chunks (`15,360 B` = 32 symbols = `12.27 MB/s @ 27 MS/s`) directly into `ofdm_frontend_push_s2_pkt()` → `ofdm_decode_frame_nv12()` → `VIDEO0`.
- **WIP standalone L1C AMT Lite (`--l1c-lite`, `hook/l1c_ofdm.c`, `hook/l1c/*`):** opt-in clean-room Band 4 receive-only AFE/PLL/RFIC/RXDFE driver replacing stock `l1c.img` + `cp.img` entirely (5.8 GHz FEM RX LNA sequencer, Bank 2/9 shared RX bias with TX strictly disabled, 33 MHz analog LPF `cap=0x74`, 44-step Band 4 gain table, exact 27.000 MS/s RXDFE ring). Stock `l1c.img` + `cp_ofdm.bin` remains the default while live OpenOFDM VTX testing is completed.

#### Raw-IQ Hook (`--engine hook`, what `auto` takes)

`--engine auto`, `--engine hook` or any explicit `--bw 20|27|27cp|30` takes the original `radio_hook.bin` + `cp_hook.bin` raw-IQ streaming path with OFDM demodulation on the Cortex-A55 host:

- **Wideband (`720p60`, `540p90`, `1080p30`):** `hook/hook.c` dynamically unlocks the strictly RX-only wideband path in L1C ITCM (`fw 01.00.1600`, signature-verified with `rc_cal` bounds checks and restored to stock on exit):
  - **Door 1 (RFIC analog baseband LPF):** widens RX-only `bw=5` multiplier (`0x0002127f` → `0x00014000`, `fc ≈ ±16.5 MHz`, ~33 MHz passband, `-0.87 dB` at `±11.72 MHz`).
  - **Door 2 (RXDFE Channel FIR bypass):** sets `desc[+0x18]` bit 3 (`+38.8 dB` at `±11.72 MHz`) while keeping the `/8` Half-Band Decimators.
  - **Hardware `+500 kHz` NCO** (`--nco 1`, default): shifts the `X.5 MHz` Band 4 LO onto integer-MHz OpenOFDM channels.
  - **Native `27.000 MS/s` RXDFE resampler** (`--bw 27`): packs `IQP_FMT_IQ66_27M` (`40.5 MB/s`, 0% CP load); quad diversity uses 4-antenna `MRC4` + CP polyphase offload (`--bw 27cp` forces CP offload on single-antenna; `--bw 30` selects 30.72 MS/s direct `IQ44`).
- **Narrowband (`540p60`):** keeps stock analog LPF + ChFIR selectivity and streams 3:2 decimated `IQ44` (`20.48 MS/s = 20.48 MB/s`).

### 3. Clean-Room CEVA-XC DSP Toolchain (`dsp/`)

`dsp/` contains a 100% clean-room Python CEVA-XC macro-assembler (`ceva_asm.py`), strict-timing scalar+vector simulator (`ceva_sim.py`), and kernel builder (`build_dsp.py`) that reproducibly generates `assets/dsp_boot.bin` (`576 B`) and `assets/dsp_rpc.bin` (`47,104 B`) with zero proprietary firmware inputs:

- **25 persistent DMEM-mailbox RPC opcodes** (`hook/dsp_offload.h`): 16-wide SIMD Radix-4 FFT `64..2048` (`fft1024`: `8.34 µs`, `78.8 dB` tone SFDR, `61.2 dB` OFDM SQNR on Goggles 3 silicon), `IFFT1024`, 128-bit hardware `DDMA_IN`/`DDMA_OUT`, `CMUL_CONJ`, `CP_PROD`, `POWER`, `VAVG`, `CONJ`, `VSHL3_16`, `VADD16`, `DEINT_W0`/`2ANT`, plus Phase C OpenOFDM kernels (`OFDM_GATHER`, `OFDM_MRC_COMBINE`, `OFDM_ROT_SLICE`, `EXEC_BATCH`, `OFDM_FFT1024_2ANT`, and phase-continuous 2-antenna Q15 complex NCO `OFDM_NCO_MIX_2ANT` at `~1.37 µs/sym` with 0° ANT2–ANT3 skew).
- **L1C-safe quiet SHARERAM staging:** stages bootstrap at `0x73340000` and container at `0x73350000` (inside the quiet window `0x732f0000..0x733bffff`, disjoint from L1C's `0x73200000..0x732effff` RXDMA). Once booted (`~400 µs`), the DSP runs entirely from internal PMEM/DMEM (`0x72000000`) and never reads SHARERAM staging again.

## Using It

1. **Choose your band mode:** In mod settings, **RF Band** defaults to **Auto** (detects Wide `720p60`/`540p90`/`1080p30` at 27 MS/s vs Narrow `540p60` at 17 MS/s), or can be locked to **Wide** or **Narrow**.
2. **Open the channel picker:** Go to **Apps → OpenOFDM** (or the experimental **OPENOFDM** row in **Select Aircraft**). The picker shows a sidebar with **Scan Now**, **Raceband**, and **Lowband**, and the channel grid (`R1–R4 | R5–R8 | E1 F1 F2 F4`, or `L1–L4 | L5–L8`) with signal bars and detected narrow/wide status marks. `L1–L3` are below Sparrow2's 5470 MHz lower bound and appear dimmed.
3. **Controls & HUD:**
   - **UP / DOWN** steps channels live; **BACK** exits and restores the stock O4 radio.
   - Before video locks, the status screen displays acquisition progress (**RF → SYNC → LOCK → VIDEO**), signal level, and diagnostic hints.
   - Over video: flight controller **MSP DisplayPort OSD** (alphanumeric characters and basic punctuation; custom Betaflight glyph icons are not yet drawn) plus a configurable reception HUD strip (active antenna, channel, signal level, mode, link bars, and goggles battery).

## Troubleshooting & Logs

`open_ofdm.log` (Home → OpenOFDM log, or `./tg logs --mod=open_ofdm`) writes a status line every 2 seconds.

### Phase C Standalone Engine (`open_ofdm (s2): ...`)

| Field | Meaning | Look for |
|---|---|---|
| `chunks/2s` | 32-symbol demodulated chunks received in 2 s | ~1600 at 27 MS/s (~1000 at 17 MS/s); `0` = USB stream stalled |
| `rdrop` | Host USB ring drops | Should stay `0` |
| `locked`, `mode` | Demod lock state and detected OpenOFDM mode | `locked=1`, e.g. `720p60`, `540p90`, `540p60` |
| `frames`, `shown` | Frames decoded vs displayed on `VIDEO0` | `shown` close to `frames`; `rep` counts skipped slots if picture decode lags |
| `drop`, `evm` | Dropped frames and error vector magnitude | `evm` below `-14 dB` is clean; `-10 dB` is blocky |
| `ap_ovr`, `ap_avg` (on stop) | Sparrow2 AP/DSP timing summary | `ap_ovr=0`; `ap_avg` well under symbol budget (`39.1 µs` @ 27 MS/s) |

### Raw-IQ Hook (default)

| Field | Meaning | Look for |
|---|---|---|
| `usb/2s` | Raw IQ USB frames in 2 s | ~2500; `0` = hook not streaming |
| `ovr`, `rlost`, `qdrop` | USB overruns, hook ring loss, decoder queue drops | Growing rapidly = hook or host CPU is falling behind |
| `cyc` | Hook packer core cycles/sample | Must stay within M7 core cycle budget |
| `pk`, `g` | Input peak (of 2047) and gain (dB) | AGC targets `pk` in `180..1650` |
| `cp` | Cyclic-prefix correlation (`0..1`) | `≥ 0.5` indicates an OpenOFDM-shaped OFDM signal |
| `hr`, `pil`, `d`, `conj` | DC-gap ratio, pilot coherence, bin offset, mirrored spectrum | Lock expects `hr < 0.25` (or `pil ≥ 0.45` and `hr < 0.45`) |
| `locked`, `frames`, `evm`, `shown` | Lock, decoded frames, EVM, displayed frames | `evm` below `-14 dB` is clean |

> [!NOTE]
> **Host CPU load:** Under the `--engine hook` path, running OFDM tracking, equalization, and picture decode on the goggles' four 1.2 GHz Cortex-A55 cores is tight. `720p60` fits: in the log `feq` (blocks waiting, 16 = full) should stay at 2-5 and `qdrop` should not grow. **Phase C (`--engine s2`)** is meant to take this load off the host.

## Build, CLI & Testing

### Build and RAM-install with Tinkerglass

```sh
# Build the tinkerglass bundle with open_ofdm (aarch64 binaries + Cortex-M7 firmware images)
./tg dev build --only=open_ofdm

# RAM-install on connected Goggles 3 (reboot undoes it; alpha mods require --experimental)
./tg dev push open_ofdm --experimental
```

### Direct `open_ofdm_view` CLI Examples

```sh
# Default receiver (raw-IQ hook, native 27 MS/s)
open_ofdm_view -f 5740 --band wide --gain 12

# Opt-in WIP standalone L1C AMT Lite (no stock l1c.img or cp.img)
open_ofdm_view -f 5740 --engine s2 --l1c-lite

# Raw-IQ hook, chosen by hand (native 27 MS/s IQ66, CP offload, or 20.48 MS/s narrowband)
open_ofdm_view -f 5740 --engine hook --bw 27 --nco 1

# Channel scan / manual stock O4 restore
open_ofdm_view scan --gain 12
open_ofdm_view stock
```

### Clean-Room DSP Verification

```sh
# Rebuild & verify all 25 DSP kernels in CevaSim (strict-timing) and confirm reproducible assets
python3 dsp/ceva_asm.py selftest
python3 dsp/ceva_sim.py selftest
python3 dsp/dsp_ofdm_kernels.py
python3 dsp/build_dsp.py --check

# Live Goggles 3 silicon check (stages assets/dsp_boot.bin + dsp_rpc.bin, runs OP_NOOP + OP_FFT1024)
open_ofdm_view dsp-test
```

### Zero-VTX Silicon Replay & Pixel-QA Regression Gate

Feed a saved 2-antenna 27 MS/s IQ capture through real Sparrow2 AP + CEVA-XC DSP silicon (`demod-batch --live-fe`) and pipe directly into the host decoder + NV12 pixel-QA analyzer (`--replay - --qa`, catching solid color, snow, chroma blowout, and frozen frames without needing a live VTX):

```sh
# Run the 4-scenario regression gate over ADB (baseline_static, thermal_ramp_clean, cp_offset_anchor, endurance_loop_ramp)
python3 test/ofdm_replay_eval.py --local-iq path/to/capture.iq
python3 test/ofdm_replay_eval.py --quick --video0      # also display decoded NV12 frames on VIDEO0 OLED
python3 test/ofdm_replay_eval.py --l1c-lite            # exercise opt-in standalone l1c_ofdm.bin

# Direct on-device pipe example
open_ofdm_view demod-batch /data/local/tmp/open_ofdm_replay.iq --ant2 --live-fe --sec 0.35 --cfo-hz 4500 --drift-hz-s 3000 -o - \
  | open_ofdm_view --replay - --qa
```

### Host End-to-End Test

Requires a checkout of [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID) (for its synthetic OpenOFDM transmitter and reference channel table):

```sh
FP=path/to/fpvDROID/native; mkdir -p /tmp/ofdm
for f in view/ofdm_*.c; do cc -std=c11 -O2 -ffast-math -c -Iview -Igen "$f" -o /tmp/ofdm/$(basename "$f" .c).o; done
for f in tables fft; do c++ -std=c++20 -O2 -w -c -I"$FP/dsp/hdz" "$FP/dsp/hdz/$f.cpp" -o /tmp/ofdm/fp_$f.o; done
c++ -std=c++20 -O2 -w -Iview -I"$FP/tools" -I"$FP/dsp" -I"$FP" -I"$FP/dsp/hdz" test/test_ofdm_e2e.cpp /tmp/ofdm/*.o -o /tmp/ofdm/e2e && /tmp/ofdm/e2e
```

One case is known to fail in this version, so the run ends with `RESULT: FAIL`: `Sparrow2 CP 27.0M IQ66 720p60 -500kHz+bw5` (`bar_ok=9/13`, one colour bar is off by 8 steps where 6 are allowed). Whether it also fails in the original was not checked.

The rules that need no radio have small tests of their own in `test/` (`agc`, `band_memo`, `genlock`, `rx_select`, `rec_times`, `movtime`, `revive`); the first lines of most say how to build them. `genlock_test.c` simulates the way from the air to the panel.

### Offline Capture & Replay

```sh
# Capture Phase C s2_ofdm_sym_pkt stream and replay through host framing/OSD/IDCT
OFDM_DUMP=/tmp/cap.s2sym open_ofdm_view --engine s2 -f 5740
open_ofdm_view --replay /tmp/cap.s2sym

# Capture legacy raw-IQ dump (16 MiB to RAM) or replay a .cs16 recording
OFDM_DUMP=/tmp/r.bin open_ofdm_view --engine hook -f 5658 --band narrow --gain 0 --osd 0
open_ofdm_view --replay /tmp/r.bin --band narrow
open_ofdm_view --replay recording.cs16 --rate 40000000 --band narrow --ppm frame0.ppm
```

### Tools for recordings

[`tools/`](tools/README.md) has four programs for the computer: `dvrfix.py` brings a recording back to a steady 60 fps, `sidebyside.py` puts two recordings of the same flight next to each other, and `latency.py` and `latency_spill.py` measure the latency from a phone's slow-motion clip.

## OPENOFDM in Select Aircraft

Like the Analog mod's `ANALOG` row, `aircraft.c` adds an **OPENOFDM** row to the stock Select Aircraft menu (`fw 01.00.1600` only). Selecting it closes the menus and opens this mod's channel list while passing through to existing menu wrappers so stock rows and other mods continue to work. Both mods share the radio; if Analog is active, pressing OPENOFDM only closes the menus. The row currently has no icon.

## Credits & License

- **OpenOFDM OFDM / DataLink / Block decoder & synthetic TX:** [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID) and [gilankpam/kepyur](https://github.com/gilankpam/kepyur) (`GPL-2.0`).
- **Tinkerglass mod platform, original Sparrow2 hook & Goggles 3 display:** [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) (`mods/analog`), and [OpenDJI](https://github.com/LAP87/OpenDJI).
- **License:** `AGPL-3.0-or-later` (see `mod.json`, [LICENSE](LICENSE), [NOTICE](NOTICE) and [THIRD-PARTY-NOTICES](THIRD-PARTY-NOTICES)). The decoder files in `view/ofdm_*` are ported from fpvDROID and kepyur; those projects state `GPL-2.0`.
