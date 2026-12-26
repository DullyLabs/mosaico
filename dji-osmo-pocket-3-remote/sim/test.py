#!/usr/bin/env python3
"""Drives the Pocket 3 screens and checks what the camera was asked. Run: make && ./test.py [FOLDER for pictures]"""
import subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).parent
SHOTS = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else None
READY = "ble 7 0\nudp 4\nwait 250\n"
HOME_APP, POCKET3 = "tap 240 155\nwait 150\n", "tap 240 270\nwait 150\n"
MENU = READY + "tap 66 364\nwait 150\n"

# name, script, and exactly what was asked (steering has its own checks)
TESTS = [
    ("looking", "ble 1 0\nwait 200\n", []),
    ("choosing", "ble 1 2\nwait 200\ntap 240 205\n", ["select 1"]),
    ("confirm", "ble 5 0\nwait 200\n", []),
    ("connecting", "ble 7 0\nwifi 1\nwait 200\n", []),
    ("wrong-band", "ble 9 0\nwait 8500\nble 7 0\nwifi 3\nwait 300\n", ["scan"] * 3),
    ("live", READY + "picture\nwait 200\n", []),
    ("live-empty", READY, []),
    ("shutter", READY + "tap 414 364\n", ["shutter"]),
    ("recording", READY + "picture\nrecording 1\nwait 200\ntap 414 364\nwait 100\n", ["shutter"]),
    ("photo", READY + "picture\nmode photo\nsaid Photo taken\nwait 200\n", []),
    ("tilt-waits", READY + "picture\ntap 66 364\nwait 150\ntap 400 358\ntilt 0 0\nwait 200\n", ["tilt mode 1"]),
    ("tilt-tracks", READY + "picture\ntap 66 364\nwait 150\ntap 400 358\ntilt 1 1\nlimit 1\nwait 200\n", ["tilt mode 1"]),
    ("menu", MENU, []),
    ("menu-recording", "recording 1\n" + MENU + "tap 120 280\ntap 360 132\n", []),
    ("menu-photo", "mode photo\n" + MENU + "tap 120 132\n", ["set 22 1 0"]),
    ("to photo", MENU + "tap 360 132\n", ["set 22 5 0"]),
    ("zoom to the end", MENU + "tap 460 204\nwait 200\n", ["set 21 434 0"]),
    ("sizes", MENU + "tap 120 280\nwait 150\n", []),
    ("size", MENU + "tap 120 280\nwait 150\ntap 80 160\nwait 200\n", ["set 20 10 3"]),
    ("speeds", MENU + "tap 360 280\nwait 150\n", []),
    ("speed", MENU + "tap 360 280\nwait 150\ntap 400 280\nwait 200\n", ["set 20 16 6"]),
    ("shapes", "mode photo\n" + MENU + "tap 120 280\nwait 150\ntap 240 160\n", ["set 23 0 3"]),
    ("files", "mode photo\n" + MENU + "tap 360 280\nwait 150\ntap 240 160\n", ["set 24 2 0"]),
    ("center", MENU + "tap 80 358\n", ["center"]),
    ("turn", MENU + "tap 240 358\n", ["turn 180"]),
    ("disconnected", MENU + "tap 120 434\nwait 3000\n", ["disconnect"]),
    ("connects again when told", MENU + "tap 120 434\nwait 300\ntap 120 430\nwait 300\n", ["disconnect", "scan"]),
    ("apps", READY + "hold\n", []),
    ("apps-switching", MENU + "hold\n" + HOME_APP, ["disconnect"]),
    ("apps-not-installed", MENU + "hold\n" + HOME_APP + "wait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("apps before connecting", "ble 1 2\nwait 200\nhold\n" + HOME_APP + "wait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("no way back while switching", MENU + "hold\n" + HOME_APP + POCKET3 + "tap 80 358\nwait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("apps back to the picture", READY + "hold\n" + POCKET3 + "tap 414 364\n", ["shutter"]),
    ("apps back to the menu", MENU + "hold\n" + POCKET3 + "tap 80 358\n", ["center"]),
    ("apps back by swipe", MENU + "hold\npress 60 420\nmove 160 420\nmove 230 420\nmove 300 420\nrelease\nwait 200\ntap 80 358\n", ["center"]),
    ("the list stays when the camera connects", "ble 1 0\nwait 200\nhold\n" + READY + HOME_APP + "wait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("and goes back to the picture", "ble 1 0\nwait 200\nhold\n" + READY + POCKET3 + "tap 414 364\n", ["shutter"]),
    ("the list stays when the camera drops", MENU + "hold\nudp 0\nble 1 2\nwait 250\n" + HOME_APP + "wait 600\n", ["disconnect", "switch app 0", "scan"]),
    ("and goes back to connecting", MENU + "hold\nudp 0\nble 1 2\nwait 250\n" + POCKET3 + "tap 240 205\n", ["select 1"]),
    ("swipe back is no tap", MENU + "press 60 358\nmove 100 358\nmove 160 358\nmove 230 358\nmove 300 358\nrelease\nwait 200\ntap 414 364\n", ["shutter"]),
    ("a lost link connects again by itself", READY + "udp 5\nwait 2600\n", ["disconnect", "scan"]),
    ("gives-up", "ble 9 0\nwait 8500\n", ["scan"] * 3),
]


def run(script, shot=None):
    out = subprocess.run([HERE / "build/sim"], input=script + (f"shot {shot}\n" if shot else ""), capture_output=True, text=True, timeout=60)
    assert out.returncode == 0, out.stdout + out.stderr
    return out.stdout.splitlines()


def check(test):
    name, script, asked = test
    lines = run(script, SHOTS and SHOTS / f"{name.replace(' ', '-')}.png")
    got = [line for line in lines if not line.startswith(("shot", "steer"))]
    hidden = [line for line in lines if "HIDDEN" in line]
    return None if got == asked and not hidden else f"{name}: asked {got}, not {asked} {hidden}"


def steering():
    """The stick follows the finger, stops at its edge, and lets go on release, on a second page and when the link drops."""
    problems = []
    def steers(script): return [tuple(line.split()[1:]) for line in run(script) if line.startswith("steer")]
    pushed = steers(READY + "press 240 362\nmove 300 362\nmove 470 362\nrelease\n")
    if pushed[0] != ("0.00", "0.00", "on") or pushed[-2][0] != "1.00" or pushed[-1] != ("0.00", "0.00", "off"): problems.append(f"push right: {pushed}")
    up = steers(READY + "press 240 362\nmove 240 270\nrelease\n")
    if not any(y == "1.00" for _, y, _ in up): problems.append(f"push up: {up}")
    lost = steers(READY + "press 240 362\nmove 300 362\nudp 5\nwait 300\n")
    if lost[-1][2] != "off": problems.append(f"link lost while steering: {lost}")
    tilt = steers(READY + "tap 66 364\nwait 150\ntap 400 358\nwait 200\npress 240 362\nmove 300 362\nrelease\n")
    if any(line[2] == "on" for line in tilt): problems.append(f"steers in tilt mode: {tilt}")
    held = steers(READY + "press 240 362\nmove 300 300\nhold\nmove 300 280\nwait 100\nrelease\n")
    if held[-1] != ("0.00", "0.00", "off") or [line[2] for line in held].count("off") != 1: problems.append(f"apps while steering: {held}")
    under = [line for line in run(READY + "press 240 362\nmove 300 280\nhold\nwait 100\nrelease\nwait 100\n" + HOME_APP + "wait 600\n") if "steer" not in line]
    if under != ["disconnect", "switch app 0", "scan"]: problems.append(f"the steering finger closed the list: {under}")
    return problems


if SHOTS: SHOTS.mkdir(parents=True, exist_ok=True)
with ThreadPoolExecutor(6) as pool:
    stick = pool.submit(steering)
    problems = [p for p in pool.map(check, TESTS) if p] + stick.result()
protocol = subprocess.run([HERE / "build/protocol"], capture_output=True, text=True)
print(protocol.stdout, end="")
print(*problems, f"{len(TESTS) + 6} screen checks, {len(problems)} failed", sep="\n")
sys.exit(bool(problems) or protocol.returncode)
