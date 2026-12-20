# Measurements

The short version is in the [README](../README.md).

## Compared with the video system's own goggles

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

Both goggles were only about 1 m apart, but the antennas were different, so take these numbers as a rough guide.

## Latency of the engines

![Latency of every engine, one dot per flash](../media/latency.png)

Measured on the bench on 2026-12-19 and 2026-12-20: `720p60`, strong signal, quad standing still. A lamp was switched off by hand, one lens was filmed at 240 fps.

| | Mean | 95 % range of the mean | Flashes |
|---|---|---|---|
| E3T, display at 100 Hz | 34.7 ms | ± 0.8 | 77 |
| E3T, Panel at camera rate | 29.1 ms | ± 0.6 | 95 |
| DSP, 2 antennas, Panel at camera rate | 21.9 ms | ± 0.9 | 102 |
| DSP, 4 antennas, Panel at camera rate | 22.6 ms | ± 1.0 | 115 |
| DSP, 4 antennas, Weights that follow, Panel at camera rate | 17.0 ms | ± 1 | 83 |
| The video system's own goggles | 25 ms as measured | ± 3 | 7 |

Read it with care:

- **The last DSP row is from another session.** The lamp and the quad stood differently and the clip was evaluated in a slightly different way. Do not take the step from 23 to 17 ms as the effect of *Weights that follow*: that setting is meant for a steady picture in motion, not for latency. Two flashes were left out there because the lamp did not switch cleanly.
- **The system's own goggles** were measured with only 7 flashes and an older evaluation. The newer one reads 2 to 3 ms lower on the same clips, so the picture shows them moved by -3 ms.
- The table further up is from the older evaluation as well, which is why it says 38 ms and not 35.
- The ranges only cover chance, not differences between the setups.
- In one later run with E3T, *Panel at camera rate* settled about 8 ms later than it could have. That run is not in the table; see [Known problems](SETTINGS.md#known-problems).
