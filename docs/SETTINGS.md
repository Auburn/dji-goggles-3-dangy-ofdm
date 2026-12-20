# Settings

Everything new is off by default. "Flown" means a few flights by one pilot with one pair of Goggles 3.

## Reception

| Setting | Default | What it does | Tested |
|---|---|---|---|
| **Reception engine** | `E3T` | `E3T` (by yi5): in the goggles' main processor, 4 antennas. `DSP` (by earlynerd): in the radio chip, 2 antennas. `DSP 4 antennas`: the same with all 4, wide band only. `DSP 4 antennas (upstream)`: earlynerd's newer firmware of it (commit `1d34efe`, [`ant4u/`](../ant4u/README.md)) unchanged, with his calibration at each tune; *Weights that follow* do nothing with it. Used the next time a channel is opened | `E3T` flown most, both `DSP` a few times, `DSP 4 antennas (upstream)` never |
| **Weights that follow** | Off | Only `DSP 4 antennas`. The radio chip corrects about every 0.5 ms how it combines the antennas, so that the picture holds in fast motion. Used the next time a channel is opened | One flight indoors, and the bench |
| **Faster weights that follow** | Off | Only with *Weights that follow*. The radio chip measures how fast the reflections change and looks ahead accordingly, for fast flying. Used the next time a channel is opened | Simulated, **never run on the radio** |
| **Extra reception log** | Off | Only with *Weights that follow* or *Steadier picture in motion*. The log also gets the radio chip's gain, levels, antenna shares and weights every 2 seconds, and a line for every burst of bad symbols. `tools/flight_report.py` reads them. Used the next time a channel is opened | Simulated, **never run on the radio** |
| **Steadier picture in motion** | Off | Only `DSP 4 antennas`. Follows like *Weights that follow*, also when that is off, and in place of *Faster weights that follow*. The radio chip holds every symbol back for 0.47 ms, until it knows how to combine the antennas for it, instead of guessing ahead. Adds 0.47 ms of latency, which the figures in the log do not show. Used the next time a channel is opened | Simulated, **never run on the radio** |
| **Correct after combining** | Off | Only with *Weights that follow* (best with the faster ones) or *Steadier picture in motion*. Every 0.16 ms is corrected once more by its own pilots after the antennas are combined, for fast flying. Used the next time a channel is opened | Simulated, **never run on the radio** |
| **Receiver** | `Flown` | Only `E3T`. `v3`: new gain control and a surer lock. `v4`: also a better channel estimation, and it holds its lock through a fade | `v4` a few flights; `v3` simulated |
| **DC per radio frame** | On | Only `v3` and `v4`. Removes the receiver's own offset in every radio frame, for weak signals | Gain simulated |
| **Faster antenna weights** | Off | Only `v4` with 4 antennas. New weights every 0.8 ms instead of 1.6 ms | Simulated |
| **Look ahead less** | Off | Only `v4`. Reads every symbol from 11 later ones instead of 15: about 0.15 ms less latency, a few more errors in fast motion | Simulated |
| **Combine per carrier** | Off | Only `v4` with 4 antennas, wide band. Finds the best mix of the antennas for every carrier | Simulated, **never run on the radio** |
| **Antennas** | Quad | All 4 antennas or only the strongest. No effect on the `DSP` engines | Flown |
| **RF Band** | Auto | `Wide` for 720p60 | Wide flown |

With `DSP 4 antennas`, *Weights that follow*, *Faster weights that follow*, *Steadier picture in motion*, *Correct after
combining* and *Extra reception log* may be on in any combination; the radio chip gets the two images made for it. The one
thing that has no effect: *Faster weights that follow* together with *Steadier picture in motion*, which has its own way of
looking ahead. *Correct after combining* together with *Steadier picture in motion* is simulated only in the radio chip's own
sources on the computer.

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
| **Soften broken blocks** | Off | Draws broken blocks soft instead of as coloured flashes; with `DSP` only where whole symbols were received badly. Wires and branches can vanish in a soft spot | Not tried live |
| **Hide broken blocks** | Off | Replaces single white, black or coloured blocks by the same place of the picture before, or by a smooth patch between their neighbours. Only where the reception was uncertain and the block does not fit its surroundings; nothing is more than 2 pictures old | Simulated with flight pictures |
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
