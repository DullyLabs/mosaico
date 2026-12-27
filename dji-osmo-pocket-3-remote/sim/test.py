#!/usr/bin/env python3
"""Drives the Pocket 3 screens and checks what the camera was asked. Run: make && ./test.py [FOLDER for pictures]"""
import os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).parent
SHOTS = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else None
READY = "ble 7 0\nudp 4\nwait 250\n"
HOME_APP, POCKET3 = "tap 240 155\nwait 150\n", "tap 240 270\nwait 150\n"
TILTING = "boot\ntap 240 359\nwait 150\ntap 240 351\nwait 150\n"
DISCONNECT = "boot\ntap 356 434\n"
MENU = READY + "tap 66 364\nwait 150\n"
GIMBAL = READY + "boot\ntap 124 434\nwait 150\n"

PICTURE = READY + "picture\nwait 150\n"
# The intervalometer: its page from a photo's menu, 5 s and 100 picked there, back to the picture, and the shutter.
PHOTO_MENU = "mode photo\n" + MENU
INTERVAL = PHOTO_MENU + "tap 358 353\nwait 150\n"
FIVE, HUNDRED = "tap 417 162\nwait 150\n", "tap 63 402\nwait 150\n"
BACK = "tap 50 48\nwait 150\n"
ARMED = INTERVAL + FIVE + HUNDRED + BACK + BACK + "picture\nwait 150\n"
SHUT = "tap 414 364\nwait 150\n"
RUNNING = ARMED + SHUT
PICKED, STARTED = ["interval 5 0", "interval 5 100"], ["interval 5 0", "interval 5 100", "run starts"]

def track(x, y, w, h): return f"set 33 {x << 16 | y} {w << 16 | h}"

