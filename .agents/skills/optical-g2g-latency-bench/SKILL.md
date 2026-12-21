---
name: optical-g2g-latency-bench
description: >-
  Measures true per-LED Glass-to-Glass (G2G) optical latency and vertical scanline timing
  on DJI Goggles 3 OLED receiver variants using the calibrated Pixel 8 Pro 240 fps Camera2
  rig and Waveshare ESP32-S3 8x8 RGB LED matrix. Use whenever benchmarking, comparing, or
  verifying G2G latency, scanline-raced display timing, OLED rolling-shutter duty cycle,
  or visual quality across Goggles 3 OFDM variants or roadmap phases.
---

# Optical Per-LED G2G Latency Bench Skill

Use this skill to run **reproducible, zero-WS2812-propagation-error, per-LED (`56/56`) rising-edge optical G2G latency measurements** on any DJI Goggles 3 OFDM receiver variant.

## Rig Hardware & Locked Calibration

| Component | Identity | Locked Bench Setting |
|---|---|---|
| **Capture Camera** | Pixel 8 Pro (`<PIXEL_ADB_SERIAL>`, `husky`) | `1920x1080 @ 239.8 fps`, `exposure_us=1000` (exact `2x` 500 us PWM cycle), `iso=250`, **`focus_diopters=2.70`** (`CONTROL_AF_MODE_OFF`, actual `2.69 D`, post-bump `2.60–2.90 D` peak), **`CONTROL_AWB_MODE_DAYLIGHT` + `AWB_LOCK=true`** |
| **Optical Emitter** | Waveshare ESP32-S3-Matrix (`COM6`, `VID 303A:1001`, `WS2812B-2020`, `2 kHz` PWM) | Pattern **`w`** (`2.000 ms/LED` single-LED 56-LED color walk = `112.000 ms` cycle + static Row-7 anchors `#56 B`, `#63 R`) at **`5%` brightness (`13/255`)** (`3%` if room is slightly dim); guaranteed **`STATE: OFF`** when idle |
| **Target Display** | DJI Goggles 3 (`987654321ABCDEF`, Seeya 049 OLED `100.079 Hz`) | Live `VIDEO0 plane 4` + `GFX0` cleared; bench OLED brightness **`693/700` (`99%`)** via `/system/bin/seeya_bright_v2.sh 693` eliminates the `100 Hz` BFI dark bar (`0.0%` dark frames); restore to **`185`** after testing |
| **Calibration File** | `tools/g2g_bench/bench_calibration.json` | Auto-loaded by `pixel8_capture.py` and `per_led_g2g.py` (contains post-bump locked `2.70 D`, `1000 us`, `ISO 250`, `-p w -b 5`, and verified 1080p ROIs `eye_r=[585,600,755,770]`, `ref=[1225,590,1390,735]`) |

## Independent Auditor Separation (Do Not Trust the Producer to Test)

