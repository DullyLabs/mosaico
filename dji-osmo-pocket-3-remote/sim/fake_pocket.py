#!/usr/bin/env python3
"""A pretend Pocket 3 for Espressif's emulator: pairs over Bluetooth, hands over its hotspot, then streams as the real one does.

./fake_pocket.py BLUETOOTH-PORT CLIP.h264... [--one-idr] [--refuse-second] [--lose-two] [--wakes]   needs Google's bumble. The emulator needs the options in OPTIONS, and prints go to stdout.
A clip is an IDR and the P pictures after it, and SIGUSR1 turns to the next. SIGUSR2 refuses the next request and gives nothing for the one after. --one-idr gives no IDR after the first, as some say the real one does; --refuse-second answers the second request with E1, and --lose-two loses the start of the IDRs for the fourth and fifth, and --wakes names no model until 3 s after it is first heard, then sends a status byte no log has shown."""
import asyncio, itertools, re, signal, struct, sys
from pathlib import Path

NAME, PASSWORD = "OsmoPocket3-FAKE", "mypassword"
OPTIONS = ["--wifi-ssid", NAME, "--wifi-password", PASSWORD, "--net", "user,net=192.168.2.0/24"]     # and --ble-hci tcp:127.0.0.1:PORT
FRAGMENT, UDP_PORT = 1452, 9004


# MARK: - DJI's frames

def reflect(value, width): return int(f"{value:0{width}b}"[::-1], 2)
def crc(data, value, poly, width):
    for byte in data:
        value ^= reflect(byte, 8) << (width - 8)
        for _ in range(8): value = (value << 1 ^ (poly if value >> (width - 1) else 0)) & ((1 << width) - 1)
    return reflect(value, width)
def frame(sender, number, flags, group, command, payload):
    head = struct.pack("<BH", 0x55, len(payload) + 13 | 0x400)
    raw = head + bytes([crc(head, 0xEE, 0x31, 8), sender, 2]) + struct.pack("<HBBB", number, flags, group, command) + payload
    return raw + struct.pack("<H", crc(raw, 0x496C, 0x1021, 16))
def frames(data):
    """What the remote sent: (receiver, number, group, command, payload)."""
    while len(data) >= 13 and data[0] == 0x55:
        size = struct.unpack_from("<H", data, 1)[0] & 0x3FF
        if len(data) < size: return
        yield data[5], struct.unpack_from("<H", data, 6)[0], data[9], data[10], data[11:size - 2]
        data = data[size:]


# MARK: - The hotspot's side