# name, script, and exactly what was asked (steering has its own checks)
TESTS = [
    ("looking", "ble 1 0\nwait 200\n", []),
    ("choosing", "ble 1 2\nwait 200\ntap 240 205\n", ["select 1"]),
    ("confirm", "ble 5 0\nwait 200\n", []),
    ("connecting", "ble 7 0\nwifi 1\nwait 200\n", []),
    ("wrong-band", "ble 9 0\nwait 8500\nble 7 0\nwifi 3\nwait 300\n", ["scan"] * 3),
    ("live", READY + "picture\nwait 200\n", []),
    ("live-empty", READY, []),
    ("battery-time", PICTURE + "drain -120 700\ntap 100 20\nwait 150\n", []),
    ("battery-until-full", PICTURE + "drain 90 400\ntap 100 20\nwait 150\n", []),
    ("battery-too-soon", PICTURE + "drain -120 60\ntap 100 20\nwait 150\n", []),
    ("battery-while-connecting", "ble 7 0\nwifi 1\ndrain -90 700\nwait 150\ntap 100 20\nwait 150\n", []),
    ("a tap on the battery tracks nothing", PICTURE + "tap 100 38\ntap 100 38\n", []),
    ("shutter", READY + "tap 414 364\n", ["shutter"]),
    ("recording", READY + "picture\nrecording 1\nwait 200\ntap 414 364\nwait 100\n", ["shutter"]),
    ("photo", READY + "picture\nmode photo\nsaid Photo taken\nwait 200\n", []),
    ("tilt-waits", READY + "picture\n" + TILTING + "tilt 0 0\nwait 200\n", ["tilt mode 1"]),
    ("tilt-tracks", READY + "picture\n" + TILTING + "tilt 1 1\nlimit 1\nwait 200\n", ["tilt mode 1"]),
    ("menu", MENU, []),
    ("menu-recording", "recording 1\n" + MENU + "tap 83 293\ntap 216 48\n", []),
    ("exposure while recording", "recording 1\n" + MENU + "tap 240 198\n", ["set 27 16 0"]),
    ("menu-photo", "mode photo\n" + MENU + "tap 142 48\n", ["set 22 1 0"]),
    ("menu-square", "mode photo\nsquare\n" + MENU, []),
    ("menu-portrait", "portrait 1\n" + MENU, []),
    ("menu-refused", MENU + "said The Pocket 3 refused\nwait 200\n", []),
    ("a square photo has no zoom to drag", "mode photo\nsquare\n" + MENU + "tap 240 130\nwait 150\n", ["set 27 16 0"]),
    ("to photo", MENU + "tap 216 48\n", ["set 22 5 0"]),
    ("to timelapse", MENU + "tap 364 48\n", ["set 22 2 0"]),
    ("to panorama", MENU + "tap 438 48\nwait 100\n", ["set 22 12 0"]),
    ("slow-motion-not-seen", MENU + "tap 290 48\nwait 100\n", []),
    ("to slow motion once the camera has shown it", "slowed\n" + MENU + "tap 290 48\n", ["set 22 0 0"]),
    ("the mode it is in is not sent again", MENU + "tap 142 48\nwait 100\n", []),
    ("menu-slow", "mic 0\nmode slow\n" + MENU, []),
    ("menu-slow-240", "mode slow\nspeed 10 8\n" + MENU + "tap 380 266\nwait 150\n", []),
    ("slow-no-color", "mode slow\nspeed 10 8\n" + MENU, []),
    ("slow size", "mode slow\nspeed 10 8\n" + MENU + "tap 100 246\nwait 150\ntap 80 160\nwait 200\n", ["set 20 16 7"]),
    ("slow rate", "mode slow\n" + MENU + "tap 240 246\nwait 150\ntap 240 160\nwait 200\n", ["set 20 16 10"]),
    ("slow color", "mode slow\n" + MENU + "tap 397 246\nwait 150\ntap 240 160\n", ["set 28 60 0"]),
    ("menu-timelapse", "mode timelapse\n" + MENU, []),
    ("menu-timelapse-long", "mode timelapse\nlapse 5 0\n" + MENU + "tap 240 246\n", []),
    ("menu-panorama", "mode panorama\n" + MENU, []),
    ("panorama-shapes", "mode panorama\n" + MENU + "tap 240 246\nwait 150\n", []),
    ("panorama shape", "mode panorama\n" + MENU + "tap 240 246\nwait 150\ntap 240 160\n", ["set 38 7 0"]),
    ("only exposure slides in a panorama", "mic 3\nmode panorama\n" + MENU + "tap 460 130\nwait 200\n", ["set 27 19 0"]),
    ("live-slow", "mic 0\ncard 5000\nmode slow\n" + PICTURE + "tap 414 446\nwait 100\n", ["set 35 1 0"]),
    ("live-timelapse", "mic 0\ncard 5000\nmode timelapse\n" + PICTURE + "tap 414 446\ntap 414 364\nwait 100\n", ["shutter"]),
    ("live-timelapse-recording", "mode timelapse\nrecording 1\nrecorded 65\n" + PICTURE + "tap 414 364\nwait 100\n", ["shutter"]),
    ("live-panorama", "mode panorama\n" + PICTURE + "tap 414 364\nwait 100\n", ["shutter"]),
    ("live-panorama-taking", "mode panorama\ntaking 1\n" + PICTURE + "tap 32 212\ntap 448 212\nai\nwait 100\n", []),
    ("a slow size keeps to 120 fps where it can", "mode slow\nspeed 16 10\n" + MENU + "tap 100 246\nwait 150\ntap 397 160\nwait 200\n", ["set 20 10 7"]),
    ("no tracking in slow motion", "mode slow\n" + PICTURE + "tap 240 143\nwait 100\n", []),
    ("no tracking in a panorama", "mode panorama\n" + PICTURE + "press 100 64\nmove 188 162\nrelease\nwait 100\n", []),
    ("holding AI goes from slow motion to photo", "mode slow\n" + READY + "ai\n", ["set 22 5 0"]),
    ("the menu follows the camera to another mode", MENU + "mode panorama\nwait 250\ntap 240 246\nwait 150\ntap 80 160\n", ["set 38 5 0"]),
    ("zoom to the end", MENU + "tap 460 130\nwait 200\n", ["set 21 434 0"]),
    ("zoom in portrait", "portrait 1\n" + MENU + "tap 460 130\nwait 200\n", ["set 21 434 0"]),
    ("exposure to the end", MENU + "tap 460 198\nwait 200\n", ["set 27 19 0"]),
    ("a drag sets each exposure once", MENU + "press 240 198\nmove 250 198\nmove 300 198\nmove 310 198\nrelease\nwait 200\n", ["set 27 16 0", "set 27 17 0"]),
    ("sizes", MENU + "tap 83 293\nwait 150\n", []),
    ("size", MENU + "tap 83 293\nwait 150\ntap 80 160\nwait 200\n", ["set 20 10 3"]),
    ("square size", MENU + "tap 83 293\nwait 150\ntap 80 280\nwait 200\n", ["set 20 105 3"]),
    ("portrait-sizes", "portrait 1\n" + MENU + "tap 83 293\nwait 150\n", []),
    ("portrait size", "portrait 1\n" + MENU + "tap 83 293\nwait 150\ntap 80 160\nwait 200\n", ["set 20 66 3"]),
    ("speeds", MENU + "tap 240 293\nwait 150\n", []),
    ("speed", MENU + "tap 240 293\nwait 150\ntap 400 280\nwait 200\n", ["set 20 16 6"]),
    ("colors", MENU + "tap 397 293\nwait 150\n", []),
    ("color", MENU + "tap 397 293\nwait 150\ntap 397 160\n", ["set 28 61 0"]),
    ("the menu follows a mode changed under a finger", MENU + "press 240 130\nsquare\nmode photo\nwait 200\nrelease\nwait 200\ntap 240 130\n", ["set 21 326 0", "set 27 16 0"]),
    ("brightness is kept when BOOT cuts the drag short", READY + "boot\npress 240 134\nmove 100 134\nmove 20 134\nboot\nrelease\n", ["remember brightness 5"]),
    ("shapes", "mode photo\n" + MENU + "tap 83 293\nwait 150\ntap 240 160\n", ["set 23 0 3"]),
    ("files", "mode photo\n" + MENU + "tap 358 272\nwait 150\ntap 240 160\n", ["set 24 2 0"]),
    ("timer", "mode photo\n" + MENU + "tap 122 353\nwait 150\ntap 240 160\n", ["set 29 3 0"]),
    ("interval-off", INTERVAL, []),
    ("interval-5s-100", INTERVAL + FIVE + HUNDRED, PICKED),
    ("menu-interval", INTERVAL + FIVE + HUNDRED + BACK, PICKED),
    ("interval-longest", INTERVAL + "tap 417 230\nwait 150\ntap 417 402\nwait 150\n", ["interval 300 0", "interval 300 1000"]),
    ("interval in a square photo", "mode photo\nsquare\n" + MENU + "tap 358 320\nwait 150\ntap 181 162\n", ["interval 1 0"]),
    ("armed", ARMED, PICKED),
    ("off takes one photo", INTERVAL + "tap 181 334\nwait 150\n" + BACK + BACK + SHUT, ["interval 0 10", "shutter"]),
    ("running", RUNNING + "taken 12\nwait 150\n", STARTED),
    ("running-long", INTERVAL + FIVE + "tap 417 402\nwait 150\n" + BACK + BACK + "picture\nbutton\ntaken 999\nwait 150\n", ["interval 5 0", "interval 5 1000", "run starts"]),
    ("running-no-limit", INTERVAL + FIVE + BACK + BACK + "picture\nbutton\ntaken 7\nwait 150\n", ["interval 5 0", "run starts"]),
    ("the shutter stops a run", RUNNING + SHUT + SHUT, STARTED + ["run stops", "run starts"]),
    ("AI starts and stops a run", ARMED + "button\nbutton\n", STARTED + ["run stops"]),
    ("armed leaves video's shutter", ARMED + "mode video\nwait 150\n" + SHUT, PICKED + ["shutter"]),
    ("an interval turns the camera's timer off", PHOTO_MENU + "tap 122 353\nwait 150\ntap 240 160\nwait 150\ntap 358 353\nwait 150\n" + FIVE, ["set 29 3 0", "set 29 0 0", "interval 5 0"]),
    ("a timer turns the interval off", INTERVAL + FIVE + BACK + "tap 122 353\nwait 150\ntap 240 160\nwait 150\n", ["interval 5 0", "set 29 3 0", "interval 0 0"]),
    ("timer Off keeps the interval", INTERVAL + FIVE + BACK + "tap 122 353\nwait 150\ntap 83 160\nwait 150\n", ["interval 5 0", "set 29 0 0"]),
    ("menu-running", RUNNING + "tap 66 364\nwait 150\ntap 216 48\ntap 142 48\ntap 122 272\ntap 358 272\ntap 122 353\ntap 358 353\nwait 150\n", STARTED),
    ("exposure, zoom and center during a run", RUNNING + "tap 66 364\nwait 150\ntap 240 198\nwait 100\ntap 460 130\nwait 150\ntap 122 434\n", STARTED + ["set 27 16 0", "set 21 434 0", "center"]),
    ("holding AI keeps the mode during a run", RUNNING + "ai\nwait 100\n", STARTED),
    ("AI on the interval page starts from there", INTERVAL + FIVE + "button\nwait 250\ntap 122 434\n", ["interval 5 0", "run starts", "center"]),
    ("disconnecting ends a run", RUNNING + DISCONNECT, STARTED + ["run stops", "disconnect"]),
    ("switching apps ends a run", RUNNING + "hold\n" + HOME_APP + "wait 600\n", STARTED + ["run stops", "disconnect", "switch app 0", "scan"]),
    ("a lost link keeps the run", RUNNING + "udp 5\nwait 2600\n" + READY + SHUT, STARTED + ["disconnect", "scan", "run stops"]),
    ("gimbal", GIMBAL, []),
    ("tilt lock", GIMBAL + "tap 240 160\n", ["set 31 1 0"]),
    ("FPV", GIMBAL + "tap 397 160\n", ["set 30 2 0"]),
    ("gimbal-while-recording", "recording 1\n" + GIMBAL + "tap 397 160\n", []),
    ("gimbal speed while recording", "recording 1\n" + GIMBAL + "tap 80 280\n", ["set 32 0 0"]),
    ("no gimbal without a camera", "ble 1 0\nwait 200\nboot\ntap 124 434\n", []),
    ("exposure-below", "exposure 8\n" + MENU, []),
    ("time-left", "card 5000\n" + READY + "picture\nwait 200\n", []),
    ("time-recording", "card 7300\nrecorded 754\nrecording 1\n" + READY + "picture\ntrack 420 480 180 320\nwait 200\n", []),
    ("time-short", "portrait 1\ncard 200\n" + READY + "picture\nwait 200\n", []),
    ("a tap tracks what is under it", PICTURE + "tap 240 143\n", [track(499, 499, 186, 332)]),
    ("a tap in the corner stays on the picture", PICTURE + "tap 66 46\n", [track(93, 166, 186, 332)]),
    ("tracks-a-box", PICTURE + "press 100 64\nmove 150 100\nmove 188 162\nrelease\nwait 50\n", [track(227, 348, 250, 494)]),
    ("a box may end off the picture", PICTURE + "press 380 200\nmove 430 230\nmove 470 300\nrelease\n", [track(948, 893, 102, 212)]),
    ("tracks in portrait", "portrait 1\n" + PICTURE + "tap 240 143\n", [track(508, 502, 332, 186)]),
    ("the black beside a portrait picture tracks nothing", "portrait 1\n" + PICTURE + "tap 100 143\n", []),
    ("tracking", PICTURE + "track 700 500 200 300\nwait 150\n", []),
    ("tracks another", PICTURE + "track 700 500 200 300\nwait 150\ntap 240 143\n", [track(499, 499, 186, 332)]),
    ("stops tracking", PICTURE + "track 700 500 200 300\nwait 150\ntap 32 78\nwait 150\ntap 32 78\n", ["stop tracking"]),
    ("tracks while recording", "recording 1\n" + PICTURE + "tap 240 143\n", [track(499, 499, 186, 332)]),
    ("the joystick takes over", PICTURE + "track 700 500 200 300\nwait 150\npress 240 362\nmove 300 362\nrelease\n", ["stop tracking"]),
    ("stops tracking while something else is under way", "recording 1\n" + PICTURE + "track 700 500 200 300\nwait 150\ntap 32 78\n", ["stop tracking"]),
    ("an old picture tracks nothing", PICTURE + "wait 3200\ntap 240 143\n", []),
    ("time-plenty", "card 200000\n" + READY + "picture\nwait 200\n", []),
    ("no picture, nothing to track", READY + "tap 240 143\n", []),
    ("center beside the picture", READY + "picture\nwait 150\ntap 32 212\nwait 100\n", ["center"]),
    ("turn beside the picture", READY + "picture\nwait 150\ntap 448 212\nwait 100\n", ["turn 180"]),
    ("everything beside the picture", "mic 0\ncard 14216\n" + PICTURE + "track 500 500 200 300\nwait 150\n", []),
    ("everything while recording", "mic 0\nportrait 1\ncard 14216\n" + PICTURE + "recording 1\nrecorded 754\nwait 150\ntap 414 446\nwait 100\n", []),
    ("mutes", "mic 0\n" + PICTURE + "tap 414 446\nwait 150\n", ["set 35 1 0"]),
    ("muted", "mic 0\nmuted\n" + PICTURE, []),
    ("and unmutes", "mic 0\nmuted\n" + PICTURE + "tap 414 446\nwait 150\n", ["set 35 0 0"]),
    ("no microphone button for a photo", "mic 0\nmode photo\n" + PICTURE + "tap 414 446\nwait 150\n", []),
    ("microphone", "mic 3\n" + MENU, []),
    ("quieter", "mic 3\n" + MENU + "tap 10 266\nwait 150\n", ["set 34 0 0"]),
    ("louder", "mic 0\n" + MENU + "press 240 266\nmove 257 266\nmove 290 266\nrelease\nwait 150\n", ["set 34 12 0", "set 34 13 0", "set 34 15 0"]),
    ("microphone-recording", "recording 1\nmic 3\n" + MENU + "tap 470 266\n", []),
    ("microphone-muted", "mic 3\nmuted\n" + MENU, []),
    ("a photo has no sound", "mic 3\nmode photo\n" + MENU + "tap 83 415\n", ["center"]),
    ("the menu below the microphone", "mic 3\n" + MENU + "tap 83 434\n", ["center"]),
    ("center", MENU + "tap 83 415\n", ["center"]),
    ("turn", MENU + "tap 360 415\n", ["turn 180"]),
    ("settings", READY + "boot\n", []),
    ("settings-dimmed", READY + "boot\npress 240 134\nmove 100 134\nmove 20 134\nrelease\nwait 100\n", ["remember brightness 5"]),
    ("brightest", READY + "boot\ntap 470 134\n", ["remember brightness 100"]),
    ("joystick speed", READY + "boot\ntap 470 209\nwait 100\n", ["remember stick_speed 100"]),
    ("joystick speed is kept when BOOT cuts the drag short", READY + "boot\npress 240 209\nmove 100 209\nmove 20 209\nboot\nrelease\n", ["remember stick_speed 10"]),
    ("BOOT again closes Settings", READY + "boot\nboot\ntap 414 364\n", ["shutter"]),
    ("Settings goes back to the menu", MENU + "boot\ntap 50 48\nwait 150\ntap 83 415\n", ["center"]),
    ("Settings before connecting", "ble 1 2\nwait 200\nboot\ntap 356 434\ntap 50 48\nwait 150\ntap 240 205\n", ["select 1"]),
    ("Settings stays when the camera connects", "ble 1 0\nwait 200\nboot\n" + READY + "tap 50 48\nwait 150\ntap 414 364\n", ["shutter"]),
    ("holds", READY + "boot\ntap 240 284\nwait 150\n", []),
    ("holding AI changes modes", READY + "ai\n", ["set 22 5 0"]),
    ("and back to video", "mode photo\n" + READY + "ai\n", ["set 22 1 0"]),
    ("held-ai-while-recording", "recording 1\n" + READY + "ai\nwait 100\n", []),
    ("holding AI does nothing without a camera", "ble 1 0\nwait 200\nai\n", []),
    ("holding AI turns around", READY + "boot\ntap 240 284\nwait 150\ntap 240 209\nwait 150\nai\n", ["remember hold_ai 1", "turn 180"]),
    ("holding AI changes the steering", READY + "boot\ntap 240 284\nwait 150\ntap 240 359\nwait 150\nai\nwait 200\nai\n", ["remember hold_ai 3", "tilt mode 1", "tilt mode 0"]),
    ("steers", READY + "boot\ntap 240 359\nwait 150\n", []),
    ("apps over Settings", READY + "boot\nhold\n" + POCKET3 + "tap 50 48\nwait 150\ntap 414 364\n", ["shutter"]),
    ("Settings from the apps", MENU + "hold\nboot\ntap 50 48\nwait 150\ntap 83 415\n", ["center"]),
    ("disconnected", MENU + DISCONNECT + "wait 3000\n", ["disconnect"]),
    ("connects again when told", MENU + DISCONNECT + "wait 300\ntap 120 430\nwait 300\n", ["disconnect", "scan"]),
    ("apps", READY + "hold\n", []),
    ("apps-switching", MENU + "hold\n" + HOME_APP, ["disconnect"]),
    ("apps-not-installed", MENU + "hold\n" + HOME_APP + "wait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("apps before connecting", "ble 1 2\nwait 200\nhold\n" + HOME_APP, ["switch app 0"]),
    ("no way back while switching", MENU + "hold\n" + HOME_APP + POCKET3 + "tap 83 415\nwait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("apps back to the picture", READY + "hold\n" + POCKET3 + "tap 414 364\n", ["shutter"]),
    ("apps back to the menu", MENU + "hold\n" + POCKET3 + "tap 83 415\n", ["center"]),
    ("apps back by swipe", MENU + "hold\npress 60 420\nmove 160 420\nmove 230 420\nmove 300 420\nrelease\nwait 200\ntap 83 415\n", ["center"]),
    ("the list stays when the camera connects", "ble 1 0\nwait 200\nhold\n" + READY + HOME_APP + "wait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("and goes back to the picture", "ble 1 0\nwait 200\nhold\n" + READY + POCKET3 + "tap 414 364\n", ["shutter"]),
    ("the list stays when the camera drops", MENU + "hold\nudp 0\nble 1 2\nwait 250\n" + HOME_APP, ["switch app 0"]),
    ("and goes back to connecting", MENU + "hold\nudp 0\nble 1 2\nwait 250\n" + POCKET3 + "tap 240 205\n", ["select 1"]),
    ("swipe back is no tap", MENU + "press 60 434\nmove 100 434\nmove 160 434\nmove 230 434\nmove 300 434\nrelease\nwait 200\ntap 414 364\n", ["shutter"]),
    ("a lost link connects again by itself", READY + "udp 5\nwait 2600\n", ["disconnect", "scan"]),
    ("gives-up", "ble 9 0\nwait 8500\n", ["scan"] * 3),
]


def run(script, shot=None, **saved):
    out = subprocess.run([HERE / "build/sim"], input=script + (f"shot {shot}\n" if shot else ""), capture_output=True, text=True, timeout=60, env=os.environ | saved)
    assert out.returncode == 0, out.stdout + out.stderr
    return out.stdout.splitlines()


def check(test):
    name, script, asked = test
    lines = run(script, SHOTS and SHOTS / f"{name.replace(' ', '-')}.png")
    got = [line for line in lines if not line.startswith(("shot", "steer"))]
    hidden = [line for line in lines if "HIDDEN" in line]
    return None if got == asked and not hidden else f"{name}: asked {got}, not {asked} {hidden}"


def steering():
    """The stick follows the finger from where it landed, stops at its edge, and lets go on release, on a second page and when the link drops."""
    problems = []
    def steers(script, **saved): return [tuple(line.split()[1:]) for line in run(script, **saved) if line.startswith("steer")]
    push = READY + "press 240 362\nmove 300 362\nmove 470 362\nrelease\n"
    if (slow := steers(push))[-2][0] != "0.38": problems.append(f"the first top speed: {slow}")
    if (slower := steers(push, stick_speed="10"))[-2][0] != "0.21": problems.append(f"the lowest top speed: {slower}")
    pushed = steers(push, stick_speed="100")
    if pushed[0] != ("0.00", "0.00", "on") or pushed[-2][0] != "1.00" or pushed[-1] != ("0.00", "0.00", "off"): problems.append(f"push right: {pushed}")
    up = steers(READY + "press 240 362\nmove 240 270\nrelease\n", stick_speed="100")
    if not any(y == "1.00" for _, y, _ in up): problems.append(f"push up: {up}")
    corner = steers(READY + "press 170 430\nmove 150 410\nmove 120 380\nrelease\n")
    if corner[0] != ("0.00", "0.00", "on") or any(float(x) > 0 or float(y) < 0 for x, y, _ in corner) or corner[-2][:2] == ("0.00", "0.00"): problems.append(f"up and left from the lower left: {corner}")
    tap = steers(READY + "tap 160 440\n")
    if any(line[:2] != ("0.00", "0.00") for line in tap): problems.append(f"a tap steers: {tap}")
    twice = steers(READY + "boot\ntap 240 284\nwait 150\ntap 240 359\nwait 150\ntap 50 48\nwait 150\npress 240 362\nmove 300 300\nai\nrelease\nwait 100\npress 250 400\nwait 100\nai\nwait 300\nrelease\n")
    off = next(i for i, line in enumerate(twice) if line[2] == "off")
    if any(line[2] == "on" and line[:2] != ("0.00", "0.00") for line in twice[off:]): problems.append(f"steers by itself after tilting: {twice}")
    lost = steers(READY + "press 240 362\nmove 300 362\nudp 5\nwait 300\n")
    if lost[-1][2] != "off": problems.append(f"link lost while steering: {lost}")
    tilt = steers(READY + TILTING + "press 240 362\nmove 300 362\nrelease\n")
    if any(line[2] == "on" for line in tilt): problems.append(f"steers in tilt mode: {tilt}")
    held = steers(READY + "press 240 362\nmove 300 300\nhold\nmove 300 280\nwait 100\nrelease\n")
    if held[-1] != ("0.00", "0.00", "off") or [line[2] for line in held].count("off") != 1: problems.append(f"apps while steering: {held}")
    turning = steers("mode panorama\ntaking 1\n" + READY + "press 240 362\nmove 300 300\nrelease\n")
    if any(line[2] == "on" for line in turning): problems.append(f"steers during a panorama: {turning}")
    cut = steers("mode panorama\n" + READY + "press 240 362\nmove 300 300\ntaking 1\nwait 250\nmove 300 280\nrelease\n")
    if (off := [line[2] for line in cut].index("off")) and any(line[2] == "on" for line in cut[off:]): problems.append(f"a panorama does not stop the joystick: {cut}")
    under = [line for line in run(READY + "press 240 362\nmove 300 280\nhold\nwait 100\nrelease\nwait 100\n" + HOME_APP + "wait 600\n") if "steer" not in line]
    if under != ["disconnect", "switch app 0", "scan"]: problems.append(f"the steering finger closed the list: {under}")
    timed = "ble 2 0\nwait 1300\nble 7 0\nwait 250\nudp 4\nwait 250\n"
    usual = {"took0": "5", "took1": "22"}
    if (first := run(timed)) != ["remember took0 2", "remember took_next 1"]: problems.append(f"the first connection's time: {first}")
    if (last := run(timed, took_next="4")) != ["remember took4 2", "remember took_next 0"]: problems.append(f"the fifth one's time: {last}")
    if (asked := run("ble 2 0\nwait 250\nble 5 0\nwait 250\nble 7 0\nwait 250\nudp 4\nwait 250\n")): problems.append(f"timed a wait for a tap on the camera: {asked}")
    if (missed := run("ble 2 0\nwait 250\nble 9 0\nwait 250\n")) and any("took" in line for line in missed): problems.append(f"timed a failure: {missed}")
    if SHOTS:
        run("ble 2 0\nwait 1200\n", SHOTS / "counting-down.png", **usual)
        run("ble 7 0\nwait 1200\n", SHOTS / "longer-than-usual.png", took0="1")
        run("ble 5 0\nwait 250\nble 7 0\nwait 250\n", SHOTS / "connecting-after-the-tap.png", **usual)
    waiting = run(RUNNING + "udp 0\nble 9 0\nwait 11000\n")
    if waiting.count("scan") < 4: problems.append(f"gave up on a run's camera: {waiting}")
    gone = run(READY + "ai\n", hold_ai="4")
    if gone != ["set 22 5 0"]: problems.append(f"a saved Hold AI choice that no longer exists: {gone}")
    return problems


if SHOTS: SHOTS.mkdir(parents=True, exist_ok=True)
with ThreadPoolExecutor(6) as pool:
    stick = pool.submit(steering)
    problems = [p for p in pool.map(check, TESTS) if p] + stick.result()
protocol = subprocess.run([HERE / "build/protocol"], capture_output=True, text=True)
print(protocol.stdout, end="")
print(*problems, f"{len(TESTS) + 19} screen checks, {len(problems)} failed", sep="\n")
sys.exit(bool(problems) or protocol.returncode)
