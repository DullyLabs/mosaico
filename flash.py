#!/usr/bin/env -S uv run -q --script
# /// script
# dependencies = ["esptool==5.7.0", "esp-idf-nvs-partition-gen==0.4.0"]
# ///
"""Puts the built apps on an ESP-Mosaico plugged in by USB-C and started with BOOT held down.

./flash.py                all, and the home remote starts first
./flash.py pocket3        only that one, or home or trackpad; the last used one starts
./flash.py first          all on a new Mosaico, with $HOME_ASSISTANT_TOKEN; forgets the Wi-Fi network and settings
./flash.py first pocket3  the same with only that one, or home or trackpad (only home needs the token)
./flash.py check          only looks whether it is ready
"""
import binascii, glob, hashlib, os, signal, struct, subprocess, sys, tempfile, time
from pathlib import Path

INSTALL_MODE = "Turn the Mosaico off and plug it in. Hold BOOT, press POWER once, let go of BOOT: the screen stays black."
SAVED = (0x9000, 0x6000)
HERE = Path(__file__).parent
APPS = {"home": (HERE / "home-assistant-remote", "home_rc.bin", 0x10000, 0x1F0000), "pocket3": (HERE / "dji-osmo-pocket-3-remote", "pocket3_rc.bin", 0x200000, 0x300000),
        "trackpad": (HERE / "mac-trackpad", "trackpad.bin", 0x800000, 0x200000)}
if (HERE / "lantern/main").exists(): APPS["lantern"] = (HERE / "lantern", "lantern.bin", 0x600000, 0x200000)
LISTED = [b"Trackpad"] + ([(HERE / "lantern/name.h").read_text().split('"')[1].encode()] if "lantern" in APPS else [])      # the names added last, which every app's list must have


def images(apps, base, build="build"):
    """What to write where: `apps` and, with `base`, what starts the first of them."""
    folder = APPS[apps[0]][0] / build
    files = [(at, APPS[app][0] / build / name, room) for app in apps for _, name, at, room in [APPS[app]]]
    if base: files += [(0x2000, folder / "bootloader/bootloader.bin", 0x6000), (0x8000, folder / "partition_table/partition-table.bin", 0x1000)]
    found = []
    for at, path, room in files:
        if not path.exists(): sys.exit(f"Not built: {path}")
        if len(data := path.read_bytes()) > room: sys.exit(f"Too big: {path}")
        for name in LISTED if path.parent.name == build else []:
            if name + b"\0" not in data: sys.exit(f"Built without {name.decode()} in its list of apps: {path}. Touch common/apps.c and build it again.")
        found.append((at, data))
    if base:
        slot = struct.pack("<I", list(APPS).index(apps[0]) + 1)
        found.append((0x500000, (slot + b"\xff" * 24 + struct.pack("<I", binascii.crc32(slot, 0xFFFFFFFF))).ljust(0x2000, b"\xff")))
    return found


def ports(): return glob.glob(os.environ.get("MOSAICO_PORT", "/dev/cu.usbmodem*"))


def too_long(*_): raise TimeoutError("it is on USB but does not answer")


def reach():
    """The Mosaico, or the reason it can't be reached, within seconds: a stuck USB port blocks for ever by itself."""
    if not ports(): sys.exit(f"Not on USB, so it is unplugged, running an app or off. {INSTALL_MODE}")
    import esptool
    signal.signal(signal.SIGALRM, too_long)
    signal.alarm(8)
    try:
        esp = esptool.detect_chip(ports()[0], connect_mode="no-reset", connect_attempts=2)
        chip, version = esp.CHIP_NAME, esp.read_reg(esp.EFUSE_BASE + 0x088) & 0xFFFF
    except Exception as e: sys.exit(f"Not in install mode: {str(e).splitlines()[0]}. Unplug it first. {INSTALL_MODE}")
    finally: signal.alarm(0)
    if (chip, version) != ("ESP32-S31", 0x0102): sys.exit(f"Not an ESP-Mosaico V1.2: {chip}, board {version:#06x}. Nothing written.")
    return esp


def token(folder):
    """The saved settings afresh, with only the token in them."""
    if not (secret := os.environ.get("HOME_ASSISTANT_TOKEN")): sys.exit("Set HOME_ASSISTANT_TOKEN to a long-lived access token.")
    (table := Path(folder, "nvs.csv")).write_text(f"key,type,encoding,value\nha,namespace,,\ntoken,data,string,{secret}\n")
    subprocess.run([sys.executable, "-m", "esp_idf_nvs_partition_gen", "generate", table, Path(folder, "nvs.bin"), hex(SAVED[1])], check=True, stdout=subprocess.DEVNULL)
    return Path(folder, "nvs.bin").read_bytes()


def write(esp, files, keep, table=None):
    from esptool import cmds
    esp = cmds.run_stub(esp)
    cmds.attach_flash(esp)
    if table and esp.flash_md5sum(0x8000, len(table)) != hashlib.md5(table).hexdigest(): sys.exit("The Mosaico has an older flash layout. Run ./flash.py without a name once. Nothing written.")
    before = esp.flash_md5sum(*SAVED)
    cmds.write_flash(esp, files, no_progress=True)
    cmds.verify_flash(esp, files)
    if keep and esp.flash_md5sum(*SAVED) != before: sys.exit("The saved Wi-Fi and settings changed.")
    cmds.reset_chip(esp, "hard-reset")


def main(*words):
    first = words[:1] == ("first",)
    only = list(words[first:])
    if words != ("check",) and (len(only) > 1 or not set(only) <= set(APPS)): sys.exit(__doc__)
    began = time.time()
    esp = reach()
    print(f"The Mosaico is ready ({time.time() - began:.1f} s)", flush=True)
    if words == ("check",): return
    apps = only or list(APPS)
    files = images(apps, first or not only)
    table = (APPS[apps[0]][0] / "build/partition_table/partition-table.bin").read_bytes() if only and not first else None
    if first:
        with tempfile.TemporaryDirectory() as folder: files.append((SAVED[0], token(folder) if "home" in apps else b"\xff" * SAVED[1]))
    for attempt in range(3):
        try: write(esp, files, not first, table); break
        except Exception as e:
            print(f"The USB cut out: {str(e).splitlines()[0]}", flush=True)
            if attempt == 2: sys.exit("Not installed. Try another cable or port.")
            time.sleep(3)
            esp = reach()
    esp._port.close()
    for _ in range(20):
        if not ports(): print(f"Installed, checked and started ({time.time() - began:.0f} s)"); return
        time.sleep(0.5)
    print("Installed and checked, but still in install mode: press POWER.")


if __name__ == "__main__": main(*sys.argv[1:])
