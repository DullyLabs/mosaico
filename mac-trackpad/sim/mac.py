#!/usr/bin/env python3
"""Runs the built trackpad on Espressif's emulator against fake_mac.py: pairing, what the Mac gets, coming back, the screen's sleep and switching apps.

./mac.py EMULATOR-FOLDER [PICTURES-FOLDER]   as ../../common/sim/board.py, with BUMBLE_PYTHON a Python that has Google's bumble."""
import os, re, signal, socket, subprocess, sys, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "common/sim"))
import board

with socket.create_server(("127.0.0.1", 0)) as free: BLUETOOTH = free.getsockname()[1]
OPTIONS = ["--wifi-ssid", "emulator", "--wifi-password", "", "--ble-hci", f"tcp:127.0.0.1:{BLUETOOTH}"]


class Mac:
    def __enter__(self):
        self.said = []
        self.run = subprocess.Popen([os.environ["BUMBLE_PYTHON"], "-u", HERE / "fake_mac.py", str(BLUETOOTH)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        threading.Thread(target=lambda: [self.said.append(line.strip()) for line in self.run.stdout], daemon=True).start()
        return self
    def __exit__(self, *_): self.run.kill()
    def hears(self, words, seconds=20):
        """Whether it said a line that starts so, and forgets the lines up to it."""
        end = time.time() + seconds
        while time.time() < end:
            for i, line in enumerate(self.said):
                if line.startswith(words): del self.said[:i + 1]; return line
            time.sleep(.05)


def clock(screen): return int(screen.ask("part clock").split()[1]) / 1000
def wait(screen, seconds):
    """By the board's own clock, which falls behind while its Bluetooth waits for the pretend Mac."""
    end = clock(screen) + seconds
    while clock(screen) < end: time.sleep(.01)

def finger(screen, *steps):
    for step in steps:
        screen.ask(f"part touch input {step}")
        wait(screen, .08)
def tap(screen): finger(screen, "down:240,230", "up")

def press(screen, button, seconds):
    screen.ask(f"part {button} input press")
    wait(screen, seconds)
    screen.ask(f"part {button} input release")
    wait(screen, 1)

def main():
    board.build_flash(app=2)
    with Mac() as mac:
        with board.Board(OPTIONS) as screen:
            board.check("starts", board.starts("trackpad"))
            board.check("is found under an address of its own", mac.hears("found True"), mac.said)
            board.check("pairs", mac.hears("paired"), mac.said)
            board.check("the Mac listens", mac.hears("listening"), mac.said)
            wait(screen, 2)         # it sets up the battery gauge first, which takes longest after a power-on
            screen.picture("trackpad")
            tap(screen)
            board.check("a tap clicks", mac.hears("mouse 1 0 0 0 0", 3) and mac.hears("mouse 0 0 0 0 0", 3), mac.said)
            finger(screen, "down:150,200", *(f"move:{150 + 12 * i},{200 + 6 * i}" for i in range(1, 11)), "up")
            wait(screen, 1)
            moves = [tuple(map(int, line.split()[1:])) for line in mac.said if line.startswith("mouse")]
            total = [sum(move[i] for move in moves) for i in range(1, 3)]
            board.check("a finger moves the pointer, no step lost", total == [216, 108] and not any(move[0] for move in moves), moves)
            mac.said.clear()
            for name, place, down, up in (("left", "100,430", "mouse 1", "mouse 0"), ("right", "400,430", "mouse 2", "mouse 0"), ("dictate", "100,50", "keys 80", "keys 00")):
                finger(screen, f"down:{place}")
                pressed = mac.hears(down, 3)
                screen.picture(name)
                finger(screen, "up")
                board.check(f"{name} is held and let go", pressed and mac.hears(up, 3), mac.said)
            mac.run.send_signal(signal.SIGUSR1)
            board.check("after a lost connection the Mac knows it again", mac.hears("known again"), mac.said)
            board.check("and listens again", mac.hears("listening"), mac.said)
            tap(screen)
            board.check("and gets clicks", mac.hears("mouse 1 0 0 0 0", 5) and mac.hears("mouse 0", 5), mac.said)
            wait(screen, 17)
            tap(screen)
            board.check("after 15 s a touch does nothing, as the screen is off", not mac.hears("mouse 1", 2), mac.said)
            press(screen, "ai", .1)
            tap(screen)
            board.check("AI brings it back, still connected", mac.hears("mouse 1", 3) and mac.hears("mouse 0", 3) and "gone" not in mac.said, mac.said)
            wait(screen, 1)
            press(screen, "ai", .1)
            mac.said.clear()
            tap(screen)
            board.check("AI turns it off", not mac.hears("mouse 1", 2), mac.said)
            press(screen, "ai", .1)
            press(screen, "boot", .15)
            screen.picture("settings")
            board.check("the Wi-Fi password and token are left alone", board.secrets_kept(screen))
            board.check("its battery readings are its own", screen.readings()[-1][7] == 3, screen.readings()[-3:])
            press(screen, "boot", .8)
            screen.picture("apps")
            mac.said.clear()
            finger(screen, "down:{},{}".format(*board.HOME), "up")
            board.check("another app starts", board.starts("home"))
            board.check("and lets go of the Mac first", mac.hears("gone", 3), mac.said)
    text = board.log.read_text(errors="replace")
    crashes = re.findall(r".*(?:Guru Meditation|Firmware abort|assert failed|lockup|Illegal instruction|Task watchdog got).*", text)
    board.check("nothing crashed", not crashes)
    print(*crashes[:5], f"log: {board.log}", sep="\n")
    sys.exit(bool(board.failed))

if __name__ == "__main__": main()
