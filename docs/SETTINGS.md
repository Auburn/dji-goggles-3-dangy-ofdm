# Settings

Everything new is off by default. "Flown" means a few flights by one pilot with one pair of Goggles 3.

## Reception

| Setting | Default | What it does | Tested |
|---|---|---|---|
| **Reception engine** | `E3T` | `E3T` (by yi5): in the goggles' main processor, 4 antennas. `DSP` (by earlynerd): in the radio chip, 2 antennas. `DSP 4 antennas`: the same with all 4, wide band only. `DSP 4 antennas (upstream)`: earlynerd's newer firmware of it (commit `67d9f44`, [`ant4u/`](../ant4u/README.md)) unchanged, with his calibration at each tune; *Weights that follow* do nothing with it. Used the next time a channel is opened | `E3T` flown most, both `DSP` a few times, `DSP 4 antennas (upstream)` never |
| **Weights that follow** | Off | Only `DSP 4 antennas`, one choice. `On`: the radio chip corrects about every 0.5 ms how it combines the antennas, so that the picture holds in fast motion. `Faster`: it also measures how fast the reflections change and looks ahead accordingly. `+ corrected`: every 0.16 ms is corrected once more by its own pilots after the antennas are combined. `Steadier`: every symbol waits 0.47 ms on the radio chip until it knows how to combine the antennas for it, instead of guessing ahead; adds 0.47 ms of latency, which the figures in the log do not show. Used the next time a channel is opened | `On` a few flights, `Faster` one; `+ corrected` and `Steadier` simulated, **never run on the radio** |
| **Extra reception log** | Off | Only with *Weights that follow* on. The log also gets the radio chip's gain, levels, antenna shares and weights every 2 seconds, and a line for every burst of bad symbols. `tools/flight_report.py` reads them. Used the next time a channel is opened | Simulated, **never run on the radio** |
| **Receiver** | `Flown` | Only `E3T`. `v3`: new gain control and a surer lock. `v4`: also a better channel estimation, and it holds its lock through a fade | `v4` a few flights; `v3` simulated |
| **DC per radio frame** | On | Only `v3` and `v4`. Removes the receiver's own offset in every radio frame, for weak signals | Gain simulated |
| **Faster antenna weights** | Off | Only `v4` with 4 antennas. New weights every 0.8 ms instead of 1.6 ms | Simulated |
| **Look ahead less** | Off | Only `v4`. Reads every symbol from 11 later ones instead of 15: about 0.15 ms less latency, a few more errors in fast motion | Simulated |
| **Combine per carrier** | Off | Only `v4` with 4 antennas, wide band. Finds the best mix of the antennas for every carrier | Simulated, **never run on the radio** |
| **Antennas** | Quad | All 4 antennas or only the strongest. No effect on the `DSP` engines | Flown |
| **RF Band** | Auto | `Wide` for 720p60 | Wide flown |

Every choice of *Weights that follow*, with or without *Extra reception log*, makes the radio chip get the two images
made for it. `Steadier + corrected` is simulated only in the radio chip's own sources on the computer.

## Picture

| Setting | Default | What it does | Tested |
|---|---|---|---|
| **Panel at camera rate** | Off | Runs the panel at 60 Hz in step with the camera instead of 100 Hz: about 6 ms less latency. The panel goes black for a moment when it changes | Bench and a few short flights |
| **Panel reads rows faster** | Off | With *Panel at camera rate*: reads the rows a little faster than they arrive. The bottom of the picture is seen up to 1 ms sooner, the top as before | Simulated |
| **Set the panel first** | Off | Lets a recording wait until the panel is set, as the panel cannot change while a recording runs | Simulated |
| **Stretch with the 2D unit** | Off | The goggles' 2D unit stretches the picture in 4, 9 or 15 strips, the processor takes over if it fails. Adds latency by calculation (see TECHNICAL.md); its filter and speed are not known yet | Never run on the goggles |
| **Early display** | On | Hands the picture over before its last rows are written | Flown |
| **Write into the shown picture** | Off | Writes every row straight into the picture on the panel | Bench only, no clear gain |
| **Picture** | 16:9 | Full screen, 1:1, or the camera's own shape | 16:9 flown |
| **Broken blocks** | Show | `Soften`: draws broken blocks soft instead of as coloured flashes; with `DSP` only where whole symbols were received badly; wires and branches can vanish in a soft spot. `Hide`: replaces single white, black or coloured blocks by the same place of the picture before, or by a smooth patch between their neighbours, only where the reception was uncertain and the block does not fit its surroundings; nothing is more than 2 pictures old. `Soften + hide`: both. `Hide rows`: as `Hide`, and a row with an eighth of its cells in doubt is shown whole as in the picture before (at most 6 pictures in a row): flight recording 0.78 % of the area broken instead of 1.16 %, but 1.9 % instead of 0.2 % standing still while it moves | `Soften` not tried live, `Hide` simulated with flight pictures |
| **Signal lost warning** | Off | Writes `SIGNAL LOST` on a picture that stands still | Not tried live |
| **Warnings** | Off | Weak signal, battery, no recording | Not tried live |
| **OSD characters** | Letters only | Adds Betaflight's symbols, or uses its whole font | Not tried live |

