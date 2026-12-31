#!/usr/bin/env python3
"""Every screen and gesture against a pretend Mac: ./test.py [folder for the pictures]"""
import os, subprocess, sys
from pathlib import Path
HERE = Path(__file__).parent
SHOTS = Path(sys.argv[1] if len(sys.argv) > 1 else HERE / "build/shots").resolve()
SHOTS.mkdir(parents=True, exist_ok=True)
failed = 0

def check(name, script, wanted, **saved):
    """`wanted` is everything it did, but for the buzzes."""
    global failed
    lines = "\n".join(line.replace("shot ", f"shot {SHOTS}/") for line in script.split("; "))
    ran = subprocess.run([HERE / "build/sim"], input=lines + "\n", text=True, capture_output=True, timeout=60, env=os.environ | {k: str(v) for k, v in saved.items()})
    out = [line for line in ran.stdout.splitlines() if line != "buzz" and (not line.startswith("shot ") or "HIDDEN" in line)]
    good = not ran.returncode and out == wanted
    failed += not good
    print("ok  " if good else "FAIL", name, "" if good else f"\n  exit {ran.returncode}, wanted {wanted}, got {out} {ran.stderr}")

DOWN, UP, RIGHT = "mouse 1 0 0 0 0", "mouse 0 0 0 0 0", "mouse 2 0 0 0 0"
check("the trackpad", "shot trackpad.png", [])
check("not paired yet", "mac new; shot pair.png; tap 240 230; tap 100 430", [])
check("away", "mac away; shot connecting.png; press 100 200; move 200 200; release; mac ready; wait 50", [])
check("a tap clicks", "tap 240 230", [DOWN, UP])
check("two taps click twice", "tap 240 230; tap 240 230", [DOWN, UP] * 2)
check("a long press does not", "press 240 230; wait 400; release", [])
check("a finger moves the pointer, and does not click", "press 200 200; move 210 200; move 220 195; release", ["mouse 0 20 -10 0 0"])
check("slower", "press 200 200; move 210 200; move 220 195; release", ["mouse 0 10 -5 0 0"], speed=1)
check("a shaky finger still taps", "press 200 200; move 203 202; release", [DOWN, UP])
check("over the edge of the pad it still moves", "press 200 350; move 200 362; move 200 420; release", ["mouse 0 0 116 0 0"])
check("the left button", "press 100 430; shot left.png; wait 500; release", [DOWN, UP])
check("the right button", "press 400 430; release", [RIGHT, UP])
check("held, the other finger drags", "press 100 430; second 200 200; second 210 200; second 230 200; second up; release", [DOWN, "mouse 1 40 0 0 0", UP])
check("two fingers scroll, the content follows them", "press 200 200; second 300 200; move 200 210; second 300 210; move 200 242; second 300 242; release; second up", ["mouse 0 0 0 -1 0"] * 2)
check("and sideways", "press 200 200; second 300 200; move 210 200; second 310 200; move 242 200; second 342 200; release; second up", ["mouse 0 0 0 0 1"] * 2)
check("the finger that leaves last moves nothing", "press 200 200; second 300 200; release; second 310 200; second 350 200; second up", [])
check("and the next one does", "press 200 200; second 300 200; release; second up; press 200 200; move 210 200; move 220 200; release", ["mouse 0 20 0 0 0"])
check("dictate follows the finger", "press 100 50; shot dictate.png; wait 900; release", ["dictate 1", "dictate 0"])
check("while Bluetooth is busy nothing is lost", "press 200 200; move 210 200; busy 20; move 220 200; move 230 200; wait 50; release", ["mouse 0 40 0 0 0"])
check("nor is letting go", "press 100 430; busy 10; release", [DOWN, UP])
check("BOOT lets go of a button", "press 100 430; boot; release", [DOWN, UP])
check("a finger left from Settings does nothing until it is lifted", "boot; press 60 440; move 160 440; move 230 440; move 300 440; wait 300; move 400 430; release; tap 240 230", [DOWN, UP])
check("Settings", "boot; shot settings.png; tap 180 280; tap 400 410; tap 460 166; shot settings-set.png; boot; press 200 200; move 210 200; move 220 200; release",
      ["remember off 30", "remember speed 3", "remember brightness 100", "mouse 0 30 0 0 0"])
check("back by the arrow", "boot; tap 50 48; tap 240 230", [DOWN, UP])
check("the battery is no part of the trackpad", "tap 400 20; shot battery.png", [])
check("another app", "apps; shot apps.png; tap 240 155", ["switch app 0"])
check("the list back to here", "apps; tap 240 350; tap 240 230", [DOWN, UP])
sys.exit(bool(failed))
