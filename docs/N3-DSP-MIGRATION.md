# N3: moving the receiver onto the radio chip (DSP engine migration plan)

Written 2026-12-21. Companion to [N3-TODO.md](N3-TODO.md) (items 2, 4, 10, 11, 12, 13). Nothing here is built yet.

## 1. Goal and non-goals

**Goal.** Free the goggles' main CPU by running the OFDM front end (FFT, pilot tracking, combining, slicing) on the radio chip's AP and CEVA-XC DSP, as upstream's *DSP* and *DSP 4 antennas* engines do on the Goggles 3. The main CPU would then do only framing, the OSD and the picture. E3T stays the default and the fallback.

**Why.** On the N3 all four cores sit at 98-99 %: `oo_eq` 91-98 %, tracker 57-68 %, rot about 22 %, picture about 57 % (N3-TODO item 12). The result is queue drops, lag, noise at 2 m and recording stutter.

**Non-goals.** Flashing anything (everything loads into RAM; a restart undoes it), narrowband, transmit.

**Both goggles keep working.** Every change is chosen by the contract macros (`TG_TUNE_LAYOUT`, `TG_CAPS_S2`), never by hand. After each change the Goggles 3 images must be byte for byte what they were.

## 2. What the engine is, and what it needs from the radio

- It replaces DJI's `ap.img`, `cp.img` and `dsp.img` in RAM with our `ap_ofdm`, `cp_ofdm`, `dsp_boot` and `dsp_rpc` (`dsp_rpc4` for four antennas). DJI's L1C stays and is driven over IPC channel 19 (AMT messages 0x01 and 0x12). Cells go to the host over the engine's own USB 3 device, 1209:5332 (`view/s2_radio.c`, `view/ofdm_rx_dsp.c`).
- State in the tree: the merge `5f238d3` brought in upstream's `hook/s2/*`, `hook/ap_ofdm.c`, `hook/cp_ofdm.c`, `ant4/`, `dsp/`, the `ap_ofdm4*` and `cp_ofdm4*` images and `dsp_rpc4.bin`. The older-code blocker of N3-TODO item 13 is gone. `contract.json` still says `s2: 0` for zv300, so `view.c` picks E3T there.
- **What it needs from the N3's L1C (01.00.0900).** Fixed addresses, taken from the Goggles 3's firmware. Counts of hex constants: `s2_l1c_amt.h` 106, `ap_ofdm.c` 136, `s2_hw.h` 63, `cp_ofdm.c` 45, `view/load.c` 37, `s2_dsp.h` 35, `s2_ipc.h` 18. The SoC ones (`s2_hw.h`, `s2_dsp.h`, `s2_ipc.h`: DWC3, mailbox, DSP power and clock) are probably the same, the chip being the same. The L1C ones (`s2_l1c_amt.h`, parts of `ap_ofdm.c` and `load.c`) are firmware-specific and must be found again.
- **The sample rate.** The engine needs 27.000 MS/s from the radio. On the N3 that rate hangs L1C's tuning (N3-TODO item 4), so today the N3 streams 30.72 MS/s and the host resamples 225/256.

## 3. Phases

Every phase is RAM only, answers one question, and has a gate: if the gate fails, stop and report. The user approves each build.

**P0. Decide whether to start.** Read the `cpu` lines of the CPU-account build on the N3 (item 12). If the host can be freed by cheaper means (moving interrupts or DJI's real-time threads, a lighter equalizer step, a cheaper stretch), the engine is not started. The engine would remove eq, tracker and rot (about three cores' worth); the picture (about 57 %) stays.

**P1. Survey, read-only.** Extend the dump code of `radio_n3_filter` (`view/radio.c`; `OPENOFDM/l1c_itcm_71000000.bin` is already on the SD card) to also save L1C DTCM from 0x71200000, the ITCM above 0x7104ffff, the IPC table at 0x61000000 and the shared-RAM header areas. No writes; each step is logged before it is tried (one ITCM read lost the hook once, 2026-12-20 15:18). *Gate:* the dumps are on the SD card.

