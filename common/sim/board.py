#!/usr/bin/env python3
"""Runs the built apps on Espressif's emulator of a Mosaico and switches between them. Nothing here is real: not the network, the home or the camera.

./board.py EMULATOR-FOLDER [PICTURES-FOLDER]   with ESP-IDF's export.sh loaded, after the three builds in the README.
EMULATOR-FOLDER holds esp-emu and mosaico/, with button/pushbutton.wasm copied into it, from the binary and the examples kit at https://github.com/espressif/esp-emulator/releases."""
import json, os, re, socket, struct, subprocess, sys, tempfile, time, zlib
from pathlib import Path

APPS = Path(__file__).resolve().parents[2]
sys.path.append(str(APPS))
from flash import APPS as BUILT, images
EMULATOR = Path(sys.argv[1]).resolve()
PICTURES = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
SIZE, NVS, NVS_SIZE = 480, 0x9000, 0x6000
with socket.create_server(("127.0.0.1", 0)) as free: PORT = free.getsockname()[1]
work = Path(tempfile.mkdtemp())
flash, log = work / "flash.bin", work / "log.txt"


def build_flash(app=0, alone=False):
    """`app` is the one that starts: 0 the home remote, 1 the camera remote. `alone`, it is the only one, on a Mosaico with something else on it."""
    wifi = b"myssid".ljust(32, b"\0") + b"mypassword".ljust(64, b"\0")
    (work / "nvs.csv").write_text("key,type,encoding,value\nha,namespace,,\ntoken,data,string,not-a-token\n"
                                  f"wifi,data,hex2bin,{wifi.hex()}\n")
    idf = Path(os.environ["IDF_PATH"])
    subprocess.run([Path(os.environ["IDF_PYTHON_ENV_PATH"], "bin/python"), idf / "components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py", "generate", work / "nvs.csv", work / "nvs.bin", hex(NVS_SIZE)],
                   check=True, stdout=subprocess.DEVNULL)
    apps = list(BUILT)
    apps.insert(0, apps.pop(app))
    image = bytearray((b"\xa5" if alone else b"\xff") * 0x1000000)
    for at, data in [*images(apps[:1] if alone else apps, True, "build-emulator"), (NVS, (work / "nvs.bin").read_bytes())]: image[at:at + len(data)] = data
    flash.write_bytes(image)
    board = json.loads((EMULATOR / "mosaico/board.json").read_text())
    for name, pin in ("boot", 61), ("ai", 7): board["parts"][name] = {"module": "pushbutton.wasm", "pins": {"A": pin}}
    for part in board["parts"].values(): part["module"] = str(EMULATOR / "mosaico" / part["module"])
    (work / "board.json").write_text(json.dumps(board))

BATTERY = 0x510000

def replace_pocket3(app):
    image = bytearray(flash.read_bytes())
    image[0x200000:0x200000 + len(app)] = app
    flash.write_bytes(image)


class Board:
    """One power-on. What it writes to flash is kept for the next. `options` are the emulator's: its radios, unless told otherwise, find no network the apps know."""
    def __init__(self, options=("--wifi-ssid", "emulator", "--wifi-password", "")): self.options = options

    def __enter__(self):
        self.out = open(log, "ab")
        elfs = [(folder / "build-emulator" / name).with_suffix(".elf") for folder, name, *_ in BUILT.values()]
        self.run = subprocess.Popen([EMULATOR / "esp-emu", "--chip", "esp32s31", "--firmware", flash, "--save-state", *self.options, "--console", "usb-jtag", "--elf", *elfs,
                                     "--cosim-board", work / "board.json", "--control-tcp", f"127.0.0.1:{PORT}"],
                                    stdin=subprocess.DEVNULL, stdout=self.out, stderr=subprocess.STDOUT)
        self.frame = bytearray(SIZE * SIZE * 4)
        for _ in range(100):
            try: self.link = socket.create_connection(("127.0.0.1", PORT)); break
            except OSError: time.sleep(.1)
        self.lines = self.link.makefile("r")
        # Its gauge has a 2000 mAh battery, which the apps rightly don't believe: 3% is the Mosaico's 60 mAh.
        self.ask("part gauge input set:charge=3")
        self.ask("part gauge input set:current=-100")
        return self

    def __exit__(self, *_):
        self.link.close()
        self.run.terminate()
        self.run.wait(20)

    def ask(self, words):
        self.link.sendall((words + "\n").encode())
        return self.lines.readline().strip()

    def tap(self, x, y): self.ask(f"part touch input tap:{x},{y}")

    def press_boot(self, ms, button="boot"):
        self.ask(f"part {button} input press")
        self.ask(f"part {button} input release after {ms}")
        while self.ask("part pending") != "ok 0": time.sleep(.1)
        time.sleep(1)

    def picture(self, name):
        data = bytes.fromhex(self.ask("part display render").removeprefix("ok").strip())
        if data:
            first, rows = struct.unpack("<HH", data[:4])
            self.frame[first * SIZE * 4:(first + rows) * SIZE * 4] = data[8:]
        if PICTURES:
            raw = b"".join(b"\0" + bytes(self.frame[y * SIZE * 4:(y + 1) * SIZE * 4]) for y in range(SIZE))
            chunk = lambda kind, body: struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
            PICTURES.mkdir(parents=True, exist_ok=True)
            (PICTURES / f"{name}.png").write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

    def readings(self):
        """Saved battery readings: number, seconds awake, time, mA, mV, mAh, percent, app."""
        self.ask(f"read-region {BATTERY:#x} 0x1000 {work / 'read.bin'}")
        found = [struct.unpack("<IIhHBBBB", row) for row in struct.iter_unpack("16s", (work / "read.bin").read_bytes()) for row in row if row != b"\xff" * 16]
        return [(n & 0xFFFFFF, n >> 24, at, current, volts & 0x3FFF, left, percent & 0x7F, (volts >> 14 & 1) * 2 + (screen >> 7)) for n, at, current, volts, left, percent, screen, _ in found]

    def nvs(self):
        self.ask(f"read-region {NVS:#x} {NVS_SIZE:#x} {work / 'read.bin'}")
        return (work / "read.bin").read_bytes()