class Camera(asyncio.DatagramProtocol):
    def __init__(self, clips, one_idr, refuse_second, lose_two):
        self.clips, self.one_idr, self.refuse_second, self.lose_two = [], one_idr, refuse_second, lose_two
        for clip in clips:
            sps, pps, *pictures = [b"\0\0\0\1" + n for n in re.split(rb"\0\0\0?\x01", Path(clip).read_bytes())[1:]]
            self.clips.append((sps + pps, pictures))
        self.session = self.streaming = None
        self.asked, self.failing = [], 0
        self.mode, self.photos = 1, 0
        self.box, self.tag, self.tracked = None, bytes(2), 0
        self.audio = bytes([0xC0, 4, 0x1D, 5, 0, 0, 0, 0, 16, 0, 0, 0, 0, 1, 1, 1, 50, 0x90, 0, 0, 0, 0, 0x90, 0, 0, 0, 0])      # as a real one with a DJI Mic 2

    def next_clip(self): self.clips.append(self.clips.pop(0))
    def fail_twice(self): self.failing = 2

    def connection_made(self, transport): self.transport = transport

    def send(self, kind, body, number=0):
        head = struct.pack("<HHHB", len(body) + 8 | 0x8000, self.session, number & 0xFFFF, kind)
        check = 0
        for byte in head: check ^= byte
        self.transport.sendto(head + bytes([check]) + body, self.peer)

    def tell(self, sender, flags, group, command, payload, number=None):
        self.told += 8
        self.number = self.number + 1 & 0xFFFF
        self.send(3, bytes(12) + frame(sender, self.number if number is None else number, flags, group, command, payload), self.told)

    async def stream(self):
        """30 pictures a second, an IDR for each request, and the parameter sets by themselves every 1.5 s or when they change. With the clip over, it stands still until the next request."""
        sent, at = None, 0
        for number in itertools.count():
            parameters, pictures = self.clips[0]
            if self.idr_due: at = 0
            if number % 45 == 0 or parameters != sent: self.show(parameters)
            if at < len(pictures): self.show(pictures[at], lost=self.lose_two and at == 0 and len(self.asked) in (4, 5))
            self.idr_due, sent, at = False, parameters, at + 1
            await asyncio.sleep(1 / 30)

    def show(self, picture, lost=False):
        """One picture, cut up as the camera does."""
        data = b"\0\0\1\xff" + struct.pack("<II", len(picture), 0) + struct.pack("<I", 0) + picture
        parts = [data[i:i + FRAGMENT] for i in range(0, len(data), FRAGMENT)]
        for first in range(0, len(parts), 63):
            group = parts[first:first + 63]
            for i, part in enumerate(group):
                self.shown += 8
                if lost and first == i == 0: continue
                self.send(2, bytes(8) + bytes([self.group, len(group) | (i & 1) << 7, i >> 1, 0]) + part, self.shown)
            self.group = self.group + 1 & 255

    async def report(self):
        """Its state, over and over."""
        gimbal, status, battery = bytearray(49), bytearray(58), bytearray(21)
        battery[20] = 76
        struct.pack_into("<II", status, 5, 120000, 60000)
        struct.pack_into("<H", status, 17, 5000)
        session = self.session
        while self.session == session:
            self.send(1, struct.pack("<HHHHHHHHHHHHH", 0, self.shown & 0xFFFF, 0, 0, 0, self.told & 0xFFFF, 0, 0, self.heard, self.heard, 0, 0, 0))
            self.tell(4, 0, 4, 5, bytes(gimbal))
            status[57] = self.mode
            self.tell(1, 0, 2, 0x80, bytes(status))
            if self.box: self.tell(1, 0, 2, 0x89, bytes(5) + self.tag + struct.pack("<4f", self.box[0] + .2, *self.box[1:]))     # it found the subject beside where it was asked
            self.tell(0x0B, 0, 0x0D, 2, bytes(battery))
            await asyncio.sleep(.05)

    def datagram_received(self, data, peer):
        kind, self.peer = data[6], peer
        session, number = struct.unpack_from("<HH", data, 2)
        if kind == 0:
            self.session, self.heard = session, struct.unpack_from("<H", data, 8)[0]
            self.told = self.shown = self.number = self.group = 0
            print("handshake", flush=True)
            self.send(0, b"\1")
            asyncio.ensure_future(self.report())
            asyncio.get_running_loop().call_later(.3, self.tell, 0x48, 0x40, 0, 0x81, bytes(64))
        elif kind == 5 and session == self.session:
            self.heard = number
            for receiver, number, group, command, payload in frames(data[20:]): self.answer(receiver, number, group, command, payload)

    def answer(self, receiver, number, group, command, payload):
        if (receiver, group, command) == (0x48, 0, 0x81): self.tell(0x48, 0x40, 0, 0x82, bytes(64))
        elif (receiver, group, command) == (0x41, 9, 0xA8):
            self.asked.append(number)
            refused, silent = self.refuse_second and len(self.asked) == 2 or self.failing == 2, self.failing == 1
            self.failing -= self.failing > 0
            print("picture asked", len(self.asked), "refused" if refused else "", flush=True)
            if self.refuse_second and len(self.asked) == 3: self.tell(0x41, 0x80, 9, 0xA8, b"\xE1", self.asked[1])     # a late second answer, which the remote must ignore
            self.tell(0x41, 0x80, 9, 0xA8, b"\xE1" if refused else b"\0", number)
            self.idr_due = not refused and not silent and not (self.one_idr and self.streaming)
            self.streaming = self.streaming or asyncio.ensure_future(self.stream())
        elif (receiver, group, command) == (1, 2, 1):
            self.photos += 1
            print("photo", self.photos, flush=True)
            self.tell(1, 0x80, 2, 1, b"\0", number)
        elif (receiver, group, command) == (1, 2, 0xE1):
            self.mode = payload[0]
            print("mode", self.mode, flush=True)
            self.tell(1, 0x80, 2, 0xE1, b"\0", number)
        elif (receiver, group, command) == (1, 2, 0x13): self.tell(1, 0x80, 2, 0x13, b"\0\0\1", number)
        elif (receiver, group, command) == (1, 2, 0x17): self.tell(1, 0x80, 2, 0x17, b"\0\1", number)
        elif (receiver, group, command) == (4, 4, 0x50): self.tell(4, 0x80, 4, 0x50, bytes([0, 1, 4, 1, 0, 5, 1, 1]), number)
        elif (receiver, group, command) == (1, 2, 0xA5): self.tell(1, 0x80, 2, 0xA5, bytes([0, bool(self.box)]) + self.tag, number)
        elif (receiver, group, command) == (1, 2, 0xA6):
            self.box, self.tag = struct.unpack("<4f", payload[5:]) if payload[0] else None, payload[3:5] if payload[0] else self.tag
            print("track " + " ".join(f"{n:.3f}" for n in self.box) if self.box else "untrack", flush=True)
            self.tracked += 1
            if self.tracked > 1: self.tell(1, 0x80, 2, 0xA6, b"\0", number)     # the first answer gets lost
        elif (receiver, group, command) == (1, 2, 0xA0): self.tell(1, 0x80, 2, 0xA0, b"\0" + self.audio, number)
        elif (receiver, group, command) == (1, 2, 0x9F):
            changed = [i for i in range(27) if payload[i] != self.audio[i]]
            self.audio = payload
            print("microphone", struct.unpack_from("b", payload, 19)[0], changed, flush=True)
            self.tell(1, 0x80, 2, 0x9F, b"\0", number)
        elif (receiver, group, command) == (4, 4, 0x4C): self.tell(4, 0x80, 4, 0x4C, b"\0", number)


