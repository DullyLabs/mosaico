#!/usr/bin/env python3
"""Runs the built camera remote on Espressif's emulator against fake_pocket.py: checks that the picture reaches the screen, and that the release build would have memory to spare.

./camera.py EMULATOR-FOLDER [PICTURES-FOLDER]   as common/sim/board.py, with BUMBLE_PYTHON a Python that has Google's bumble."""
import contextlib, os, queue, re, signal, statistics, subprocess, sys, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parents[1] / "common/sim")]
import board, fake_pocket

BLUETOOTH = "9544"
LEFT, TOP, WIDTH, HEIGHT = 64, 44, 352, 198     # where main/ui.c puts the picture
SPARE = 3 << 20
CORNERS = {(1, 1): (255, 0, 0), (7, 1): (0, 255, 0), (1, 7): (0, 0, 255), (7, 7): (255, 255, 255)}
since = 0


def logged(words, seconds=60):
    """The next match in the log, which later calls start after."""
    global since
    end = time.time() + seconds
    while time.time() < end:
        found = re.compile(words.encode()).search(board.log.read_bytes(), since)
        if found:
            since = found.end()
            return found
        if b"Firmware abort" in board.log.read_bytes(): return
        time.sleep(.1)

def shown(remote, name, wide, rows=(1, 7)):
    """Whether the clip's corner boxes are where a picture `wide` pixels wide has them, in eighths, with black beside it."""
    time.sleep(.5)
    remote.picture(name)
    def near(x, y, colour):
        at = ((TOP + y) * board.SIZE + LEFT + x) * 4
        return all(abs(a - b) < 40 for a, b in zip(remote.frame[at:at + 3], colour))
    side = (WIDTH - wide) // 2
    return all(near(side + wide * x // 8, HEIGHT * y // 8, colour) for (x, y), colour in CORNERS.items() if y in rows) and \
        (not side or near(side // 2, HEIGHT // 2, (0, 0, 0)) and near(WIDTH - side // 2, HEIGHT // 2, (0, 0, 0)))

@contextlib.contextmanager
def session(*options):
    """A power-on with a camera to find, up to the tap that connects to it."""
    clips = [HERE / f"pictures/{name}.h264" for name in ("landscape", "portrait")]
    pocket = subprocess.Popen([os.environ["BUMBLE_PYTHON"], "-u", HERE / "fake_pocket.py", BLUETOOTH, *clips, *options], stdout=subprocess.PIPE, text=True)
    pocket.lines = queue.Queue()
    threading.Thread(target=lambda: [pocket.lines.put(line) for line in pocket.stdout], daemon=True).start()
    try:
        assert told(pocket, "ready", 60)
        with board.Board(fake_pocket.OPTIONS + ["--ble-hci", f"tcp:127.0.0.1:{BLUETOOTH}"]) as remote:
            logged("oft_ble: advertisement type=. maker=2000")
            time.sleep(1.5)
            remote.tap(240, 136)
            yield remote, pocket
    finally:
        pocket.kill()
        again_if_the_emulator_failed()

def again_if_the_emulator_failed():
    """Its own Bluetooth loses count now and then on a busy Mac. Twice is let go."""
    failures = int(os.environ.get("EMULATOR_FAILED", 0))
    if b"BLE trampoline return" in board.log.read_bytes() and failures < 2:
        print("the emulator's Bluetooth failed: starting over", flush=True)
        os.execve(sys.executable, [sys.executable, *sys.argv], os.environ | {"EMULATOR_FAILED": str(failures + 1)})

def heard(pocket, end):
    """The next thing the camera says it was asked, or nothing by `end`."""
    try: return pocket.lines.get(timeout=max(0, end - time.time()))
    except queue.Empty: return ""

def told(pocket, words, seconds=20):
    """Whether the camera was asked this."""
    end = time.time() + seconds
    while time.time() < end:
        if words in heard(pocket, end): return True

def clock(remote):
    """Seconds on the emulated board, which can run at half the speed of ours."""
    return int(remote.ask("part clock").split()[1]) / 1000

def passes(remote, seconds):
    end = clock(remote) + seconds
    while clock(remote) < end: time.sleep(.05)

def run_of_photos(remote, pocket):
    """10 photos a second apart, picked in the menu and started by the shutter: how many came, when, and that no more did."""
    def tap(x, y):
        remote.tap(x, y)
        time.sleep(1)
    tap(66, 364)
    tap(383, 48)
    time.sleep(3)
    tap(358, 320)
    tap(181, 162)
    tap(181, 334)
    remote.picture("interval")
    tap(50, 48)
    tap(50, 48)
    remote.picture("interval-armed")
    remote.tap(414, 364)
    at, end = [], time.time() + 60
    while len(at) < 10 and time.time() < end:
        line = heard(pocket, end)
        if line.startswith("photo "): at.append(clock(remote))
        if len(at) == 5 and line.startswith("photo "): remote.picture("interval-running")
    passes(remote, 4)
    remote.tap(240, 143)
    more, end = 0, time.time() + 20
    while time.time() < end and "track " not in (line := heard(pocket, end)): more += line.startswith("photo ")
    gaps = [b - a for a, b in zip(at, at[1:])]
    spacing = f"{min(gaps):.2f} to {max(gaps):.2f} s, median {statistics.median(gaps):.2f}" if gaps else "none"
    board.check(f"a run takes its 10 photos: {len(at)}", len(at) == 10)
    board.check(f"a second apart: {spacing}", bool(gaps) and .5 < min(gaps) and .9 < statistics.median(gaps) < 1.2)
    board.check(f"and ends by itself: {more} more", len(at) == 10 and not more)
    remote.picture("interval-done")
    tap(66, 364)
    tap(197, 48)
    time.sleep(3)
    tap(50, 48)

def rate(remote, seconds=25):
    """Pictures a second from now on: the middle of the next five counts, as the lost IDRs stop it now and then."""
    start, end, rates = len(board.log.read_bytes()), time.time() + seconds, []
    while len(rates) < 5 and time.time() < end:
        time.sleep(.5)
        rates = [int(tenths) for tenths in re.findall(rb"rate fps_x10=(\d+)", board.log.read_bytes()[start:])]
    return statistics.median(rates[:5]) / 10 if rates else 0

@contextlib.contextmanager
def steering(remote):
    remote.ask("part touch input down:240,362")
    time.sleep(.1)
    remote.ask("part touch input move:290,362")
    try: yield
    finally: remote.ask("part touch input up")

def psram(text): return sum(int(size) << 10 for size in re.findall(rb"Adding pool of (\d+)K of PSRAM", text))


def main():
    board.build_flash(app=1)
    with session("--refuse-second", "--lose-two") as (remote, pocket):
        board.check("a landscape picture reaches the screen", logged("picture 1 idr=1 320x180") and shown(remote, "1-landscape", 352))
        idr = r"I \((\d+)\) oft_video: picture \d+ idr=1 320x180"
        before = logged(r"request refused \(E1\); asking again in 4 s") and logged(idr)
        board.check("a refused request is asked again", bool(before))
        after = before and logged(idr)
        gap = int(after[1]) - int(before[1]) if after else None
        board.check(f"two lost IDRs in a row are soon made up for: {gap} ms", bool(after) and 2000 < gap < 7000)
        passes(remote, 6)
        resting = rate(remote)
        board.check(f"at rest a picture comes about once a second: {resting}", .5 <= resting <= 1.5)
        with steering(remote):
            begun, start = clock(remote), len(board.log.read_bytes())
            while clock(remote) < begun + 5 and not re.search(idr.encode(), board.log.read_bytes()[start:]): time.sleep(.05)
            waited, quick = clock(remote) - begun, rate(remote)
            board.check(f"steering brings the first picture after {waited:.1f} s, then {quick} a second", waited < 3 and quick > 5)
        failing = len(board.log.read_bytes())
        passes(remote, 6)
        pocket.send_signal(signal.SIGUSR2)
        passes(remote, 15)
        came = [int(at) for at in re.findall(idr.encode(), board.log.read_bytes()[failing:])]
        gap = max((b - a for a, b in zip(came, came[1:])), default=None)
        board.check(f"a refused request and an unanswered one at rest stop the picture for a while only: {gap} ms", gap and 4000 < gap < 10000)
        passes(remote, 3)
        remote.tap(240, 143)
        board.check("a tap on the picture is tracked", told(pocket, "track 0.499 0.499 0.186 0.332"))
        time.sleep(1.5)
        remote.tap(32, 78)
        board.check("the X stops it at once, though the camera's answer to the tap was lost", told(pocket, "untrack", 2))
        time.sleep(1.5)
        remote.tap(240, 143)
        told(pocket, "track 0.499")
        time.sleep(1)
        remote.picture("track")
        edge = ((TOP + 99) * board.SIZE + LEFT + int((.7 - .093) * WIDTH) + 1) * 4
        board.check("its box is where the camera sees it", all(abs(a - b) < 40 for a, b in zip(remote.frame[edge:edge + 3], (76, 217, 100))))
        remote.tap(32, 78)
        board.check("the X stops it", told(pocket, "untrack"))
        remote.tap(414, 446)
        board.check("the microphone button mutes and nothing else of its sound changes", told(pocket, "microphone 0 [17]"))
        time.sleep(.5)
        remote.picture("muted")
        remote.tap(414, 446)
        board.check("and unmutes", told(pocket, "microphone 0 [17]"))
        time.sleep(.5)
        remote.tap(66, 364)
        time.sleep(.5)
        remote.tap(290, 198)
        board.check("the microphone's gain changes and nothing else of its sound", told(pocket, "microphone 3 [19]"))
        time.sleep(.5)
        remote.picture("microphone")
        remote.tap(50, 48)
        time.sleep(1)
        pocket.send_signal(signal.SIGUSR1)
        board.check("a portrait picture keeps its shape", logged("idr=1 180x320") and shown(remote, "2-portrait", 111))
        pocket.send_signal(signal.SIGUSR1)
        board.check("and back to landscape", logged("idr=1 320x180") and shown(remote, "3-landscape-again", 352))
        run_of_photos(remote, pocket)
        remote.tap(240, 143)
        tracked = told(pocket, "track 0.499")
        remote.press_boot(100)
        time.sleep(1)
        remote.tap(240, 434)
        board.check("disconnecting stops the tracking", tracked and told(pocket, "untrack"))
    first = board.log.read_bytes()
    with session("--one-idr", "--wakes") as (remote, _):
        board.check("a camera that is slow to say what it is gets found", b"maker=2000" in board.log.read_bytes()[len(first):])
        board.check("a camera that gives one IDR shows it", logged("picture 1 idr=1") and shown(remote, "4-one-idr", 352))
        board.check("it says that no other came", bool(logged("No new IDR came")))
        time.sleep(5)
        board.check("and keeps the picture and the session", shown(remote, "5-one-idr-later", 352, rows=(1,)))
    text = board.log.read_bytes()
    board.check("no session was lost", text.count(b"UDP handshake") == 2 and b"oft_udp: state=5" not in text)
    board.check("a late answer is not taken for the next", text.count(b"request refused") == 2)
    board.check("nothing failed to decode or crashed", not re.search(rb"decode error|Guru Meditation|Firmware abort|assert failed|lockup|Illegal instruction|Task watchdog got", text))
    board.replace_pocket3((board.APPS / "dji-osmo-pocket-3-remote/build/pocket3_rc.bin").read_bytes())
    with board.Board(): board.check("the release build starts", bool(logged("pocket3: first frame after")))
    least = min(int(free) for free in re.findall(rb"least_free=(\d+)", text))
    release = least - psram(first) + psram(board.log.read_bytes()[len(text):])
    board.check("the release build has memory to spare", release >= SPARE)
    print(f"least PSRAM free: {release}, and {least} in the emulator build", f"log: {board.log}", sep="\n")
    sys.exit(bool(board.failed))

if __name__ == "__main__": main()
