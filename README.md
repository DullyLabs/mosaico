# Mosaico apps

Two apps on Espressif's 480×480 touchscreen gadget, in C with LVGL and ESP-IDF 6.1.1: the lights and the aircon at home, and a remote with live picture for a DJI Osmo Pocket 3. One runs at a time: hold BOOT in either for the list of apps and tap one. Turning it on starts the one used last.

![The Home Assistant remote](pr-assets/home-assistant-remote.png)

- [`home-assistant-remote/`](home-assistant-remote): the lights and the aircon.
  - `app/`: the screens and the Home Assistant client. Runs on the Mosaico and in the simulator.
  - `main/`: Wi-Fi, sleep and the buttons.
  - `sim/`: the same screens on a Mac against a fake Home Assistant.
- [`dji-osmo-pocket-3-remote/`](dji-osmo-pocket-3-remote): the camera remote. Its `sim/` has a pretend camera and also runs the protocol tests.
- [`common/`](common): what both use: the screen, touch, battery gauge and app switch (`board.c`), the list of apps (`apps.c`), drawing parts, fonts, LVGL's settings and the flash layout.

To test either app: `cd <app>/sim && make && ./test.py`

## Buttons

| Button | Screen on | Asleep | Off |
|---|---|---|---|
| AI | Sleeps | Wakes | Nothing |
| BOOT | Opens Settings. Held: the list of apps | Nothing | Held while pressing POWER: install mode |
| POWER | Turns off | Turns off | Turns on |

A touch doesn't wake the screen. Settings is also at the top of Home. What it changes goes back to normal at 21:00 and 07:00, and when it is switched off or changes apps. The normal values are in `home-assistant-remote/app/ui.c`: 60% by day, 25% from 21:00, 5% from midnight to 07:00, screen off after 15 s, vibration on.

In the Pocket 3 remote AI records or takes a photo. Held, it switches between photo and video, or does what you pick in Settings: turn around, center, joystick and tilting, or landscape and portrait. BOOT opens Settings there too: brightness, which it remembers, that choice, how to steer, gimbal mode and speed, and disconnect. Without a camera it sleeps after three minutes.

## The Pocket 3

On the camera, set Settings > Wireless Connection > Wi-Fi Frequency to 2.4 GHz, the only band the Mosaico has, and close DJI Mimo. Then turn the camera on near the Mosaico. The first time, tap Confirm on the camera; after that it connects by itself. The camera hands over its Wi-Fi password each time, so there is nothing to type and nothing to lose. The home Wi-Fi and token stay where they are.

- Joystick: put a finger anywhere on it and drag; further is faster, and letting go stops. Or pick Tilting in Settings: hold the disc for a second, then tilt the Mosaico to aim.
- Tap the picture to track what is there, or drag a box around it. The green X, the joystick and disconnecting end it. The camera does the following, and only the box is drawn here.
- Beside the picture: the time left on the card, and how long it has been recording.
- Three bars: photo or video, zoom, exposure, microphone volume, size, frame rate, color, photo shape, file and timer, center, turn around. The camera remembers what you set, D-Log M included.
- For portrait or landscape, turn the camera's screen or use its own setting; the sizes and zoom follow.
- Changing the gimbal to or from FPV centers the camera, so it can't be done while recording.
- The picture is soft so that it comes more often: it is for framing.

## Your home

    cp home-assistant-remote/home_config.example.h home-assistant-remote/home_config.h

Fill in your server's address, two lights, an aircon, its timer and a room temperature sensor. The build puts them into the app. Git ignores the file. The aircon needs the fan speeds auto, quiet, low, mid and high; other names are in `modes` and `fans` in `app/home.c`.

The token and the Wi-Fi password are only ever on the Mosaico. The built app holds your server's address and device names, so don't publish it.

## Build

`idf.py build` with ESP-IDF 6.1.1, in each app's folder.

## Put it on the Mosaico

1. Turn it off and plug it in by USB-C. Hold BOOT, press POWER once, let go of BOOT: the screen stays black.
2. Set `HOME_ASSISTANT_TOKEN` to a long-lived access token and run `./flash.sh first`. Later versions: `./flash.sh`.
3. Unplug it, start it, pick the Wi-Fi network (2.4 GHz) and type its password.

## Emulator

`common/sim/board.py` runs both apps on Espressif's [emulator](https://github.com/espressif/esp-emulator) of the Mosaico and switches between them, with the made-up home inside. It needs the DJI app's normal build and this one of each app:

    idf.py -B build-emulator -DSDKCONFIG=build-emulator/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.emulator" build

`dji-osmo-pocket-3-remote/sim/camera.py` then connects the camera remote to a pretend Pocket 3 and checks its picture. It also needs Google's [Bumble](https://github.com/google/bumble) for the Bluetooth.

## License

MIT, see [LICENSE](LICENSE). The Pocket 3 remote grew from OpenFrameTap-Mosaico, also MIT: see [its notices](dji-osmo-pocket-3-remote/THIRD_PARTY_NOTICES.md). The fonts keep their own licenses, in `common/fonts/`: Nunito (OFL) and Material Symbols Rounded (Apache 2.0).
