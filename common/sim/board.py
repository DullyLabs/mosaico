#!/usr/bin/env python3
"""Runs the built apps on Espressif's emulator of a Mosaico and switches between them. Nothing here is real: not the network, the home or the camera.

./board.py EMULATOR-FOLDER [PICTURES-FOLDER]   with ESP-IDF's export.sh loaded, after the three builds in the README.
EMULATOR-FOLDER holds esp-emu and mosaico/, from the binary and the examples kit at https://github.com/espressif/esp-emulator/releases."""
import os, re, socket, struct, subprocess, sys, tempfile, time, zlib
from pathlib import Path

APPS = Path(__file__).resolve().parents[2]
EMULATOR = Path(sys.argv[1]).resolve()
PICTURES = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
SIZE, NVS, NVS_SIZE, PORT = 480, 0x9000, 0x6000, 5556
work = Path(tempfile.mkdtemp())
flash, log = work / "flash.bin", work / "log.txt"


def build_flash():
    wifi = b"myssid".ljust(32, b"\0") + b"mypassword".ljust(64, b"\0")
    (work / "nvs.csv").write_text("key,type,encoding,value\nha,namespace,,\ntoken,data,string,not-a-token\n"
                                  f"wifi,data,hex2bin,{wifi.hex()}\n")
    idf = Path(os.environ["IDF_PATH"])
    subprocess.run([sys.executable, idf / "components/nvs_flash/nvs_partition_generator/nvs_partition_gen.py", "generate", work / "nvs.csv", work / "nvs.bin", hex(NVS_SIZE)],
                   check=True, stdout=subprocess.DEVNULL)
    image = bytearray(b"\xff" * 0x1000000)
    for at, file in ((0x2000, "home-assistant-remote/build-emulator/bootloader/bootloader.bin"), (0x8000, "home-assistant-remote/build-emulator/partition_table/partition-table.bin"), (NVS, work / "nvs.bin"),
                     (0x10000, "home-assistant-remote/build-emulator/home_rc.bin"), (0x200000, "dji-osmo-pocket-3-remote/build-emulator/pocket3_rc.bin"), (0x500000, "home-assistant-remote/build-emulator/ota_data_initial.bin")):
        data = (APPS / file).read_bytes()
        image[at:at + len(data)] = data
    flash.write_bytes(image)

def use_release():
    image, app = bytearray(flash.read_bytes()), (APPS / "dji-osmo-pocket-3-remote/build/pocket3_rc.bin").read_bytes()
    image[0x200000:0x200000 + len(app)] = app
    flash.write_bytes(image)


class Board:
    """One power-on. What it writes to flash is kept for the next."""
    def __enter__(self):
        self.out = open(log, "ab")
        elfs = [APPS / "home-assistant-remote/build-emulator/home_rc.elf", APPS / "dji-osmo-pocket-3-remote/build-emulator/pocket3_rc.elf"]
        self.run = subprocess.Popen([EMULATOR / "esp-emu", "--chip", "esp32s31", "--firmware", flash, "--save-state", "--wifi-ssid", "emulator", "--wifi-password", "", "--console", "usb-jtag", "--elf", *elfs,
                                     "--cosim-board", EMULATOR / "mosaico/board.json", "--control-tcp", f"127.0.0.1:{PORT}"],
                                    stdin=subprocess.DEVNULL, stdout=self.out, stderr=subprocess.STDOUT)
        self.frame = bytearray(SIZE * SIZE * 4)
        for _ in range(100):
            try: self.link = socket.create_connection(("127.0.0.1", PORT)); break
            except OSError: time.sleep(.1)
        self.lines = self.link.makefile("r")
        return self

    def __exit__(self, *_):
        self.link.close()
        self.run.terminate()
        self.run.wait(20)

    def ask(self, words):
        self.link.sendall((words + "\n").encode())
        return self.lines.readline().strip()

    def tap(self, x, y): self.ask(f"part touch input tap:{x},{y}")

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

    def nvs(self):
        self.ask(f"read-region {NVS:#x} {NVS_SIZE:#x} {work / 'read.bin'}")
        return (work / "read.bin").read_bytes()


seen, failed = 0, 0
def starts(app, seconds=20):
    """Whether `app` is the next one to draw its first frame."""
    global seen
    end = time.time() + seconds
    while time.time() < end:
        found = re.search(rb"(home|pocket3): first frame after (\d+) ms", log.read_bytes()[seen:])
        if found:
            seen += found.end()
            return found[1].decode() == app and f"{found[2].decode()} ms"
        time.sleep(.2)

def check(name, result):
    global failed
    failed += not result
    print("ok  " if result else "FAIL", name, "" if result in (True, False, None) else result, flush=True)

def secrets_kept(board): return all(word in board.nvs() for word in (b"not-a-token", b"myssid", b"mypassword"))


build_flash()
with Board() as board:
    check("a fresh install starts the home remote", starts("home"))
    time.sleep(6)
    board.picture("1-home")
    board.tap(240, 22)
    check("Pocket 3 restarts into the camera remote", starts("pocket3"))
    time.sleep(6)
    board.picture("2-pocket3")
    check("it looks for the camera over Bluetooth", b"GAP procedure initiated" in log.read_bytes() or b"BLE HCI: Reset" in log.read_bytes())
    check("its motion sensor is on", "configured=true" in board.ask("part imu state"))
    check("the camera remote leaves the Wi-Fi password and token alone", secrets_kept(board))
with Board() as board:
    check("after a power-off the camera remote starts again", starts("pocket3"))
    time.sleep(4)
    board.tap(360, 430)
    check("Home remote restarts into the home remote", starts("home"))
    time.sleep(6)
    board.picture("3-home-again")
    check("the motion sensor is off again", "configured=false" in board.ask("part imu state"))
    check("the Wi-Fi password and token are still there", secrets_kept(board))
with Board() as board:
    check("after a power-off the home remote starts again", starts("home"))
    time.sleep(3)
    board.tap(240, 22)
    starts("pocket3")
    time.sleep(1)
use_release()
with Board() as board:
    check("the release build of the camera remote starts after a power-off", starts("pocket3"))
text = log.read_text(errors="replace")
crashes = re.findall(r".*(?:Guru Meditation|Firmware abort|assert failed|lockup|Illegal instruction|Task watchdog got).*", text)
check("nothing crashed", not crashes)
print(*crashes[:5], f"log: {log}", sep="\n")
sys.exit(bool(failed))
