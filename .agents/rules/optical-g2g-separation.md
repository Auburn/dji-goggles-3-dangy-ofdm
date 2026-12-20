---
trigger: always_on
description: Enforce strict producer/auditor separation for DJI Goggles 3 optical Glass-to-Glass (G2G) latency benchmarks.
---

# Optical G2G Benchmark Separation Rule (Do Not Trust the Producer to Test)

1. **No Self-Certification by Builders/Producers:** Any agent implementing, tuning, or modifying receiver/display/firmware code (`view/`, `hook/`, `ant4/`, `dsp/`) MUST NOT self-certify optical Glass-to-Glass (G2G) or full-frame latency targets (`< 10 ms` G2G, `< 15 ms` full-frame).
2. **Mandatory Independent Audit Delegation:** Whenever optical G2G latency verification is required, delegate capture and evaluation to the dedicated **`optical-g2g-auditor`** subagent (defined in `.agents/agents/optical-g2g-auditor.md`), which runs mandatory pre-capture setup calibration, auto-ROI alignment, focus/exposure/zero-BFI stabilization, bloom-immune `subpx_saddle4_debloom` evaluation, and raw `240 fps` visual inspection via `tools/g2g_bench/bench_preflight_calibrate.py`.
3. **Live OFDM & Zero-Blue-DJI-Background Rejection Gate:** Before capturing or accepting any test, `optical-g2g-auditor` MUST validate that OFDM is actively running on Goggles 3 (`pidof open_ofdm_view > 0`, `/data/local/tmp/fb_gfx0_cleared >= 2`, `plane 4 - video` enabled & live) AND MUST immediately **REJECT** (`AUDIT_REJECTED`) any live or offline capture whose OLED frames show the default blue/cyan DJI standby background (`hdzero_no_dji_blue_bg_ok == false` or visible blue DJI wallpaper in raw frame inspection).
4. **Stabilization Before Measurement:** Never accept an optical G2G number captured without verified preflight image stabilization (`hdzero_no_dji_blue_bg_ok == true`, `dark_bar_frac <= 4%`, `camera_jitter_px <= 0.85 px`, `oled_sharpness_lap >= 75`, `locked_leds >= 48/56`, `median_snr_sigma >= 15 σ`, `bloom_slope_r6_ms >= -8.0 ms`) and visual verification of the overlay & raw frame strip.