- **Always delegate official optical G2G verification** to the independent **`optical-g2g-auditor`** subagent (`.agents/agents/optical-g2g-auditor.md`, enforced by `.agents/rules/optical-g2g-separation.md`). Builder/producer agents modifying receiver or display code must NEVER self-certify `< 10 ms` G2G or `< 15 ms` full-frame claims.
- **Mandatory Pre-Capture Calibration & Stabilization Gate (`bench_preflight_calibrate.py`):**
  Before running the official `3 s` measurement capture, the auditor MUST run:
  ```powershell
  python tools\g2g_bench\bench_preflight_calibrate.py --variant <variant_tag> --duration-sec 3
  ```
  What this executes automatically:
  1. **Hard OFDM-Live & Zero-Blue-DJI-Background Pre-Check:** Fingerprints the live Goggles 3 binary (`md5sum` + `PID`), verifies `open_ofdm_view` is actively running (`pid > 0`), `/data/local/tmp/fb_gfx0_cleared >= 2` (DJI blue wallpaper DMA-BUFs cleared), `plane 4 - video` enabled & live, and panel temp `<= 55 C`, then enables zero-BFI `693/700` OLED brightness (always restoring `185/700` and ESP32 `STATE: OFF` in `finally:`). Immediately rejects with `AUDIT_REJECTED: HDZERO_NOT_RUNNING_OR_DJI_BLUE_BG` if OFDM is not running.
  2. Runs a bounded preflight calibration/tuning loop (`max 3` passes): checks the OLED ROI temporal median for the default blue/cyan DJI standby background (`hdzero_no_dji_blue_bg_ok` — immediately rejects with `AUDIT_REJECTED: DJI_BLUE_STANDBY_BACKGROUND` before wasting tuning passes), auto-discovers/recenters `OLED` + `REF` ROIs on full `1920×1080` frames, verifies all 10 image stabilization gates (`hdzero_no_dji_blue_bg_ok == true`, `dark_bar_frac <= 4%`, `camera_jitter_px <= 0.85 px`, `oled_sharpness_lap >= 75`, `oled_peak_luma >= 40`, `oled_clipped_frac <= 22%`, `locked_leds >= 48/56`, `median_snr_sigma >= 15 σ`, `bloom_slope_r6_ms >= -8.0 ms`, `valid_quality_gate == true`), and automatically re-applies `693/700`, runs a 5-point `-p k` focus micro-sweep, or steps LED brightness / ISO until a stabilized image is achieved.
  3. **Only after stabilization passes**, automatically executes a **2-stage official capture** in one back-to-back session:
     - **Stage 1 — Running Lights (`-p w`):** `2.000 ms/LED` 56-LED color walk evaluated with bloom-immune **`per_led_g2g.py` (`subpx_saddle4_debloom`)**, generating raw `240 fps` frame strips (`*_audit_seq_R6C0.png`, `*_audit_seq_R0C4.png`) + `*_perled_verify.png` (`25%` first-photon, `50%` mid-edge, per-row `R6..R0` scanout).
     - **Stage 2 — Dark-to-Full-White Flash (`-p f`):** Immediately after the running lights, switches the 8×8 matrix to **coprime Dark (`0x000000`) -> 100% Full White (`0xFFFFFF`)** flashes (`230 ms` ON / `257–311 ms` coprime OFF so all `60 Hz`/`100 Hz` camera & panel phases are uniformly sampled without harmonic aliasing), evaluates sub-frame linear-light step latency via `per_led_g2g.py --flash` (`analyze_dark_to_white_flash`: `r10`, `r25`, `r50`, `r90` full-white completion, Top/Mid/Bottom scanout zones, and `fall50`), saves `*_flash_verify.png` + `*_flash_report.json`, and embeds `"flash_dark_to_white"` into `*_audit_verdict.json` and `tools/g2g_bench/captures/audit_g2g_scorecard.jsonl`.
  - *(Offline audit of an existing MP4 without touching hardware: `python tools\g2g_bench\bench_preflight_calibrate.py --variant <tag> --evaluate-existing-mp4 <path.mp4>`.)*

## Standard Direct Variant Capture (Raw Harness)

Ensure your Goggles 3 receiver variant is actively streaming live OFDM video on `plane 4` (with `GFX0` cleared), then run:

```powershell
python tools\g2g_bench\run_variant_g2g.py --variant <variant_tag> --duration-sec 3
```

What this single command executes automatically:
1. Verifies Goggles 3 `plane 4 - video` is active and `frame cnt` is advancing over `1 s`.
2. Checks Seeya OLED panel temperatures (`<= 55 C` safety gate) and sets brightness to `693/700` (`99%`, zero dark rolling-shutter bar).
3. Runs `tools/g2g_bench/pixel8_capture.py` on Pixel 8 Pro (`<PIXEL_ADB_SERIAL>` only; `987654321ABCDEF` is hard-blocked inside `pixel8_capture.py`) at locked `2.70 D`, `1000 us`, `ISO 250`, ESP32 `-p w -b 5`, and guarantees ESP32 returns to `STATE: OFF` in `finally:`.
4. Runs `tools/g2g_bench/per_led_g2g.py` (RGB-equalized steady-state `8.92857 Hz` lock-in DFT + 8-way color+phase rigid skew-parallelogram / bounded keystone homography + per-frame common-mode subtraction comparing each individual physical LED die `(r, c)` directly against the exact same LED die `(r, c)` on the OLED — `0.000 ms` WS2812B chain delay and zero double-attribution of pixels!).
5. Restores Goggles 3 OLED brightness to `185/700` in `finally:`, writes `<variant>_*_perled_report.json` + `<variant>_*_perled_verify.png`, and appends a row to `tools/g2g_bench/captures/variant_g2g_scorecard.jsonl`.

### Back-to-Back Multi-Variant Sweep (Avoid Repeated Brightness Toggles)
Pass `--keep-bright` on intermediate variants and omit it on the final variant (or explicitly restore afterward):
```powershell
python tools\g2g_bench\run_variant_g2g.py --variant base_r17 --keep-bright
python tools\g2g_bench\run_variant_g2g.py --variant p1_ceva --keep-bright
python tools\g2g_bench\run_variant_g2g.py --variant p2_bandrace
```
Explicit manual restore if ever aborted:
```powershell
& '%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe' -s 987654321ABCDEF shell "/system/bin/seeya_bright_v2.sh 185"
python tools\g2g_bench\pixel8_capture.py --esp-cmd 0
```

