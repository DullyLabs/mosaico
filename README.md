# Mosaico apps

Three apps for the ESP-Mosaico, Espressif's gadget with a 480×480 touchscreen. One controls the lights and the aircon at home. One is a remote with a live picture for a DJI Osmo Pocket 3. One is a trackpad for a Mac. Install one or all. One runs at a time.

| Home | Lights | One light |
|---|---|---|
| ![Home](pr-assets/home-assistant-remote/home.png) | ![Lights](pr-assets/home-assistant-remote/lights.png) | ![One light](pr-assets/home-assistant-remote/light.png) |
| Aircon | Pocket 3: recording and tracking | Pocket 3: camera menu |
| ![Aircon](pr-assets/home-assistant-remote/aircon.png) | ![Pocket 3: recording and tracking](pr-assets/dji-osmo-pocket-3-remote/tracking.png) | ![Pocket 3: camera menu](pr-assets/dji-osmo-pocket-3-remote/menu-video.png) |
| Trackpad for a Mac | | |
| ![Trackpad for a Mac](pr-assets/mac-trackpad/trackpad.png) | | |

The screenshots come from the simulators, with a made-up home and camera.

## Apps

| App | What it does |
|---|---|
| [Home Assistant remote](home-assistant-remote/README.md) | Turns two lights and an aircon on and off, sets their brightness, color and temperature, and has an off timer for the aircon. |
| [DJI Osmo Pocket 3 remote](dji-osmo-pocket-3-remote/README.md) | Shows the live picture, aims the camera by joystick or tilting, tracks what you tap, records, takes photos and changes the camera's settings. |
| [Mac trackpad](mac-trackpad/README.md) | Moves the pointer, clicks, scrolls and starts dictation on a Mac, over Bluetooth. The Mac needs no extra software. |

## Get it running

You need ESP-IDF 6.1.1 and `uv` (used by `flash.py`).

1. For the Home Assistant remote, set up your home config in `home-assistant-remote/home_config.h`. See [Configure your home](home-assistant-remote/README.md#configure-your-home).
2. Build the apps you want with ESP-IDF 6.1.1:

   ```sh
   cd home-assistant-remote && idf.py build
   cd ../dji-osmo-pocket-3-remote && idf.py build
   cd ../mac-trackpad && idf.py build
   ```

3. Turn the Mosaico off and plug it in by USB-C. Hold BOOT, press POWER once, then let go of BOOT. The screen stays black (install mode).
4. From the repo root, install one app or all. This replaces Vibe Mode and the factory app. The Home Assistant remote needs a Home Assistant long-lived access token:

   ```sh
   HOME_ASSISTANT_TOKEN=your-token ./flash.py first home   # only the Home Assistant remote
   ./flash.py first pocket3                                # only the Pocket 3 remote
   ./flash.py first trackpad                               # only the Mac trackpad
   HOME_ASSISTANT_TOKEN=your-token ./flash.py first        # all
   ```

   `first` clears any saved token, Wi-Fi network and settings. For later updates, leave it out: `./flash.py home`, `./flash.py pocket3`, `./flash.py trackpad` or `./flash.py` for all. To add the trackpad to a Mosaico that never had it, run `./flash.py` without a name once, as it needs the new flash layout. To add the Home Assistant remote, run `first` for all, since it needs the token. It stops within seconds and says why if the Mosaico is not on USB in install mode. With all, the Home Assistant remote starts first.

5. Unplug the Mosaico, press POWER to turn it on, pick your 2.4 GHz Wi-Fi network and type its password.

## Switching apps

Hold BOOT in any app to open the list of apps, then tap one. Turning the Mosaico on starts the app you used last.

## Buttons

| Button | Screen on | Asleep | Off |
|---|---|---|---|
| POWER | Turns off | Turns off | Turns on |
| BOOT | Opens Settings. Held: list of apps | Nothing | Held while pressing POWER: install mode |
| AI | Depends on the app | Wakes | Nothing |

A touch does not wake the screen. See each app's README for what AI does while the screen is on and what is in Settings.

## Battery

Tap the battery in any app for the current and the time left, or the time until full. The time comes from how fast the charge changed over the last minutes in that app, so it appears after about 4 minutes of use and a change of 4 mAh.

Every app saves a gauge reading every 30 seconds of use, and never wakes the Mosaico for it. The last 4,000 or so stay in flash, also when it is off. The home remote [sends them to Home Assistant](home-assistant-remote/README.md#battery-readings-in-home-assistant). Install this the first time with `./flash.py` without an app name: it needs the new flash layout.

## Developer details

The apps are written in C with LVGL and ESP-IDF 6.1.1.

### Simulator

Each app has a Mac simulator that runs its screens against a fake home, camera or Mac:

```sh
cd <app>/sim && make && ./test.py
```

### Emulator

`common/sim/board.py` runs the apps on Espressif's [emulator](https://github.com/espressif/esp-emulator) of the Mosaico and switches between them, using the made-up home inside.

1. Keep a normal build of `dji-osmo-pocket-3-remote` (`idf.py build`).
2. Make the emulator build in `home-assistant-remote/`, `dji-osmo-pocket-3-remote/` and `mac-trackpad/`:

   ```sh
   idf.py -B build-emulator -DSDKCONFIG=build-emulator/sdkconfig "-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.emulator" build
   ```

3. Get the emulator and its examples kit. The top of [`board.py`](common/sim/board.py) says which files go in the folder.
4. With ESP-IDF's `export.sh` loaded, run:

   ```sh
   ./common/sim/board.py <emulator-folder>
   ```

For the tests against a pretend Pocket 3 and a pretend Mac, see the [Pocket 3 remote](dji-osmo-pocket-3-remote/README.md#emulator) and the [Mac trackpad](mac-trackpad/README.md#tests).

### Code layout

| Path | Contents |
|---|---|
| [`home-assistant-remote/`](home-assistant-remote/README.md) | Home Assistant remote app and simulator. |
| [`dji-osmo-pocket-3-remote/`](dji-osmo-pocket-3-remote/README.md) | DJI Osmo Pocket 3 remote app, protocol tests and emulator camera check. |
| [`mac-trackpad/`](mac-trackpad/README.md) | Mac trackpad app, simulator and pretend Mac. |
| [`common/`](common) | Shared board code (screen, touch, battery gauge and app switch in `board.c`), battery readings (`battery.c`), the BOOT button (`boot.c`, with what an app must do to change it in `boot.h`), app list (`apps.c`), drawing parts, fonts, LVGL settings, flash layout (`partitions.csv`) and emulator runner (`sim/board.py`). |
| [`flash.py`](flash.py) | Installs one built app or all, and the Home Assistant token, over USB-C. |

## License

MIT, see [LICENSE](LICENSE). The Pocket 3 remote grew from OpenFrameTap-Mosaico, also MIT: see [its notices](dji-osmo-pocket-3-remote/THIRD_PARTY_NOTICES.md). The fonts keep their own licenses in [`common/fonts/`](common/fonts): Nunito (OFL) and Material Symbols Rounded (Apache 2.0).