**P2. Address table.** A tool, `tools/n3_s2_survey.py`, finds each L1C-specific constant's counterpart in the N3 dump by structure, not by number: the literal-pool words around it, the IPC channel table rows, the role of the variable (gain override bit, per-antenna AMT gain base, link state, role index), as the filter search does with the 61440000 / 30720000 / 15360000 triple. Output `hook/s2/s2_l1c_addr_n3.h`: addresses and a hit count per entry (found once, ambiguous, not found). No DJI bytes go into the repository. *Gate:* every L1C-specific address found exactly once, or a named list of what is missing. Without a Goggles 3 L1C to compare with, the search relies on the code around each constant; say so in the result.

**P3. Gate the headers.** Choose the L1C addresses per model with `TG_TUNE_LAYOUT == 2`. An N3 entry not yet found is `S2_UNKNOWN` and stops the build or the start. *Gate:* the Goggles 3 images (`ap_ofdm*.bin`, `cp_ofdm*.bin`, `l1c_ofdm*.bin`, `dsp_*.bin`) compare equal (`cmp`) to the ones before the change, and `tg dev check --target=g3` shows 0 errors.

**P4. Boot chain, no contact with L1C.** On the N3 load only `ap_ofdm` and `cp_ofdm` through the same LK path that loads our hook (`view/load.c`, the `TG_TUNE_LAYOUT == 2` branch near line 389), and do not tune. *Gate:* the USB device 1209:5332 enumerates, log lines come back, a restart brings the goggles back to stock.

**P5. DSP boot.** `dsp_boot.bin` and `dsp_rpc.bin`: boot the CEVA-XC, one RPC ping, kernel timing (`ap_avg`). *Gate:* the mailbox magic answers and the timings match the Goggles 3's.

**P6. Tune over IPC.** AMT messages 0x01 and 0x12 at 5880 MHz (R7, wideband). *Gate:* L1C answers, the RXDFE ring fills, the spectrum matches the one E3T shows.

**P7. The 27 MS/s question (the main risk).** Cheapest first, each on its own:
1. After a normal tune at 30.72 MS/s, set the RXDFE rate from the AP (`hook/s2/s2_rxdfe.h`) instead of patching L1C's rate word, which is what hung the tune.
2. The L1C-lite path (`hook/l1c_ofdm.c`, `hook/l1c/*`): our own AFE, PLL and RXDFE bring-up with a native 27.000 MS/s ring. Larger: its RFIC sequences are the Goggles 3's and must be checked against the N3's.
3. Keep 30.72 and resample 225/256 on the chip: a polyphase kernel in `dsp/dsp_ofdm_kernels.py` (assembler, simulator and tests exist in `dsp/`). It costs DSP and AP time, and the AP is the tight part already.

*Gate:* a 1024-point grid at 26.37 kHz with pilots found, or, on route 3, the kernel's measured time per 32-symbol chunk below the chunk's own duration.

**P8. One antenna, then two.** The `s2` demodulator: lock, EVM, and a picture next to E3T from the same transmitter. *Gate:* a picture with no freeze for 10 minutes, and EVM within about 1 dB of E3T on one antenna.