## Recording and start

| Setting | Default | What it does | Tested |
|---|---|---|---|
| **Record by radio switch** | Off | See the [README](../README.md#record-with-a-switch-on-your-radio) | Flown |
| **Recordings at true speed** | Off | Writes the true frame times into the finished file | Hardly |
| **Record all 60 pictures** | Off | With *Panel at camera rate* a recording gets only 30 pictures a second, with this all 60 | Not tried live |
| **Lossless recording** | Off | Writes the received pictures as they are, 620 MB a minute. [`tools/cells.c`](../tools/README.md) makes a video of them | Computer only |
| **Open at power-on** | Off | Opens the last channel after power-on. Does nothing with the `DSP` engines | Flown with `E3T` |
| **Open what the scan finds** | Off | Opens the channel when the scan finds a single transmitter | Not tried live |

## Known problems

- **Panel at camera rate**: when the first seconds of reception were uneven, the panel may be set once more, only while the OSD says `DISARMED`: the picture is black for another moment. If you arm before that, it can stay a few milliseconds later than it has to be until you land.
- **With a weak signal** the `DSP` engines lose the picture earlier than `E3T` (simulated). Use `E3T` for distance.
- **A `DSP` engine that does not start** shows a message and brings the DJI radio back. `E3T` is not tried in its place.

## Full descriptions

The settings page shows short help: the goggles keep a mod.json of at most 12 KiB as compact JSON
(`limits.mod_manifest_max`, checked by `tools/test/test_manifest_size.py`). The full text of each setting:

- **Reception engine** (`engine`): Where the signal is demodulated. E3T, by yi5: in the goggles' main processor, from raw samples of 4 antennas; the default. DSP, by earlynerd: in the radio chip itself, with 2 antennas. DSP 4 antennas: the same with all 4, wide band only. DSP 4 antennas (upstream): earlynerd's newer version of it, unchanged, with his calibration of the radio at each tune; never flown here, and Weights that follow do nothing with it. The other DSP engines are experimental and have flown here only a few times. Takes effect the next time a channel is opened: leave with BACK and open it again. If a DSP engine does not start, a message says so; nothing else is tried in its place. Receiver and DC per radio frame work with E3T only; with DSP, RF Band Auto means Wide, and Open at power-on does nothing.
- **Receiver** (`rx`): Flown is the receiver with the most flights, the one of the first version. v3 has a new gain control, a surer lock and picture starts found deeper in noise. v4 also has a better channel estimation and holds its lock through a fade. v4 has flown only a few times, v3 not yet. A change tunes anew: the picture is gone for a second or two, so change it on the ground.
- **Weights that follow (DSP 4 antennas)** (`weights`): Only DSP 4 antennas. Off: the original radio firmware, unchanged. On (flown a few times): the radio chip keeps correcting how it combines the antennas, meant for fast motion. Faster (flown once): it also measures how fast the reflections change and looks ahead accordingly. Corrected (simulated only): each 0.16 ms is corrected once more by its own pilots after combining; costs the radio chip more time, and if that runs out it goes back to the weights without following. Steadier (simulated only): every symbol waits 0.47 ms on the radio chip for weights of its own time instead of guessing ahead; adds 0.47 ms of latency. Loads a changed firmware into the radio's RAM. Takes effect the next time a channel is opened: leave with BACK and open it again.
- **Extra reception log** (`rx_log`): Never run on the radio. Only with DSP 4 antennas and Weights that follow on: the radio chip also tells its gain, levels, antenna shares and weights, and the log gets a line about them every 2 seconds and one for every burst of bad symbols (20 a minute at most). For finding out why the picture broke up; it changes nothing in the reception. Takes effect the next time a channel is opened: leave with BACK and open it again.
- **DC per radio frame** (`dc_frame`): With v3 and v4: takes the receiver's own offset off every radio frame instead of following it slowly. Meant for weak signals. Flown never does it. A change tunes anew, as with Receiver.
- **Combine per carrier** (`pair`): Experimental, only simulated, never run on the radio. With v4, Quad and the wide band: the radio sends two sums of the four antennas instead of one and the best mix is found for every carrier, which should help behind trees and walls. Takes twice the USB data and more of the processor. The radio is loaded anew at a change, about 8 seconds without a picture: never in flight.
- **Faster antenna weights** (`ant_fast`): Only with v4 and all four antennas: the radio weighs the antennas anew every 0.8 ms instead of every 1.6 ms. Meant for fast flying behind obstacles. Simulated only, not flown yet. A change tunes anew, as with Receiver.
- **Look ahead less** (`look_short`): Experimental, only simulated. Only with v4: every symbol is read from 11 symbols that came after it instead of 15, so the picture comes about 0.15 ms sooner. A few more wrong points in fast motion. A change tunes anew, as with Receiver.
- **Open at power-on** (`at_start`): Opens the channel last watched by itself, once after the goggles are switched on. BACK leads to DJI's menus as always. Not while Analog has the radio.
- **RF Band** (`band`): Auto detects Wide (720p60/540p90/1080p30, 27 MS/s) vs Narrow (540p60, 17 MS/s) from cyclic prefix on each tune.
- **Picture** (`aspect`): 16:9 Fullscreen stretches the picture over the whole panel, as the goggles these transmitters are made for show a 16:9 camera (720p60 arrives squeezed to 960x720). Native shows it pixel for pixel in the middle. Camera shape is as high as Fullscreen, but 4:3 with black sides for a 4:3 camera (as the transmitter reports it) and for the 540 modes.
- **Stretch with the 2D unit** (`c2d`): Experimental, never run on the goggles. The picture is stretched to the panel by the goggles' 2D unit instead of the processor, in so many strips. By calculation this adds latency (1.5 ms with 15 strips to 5 ms with 4), as a strip can only be shown once all its rows are in; it is there to try the smoother picture. If the unit fails or takes too long, the processor goes on. Needs 16:9 Fullscreen or Camera shape and Write into the shown picture off. Takes effect the next time a channel is opened: leave with BACK and open it again.
- **Early display** (`early`): Hands a picture to the display while its last rows are still being written, timed to be ahead of the panel: up to one refresh (10 ms) less latency. Turn it off if the bottom of the picture tears.
- **Panel at camera rate** (`match`): Experimental. The panel is set to the camera's 60 Hz, in step with it: less latency and even motion. The picture goes black for a moment then: after 20 seconds of clear picture the first time, about 2 seconds after the picture once the camera's rate is known, and once more about 4 seconds after a new battery. Never in flight if Betaflight's OSD element Disarmed is on the screen: the panel is then set only while it says DISARMED. Needs Early display and a stretched Picture; for 720p60, 1080p30 and 540p60, the last two only simulated. DJI's recorder gets only 30 pictures a second meanwhile, or all 60 with Record all 60 pictures.
- **Panel reads rows faster** (`panel_rows`): Experimental, only simulated. With Panel at camera rate: of the panel timings that fit the camera's rate, one is taken that reads the rows a little faster than they arrive. The top of the picture is seen at the same time, the bottom up to about 1 ms sooner. Counts the next time that the panel is set: change it before opening a channel. Not with Write into the shown picture or 1080p30. Turn it off if the bottom of the picture tears.
- **Set the panel first** (`match_first`): Not flown yet. For Panel at camera rate, which has no effect while DJI's recorder runs. A recording asked for while the panel is about to be set starts right after it, 6 seconds later at the latest (the link bar says WAIT). While the OSD says DISARMED, the first 2 or 3 seconds of a known camera are kept back, so that the picture does not go black once it is there, and a recording that runs already is interrupted once for about a second and goes on in a new file. In flight nothing of this happens: the panel stays at 100 Hz and the recording goes on.
- **Write into the shown picture** (`direct`): Experimental, bench-tested only. Every row goes into the picture that is on the panel as soon as it is decoded. Meant to lower the latency, which was not measured for this alone. At the panel's own 100 Hz fast motion then shows a moving tear line; with Panel at camera rate it does not. Needs Early display and 16:9 Fullscreen.
- **Signal lost warning** (`lost`): Not flown yet. Writes SIGNAL LOST on the last picture when nothing new came for 0.3 seconds, as a picture that stands still can pass for a live one. Afterwards the first picture is shown only once it is whole: with a very weak signal that can take longer than without this setting.
- **Broken blocks** (`broken`): Show: as received. Soften: a block that was received badly is drawn soft and in the colour around it instead of as a coloured flash; nothing old is shown, but thin things such as wires and branches can vanish in a soft spot. Hide (not flown yet): single white, black or coloured blocks that stand out are replaced by the same place of the picture before (never more than 2 pictures old) or by a smooth patch between the neighbours; only where reception was uncertain. Both can be used together. When the signal is really gone most of the picture stays broken: land or turn back as without them.
- **Record by radio switch** (`rec_switch`): Starts and stops the goggles' recorder by the sign &0 .. &9 in the flight controller's OSD (Betaflight: AUX value). The sign comes with the picture: leave it off when you watch other pilots.
- **Record all 60 pictures** (`rec_all`): Experimental, not tested on the goggles yet. While the panel runs at the camera's 60 Hz (Panel at camera rate), a recording gets every picture instead of every second one, as DJI does it with an aircraft of 60 fps. Only for a recording begun after the panel has changed its rate. Changes one value in DJI's media service while a recording of ours runs. Nothing changes at the panel's own 100 Hz.
- **Recordings at true speed** (`rec_times`): Once a recording is over, its file gets frame times that add up to the time it really took: DJI's own make it play too slow. Only the times are written, never the pictures. Off by default: it changes the finished file on the SD card and has hardly been tested.
- **Lossless recording** (`cells`): Writes every received picture to the SD card as it came off the air: all 60 a second, at their true times, not encoded again. Both: next to the goggles' own recording. Lossless only: instead of it. The same Record button and switch start it. Needs 620 MB a minute and a fast card; the files (folder OpenOFDM) do not play in the goggles, tools/cells.c turns them into a video on a computer. Not flown yet.
- **OpenOFDM OSD** (`osd`): Decode and display the flight controller's MSP DisplayPort OSD from the OpenOFDM data link.
- **OSD characters** (`osd_font`): With symbols adds Betaflight's own signs to the large letters: battery, link quality, arrows, horizon, cross hairs, units. Betaflight font has its smaller letters as well. Letters only leaves the signs out.
- **Warnings** (`warnings`): Signal and battery: WEAK SIGNAL when more than about a tenth of the picture is wrong, and the goggles' battery at 15 %. Recording too: NO REC when the radio's record switch is on, or the quad is armed, and nothing is recorded, and when the SD card is missing or nearly full. Armed is known only if the OSD has Betaflight's element Disarmed.
- **Open what the scan finds** (`scan_open`): When Scan Now finds a single transmitter, its channel opens after 3 seconds. With a second one about as strong on another channel, the strongest is marked and you choose.
- **RF gain at the start** (`gain`): What the receiver begins with, and what the scan uses. Once a channel is open the gain follows the signal by itself, so there is normally nothing to change here.
- **Antennas** (`diversity`): Quad monitors all four antennas and switches with OFDM-safe hysteresis when another antenna is stronger; Single locks onto the strongest antenna at tune time.
- **Reception HUD** (`hud_side`): Active antenna, channel, signal level, mode, and goggles battery. Center draws a slim single-row strip at the top or bottom edge (top center by default); hides under DJI menus.
- **HUD position** (`hud_vpos`): Top, Middle or Bottom when on the Left or Right side; with Center, Bottom moves the strip to the bottom edge.
- **HUD size** (`hud_size`): The reception HUD's size.
