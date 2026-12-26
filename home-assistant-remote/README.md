# Home Assistant remote

Controls two lights and an aircon in Home Assistant from an ESP-Mosaico, over 2.4 GHz Wi-Fi. It also shows the time, the room temperature and its battery. The screen turns off after 15 seconds unless you change that.

| Home by day | Home at night | Lights |
|---|---|---|
| ![Home by day](../pr-assets/home-assistant-remote/home.png) | ![Home at night](../pr-assets/home-assistant-remote/night.png) | ![Lights](../pr-assets/home-assistant-remote/lights.png) |
| One light | Aircon | Mode & Fan |
| ![One light](../pr-assets/home-assistant-remote/light.png) | ![Aircon](../pr-assets/home-assistant-remote/aircon.png) | ![Mode & Fan](../pr-assets/home-assistant-remote/mode.png) |
| Off Timer | Settings | Wi-Fi setup |
| ![Off Timer](../pr-assets/home-assistant-remote/timer.png) | ![Settings](../pr-assets/home-assistant-remote/settings.png) | ![Wi-Fi setup](../pr-assets/home-assistant-remote/wifi.png) |

For switching apps, shared buttons, building, flashing and license, see the [main README](../README.md).

## Configure your home

1. Copy the example config inside `home-assistant-remote/`:

   ```sh
   cp home_config.example.h home_config.h
   ```

   Git ignores `home_config.h`.

2. Edit `home_config.h` with your Home Assistant server address, two lights, an aircon, its off timer helper (your own Home Assistant automation turns the aircon off when it ends) and a room temperature sensor. You can also edit the light presets and aircon temperatures there.
3. Check your aircon's fan speed names. The app expects `auto`, `quiet`, `low`, `mid` and `high`. If your aircon uses other mode or fan names, change `modes` and `fans` in [`app/home.c`](app/home.c).
4. Build, flash with `HOME_ASSISTANT_TOKEN` and join your 2.4 GHz Wi-Fi network by following [Get it running](../README.md#get-it-running).

The access token and Wi-Fi password are only ever on the Mosaico. The built app holds your server address and device names, so do not publish it.

## Using it

Shared buttons (POWER, holding BOOT for apps, waking with AI) are in the [main README](../README.md#buttons).

### Controls

| Control | What it does |
|---|---|
| AI (screen on) | Sleeps the Mosaico. |
| BOOT (screen on) | Opens Settings (ignored during Wi-Fi setup). |
| Top bar | Clock on the left (becomes Set up Wi-Fi when offline), Settings in the middle, battery on the right (tap battery for current draw and sleep drain). |
| Swipe right | Goes back one screen. |

### Screens

| Screen | What is on it |
|---|---|
| Home | Lights and Aircon cards, each with a power button and two presets that follow the clock (Daylight, Evening, Day and Heat from 07:00; Night Light, Red, Sleep and Heat from 21:00). Tap a card for more. |
| Lights | Power button, four presets (Daylight lights the main light alone; Evening, Night Light and Red light both) and links to each light. |
| One light | Power button, plus Brightness, Warmth and Colour sliders. |
| Aircon | Power button, temperature +/- (18° to 30°), four presets (Day, Sleep, Heat, Fan; Fan also starts a 15-minute off timer), Mode & Fan and Off Timer. |
| Mode & Fan | Modes (Heat, Cool, Auto, Dry), fan speeds (Auto, Quiet, Low, Mid, High) and Send Again. |
| Off Timer | 30 min, 1, 2, 4, 6 or 8 hours, and Cancel Timer (available while the aircon is on). |

## Settings

Open Settings with BOOT or from the top of Home. Changes go back to normal at 21:00 and 07:00, and when the Mosaico is switched off or changes apps. Normal values live in [`app/ui.c`](app/ui.c).

| Setting | Normal value | Options |
|---|---|---|
| Brightness | 60% from 07:00, 25% from 21:00, 5% from midnight to 07:00 | Slider |
| Screen off after | 15 s | 15 s, 30 s, 1 min, 2 min |
| Vibration | On | On, Off |

## Developer details

### Simulator and emulator

`sim/` runs the same screens on a Mac against a fake Home Assistant (`sim/fake_ha.c`). See [Simulator](../README.md#simulator) and [Emulator](../README.md#emulator) in the main README for the commands.

### Code layout

| Path | Contents |
|---|---|
| [`app/`](app) | Screens (`ui.c`) and Home Assistant client (`home.c`, `http.c`). Runs on the Mosaico and in the simulator. |
| [`main/`](main) | Wi-Fi (`wifi.c`), sleep and buttons (`main.c`). |
| [`sim/`](sim) | Mac simulator, fake Home Assistant (`fake_ha.c`) and automated tests (`test.py`). |
| [`home_config.example.h`](home_config.example.h) | Made-up home config used by the simulator and emulator, and starting point for `home_config.h`. |
