# Tools for recordings

Four Python programs for the computer, not for the goggles. They need Python 3.10 or newer, `numpy`, `opencv-python` and `ffmpeg` in the `PATH`:

```bash
python3 -m venv venv && venv/bin/pip install numpy opencv-python
```

The files you give them are only read; results go into new files.

## `dvrfix.py`: a Goggles 3 recording at a steady 60 fps

```bash
venv/bin/python dvrfix.py DJI_0100.MOV                    # DJI_0100_60.mp4 + DJI_0100_60.json
venv/bin/python dvrfix.py DJI_0100.MOV --no-interp        # repeat missing pictures instead of making them
venv/bin/python dvrfix.py DJI_0100.MOV --keep-real-only   # recorded pictures only, at their true times
```

The goggles' recorder takes about 50 pictures a second of a 60 fps picture and writes times that make the file too slow. The tool finds out which pictures are missing, puts the others where they belong and makes the missing ones from their neighbours. The JSON file says for every picture whether it is `real`, `made` or `repeated`: for a strict comparison use the real ones only. Break-ups are neither smoothed nor hidden. In a still or fully broken picture the place of a missing one is a guess.

## `sidebyside.py`: two recordings of the same flight, next to each other

```bash
venv/bin/python sidebyside.py a_60.mp4 b.mp4 -o compare.mp4 --label-a "Goggles 3" --label-b "Other goggles"
```

It lines the two files up by what they show, not by their times, and refuses files that do not belong together. Because of that **it does not show latency**.

## `latency.py`: how late is the picture?

```bash
venv/bin/python latency.py phone_a.MOV phone_b.MOV -o result --label-a "Goggles 3" --label-b "Other goggles"
```

1. Take the propellers off. Point the quad's camera at something bright in a dark room with one lamp that switches at once.
2. Film one lens with a phone at 240 fps, with a piece of table or wall beside it. Shade the lens, so that no light of the lamp falls on it.
3. Lock the phone's exposure with the lamp on. The lens must not be burnt out to white.
4. Switch the lamp off and on at least 12 times, two seconds apart.
5. Do the same with the other goggles. Change nothing else.

The result is the whole way from the quad's camera to the display. Look at `regions_a.png` before you trust the number; if the wrong places were found, give them with `--room-a` and `--lens-a`. A clip exported as slow motion needs `--capture-fps 240`.

## `latency_spill.py`: the same, when the lamp lights up something beside the lens

```bash
venv/bin/python latency_spill.py setting_off.MOV setting_on.MOV
```

For clips in which the lamp is not to be seen itself, only its light on a bed, a table or a wall. It finds that place and the lens by itself, takes the mean of all flashes and compares every clip with the first. Make 50 flashes or more, at uneven times; rest the phone on something and do not move it between the clips. `--fps` is the rate at which the phone took the pictures (default 240), whatever the file says. It needs only `numpy` and `ffmpeg`.

Compare "lamp off" with "lamp off". If it warns that the lamp's light is very weak, film the clip again with more of the lit place in it.

## Tests

`test/test_ab.py` and `test/test_lat.py` check the last two with made-up clips whose answer is known. Both need a 60 fps flight video of your own as a source.