# MARK: - Its Bluetooth

async def main():
    from bumble import hci
    from bumble.controller import Controller
    from bumble.core import AdvertisingData, UUID
    from bumble.device import Device
    from bumble.gatt import Characteristic, CharacteristicValue, Service
    from bumble.host import Host
    from bumble.link import LocalLink
    from bumble.transport import open_transport

    # Bumble leaves these unanswered, and the firmware's Bluetooth waits for them: Espressif's tools/bumble_test.py does the same.
    def accept(self, command):
        done = hci.HCI_GenericReturnParameters(data=b"\0")
        if isinstance(command, hci.HCI_SyncCommand): return done
        self.send_hci_packet(hci.HCI_Command_Complete_Event(num_hci_command_packets=1, command_opcode=command.op_code, return_parameters=done))
    for name in ("le_set_privacy_mode", "le_clear_resolving_list", "le_add_device_to_resolving_list", "le_remove_device_from_resolving_list"):
        if not hasattr(Controller, f"on_hci_{name}_command"): setattr(Controller, f"on_hci_{name}_command", accept)

    loop, link = asyncio.get_running_loop(), LocalLink()
    clips = [word for word in sys.argv[2:] if not word.startswith("--")]
    _, camera = await loop.create_datagram_endpoint(lambda: Camera(clips, "--one-idr" in sys.argv, "--refuse-second" in sys.argv, "--lose-two" in sys.argv), ("127.0.0.1", UDP_PORT))
    loop.add_signal_handler(signal.SIGUSR1, camera.next_clip)
    loop.add_signal_handler(signal.SIGUSR2, camera.fail_twice)
    wire = await open_transport(f"tcp-server:127.0.0.1:{sys.argv[1]}")
    remote = Controller("remote", host_source=wire.source, host_sink=wire.sink, link=link, public_address="00:11:22:33:44:55")
    remote.random_address = hci.Address("00:11:22:33:44:55", hci.Address.PUBLIC_DEVICE_ADDRESS)
    noticed = asyncio.Event()
    heard, hear, turn = set(), remote.on_advertising_pdu, remote.on_hci_le_set_scan_enable_command
    def hear_once(pdu):
        """As the real chip does: each device is reported once, until the search starts again."""
        scanning = remote.le_scan_enable
        remote.le_scan_enable = scanning and pdu.advertiser_address not in heard
        if remote.le_scan_enable:
            heard.add(pdu.advertiser_address)
            noticed.set()
        hear(pdu)
        remote.le_scan_enable = scanning
    def start_again(command):
        heard.clear()
        return turn(command)
    remote.on_advertising_pdu, remote.on_hci_le_set_scan_enable_command = hear_once, start_again
    host = Host()
    host.controller = Controller("camera", link=link, public_address="AA:BB:CC:DD:EE:FF")
    host.controller.host = host
    for controller in (remote, host.controller): controller.le_features &= ~hci.LeFeatureMask.LE_EXTENDED_ADVERTISING     # the firmware hears only the older kind
    device = Device(name=NAME, host=host)

    def written(_, value):
        for receiver, number, group, command, payload in frames(bytes(value)):
            answer = {(7, 0x45): b"\0\1", (7, 7): bytes([0, len(NAME)]) + NAME.encode(), (7, 0x0E): bytes([0, len(PASSWORD)]) + PASSWORD.encode()}.get((group, command))
            if answer: loop.create_task(device.notify_subscribers(notify, frame(receiver, number, 0xC0, group, command, answer)))
    notify = Characteristic(UUID.from_16_bits(0xFFF4), Characteristic.Properties.NOTIFY, Characteristic.READABLE, b"")
    write = Characteristic(UUID.from_16_bits(0xFFF5), Characteristic.Properties.WRITE_WITHOUT_RESPONSE, Characteristic.WRITEABLE, CharacteristicValue(write=written))
    device.add_service(Service(UUID.from_16_bits(0xFFF0), [notify, write]))
    await device.power_on()
    device.on("connection", lambda _: print("bluetooth connected", flush=True))
    async def advertise(model, status):
        await device.start_advertising(auto_restart=True,
            advertising_data=bytes(AdvertisingData([(AdvertisingData.FLAGS, b"\6"), (AdvertisingData.MANUFACTURER_SPECIFIC_DATA, bytes([0xAA, 8, model, 0, status]) + bytes(6))])),
            scan_response_data=bytes(AdvertisingData([(AdvertisingData.COMPLETE_LOCAL_NAME, NAME.encode())])))
    wakes = "--wakes" in sys.argv
    await advertise(0 if wakes else 0x20, 0x80)
    print("ready", flush=True)
    if wakes:
        await noticed.wait()
        await asyncio.sleep(3)
        await device.stop_advertising()
        await advertise(0x20, 0x40)
    await wire.source.wait_for_termination()

if __name__ == "__main__": asyncio.run(main())
