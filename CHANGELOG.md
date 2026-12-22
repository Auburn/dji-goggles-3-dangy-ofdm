# Changelog

All notable changes to OpenOFDM. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).
Versions marked `-experimental` are test builds: fly them only where losing the picture is safe.

## [Unreleased] – v0.2.3 (draft)

- **DJI's camera view (double tap) works while OpenOFDM runs**: the tap that opens it waits until OpenOFDM has given the
  screen up (panel back at its own rate, video plane released, HUD hidden); reception and lossless recording go on
  behind it. The tap that closes it brings the picture and the HUD back. Before, the view took the plane OpenOFDM
  held, and closing it made DJI's media service abort again and again. Not while DJI's recording runs with the panel
  at the camera's rate: then the tap is ignored, as in the Analog mod.
- **Select Aircraft → OPENOFDM while Analog runs**: asks first, then stops Analog video and opens the channel list
  once Analog has given the radio back (up to 30 s). BACK keeps Analog. By j4sper (#2).
- **OPENOFDM has its own picture** in Select Aircraft.
- **DSP 4 antennas**: the radio's VCO, RX tank and LNA are tuned for the chosen channel instead of fixed for R8
  (earlynerd's 7d250a6).
- **DSP 4 antennas, radio programs**: earlynerd's newer AP and CP (1d34efe, 67d9f44, e607670, bd6bf91, 87dfa7f, bb55fd9). With no
  signal they no longer overrun: before, the search for a signal took longer than the radio's buffer holds, some 45 times
  in 2 s, and the following weights were switched off. The guard gives them back after 2.6 s without overruns. After a
  drop the picture comes back instead of hanging for 6 to 28 s at full signal, and the first lock after power-on no longer
  waits for a drifted NCO.
- **Radio start**: re-inits the AFE when a warm restart left the stock lock bit set (Spacebug).
- **Setup D** (Spacebug): adaptive genlock trim, NEON 2:3 upscale for the 540 modes, 5-bin LO canceller.
- **OSD**: the datalink stays in step with the picture.
- **On signal loss** (new setting, default `Last picture 8 s`): a lost picture no longer throws you onto the search
  page after 1.5 s, nor does a start of the stream anew (watchdog, radio restart). The last picture stays with
  SIGNAL LOST and the seconds since the last complete picture in the HUD while the receiver searches behind it; the
  search page comes only after the time chosen (5, 8, 15 or 30 s, never, or at once as before). Rows of pictures that
  never complete no longer keep SIGNAL LOST away. The lossless recording never contains the held picture.
- **REC counter**: with only the lossless recording running, DJI's REC sign counts up again instead of staying at 0:00.
- **E3T v4, dev.conf `keep_place=1`** (off): samples lost on the way to the decoder cost the rows they were part of, not the
  whole picture. Tested on recordings, never run on the radio.
- Recordings note the engine and radio image; `tools/cells.c` reads old and new files.
- Known: at mid range the picture can break up for 10-25 s where an HDZero goggle stays clean, and it comes back
  slowly. Flown on R5 only.

## [v0.2.2] – lossless recording by default, recordings to video in one command

- **Recording: Lossless (60 fps)** is the new default. With *Both*, DJI's own recording often broke up while the
  lossless one ran beside it. Who chose *Both* or another value keeps it; *Both* is still in the menu.
- **`tools/cells2video.py`**: turns the lossless recordings on the SD card into normal MP4 videos (60 fps, 1280x720,
  OSD drawn in, broken blocks hidden as in the goggles) with `python3 tools/cells2video.py`. It finds the card,
  builds the converter once and joins split recordings. Options `--small`, `--raw`, `--no-osd`, `--list`.
  Needs ffmpeg and a C compiler; on Windows WSL.
- README: new section "Your recordings as videos"; SETTINGS and tools/README describe the new default and script.

## [v0.2.1] – in the tinkerglass mod catalog

Same mod as v0.2.0-experimental, now released the official way: the tag builds `tinkerglass-mod.zip` with
tinkerglass' release workflow, with build provenance, and announces it to the tinkerglass mod catalog.

- Listed in the catalog of tinkerglass 0.5.0 (dev.tinkerglass.org) as an untrusted mod: turn on
  **Developer → allow untrusted mods** to see it.
- tinkerglass 0.4.0 users: keep using the full download (`tinkerglass-0.4.0-…` zip).
- `mod.json`: plain version number (the catalog takes no prereleases; the mod stays `alpha`), authors fpvdangy,
  yi5, earlynerd.

## [v0.2.0-experimental] – for tinkerglass v0.4.0

First release. Needs DJI Goggles 3 on firmware 01.00.1600 and tinkerglass v0.4.0.

### New defaults

- **Engine: DSP 4 antennas** with faster antenna weights. Demodulates on the radio chip, uses all four antennas.
- **Glitch cleanup: Hide.** Single broken blocks are replaced from the previous pictures. With the E3T engine the
  default is Soften instead (see Known issues).
- **Recording: Both.** A lossless 60 fps recording (folder `OpenOFDM`) plus the normal DJI recording.
- **Resume last channel** after power-on; the last channel flown is remembered.

### Reception

- DSP 4 antennas: antenna weights follow fast motion, with a faster variant that also predicts.
- DSP 4 antennas: the gain control returns to the last clean gain after a restart and steps out of an overload
  without a restart.
- DSP 4 antennas: a watchdog restarts the stream when a strong signal carries no picture for 1.25 s.
- earlynerd's newer DSP version ("upstream") is in the build for testing, chosen in the development file only. Not flown by us yet.
- E3T: receiver v4 handles doubtful symbols better while the equalizer catches up; threads wake sooner.

### Picture

- Broken blocks can now be shown, softened, hidden, or hidden by whole rows, with every engine, not only E3T.
- A picture keeps its place when single symbols in it are lost (DSP engine).

### Recording

- Lossless recordings can be played back with the same Hide / Hide rows cleanup as in the goggles
  (`tools/cells.c --hide`, `--hide-rows`).
- REC indicator in the HUD while recording.

### Settings and UI

- Settings are split into **Simple** (the few you need) and **Advanced** (everything else).
- Shorter help texts, so the manifest fits the 12 KiB tinkerglass keeps.
- Both engines write the same reception figures to the log; `tools/flight_report.py` turns them into a table.

### Fixes

- The watchdog's error limit matches what the log counts (−6.5 dB by power).
- Continual pilots on comb positions are no longer scaled wrongly (DSP 4 antennas).
- Antenna weights stay right when the window is centred.
- Panel: the 60 Hz timing is set before the output is switched, and the radio is held in reset for 120 ms on start-up (both by Spacebug).

### Known issues

- **E3T + Hide is not flyable** and is blocked; E3T uses Soften.
- The DJI recording stopped by itself in some tests. A warning is shown; check your DJI files after a flight.
- At weak signal the range is shorter than with HDZero goggles.
- Latency is about 3 ms behind an HDZero Goggle 2 measured on the same flashes. Absolute latency numbers depend on
  the bench and camera, compare only numbers from the same setup.
- Panel at camera rate, Write into the shown picture, and settings marked "simulated" or "not flown" are for testing.

[v0.2.1]: https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/releases/tag/v0.2.1
[v0.2.0-experimental]: https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/releases/tag/v0.2.0-experimental
