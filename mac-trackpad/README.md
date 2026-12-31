# Mac trackpad

Controls a Mac from the bed or the sofa with an ESP-Mosaico. To the Mac it is a Bluetooth mouse and keyboard, so the Mac needs no extra software.

| Trackpad | First time | Settings |
|---|---|---|
| ![Trackpad](../pr-assets/mac-trackpad/trackpad.png) | ![First time](../pr-assets/mac-trackpad/pair.png) | ![Settings](../pr-assets/mac-trackpad/settings.png) |

For switching apps, building, flashing and license, see the [main README](../README.md).

## Connect to your Mac

Open the app on the Mosaico. On the Mac, open System Settings > Bluetooth and connect Mosaico Trackpad. This is needed once.

## Using it

| Control | What it does |
|---|---|
| One finger | Moves the pointer. A tap clicks. |
| Two fingers | Scroll, up and down or sideways. |
| Left and right buttons | Click, or hold one and move another finger to drag. |
| Dictate | Holds the right Command key down for as long as you touch it. |
| AI | Turns the screen off and on. |
| BOOT | Opens Settings. Held: the list of apps. |

The screen dims and then turns off after 15 seconds without a touch. For the next minute the Mosaico stays connected, so AI brings it back at once. After that it sleeps, and AI starts it and connects again.

### Dictation

Dictate works with any dictation app that can use the right Command key as its shortcut. In [VoiceInk](https://github.com/Beingpax/VoiceInk), record right Command as the recording shortcut and leave the mode on Hybrid: a tap starts dictation and the next one ends it, or hold the button while you talk. The text goes where the cursor is.

## Settings

| Setting | Normal value | Options |
|---|---|---|
| Brightness | 25% | Slider |
| Screen off after | 15 s | 15 s, 30 s, 1 min, 2 min |
| Pointer speed | Normal | Slow, Normal, Fast. The Mac's own Tracking speed for a mouse applies too. |

## Tests

```sh
cd sim && make && ./test.py      # every screen and gesture, on a Mac
./sim/mac.py EMULATOR-FOLDER     # the firmware on the emulator, paired with a pretend Mac, after the builds in the main README
```

`sim/mac.py` needs `BUMBLE_PYTHON`, a Python with Google's [bumble](https://github.com/google/bumble).

## Code layout

| File | What it does |
|---|---|
| `main/pad.c` | What the fingers mean |
| `main/hid.c` | The Bluetooth mouse and keyboard |
| `main/ui.c` | The screens |
| `main/main.c` | Buttons, touch, sleep and the main loop |
