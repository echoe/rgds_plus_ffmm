# FFMM

![Picture of app.](./screenshot.png)

A small toy two-voice FM drum synth and step sequencer for handhelds and desktop Linux, inspired by both mutable instruments and Fors Dyad, and made via llm as a small personal 'for fun' project. Provided without any guarantees of ... anything.

The screenshot is the bottom screen/touchscreen, the top screen displays additional information if it's available.

- Two FM voices (A and B), each with its own 16-step note row and its own 16-step modulation row
- 16 patterns per project, with a different length and speed on each of the four rows, so you get polymeter and polyrhythm
- Cross-voice FM: either voice can phase-modulate the other
- 12 save slots and a one-tap WAV recorder
- Made for a two-screen device (a display on top, a touchscreen below), but it also runs on a single screen, with or without a touchscreen

It was written for the Anbernic RG DS / RG DS Plus on BananaOS. It also runs on other PortMaster firmware [at least Rocknix on the RGDS+, that's all I've tested] and on a desktop if you build it for that [.. I will not be providing desktop builds but it's an option in the build script].

---

## Install

On the device, copy this layout into the ports folder (`/data/roms/ports` on BananaOS, the normal `ports` folder elsewhere):

```
ports/
  FFMM.sh
  ffmm/
    ffmm              the binary (see "Building")
    gamecontrollerdb.txt optional, only if your pad has no mapping
```

`build_ffmm.sh` produces this as `dist/ffmm-ports.zip`. Unzip it into the ports folder and launch **FFMM** from the ports menu.
Logs in `ffmm/log.txt`.

---

## Screens

The app draws one surface made of two 1024x768 screens:

| Screen | What it shows |
|---|---|
| **Top (display)** | Both voices' step rows and modulation rows with playheads, the six parameters of each voice with live values, a scope, play state, pattern, BPM, a short status line, and a context hint for whatever the controller has focused |
| **Bottom (touch)** | The editor: 8x8 step grid, mod-lane buttons, pattern row, knobs, PTN page, FM sliders, keyboard, velocity, octave, save/load/record, play |

**Bottom-screen grid**

| Rows | Content |
|---|---|
| 1-2 | Voice A notes, 16 steps |
| 3-4 | Voice A mod sequencer; the buttons to its right pick which parameter it modulates |
| 5-6 | Voice B notes, 16 steps |
| 7-8 | Voice B mod sequencer |
| Row 9 | The 16 patterns |

Below that are a one-octave keyboard, octave -/+ and the velocity slider. The right-hand panel has the A/B tab, knobs (WAVE, RATIO, AMOUNT, FEEDBACK, TONE, DECAY) for the selected voice, BPM, PLAY, RAND and CLEAR. SAVE, LOAD and REC are on the left of the panel.

---

## Controls

Everything on the bottom screen can be reached by touch, by game controller or from a desktop keyboard. All three can be used at the same time. Touching the screen hides the controller's focus ring, and pressing any pad button shows it again.

### Game controller

The controller moves a yellow **focus ring** around the bottom screen. The D-pad jumps to the nearest control in the direction you press, like a menu, so you can get to the grid, pattern row, knobs, sliders, keyboard and buttons without any hidden modes. Pressing the opposite direction returns to where you came from. The ring turns **orange** while A is held (editing). While the ring is visible, the bottom of the top screen shows what A does on the focused control.

| Input | Action |
|---|---|
| **D-pad / left stick** | Move the focus |
| **A** (tap) | Use the focused control: toggle or select a step, press a button, pick a pattern, play a key. On a lit step, A selects it; A again turns it off |
| **Hold A + D-pad** | **Change** the focused thing (see below). Hold the direction to speed up |
| **Hold A + L / R** | Big steps. On a note step it changes velocity |
| **B** | Clear the step under the focus. Anywhere else it just deselects the step the keyboard writes to. In the slot picker it cancels |
| **X** | Show the other voice. If the focus is on a step it stays in the same place in the other voice |
| **Y** | Swap the right panel between the knobs and the PTN page (length and speed) |
| **L / R** | Previous / next pattern. While playing, the new pattern starts at the next bar |
| **START** | Play / stop |
| **B + START** | Start / stop recording |
| **SELECT + START** | Quit |
| **SELECT + D-pad** | Jump: left = step grid, right = knobs / PTN panel, up = pattern row, down = keyboard |
| **SELECT + L / R** | Previous / next mod lane (the parameter the mod row controls) |
| **SELECT + A / B** | Open the save / load slot picker |
| **SELECT + X / Y** | Randomize / clear the focused voice |

**What hold-A + D-pad changes**

| Focused control | Up / down | Left / right |
|---|---|---|
| Note step | Note +/- 1 semitone | Note +/- 1 octave (A + L / R: velocity) |
| Empty note step | Writes the step, then edits it | |
| Mod step | Strength +/- 0.05 | Same |
| Knob, BPM, FM TONE, VEL | Value up / down | Same |
| FM slider | Toward B / toward A | Same. A taps it back to OFF |
| LEN, SPEED, OCT | +/- 1 | Same |

Up and right always mean "more". A tap on a knob or slider only flashes its value on the top screen.

A taps on steps, knobs and sliders fire when you **release** A, so holding A to edit never toggles the step by accident. Buttons, keys and patterns fire the moment you press.

**Slot picker.** D-pad moves, A picks the slot, B cancels. Saving over a different slot that already holds something asks for a second A.

### Keyboard (desktop)

| Key | Pad equivalent |
|---|---|
| Arrow keys | D-pad |
| Z / X | A / B |
| S / D | X / Y |
| Q / W | L / R |
| Tab or Right Shift | SELECT |
| Enter | START |
| Space | Play / stop |
| R | Record |
| F5 / F9 | Save / load picker |
| F2 | Flip between side-by-side and stacked layout |
| Esc | Close the picker; otherwise quit |

### Touch / mouse

- Tap a step to turn it on or select it. Tap the selected step again to turn it off. After selecting a step, play the keyboard to set its note and velocity.
- On mod rows, tap or drag vertically to set a step's strength. Tapping a lit step clears it.
- Drag a knob vertically to change it. Drag the sliders horizontally.
- Mouse = one finger. A touchscreen on a normal desktop works too.

---

## Sound engine

Each voice is a Braids-style 2-operator FM voice:

| Parameter | What it does |
|---|---|
| **WAVE** | Morphs both operators from sine through saw to square |
| **RATIO** | Modulator-to-carrier frequency, 0.5x to 8x, with 1:1 at the centre. The knob shows the ratio itself (`1.37x`, or `3/2` in pure mode) instead of 0-100 |
| **AMOUNT** | FM index (how hard the modulator pushes the carrier's phase) |
| **FEEDBACK** | Feeds the previous carrier sample back into the modulator (FBFM) |
| **TONE** | Low-pass filter |
| **DECAY** | Envelope length, about 30 ms to 1.8 s |

On each step where a mod row is lit, it adds 0.6 times that step's strength to the matching knob value (RATIO, AMOUNT, FEEDBACK, TONE or DECAY, depending on the lane).

**PURE RATIO.** The PURE RATIO button (left of the knobs, under the mod-lane buttons) is a per-voice switch for whichever voice is shown. When on, RATIO only lands on simple fractions: 1/2, 2/3, 3/4, 4/5, 1, 5/4, 4/3, 3/2, 5/3, 2, 5/2, 3, 4, 5, 6, 7, 8. Dragging the knob clicks between them, and hold-A + D-pad moves one fraction per press (A + L / R moves three). The RATIO mod row also steps through the table, so a modulated ratio stays consonant. Turn it off to get the continuous knob back. The setting is saved with each slot (older saves load with it off).

**FM slider.** The centre is off. Moving toward A makes voice A phase-modulated by voice B. Moving toward B makes voice B modulated by voice A. Both voices stay audible. **FM TONE** low-passes the modulator signal only.

**PTN page** (the PTN A / PTN B tabs, or Y). For each voice's note row and mod row you can set **LEN** (1-16 steps) and **SPEED** (2X, 1X, 1/2, 1/3, 1/4). Steps beyond the length are kept but dimmed and not played. These settings are stored per pattern.

---

## Saving and recording

- **12 slots.** Slot 1 is `ffmm/ffmm.sav` and the rest sit beside it as `ffmm.2.sav` ... `ffmm.12.sav`. The slot you used last is loaded at start. Files are written to a temporary name and renamed, so a failed write does not destroy the old save.
- **Recording** captures everything you hear as 16-bit stereo WAV in `ffmm/recordings/rec001.wav`, `rec002.wav` and so on. Tap REC again, or press B + START, to stop. The recorder writes on a separate thread through a roughly 12-second buffer, and the top screen reports `GAPS` if a slow SD card ever dropped frames.

---

## Display and screen sizes

You do not need to configure anything per device.

- The app draws at a fixed 2048x768 (side by side) or 1024x1536 (stacked), then **scales that to whatever window or screen it gets, letterboxed**. Touch and mouse positions are mapped back through the same scaling, so taps stay accurate at any size.
- On a single screen it **chooses the layout from the screen's shape**, whichever comes out larger. Landscape screens get side by side. Portrait or squarish screens get stacked. It follows window resizes. **F2** flips it by hand.
- On BananaOS's two panels it draws a native 2048x768 window with no scaling, one half per panel.
- The window is never opened larger than the display.

Very small screens (about 640x480 and under) work, but the 5x7 pixel font gets tiny because the whole 2048-wide surface is scaled down by roughly 0.3.

**Launcher options** (`FV_*` environment variables, set before launching or exported at the top of `FFMM.sh`):

| Variable | Meaning |
|---|---|
| `FV_VIDEO` | `panels` (BananaOS two-panel SDL, default there), `evdev` (BananaOS CPU-drawn window), `kmsdrm`, or `auto` (leave SDL alone, fullscreen, default everywhere else) |
| `FV_LAYOUT` | `side`, `stack` or `auto` (default) |
| `FV_FULLSCREEN=0` | Use a window instead of fullscreen (handy on a desktop) |
| `FV_PANELS` | `side` or `stack` for the BananaOS panels |
| `FV_RENDER` | `software` or `opengles2`. Forced to `software` on BananaOS; elsewhere SDL picks and falls back to software |
| `FV_DEBUG=1` | BananaOS SDL trace |
| `FV_SWAP_AB=1`, `FV_SWAP_XY=1` | Flip the face buttons if A/B or X/Y feel mirrored |
| `FV_SAVE=<file>` | Slot 1's file |
| `FV_AUTOSAVE=1` | Also save to the current slot on exit |
| `FV_REC_DIR=<dir>` | Where recordings go |
| `FV_GCDB=<file>` | A `gamecontrollerdb.txt` to load |

**Binary options:** `./ffmm [--fullscreen] [--side | --stack] [--swap] [--native] [--window WxH] [--shot out.bmp]`

| Option | Meaning |
|---|---|
| `--swap` | Exchange which half is the display and which is the touch screen |
| `--native` | Exact 2048x768 window, no scaling |
| `--window WxH` | Open a window of that size (useful for trying other screens on a desktop) |
| `--shot` | Run briefly, save the surface as a BMP and exit (headless screenshots) |

---

## Controllers on other devices

On BananaOS the launcher borrows the built-in RG DS mapping from GBA DS / Super Metroid DS if they are installed. On other PortMaster firmwares it uses PortMaster's own mapping (`get_controls`), and SDL's built-in database does the rest.

If the log says `no usable game controller`, put a `gamecontrollerdb.txt` for your device next to the binary (or in `ffmm/`), or point `FV_GCDB` at one. Touch and keyboard still work without it.

The editing scheme only needs the 12 RG DS buttons: D-pad, A, B, X, Y, L, R, SELECT and START. Analog sticks work as a D-pad. Triggers and a right stick are not used.

---

## Building

```
./build_ffmm.sh          # aarch64 handheld build in podman -> dist/ffmm-ports.zip
./build_ffmm.sh host     # desktop build -> dist/ffmm-host
PLATFORM=linux/amd64 IMAGE=<x86_64 image> ./build_ffmm.sh   # x86 devices
```

By hand: `g++ -O2 -std=c++17 -Wall -pthread ffmm.cpp $(sdl2-config --cflags --libs) -o ffmm`. The only requirement is SDL2 development files. The default container image is the PortMaster aarch64 builder; set `IMAGE` to use another.

Quick desktop checks:

```
dist/ffmm-host --window 640x480       # small landscape
dist/ffmm-host --window 480x854       # portrait phone shape, picks the stacked layout
dist/ffmm-host --stack --shot out.bmp # headless screenshot of the stacked layout
```

---

## Troubleshooting

| Symptom | Try |
|---|---|
| Only one panel lights up or both stay dark (BananaOS) | `FV_VIDEO=evdev`, then `FV_VIDEO=kmsdrm`. Send `log.txt` |
| Black screen or crash on a non-BananaOS device | `FV_RENDER=software`; check `log.txt` for the video driver and window lines |
| Window is the wrong shape | `FV_LAYOUT=side` or `FV_LAYOUT=stack`, or press F2 |
| A/B or X/Y feel swapped | `FV_SWAP_AB=1` / `FV_SWAP_XY=1` |
| Pad does nothing | Look for `no usable game controller` in `log.txt`; provide a `gamecontrollerdb.txt` |
| No sound | The log prints `audio: ... (running silent)` if no audio device opened |
| Recording stops with `REC FAILED` | The disk is full or the folder is read-only; set `FV_REC_DIR` |
| `GAPS` after a recording | The SD card was too slow; record to faster storage with `FV_REC_DIR` |