## Interpreting Results & Mandatory Validation Gates

Always report **per-LED rising-edge** latency (NOT whole-block cross-correlation peak, which adds `+½ × OLED hold FWHM`):
- **`first_photon_rise25_ms`**: True first-photon G2G arrival (`25%` of individual LED peak). Post-bump baseline `720p60` (`baseline_r17_clean`, `55/56` @ `52.5 σ`): **`33.17 ms`** (pre-bump `perled_walk2ms_w`: `28.80 ms`).
- **`mid_edge_rise50_ms`**: Robust mid-edge G2G (`50%` rise across 56 LEDs). Post-bump baseline `720p60`: **`37.59 ms`** (`±4.94 ms`; pre-bump: `34.11 ms`).
- **`row_summary.R6.r50_median_ms` vs `R0.r50_median_ms`**: Top-of-board (`35.33 ms`) vs bottom-of-board (`42.42 ms`) scanline G2G gradient (critical for verifying Phase 2 `< 10 ms` scanline-matched G2G and `< 15 ms` full-frame completion!).
- **`peak_ms` & `hold_fwhm_ms`**: Impulse center-of-mass (`45.87 ms`) and OLED frame hold width (`8.88 ms` with common-mode bloom subtraction).

**Validity Gates & Lighting Rule (Must All Pass Before Trusting a Variant Number):**
1. `valid_quality_gate == true` (`locked_leds >= 40/56` and `median_snr_sigma >= 10.0`; healthy lit-VTX bench hits `55–56/56` at `~30–52 σ`).
2. `actual_focus_diopters` is `~2.69` (`2.60–2.90 D`) and `measured_sensor_fps` is `~239.8`.
3. **2-Zone Lighting Rule:** Keep **steady ambient/desk lighting on the FPV camera + 8×8 LED board** so the FPV camera's auto-exposure stays in short-shutter, low-gain mode (pitch-black PCB + pinpoint LED dots). Turning off room light around the FPV camera maxes out FPV camera AGC/exposure and causes severe full-screen lens bloom (`52.5 σ -> 5–6 σ`) at every LED brightness (`3%–20%`). Shading ONLY the goggles eyepiece / phone side is safe.
4. Inspect `<variant>_*_perled_verify.png` via `read_file` to confirm evenly-spaced green circles land dead-center on matching LEDs (`R0C0..R6C7`) on both `OLED` and `REF`.
5. Confirm `ESP32 STATE: OFF` after the run.

## Alternative Patterns & Recalibration (If Physical Bench Moves)
- **All ESP32-S3 serial modes (`tools/g2g_bench/esp32s3_firmware/src/main.cpp`):**
  - `w` (**Stage 1 Default — Running Lights**): `2.000 ms/LED` 56-LED color walk @ dim level (`5%`) — unlocks `56/56` per-LED attribution via `per_led_g2g.py`.
  - `f` (**Stage 2 Default — Dark-to-Full-White Flash**): All 64 LEDs switch from `0x000000` (dark) to `0xFFFFFF` (`100%` full white) for `230 ms` ON / `257–311 ms` coprime OFF — analyzed automatically right after `w` via `per_led_g2g.py --flash` (and also compatible with `dangy-ofdm/tools/latency.py`).
  - `t`: Top 2 rows + Bottom 2 rows staggered `40/80 ms` 6-color split flip (`--esp-pattern t --esp-brightness 5 --exposure-us 1500 --iso 400`).
  - `d`: Center 4×4 constant-luma 6-color aperiodic flip (`60–100 ms` dwells, great for catching OLED frame-reversion ping-pong on 240 fps frame strips).
  - `k`: Static 5% RGB 8×8 checkerboard for manual focus calibration (`0.0–6.0 D` sweep, never rely on single-shot AF!).
  - `3`/`5`/`7`/`l`/`m`/`h`/`u` = `3/5/7/10/15/20/100%` brightness; `0` = ALL OFF; `?` = query state.
- **If the phone or goggles physically move:** Re-capture a 1 s `-p k -b 5` focus sweep (`--no-bench-cal --focus-diopters <D>`), verify sharp individual LEDs on `EYE_R` (Left = DJI Goggles 3), `REF` (Center = physical ESP32-S3 Source), and `COMP_OLED` (Lower-Right = comparison goggle eyepiece, if active), and update `focus_diopters` + `verified_rois_1080p` in `tools/g2g_bench/bench_calibration.json`.
- **Unit Tests (Offline Self-Check):** `python tools\g2g_bench\test_g2g_capture.py` (must exit `0`).
