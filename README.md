# OpenOFDM for DJI Goggles 3

**A [tinkerglass](https://github.com/tinkerglass-org/tinkerglass) mod that lets DJI Goggles 3 receive HDZero-compatible 5.8 GHz OFDM digital video, with the goggles' own radio. No extra receiver, no soldering.**

[![Discord](https://img.shields.io/badge/Discord-join%20us-5865F2?logo=discord&logoColor=white)](https://discord.gg/6zQ3ApQqKN)
![Status](https://img.shields.io/badge/status-experimental-orange)

<a href="media/demo.mp4"><img src="media/demo.jpg" alt="Demo video: a flight seen through the goggles" width="480"></a>

*Click for the demo video. Music: ZERTAL, "pyro - slowed" (not covered by this repository's license).*

> [!CAUTION]
> **Experimental. Do not rely on it for flying.** The picture can break up, freeze or disappear at any time. No warranty.

## What you need

- DJI Goggles 3 with firmware **01.00.1600**
- An HDZero VTX (720p60 tested most)
- A computer with Chrome, Edge or Brave and a USB cable

## Install

Read tinkerglass' [safety notes](https://github.com/tinkerglass-org/tinkerglass/blob/main/docs/safety.md) first. There is no known way to reflash Goggles 3 if something goes badly wrong.

**Easiest: from the tinkerglass mod catalog**

<img src="media/readme/catalog.png" alt="The mod in the tinkerglass catalog" width="260" align="right">

1. Open <https://dev.tinkerglass.org/app/> and connect the goggles by USB. Install tinkerglass (or update to the version it offers).
2. **More → Developer mode** on, then tick **Show and install untrusted mods** (only for this page visit).
3. **Mods**: find **OpenOFDM** (from fpvdangy), pick the newest version (**v0.2.3**) and install. **Try** keeps it until the next restart.
4. On the goggles: **Apps → OpenOFDM**, pick your channel or press **Scan Now**. **BACK** leaves the mod and brings the DJI radio back.

dev.tinkerglass.org is tinkerglass' development build; *untrusted* means not reviewed by tinkerglass yet.

**Or on tinkerglass 0.4.0 (tinkerglass.org):** download `tinkerglass-0.4.0-open-ofdm-0.2.3.zip` from the [latest release](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/releases/latest) (tinkerglass 0.4.0 with the mod built in), run `node serve.mjs`, open <http://localhost:5199/app/>, turn on Developer mode and tick OpenOFDM.

Step by step: [docs/INSTALL.md](docs/INSTALL.md)

## Settings

<img src="media/readme/settings-simple.png" alt="The Simple settings page on the goggles" width="420">

| Setting | Options | Start with |
|---|---|---|
| **Settings** | Simple / Advanced | Simple |
| **Engine** | DSP / E3T | DSP (recommended) |
| **Recording** | Off / DJI 30 fps / Lossless 60 fps / Both | Lossless 60 fps |
| **Start recording** | Switch or button / Automatic | Switch or button |
| **Resume last channel** | On / Off | On |
| **OSD** | On / Off | On |
| **HUD** | Position of the reception strip, or Off | Your choice |

- **DSP** decodes on the radio chip with all 4 antennas: lowest latency, cleanest picture in flight tests.
- **E3T** decodes on the goggles' processor: about 10 ms more latency, needed for 540p60 / narrow band.

Advanced settings: [docs/SETTINGS.md](docs/SETTINGS.md)

## Your recordings as videos

**Lossless 60 fps** is the default: the goggles write every received picture to the SD card (folder `OpenOFDM`, about 620 MB a minute, use a fast card). These `.cells` files do not play in the goggles; one command turns them into normal MP4 videos on your computer, 60 fps, with the OSD in it:

1. Put the goggles' SD card into your computer.
2. Get this repository (`git clone` or **Code → Download ZIP**) and install [ffmpeg](https://ffmpeg.org/download.html) (macOS: `brew install ffmpeg`, Linux: `sudo apt install ffmpeg build-essential`).
3. In the repository's folder run:

```bash
python3 tools/cells2video.py
```

It finds the card by itself, builds its converter the first time (needs a C compiler: macOS `xcode-select --install`), and writes `OpenOFDM-videos/OFDM_0001.mp4` and so on. The card is only read. Options: `-o FOLDER`, `--small` for sharing, `--no-osd`, `--raw` (broken blocks as received, for comparing reception), `--list`. Windows: run it in WSL (Ubuntu), the card is `/mnt/d` or similar.

*Both* (DJI's own recorder and lossless at the same time) is still there, but DJI's recording often breaks up then; use it only if you need the DJI file. More: [tools/README.md](tools/README.md#cells2videopy-lossless-recordings-to-mp4-the-easy-way).

## Results

- **Latency:** about 3 ms behind the HDZero Goggle 2 on the same flashes (own bench +2.6 ms with lossy DVR, Spacebug's LED bench +2.6 ms).
- **In flight (R5, DSP):** 88 % of 2-second windows with a clean picture.
- Small tests on few goggles: take them as a rough guide.

Details: [docs/RESULTS.md](docs/RESULTS.md) · [docs/MEASUREMENTS.md](docs/MEASUREMENTS.md) · Help testing: [docs/TESTING.md](docs/TESTING.md)

## For AI agents

Read [AGENTS.md](AGENTS.md) first.

## More

- [Integrating into tinkerglass](docs/TINKERGLASS.md)
- [Technical notes](docs/TECHNICAL.md): how reception works, logs, command line
- [Tools](tools/README.md): lossless recordings to video, repair recordings, measure latency
- **Help:** ask on [Discord](https://discord.gg/6zQ3ApQqKN) with your goggles firmware, VTX, camera, video mode, channel and the log (**Home → OpenOFDM log**; look through it before you post it).

## Credits

- **[yi5 / 0x796935](https://github.com/0x796935)**: the E3T demodulator, most of the code this mod runs on.
- **[earlynerd](https://github.com/earlynerd)**: the Sparrow2 / DSP engine and the [original mod](https://github.com/earlynerd/tinkerglass-mod-open-ofdm).
- **[Spacebug](https://github.com/SpaceBug199)**: had HDZero video running on Goggles 3 on his own early on ([r/hackg3](https://www.reddit.com/r/hackg3/comments/1ym4q04/)) and joined forces; latency bench and measurements, panel and radio fixes, Setup D (on `dev`), testing.
- **[j4sper](https://github.com/j4sper-FPV)**: switching from Analog to OpenOFDM in Select Aircraft ([#2](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/2)).
- **[DoTheDIY](https://github.com/apoorv1in)**: support for the N3 goggles, on the [`n3`](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/tree/n3) branch ([#3](https://github.com/fpvdangy/dji-goggles-3-dangy-ofdm/pull/3)).
- **Decoder:** [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID) and [gilankpam/kepyur](https://github.com/gilankpam/kepyur) (`GPL-2.0`).
- **Platform and hook:** [tinkerglass](https://github.com/tinkerglass-org/tinkerglass), [OpenDJI](https://github.com/LAP87/OpenDJI); Sparrow2 DSP tracking work by lukdmine (see [NOTICE](NOTICE)).
- **OSD font:** [betaflight-configurator](https://github.com/betaflight/betaflight-configurator) (`GPL-3.0`).

## License

`AGPL-3.0-or-later`: see [LICENSE](LICENSE), [NOTICE](NOTICE) and [THIRD-PARTY-NOTICES](THIRD-PARTY-NOTICES). The decoder files in `view/ofdm_*` are ported from fpvDROID and kepyur (`GPL-2.0`). This repository is a modified version of [earlynerd/tinkerglass-mod-open-ofdm](https://github.com/earlynerd/tinkerglass-mod-open-ofdm); NOTICE lists what came from where.

- **Receive-only, RAM-only:** nothing is written to flash and all transmit paths stay off. Leaving the mod or restarting the goggles restores the stock radio. You are responsible for hardware safety and local RF rules.
- **No affiliation:** not affiliated with, endorsed by or supported by DJI, HDZero or any other maker. Product names and trademarks belong to their owners.
- **No third-party firmware:** the repository contains no firmware files, keys or artwork of DJI or of a video system's maker. Where the stock `l1c.img` is used, it is the one already on the user's goggles, in RAM.
