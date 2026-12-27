# DJI Osmo Pocket 3 remote

Turns an ESP-Mosaico into a wireless remote for a DJI Osmo Pocket 3. You see the live picture, aim the camera by joystick or by tilting the Mosaico, tap something to track it, record, take photos and change the camera's settings. It also does slow motion, timelapse and panorama.

| Recording and tracking | Tilting to aim | Camera menu, video |
|---|---|---|
| ![Recording and tracking](../pr-assets/dji-osmo-pocket-3-remote/tracking.png) | ![Tilting to aim](../pr-assets/dji-osmo-pocket-3-remote/tilting.png) | ![Camera menu, video](../pr-assets/dji-osmo-pocket-3-remote/menu-video.png) |
| Camera menu, photo | Settings | Gimbal |
| ![Camera menu, photo](../pr-assets/dji-osmo-pocket-3-remote/menu-photo.png) | ![Settings](../pr-assets/dji-osmo-pocket-3-remote/settings.png) | ![Gimbal](../pr-assets/dji-osmo-pocket-3-remote/gimbal.png) |
| Slow motion | Timelapse | Panorama |
| ![Slow motion](../pr-assets/dji-osmo-pocket-3-remote/menu-slow.png) | ![Timelapse](../pr-assets/dji-osmo-pocket-3-remote/menu-timelapse.png) | ![Panorama](../pr-assets/dji-osmo-pocket-3-remote/menu-panorama.png) |

For switching apps, shared buttons, building, flashing and license, see the [main README](../README.md).

## Connect to your Pocket 3

1. Build and flash the apps onto the Mosaico by following [Get it running](../README.md#get-it-running), then hold BOOT and tap Pocket 3.
2. On the Pocket 3, open Settings > Wireless Connection > Wi-Fi Frequency and set it to 2.4 GHz (the only band the Mosaico has).
3. Close DJI Mimo on your phone.
4. Turn the Pocket 3 on near the Mosaico.
5. The first time, tap Confirm on the Pocket 3. After that it connects by itself.

While connecting, the Mosaico counts down from the longest of its last five connections, then says when this one is taking longer than usual.

The camera hands over its Wi-Fi password each time, so there is nothing to type. Your home Wi-Fi and Home Assistant token stay where they are.

## Using it

Shared buttons (POWER, holding BOOT for apps, waking with AI) are in the [main README](../README.md#buttons). Without a camera connected, the Mosaico sleeps after three minutes, unless a run of photos is under way: that waits ten minutes for the camera to come back.

### Buttons

| Button | Action |
|---|---|
| AI (short press) | Same as the shutter. |
| AI (held) | Switches between photo and video, or runs what you picked under Hold AI in Settings. |
| BOOT (short press) | Opens or closes Settings. |

### Live screen

| Control | What it does |
|---|---|
| Picture | Tap to track what is there, or drag a box around it. The camera does the following; only the box is drawn on the Mosaico. Video and photo only. |
| Green X | Ends tracking. Using the joystick or disconnecting also ends it. |
| Beside the picture | Center at the bottom left, Turn 180° at the bottom right, and the time left on the card above it. Remote and camera battery sit in the top corners; tap the remote's for its current and [time left](../README.md#battery). |
| Joystick (default) | Put a finger anywhere on the circle and drag; further is faster, and letting go stops. |
| Tilting (Settings) | Hold a finger on the circle for a second, then tilt the Mosaico to aim. Let go to stop. |
| Shutter (bottom right) | Starts or stops a recording or timelapse, or takes a photo or panorama. With an interval set, starts or stops a run of photos, and shows the interval below. The recording time, or the number of photos taken, is above it. |
| Microphone (below the shutter) | Mutes or unmutes the camera, except while recording. Video and slow motion only. |
| Three bars (bottom left) | Opens the camera menu. |

Swipe right to go back from any menu or settings page.

## Camera menu

Open with the three-bar button on the live screen. The camera remembers what you set, D-Log M included.

| Control | Mode | Options |
|---|---|---|
| Mode | All | Icons: video, photo, slow motion, timelapse, panorama |
| Zoom | Video, photo (when available) | Slider |
| Exposure | All | Slider (-1.0 to +1.0) |
| Microphone volume | Video, slow motion (not while recording) | Slider |
| Size | Video | Resolutions reported by the camera |
| Frame rate | Video | Frame rates for the chosen size |
| Size, frame rate | Slow motion | 4K at 100 or 120 fps, 2.7K at 120, 1080p at 120 or 240 |
| Color | Video, slow motion at 4K 120 fps | Normal, HLG, D-Log M |
| Shape | Photo | 16:9, Square |
| File | Photo | JPEG, RAW + JPEG |
| Timer | Photo | Off, 3 s, 5 s, 7 s |
| Interval | Photo | Off, or every 1 s to 5 min; no limit, or 10 to 1000 photos. Sets the camera's timer to Off, and the timer sets this to Off. Forgotten at restart. |
| Shape | Panorama | 180°, 3 by 3 |
| Center, Turn 180° | All | Centers the camera or turns it around |

## Settings

Open Settings with BOOT.

| Setting | What it changes |
|---|---|
| Brightness | 5% to 100%, remembered across restarts. |
| Joystick speed | The top speed, 10% to 100%, remembered across restarts. It starts at 30%, for small corrections. |
| Hold AI | Photo or video, Turn 180°, Center, or Joystick or tilting (remembered across restarts). |
| Steer by | Joystick or Tilting. |
| Gimbal | Mode (Follow, Tilt lock, FPV) and speed (Fast, Normal, Slow). |
| Disconnect | Drops the camera link until you tap Connect. |

## Limits

- Slow motion, timelapse and panorama: tested only against the pretend camera so far.
- Slow motion: choose it on the camera's own screen once, with the Mosaico connected. The Mosaico then remembers it, and the icon works.
- Timelapse: the menu shows the interval and length; change them on the camera.
- Panorama: steering, Center and Turn 180° wait until it is done.
- Portrait or landscape: turn the camera's screen or use its own setting; the sizes and zoom follow.
- FPV mode: changing the gimbal to or from FPV centers the camera, so it cannot be done while recording.
- Live picture: the picture is soft so that it comes more often; it is for framing. To save the battery it comes about once a second, and faster while you steer or track; the first moving picture takes about a second.
- Wi-Fi band: 2.4 GHz only.

## Developer details

### Simulator

`sim/` has a pretend camera for the Mac screen simulator and also runs the protocol tests. See [Simulator](../README.md#simulator) in the main README for the command.

### Emulator

After making the emulator builds in [Emulator](../README.md#emulator), `sim/camera.py` connects the camera remote to a pretend Pocket 3 (`sim/fake_pocket.py`) and checks its picture. It also needs Google's [Bumble](https://github.com/google/bumble) for Bluetooth:

```sh
BUMBLE_PYTHON=/path/to/python ./sim/camera.py <emulator-folder>
```

### Code layout

| Path | Contents |
|---|---|
| [`main/`](main) | Screens (`ui.c`), touch (`touch.c`), Bluetooth (`oft_ble.c`), Wi-Fi (`oft_network.c`), UDP (`oft_udp.c`), video (`oft_video.cpp`), motion (`oft_motion.c`) and app loop (`main.c`). |
| [`components/`](components) | Camera protocol (`oft_protocol`) and OpenH264 wrapper (`oft_openh264`). |
| [`sim/`](sim) | Mac screen simulator, protocol tests (`test.py`), pretend camera (`fake_pocket.py`) and emulator camera check (`camera.py`). |
| [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) | Upstream notices for OpenFrameTap-Mosaico and build-time libraries. |
