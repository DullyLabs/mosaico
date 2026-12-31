#!/usr/bin/env python3
"""A pretend Mac for Espressif's emulator: pairs with the trackpad as macOS does and prints every report it gets.

./fake_mac.py BLUETOOTH-PORT   needs Google's bumble. SIGUSR1 drops the connection and comes back with the saved key."""
import asyncio, signal, struct, sys

NAME = "Mosaico Trackpad"

async def main():
    from bumble import hci
    from bumble.controller import Controller
    from bumble.core import AdvertisingData, UUID
    from bumble.device import Device, Peer
    from bumble.host import Host
    from bumble.keys import MemoryKeyStore
    from bumble.link import LocalLink
    from bumble.pairing import PairingConfig
    from bumble.transport import open_transport

    # Bumble leaves these unanswered, and the firmware's Bluetooth waits for them: Espressif's tools/bumble_test.py does the same.
    def accept(self, command):
        done = hci.HCI_GenericReturnParameters(data=b"\0")
        if isinstance(command, hci.HCI_SyncCommand): return done
        self.send_hci_packet(hci.HCI_Command_Complete_Event(num_hci_command_packets=1, command_opcode=command.op_code, return_parameters=done))
    for name in ("le_set_privacy_mode", "le_clear_resolving_list", "le_add_device_to_resolving_list", "le_remove_device_from_resolving_list"):
        if not hasattr(Controller, f"on_hci_{name}_command"): setattr(Controller, f"on_hci_{name}_command", accept)

    link = LocalLink()
    wire = await open_transport(f"tcp-server:127.0.0.1:{sys.argv[1]}")
    trackpad = Controller("trackpad", host_source=wire.source, host_sink=wire.sink, link=link, public_address="00:11:22:33:44:55")
    host = Host()
    host.controller = Controller("mac", link=link, public_address="AA:BB:CC:DD:EE:FF")
    host.controller.host = host
    for controller in (trackpad, host.controller): controller.le_features &= ~hci.LeFeatureMask.LE_EXTENDED_ADVERTISING     # the firmware knows only the older kind
    mac = Device(name="Mac", address=hci.Address("F0:BB:CC:DD:EE:FF"), host=host)
    mac.keystore = MemoryKeyStore()
    mac.pairing_config_factory = lambda connection: PairingConfig(sc=True, mitm=False, bonding=True, identity_address_type=PairingConfig.AddressType.RANDOM)
    await mac.power_on()
    print("ready", flush=True)

    found = asyncio.Queue()
    mac.on("advertisement", lambda heard: found.put_nowait(heard) if heard.data.get(AdvertisingData.COMPLETE_LOCAL_NAME) == NAME else None)
    again = asyncio.Event()
    asyncio.get_running_loop().add_signal_handler(signal.SIGUSR1, again.set)
    paired = False
    while True:
        while not found.empty(): found.get_nowait()
        await mac.start_scanning(filter_duplicates=False)
        heard = await found.get()
        await mac.stop_scanning()
        print("found", heard.address.is_random, hex(heard.data.get(AdvertisingData.APPEARANCE) and int(heard.data.get(AdvertisingData.APPEARANCE)) or 0), flush=True)
        connection = await mac.connect(heard.address)
        gone = asyncio.Event()
        connection.on("disconnection", lambda _: gone.set())
        if paired: await connection.encrypt()
        else: await connection.pair()
        print("known again" if paired else "paired", flush=True)
        paired = True
        peer = Peer(connection)
        await peer.discover_all()
        for service in peer.services:
            for characteristic in service.characteristics:
                if characteristic.uuid == UUID.from_16_bits(0x2A4B): print("map", (await characteristic.read_value()).hex(), flush=True)
                if characteristic.uuid != UUID.from_16_bits(0x2A4D): continue
                kind = (await characteristic.descriptors[[d.type for d in characteristic.descriptors].index(UUID.from_16_bits(0x2908))].read_value())[0]
                await characteristic.subscribe(lambda value, kind=kind: print(*(("mouse", *struct.unpack("<Bhhbb", value)) if kind == 1 else ("keys", value.hex())), flush=True))
        print("listening", flush=True)
        waits = [asyncio.create_task(gone.wait()), asyncio.create_task(again.wait())]
        await asyncio.wait(waits, return_when=asyncio.FIRST_COMPLETED)
        for task in waits: task.cancel()
        if again.is_set():
            again.clear()
            await connection.disconnect()
        print("gone", flush=True)

if __name__ == "__main__": asyncio.run(main())