**P9. Four antennas.** The `ant4` firmware (upstream's branch, unfinished, README in `ant4/`). It needs N3 per-antenna calibration and weights. No antenna is named, biased or excluded (N3-TODO items 2 and 11): the combination judges each by what it measures. *Gate:* combined EVM at least as good as E3T's four-antenna runs (-14 to -22 dB), no queue drops, `ap_ovr=0`.

**P10. Integration.** `s2: 1` for zv300 in `contract.json` (and its comment), `view.c` no longer forces E3T on the N3, the engine list shows what each model has (limits in AGENTS.md: at most 12 options in an enum, 32 settings, `mod.json` at most 12288 bytes; run `python3 tools/test/test_manifest_size.py`), then `SETTINGS.md` and `TECHNICAL.md`. E3T stays the default.

## 4. Rules for every phase

- RAM only. Never flash the goggles or the radio's flash. Every phase can be left by a restart.
- Bench tests only, VTX at a power and channel legal where the user is. Never fly with the mod.
- One test, one question. No blind builds; the user approves each build.
- After every header change: Goggles 3 images compared byte for byte, `tg dev check` for both `--target=n3` and `--target=g3`.

## 5. Risks

- P7 can fail on all three routes. Then the work stops at P6 and the engine is not worth doing on the N3.
- The address search can leave entries ambiguous. Those need a probe through the hook (read the candidate, see if it behaves like the variable), which is slow.
- Upstream's four-antenna engine is unfinished, and its two-antenna engine loses the picture earlier on a weak signal (simulated), which goes against the range goal. P9 decides whether it beats the current E3T combine.
- Estimate: P1 to P4 days; P5 and P6 days to a week; P7 open-ended; P8 to P10 weeks. Many RAM tests, no flashes.

## 6. Smallest useful next step

P0 and P1, both read-only: read the `cpu` lines, and add the dumps.

## 7. Progress log (newest last)

**2026-12-21, P1 done (dumps), P2 begun.**

- Dumps taken by `n3_dump_region` (`view/radio.c`, once, after the filter search; a `.try` marker file protects against a hang, a partial copy stays as `.part`). On the SD card in `OPENOFDM/`: `l1c_itcm_71000000.bin` (320 KiB, code), `l1c_dtcm_71200000.bin` (576 KiB, data memory, 14 % non-zero, taken before any tune), `l1c_shram_73000000.bin` (432 KiB, shared-RAM L1C segment). All three read without a fault. They are DJI firmware: never commit them or post them.
- **Code is the same family.** The four ITCM patch sites are found once each by byte signature, shifted by -0x3c0 to -0x424 (lpf `0x7101259c`, three more at about `0x7101528c`/`0x710153f8`/`0x710155f4`, band4 word at `0x71047e3c`). `arm-none-eabi-objdump -D -b binary -marm -Mforce-thumb --adjust-vma=0x71000000` disassembles the ITCM cleanly.
- **Data addresses cannot be found by value.** None of the 16 Goggles 3 data variables occurs as an address literal in the ITCM or the shared RAM. The code reaches its data through struct base pointers (`ldrh r2,[r1,#600]`). 52 aligned pointer literals into `0x2000xxxx` exist; none matches a Goggles 3 variable by a common shift.
- **Hints that the data addresses are unchanged** (N3 dump, before the tune): `0x71202780` (DUMP_BASE_PTR) holds a table of buffer pointers (`5201b000 5201c000 5201d800 …`); `0x71286028` (ROLE_BASE) holds small structured values; `0x712035d4` (RX_GAIN_CTL) a `00 01 00 00` pattern every 16 bytes. The others read zero, which proves nothing (not tuned yet). The code shift does not carry over to data (the band4 word moved by +0xdb8).
- **No Goggles 3 dump is available** (and none is allowed in the repository), so a code-reference comparison is not possible.
- **Next test (built, not yet run): the live probe.** `radio_n3_probe` (`view/radio.c`), called in `view.c` right after the tune and before the stream starts, on the N3 only, logs `radio: probe 0.0s: <name> <addr>: <words>` for 15 spots, and again after 1.5 s (`probe 1.5s`). Read only, not while streaming. **How to read it:** the engine's addresses are the same on the N3 if `amt_gain` follows the gain set (int16 per antenna), `link0` shows a link mode (+0x0e), `rf_ticks` changes between 0.0 s and 1.5 s, `role` holds antenna roles and `rx_gain_ctl`/`rx_gain_val` look sane. All zeros or noise everywhere: the data layout differs, and the survey needs real reverse engineering of the N3 code (P2 by hand) or a Goggles 3 dump.
- If the probe says yes: P3 (gate the headers per model), then the staged P4 to P6 build (boot, DSP ping, tune over IPC) as one build that stops at the first failed gate. If it says no: stop, or reverse the N3 code by hand.

**2026-12-21 (later), live probe and post-tune dump: result.**

- The probe (`radio_n3_probe`, after the tune, read only) ran without any harm: tune and stream came up as before. A second copy of the data memory, taken tuned and idle, is `OPENOFDM/l1c_dtcm_tuned_71200000.bin` (576 KiB; DJI firmware, never commit or post it). `l1c_dtcm_71200000.bin` is the one from before the tune.
- **At the Goggles 3's address, same content, unchanged by the tune** (static tables): `dump_base_ptr 0x71202780` (buffer pointers `5201b000 5201c000 5200d800 5200e800`), `coef_b 0x71200824` (the 72-byte AGC table, values like `05a8 0e70 0b8e 0764 0a58`), `role 0x71286028` (small structured values).
- **Empty before and after the tune** at the Goggles 3's address (the 4 KiB pages `0x48`, `0x79`, `0xe` are wholly zero): `rf_cur_nf`, `rf_ticks`, `rf_mode_blk`, `link0`, `amt_gain`, `amt_gain_en`, `coef_a`, `rx_gain_val`. The AMT-only ones (`link0`, `amt_gain`) may be idle simply because the AMT engine does not run on the N3; `rf_cur_nf` and `rf_ticks` should be alive after a tune, so those two very probably live elsewhere on the N3.
- **Changed by the tune: 13,288 words.** One structure identified by meaning: a table of 44-byte entries from `0x71218280`; the halfword at +0x16 of the first entry was `0x098f` (5633.5 MHz) before and is `0x0a86` (5880 MHz, nf = f - 3186.5) after the tune. This is the N3's own tuned-frequency state, not the Goggles 3's `rf_cur_nf` address. Other changed clusters (`0x712000f0..0x71200150`, `0x71201bd8..0x71201f38`, `0x71202c28`, `0x712077a0..`) look like per-band gain/threshold tables and counters, not yet identified.
- **Conclusion.** The Goggles 3's data table cannot be copied to the N3: the static tables match, the live RF and link state does not. Each of about 6 to 8 variables must be found by meaning (before/after diffs, known values such as the frequency number, the gain we set, the antenna count), then confirmed by a live read. Method works, needs no Goggles 3. Cost is high, and P6 (tune over IPC with AMT messages) and P7 (27 MS/s) are still ahead and untested.
- **Status: parked here.** Nothing of the engine is ported. Reopen with: (1) a gain sweep (set gain, tuned dump, diff) to find `rx_gain_val` / the live gain; (2) a dump with the stream running (needs care: reads share the bulk endpoint with the stream), to find `rf_ticks`; (3) the sources of the changed clusters above. Before any of it, the distance test of the agc build (about 1 m, 5 m, 10 m) decides whether the main CPU is the limit that the engine would remove.
- Code added for this work, all N3 only and read only: `n3_dump_region`, `radio_n3_probe` (`view/radio.c`, `view/radio.h`), the call after the tune in `view/view.c`. Remove the probe and the extra dumps before a release; they cost about 3 s at every channel open.

### 7.1 Outside findings (read 2026-12-21, not copied into the repo)

Source: `zoladkow/tinkerglass-mod-analog-n3-bz`, `findings/sdr/rxdfe-and-iq-streaming.md`, `sparrow2-firmware-map.md`, `radio-control-and-telemetry.md` (read in a clone, not vendored; the notes are their authors' work and the repo is GPL-3.0, so cite it and do not paste their text into ours). Their live N3 (fw 0900) and Goggles 3 (fw 1400) work was done with a USB probe, not with our mod.

- **Confirmed same addresses for the engine's data:** `L1C_DUMP_BASE_PTR 0x71202780`, `L1C_RXDFE_DUMP_CTL 0x71203634`, `L1C_RF_CUR_NF 0x71248f7c` (the Goggles 3's, as in `hook/s2/s2_l1c_amt.h`).
- **N3 live RX rings:** RXDFE2 and RXDFE3 descriptor rings at `0x71213680` and `0x71214a80` (32 x 160 B). Our post-tune dump holds an identical record at both, so their N3 addresses agree with our dump.
- **Link context `g_link_ctx` at `0x71252a18`, stride `0x4a80`:**
  - `+0x904` (`0x7125331c`) `bw_cfg`: `0x00040402` (10 MHz) or `0x00050402` (20 MHz). Our tuned dump still reads `0x00040402` while we stream 30.72 MS/s, so this is the scan configuration, not the stream rate.
  - `+0x90c` (`0x71253324`) `scan_freq_0`: **the tuned frequency.** Before the tune `0x098f`, after `0x0a86` (5880 MHz). `scan_freq_1` (`0x71253328`) shows the same pair. This is the same value we found by meaning at `0x71218280`, now named.
  - Per-antenna gain bytes at `+0x11..+0x18` (candidate for manual AGC): zero in our dump.
- **The bw table** (`l1c_bllk @ 0x47670`) lists 3.84, 7.68, 15.36, 30.72, 61.44 and 122.88 MSPS. **27 MS/s is not in it.** So our Goggles 3 engine's 27 MS/s comes from the Goggles 3's own resampling (the CP polyphase, as found earlier), not from a native L1C mode. That makes P7 harder than route 1 in the plan assumes: setting a 27 MS/s rate word is not a native option on any model; it must be built by us or by the DSP.
- **Radio firmware versions:** the L1C image (BLLK) is byte-identical across N3 releases 0100, 0200 and 0900; it changed from 1000 on. So the N3 L1C we dumped (0900) is an old build. The Goggles 3 1600 that our engine targets is newer. Any address reused from the 1600 image is an assumption about a later build. This is a reason to expect differences.
- **Not in the notes:** no N3 27 MS/s rate, no N3 link-state (`link0`) values, no N3 AMT gain values, no CEVA boot on the N3. The N3 analog repo's DSP work (`sdr/dsp/`) boots its own small image (`s2_dsp_fm.bin`) and runs an FM demodulator on the DSP, which is a different job from our OFDM engine.

**Net for the plan:** the data addresses we need are partly confirmed (frequency, DSP base pointer, RF current, RXDFE rings); the 27 MS/s step has no native mode; the N3's L1C build is older than the one our engine targets. P7 stays the main risk, and the analog mod's DSP work shows the radio's DSP can be used on the N3 for a simpler demodulator, not for OFDM.

### 7.2 The DSP side, explored offline (2026-12-21)

**Correction to the earlier wall.** The outside notes say the DSP cannot be loaded with our own code (no toolchain, signed images, LK cannot read the DSP's image). That is not our situation. The G3 engine does not use DJI's `dsp.img`; it boots our own clean-room image:
- `assets/dsp_boot.bin` (576 B) and `assets/dsp_rpc.bin` (50,976 B) are built only from `dsp/build_dsp.py`, `dsp/ceva_asm.py` (assembler and disassembler for the CEVA-XC ISA), `dsp/ceva_sim.py` (simulator), `dsp/dsp_kernels.py` and `dsp/dsp_ofdm_kernels.py`. No DJI bytes. `python dsp/build_dsp.py --check` reports "Verified reproducible clean-room DSP images" on this machine (2026-12-21).
- Kernel self-tests (simulated) pass, e.g. the 1024-point FFT for two antennas at SQNR 46.4 dB and the NCO mix at 57.5 dB.
- The RPC: the image is staged at `0x73340000` (bootstrap) and `0x73200000` (container). AP sets `DSP_BOOT_VEC` (`0x500d0004`) = `0x73340000`, releases the resets (`0x50013090/94` = 3), clears the stall (`0x500d0008` = 0) and kicks (`0x500d000c` = `0x20`). The DSP runs from PMEM `0x2d0`, writes `S2RP` at DMEM `0x100` (AP `0x72000100`) when ready, then serves ops: FFT 64 to 2048, conj, ifft1024, power, vavg, cmul_conj, DDMA in/out, deint, cp_prod, vadd16 and the two-antenna de-interleave.
- The SoC addresses in that sequence (`0x500d...`, `0x5001...`, `0x73340000`, `0x72000100`) are in `hook/s2/s2_dsp.h`, `s2_dsp_rpc.h`, `s2_hw.h`. The chip is the same family, so they are probably the same on the N3 (N3-TODO item 13 says "carries over"). Not tested on the N3.

**What this means.** The DSP needs no L1C addresses at all. Its only dependencies on the radio are the sample input (the ring from L1C and the 27 MS/s rate, P7) and the IPC from L1C. So the 160 fixed addresses in the N3-TODO are mostly the AP and CP side, and the DSP side is cheaper than the plan assumed. The remaining unknowns are:
1. Whether the SoC boot sequence works on the N3 (P4/P5). This can be tested with no tune and no L1C writes: stage the bootstrap, kick it, look for `S2RP` at `0x72000100`. A failure would show the N3 boot differs from the G3 one.
2. The 27 MS/s input (P7), which is still the real blocker.

**Outside evidence on the same question.** The analog N3 repo (`zoladkow/tinkerglass-mod-analog-n3-bz`) has `sdr/dsp/stage0_loader.s`, `stage1_hello.s` (a "live CEVA-X hello-world") and `s2_dsp_fm.s` (an FM kernel), so someone wrote a DSP boot for the N3. Its notes do not record a live run of those files, so treat the N3 DSP boot as written but not shown to work.

**Proposed next test (not built yet).** P4/P5 on the N3 with no tune: stage the clean-room bootstrap and RPC, kick the DSP, read `0x72000100` for `S2RP` and log the result. It uses the SoC addresses, touches no L1C, and is RAM only. It needs a build and your run. The radio may need a restart if the DSP hangs.

### 7.3 N3 DSP status (2026-12-21)

- The user reports that the N3 DSP is tested and working.
- **Not yet verified from the logs.** `I:\OPENOFDM\open_ofdm.log` (the latest session), `open_ofdm - Copy.log` and `open_ofdm - Copy (2).log` contain no DSP or `S2RP` lines. So the test was either run on a build without the log lines, or its log is somewhere else. Before this status is relied on, the log of that run should be read: the `S2RP` ready word at `0x72000100`, the `dsp_boot`/`dsp_rpc` load lines, and the RPC ping timings.
- What "working" needs to mean for the plan (P4 to P5): the ready word answers, one RPC ping returns, and the timings match the Goggles 3's. It does not yet mean the 27 MS/s input (P7) or the picture (P8).
- **The test already exists, so no new build was made.** `open_ofdm_view dsp-test` (`view/view.c`, `run_dsp_test`; documented in `docs/TECHNICAL.md`, "Live Goggles 3 silicon check") loads the clean-room `dsp_boot.bin` and `dsp_rpc.bin`, runs OP_NOOP and OP_FFT1024 on a tone at bin 37, and prints one line: `dsp-test: boot=…us noop=…us fft1024=…us peak_bin=37/37 sfdr=…dB PASS|FAIL`. It needs no tune and writes no L1C memory. The pass rule is peak bin = 37 and SFDR of at least 65 dB. Its output goes to the mod's stderr from that command, not to `open_ofdm.log`, so the line must be copied from the terminal or the adb session.
- To count the N3 DSP as verified, the `dsp-test` line from the N3 run is the evidence to keep in this doc.
- **Test from the zip, no shell.** `view/view.c` has a `dsp_test=1` key for `OPENOFDM/test.txt`. When the view starts, it runs the DSP test once and writes the `dsp-test:` line to `OPENOFDM/open_ofdm.log`. The zip is `tinkerglass-n3/out/tinkerglass-mod-zv300.zip`. Then the log is read from the card, as with the other tests. Run it on a goggles only with the user's go-ahead (not yet run).
- **First zip run (2026-12-21, log read):** the `dsp_test=1` key was read, but the test did not run: `radio: cannot read DSP images` for `/vendor/tinkerglass/current/mods/open_ofdm/assets/dsp_*.bin`. The paths were built from the `/vendor` root, while the mod was running from `/data/tinkerglass/current`. Fixed: the DSP image paths now come from the folder of the hook image the mod loads. Rebuilt zv300 zip (11:28). Not yet run.
- **Second zip run (log read):** the test loaded the hook, then failed with no output. `run_dsp_test` returned silently on its failure paths. `R.running` is set only by `radio_start`, which runs later, so "already running" was unlikely. Added a printed reason to the open, hook-load and DSP-load failures. Rebuilt zv300 zip (11:36). Not yet run.

### 7.4 Result: the N3 clean-room DSP boot fails (2026-12-21)

- The `dsp-test` run from the zip (`dsp_test=1`, log read at 12:11) loaded the hook, opened the radio, found both DSP images on the mod's folder, and then failed in `radio_dsp_load` with no further message. The E3T picture ran normally afterwards; the DSP never replaced anything.
- The failing step is not known. Either the staging write of the two images to the radio's shared memory (`0x73340000`, `0x73350000`) or the boot request. Both return silently. Adding a message there was not done.
- An earlier note in this doc said "tested and working". That was user-reported and was not supported by the logs; it is withdrawn.
- **Status: parked.** The N3 DSP boot does not work with the current code. Whether that is a small fix (staging layout on the N3) or a real difference is unknown. Even if the boot works, P7 (27 MS/s input) and the L1C addresses remain open, so the engine stays off for the N3.

**Cleanup (2026-12-21).** The temporary code is removed from the source: the L1C data and shared-RAM dumps (`n3_dump_region`), the live probe (`radio_n3_probe`, its call after the tune), and the `dsp_test=` key in `test.txt`. The committed ITCM copy in `view/radio.c` stays. The `dsp-test` command stays, with the reason printed on each failure. The uncommitted changes that remain are the N3 antenna and gain-control fixes in `view/view.c`, the merge work in `hook/hook.c` and `hook/cp_hook.c`, and this doc. Nothing is committed or pushed. A copy of the patch from before the cleanup is kept outside the repo (`%TEMP%\cleanup-backup\uncommitted-before-cleanup.patch`).
