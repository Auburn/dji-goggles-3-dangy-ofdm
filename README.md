# DJI Goggles 3 Dangy OFDM

**Watch 5.8 GHz OFDM digital FPV video on DJI Goggles 3, with the goggles' own radio. No extra receiver, no soldering.**

[![Discord](https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white)](https://discord.gg/6zQ3ApQqKN)

**Questions, help, test results:** [join the Discord](https://discord.gg/6zQ3ApQqKN)

[![Demo video: a flight seen through the goggles](media/demo.jpg)](media/demo.mp4)

*Click for the demo video: first a look through the lens, then the goggles' own recording of a flight with a 65 mm whoop, edited to a steady 60 fps. Music: ZERTAL, "pyro - slowed" (not covered by this repository's license).*

> [!CAUTION]
> **Experimental. Do not rely on it for flying.** The picture can break up, freeze or disappear at any time. It was tried on **one** pair of Goggles 3 with few transmitters, and it comes without any warranty.

## What works

- Live video at 720p60, full screen in 16:9
- **New:** three ways to receive, chosen in the settings: `E3T`, `DSP` and `DSP 4 antennas`
- **New:** the display can run in step with the camera, for less latency
- The flight controller's OSD, on request with Betaflight's symbols
- Channel list and channel scan
- Recording on the goggles, also by a switch on your radio
- Leave the mod and the normal DJI radio is back

## What does not work well yet

- **Range:** farther out, the picture breaks up much earlier than in the video system's own goggles.
- **Recordings:** some pictures are missing (41 to 49 fps instead of 60) and the files play 8 to 12 % too slow. [`tools/dvrfix.py`](tools/README.md) repairs that on a computer.
- **Other video modes** than 720p60 were only tried with a simulated transmitter.

## Which settings?

The defaults are the settings that flew best here. The settings are on the mod's page on the goggles: **Settings** `Simple` shows the main ones, `Advanced` all of them. **What do these do?** on the same page explains them.

| You want | Engine | Also |
|---|---|---|
| **The least latency, the cleanest picture** (default) | `DSP (recommended)` | nothing |
| **540p60 (narrow band) or distance** | `E3T` | try *E3T receiver* `v4` (Advanced) |

- **`DSP`**, by earlynerd, works in the radio chip itself with all 4 antennas: about 17 ms latency.
- **`E3T`**, by yi5, works in the goggles' main processor: about 10 ms more, and more glitches.
- A new engine is used the next time you open a channel: press **BACK**, then open the channel again.

[All settings explained](docs/SETTINGS.md)

## How good is it?

**Latency**, from the light in front of the camera to the picture in the goggles:

![Latency: E3T 35 ms, with the display at the camera's rate 29 ms, DSP 22 to 23 ms, newest DSP run 17 ms, the system's own goggles 22 ms](media/latency.png)

The runs come from several sessions, and the lowest row had another setup than the others, so do not read too much into small differences. [Details](docs/MEASUREMENTS.md#latency-of-the-engines)

**Broken picture**, both goggles on the same flights, with the first version of this mod (`E3T`):

| Flight | Goggles 3 with this mod | The system's own goggles |
|---|---|---|
| 65 mm whoop, near | 3.7 % | 4.6 % |
| 3.5" quad, near | 6.6 % | 2.1 % |
| 3.5" quad, farther out | 18.6 % | 1.8 % |
| 3.5" quad, long range | 22.2 % | 1.5 % |

These are small tests from December 2026. Both goggles were only about 1 m apart, but the antennas were different, so take them as a rough guide. [How it was measured](docs/MEASUREMENTS.md)

## Help testing

Do you have Goggles 3, and maybe the system's own goggles too? Then you can help a lot: [what to test and with which settings](docs/TESTING.md).

## Install

There is no ready-made download yet, you have to build it yourself. If you have never used a terminal, better wait for the first release or ask on [Discord](https://discord.gg/6zQ3ApQqKN).

**You need:** DJI Goggles 3 with firmware `01.00.1600`, a USB cable, and on the computer [Node.js](https://nodejs.org) 24 or newer, pnpm, adb and the Android NDK.

> [!WARNING]
> There is no known way to reflash Goggles 3 if something goes badly wrong. Read tinkerglass' [safety notes](https://github.com/tinkerglass-org/tinkerglass/blob/main/docs/safety.md) first. You do this at your own risk.

**1. Get the sources.** [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) is the platform that runs mods on the goggles. Version 0.4.0 is the one this mod was flown with.

```sh
git clone --branch v0.4.0 https://github.com/tinkerglass-org/tinkerglass
cd tinkerglass
git clone https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm mods/open_ofdm
pnpm install
```

**2. Build it.**

```sh
./tg dev build --only=open_ofdm
```

**3. Try it.** Connect the goggles by USB. This only loads the mod into memory: a restart of the goggles removes it.

```sh
./tg dev push open_ofdm --experimental
```

With a newer tinkerglass see [INSTALL.md](INSTALL.md).

## Use

1. On the goggles, open **Apps → OpenOFDM**.
2. Pick your channel, or press **Scan Now**.
3. **UP / DOWN** changes the channel. **BACK** leaves the mod and brings the DJI radio back.

No picture? Set **RF Band** to **Wide** in the mod's settings for 720p60. Channels L1 to L3 are too low for the goggles' radio.

**Asking for help:** tell us your goggles firmware, VTX, camera, video mode and channel, and what you see. The log is under **Home → OpenOFDM log**. Look through it before you post it.

## Record with a switch on your radio

The goggles have no receiver for an ELRS backpack, so the switch comes over the video link: Betaflight's OSD element *AUX value* writes the channel's value behind a sign of one's choice, and the mod reads it and does not draw it.

```text
set osd_aux_channel = 7      # the AUX number of the switch (7 = channel 11)
set osd_aux_scale = 9        # "&0" off .. "&9" on
set osd_aux_symbol = 38      # '&'
set osd_aux_pos = 2145       # OSD profile 1, column 1, row 3: any place where nothing else is drawn
save
```

Make a backup (`diff all`) first. The goggles always look for the sign; it comes with the picture, so a picture of somebody else could carry it too. A change of the switch starts or stops the recording, and a switch that is already on when the channel opens starts it; what is recorded is the setting **Recording**; when the link is lost or the battery is changed, the recording goes on; leaving OpenOFDM stops it. Betaflight writes the value once a second, so it takes one to two seconds. The file is a normal `DJI_nnnn.MOV` on the SD card, with the OSD in it; for its frame rate see [above](#what-does-not-work-well-yet).

If nothing is recorded, look for `record switch on` / `off` in `open_ofdm.log`. If it is not there, the sign does not reach the goggles: something else may be drawn over its place.

## Changes in this version

| Area | What |
|---|---|
| Engines | earlynerd's DSP engines with 2 and 4 antennas can be chosen in the settings; for 4 antennas optionally with weights that follow the motion (`ant4/`) |
| Reception with E3T | Two new receivers, `v3` and `v4`, next to the flown one; the radio is started again when its data stops |
| Latency | The panel in step with the camera (`view/genlock.h`, setting **Panel at camera rate**) |
| Recording | True frame times, all 60 pictures, or a lossless recording: all off by default and hardly tested |
| OSD | Betaflight's symbols or its whole font; warnings for a weak signal, the battery and a missing recording |
| Scan | Marks the transmitter's own channel instead of a neighbour that is as loud |

The first version brought the 4-antenna combiner, full speed at `720p60`, decoding while the picture arrives, 16:9 full screen, recording by a switch, and opening at power-on.

## For developers

- [Settings](docs/SETTINGS.md): every setting, and how well it was tested
- [Technical notes](docs/TECHNICAL.md): how reception works, log fields, command line, tests
- [Measurements](docs/MEASUREMENTS.md): how the numbers above came about
- [Tools](tools/README.md): repair recordings, put two recordings side by side, measure latency

## Credits & License

- **This mod would not exist without these two:**
  - **[yi5 / 0x796935](https://github.com/0x796935)** wrote the E3T demodulator, the receiver on the goggles' main processor. That is most of the code this fork runs on.
  - **[earlynerd](https://github.com/earlynerd)** did most of the work that runs directly on the Sparrow2 radio chip, and maintains the [original mod](https://github.com/earlynerd/tinkerglass-mod-open-ofdm).
- **OpenOFDM OFDM / DataLink / Block decoder & synthetic TX:** [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID) and [gilankpam/kepyur](https://github.com/gilankpam/kepyur) (`GPL-2.0`).
- **Tinkerglass mod platform, original Sparrow2 hook & Goggles 3 display:** [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) (`mods/analog`), and [OpenDJI](https://github.com/LAP87/OpenDJI).
- **License:** `AGPL-3.0-or-later` (see `mod.json`, [LICENSE](LICENSE), [NOTICE](NOTICE) and [THIRD-PARTY-NOTICES](THIRD-PARTY-NOTICES)). The decoder files in `view/ofdm_*` are ported from fpvDROID and kepyur; those projects state `GPL-2.0`.
- **This repository** is a **modified version** of [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm), based on its commit `b24f479` and changed in December 2026. Its DSP engine is the one of the later commit `3edb1b3`, with 4 antennas the one of the unfinished branch `phase-d/4ant-mrc-preflight`, commit `8d7c166` ([`ant4/`](ant4/README.md)).
- **OSD font:** from [betaflight-configurator](https://github.com/betaflight/betaflight-configurator) (`GPL-3.0`).

### Legal

- **Strictly Receive-Only & RAM-Only:** All firmware runs exclusively in volatile RAM with no persistent flash writes, and all transmit paths remain disabled. Exiting the mod or rebooting the goggles restores stock O4 operation. Even so, you are solely responsible for hardware safety and local RF compliance.
- **Independent Research — No Affiliation:** This is an independent community research project and is **not affiliated with, endorsed by, or supported by DJI or any other manufacturer**. The names only say what it works with. All product names and trademarks belong to their respective owners.
- **No firmware files of other makers:** the repository contains no firmware files, keys or artwork of DJI or of a video system's maker. Register addresses, register values and tables needed to work with the stock radio were found by studying it. Where the mod works with the stock `l1c.img`, it uses the one already on the user's own goggles, in RAM.