seen, failed = 0, 0
def starts(app, seconds=20):
    """Whether `app` is the next one to draw its first frame."""
    global seen
    end = time.time() + seconds
    while time.time() < end:
        found = re.search(rb"(\w+): first frame after (\d+) ms", log.read_bytes()[seen:])
        if found:
            seen += found.end()
            return found[1].decode() == app and f"{found[2].decode()} ms"
        time.sleep(.2)

def check(name, result, got=""):
    global failed
    failed += not result
    print("ok  " if result else "FAIL", name, ("" if result in (True, False, None) else result) if result else got, flush=True)

def secrets_kept(board): return all(word in board.nvs() for word in (b"not-a-token", b"myssid", b"mypassword"))


HOME, POCKET3, TRACKPAD = (240, 155), (240, 270), (240, 350)      # in the list of apps

def main():
    build_flash(app=1, alone=True)
    with Board() as board:
        check("the camera remote installed alone starts", starts("pocket3"))
        time.sleep(6)
        board.press_boot(800)
        board.tap(*HOME)
        check("and does not switch to the home remote", not starts("home", 5))
        board.picture("0-pocket3-alone")
    build_flash(alone=True)
    with Board() as board:
        check("the home remote installed alone starts", starts("home"))
        time.sleep(6)
        board.press_boot(800)
        board.tap(*POCKET3)
        check("an app that is not installed is not switched to", not starts("pocket3", 5))
        board.picture("0-not-installed")
    build_flash()
    with Board() as board:
        check("a fresh install starts the home remote", starts("home"))
        time.sleep(6)
        board.picture("1-home")
        board.press_boot(150)
        board.tap(*POCKET3)
        check("a short press of BOOT does not list the apps in the home remote", not starts("pocket3", 4))
        board.press_boot(800)
        board.picture("1-home-apps")
        board.tap(*POCKET3)
        check("Pocket 3 restarts into the camera remote", starts("pocket3"))
        time.sleep(6)
        board.picture("2-pocket3")
        check("it looks for the camera over Bluetooth", b"GAP procedure initiated" in log.read_bytes() or b"BLE HCI: Reset" in log.read_bytes())
        check("its motion sensor is on", "configured=true" in board.ask("part imu state"))
        check("the camera remote leaves the Wi-Fi password and token alone", secrets_kept(board))
        taken = board.readings()
        check("both apps save battery readings, the camera remote knowing the time from the home", [r[7] for r in taken[-2:]] == [0, 1] and taken[-1][2] > 1800000000 and all(r[4] > 2500 for r in taken), taken)
        time.sleep(28)
        check("and the next one 30 s later", len(more := board.readings()) == len(taken) + 1 and 29 <= more[-1][1] <= 32, more)
    with Board() as board:
        check("after a power-off the camera remote starts again", starts("pocket3"))
        time.sleep(4)
        now = board.readings()
        check("the battery readings are still there, and it goes on from them", len(now) > len(more) and now[:len(more)] == more and [r[0] for r in now] == list(range(len(now))) and now[-1][2] < 60 and now[-1][1] == 255, now)
        board.press_boot(150)
        board.picture("2-pocket3-settings")
        board.tap(430, 142)
        check("a short press of BOOT opens Settings, not the apps, in the camera remote", not starts("home", 4) and b"brightness" in board.nvs())
        board.press_boot(800)
        board.picture("2-pocket3-apps")
        board.tap(*HOME)
        check("Home restarts into the home remote", starts("home"))
        time.sleep(6)
        board.picture("3-home-again")
        check("the motion sensor is off again", "configured=false" in board.ask("part imu state"))
        check("the Wi-Fi password and token are still there", secrets_kept(board))
    with Board() as board:
        check("after a power-off the home remote starts again", starts("home"))
        time.sleep(3)
        board.ask("part boot input press")
        time.sleep(3)
        board.tap(*POCKET3)
        check("with BOOT still down it waits", not starts("pocket3", 4))
        board.ask("part boot input release")
        check("and restarts when BOOT is let go", starts("pocket3"))
        time.sleep(1)
    replace_pocket3((APPS / "dji-osmo-pocket-3-remote/build/pocket3_rc.bin").read_bytes())
    with Board() as board:
        check("the release build of the camera remote starts after a power-off", starts("pocket3"))
    text = log.read_text(errors="replace")
    crashes = re.findall(r".*(?:Guru Meditation|Firmware abort|assert failed|lockup|Illegal instruction|Task watchdog got).*", text)
    check("nothing crashed", not crashes)
    print(*crashes[:5], f"log: {log}", sep="\n")
    sys.exit(bool(failed))

if __name__ == "__main__": main()
