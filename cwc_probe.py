"""BLE probe. Read-only unless --wifi is supplied. Python 3.10+ and bleak."""
import argparse
import asyncio
import getpass
import hmac
from bleak import BleakClient, BleakScanner

RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"


async def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--wifi", choices=["off", "client", "ap"], help="Change saved mode over BLE")
    args = parser.parse_args()
    key = getpass.getpass("Access key (16 ASCII): ").encode("ascii")
    if len(key) != 16:
        raise ValueError("Expected 16 characters")
    device = await BleakScanner.find_device_by_name("CWC1.0", timeout=12)
    if device is None:
        raise RuntimeError("CWC1.0 not found")
    queue = asyncio.Queue()
    async with BleakClient(device) as client:
        await client.start_notify(TX, lambda _, data: queue.put_nowait(bytes(data)))

        async def exchange(data, prefix):
            await client.write_gatt_char(RX, data, response=True)
            async def receive():
                while True:
                    msg = await queue.get()
                    if msg.startswith(b"\xfe\x7f"):
                        raise RuntimeError(msg.hex(" "))
                    if msg.startswith(prefix):
                        return msg
            return await asyncio.wait_for(receive(), 3)

        version = (await exchange(b"sw", b"MCU")).decode()
        print(version)
        challenge = await exchange(b"\xa0", b"\xa0")
        if len(challenge) != 17:
            raise ValueError("Bad nonce")
        tag = hmac.digest(key, challenge[1:], "sha256")[:16]
        auth = await exchange(b"\xa1" + tag, b"\xfe\xa1")
        if auth[2] != 1:
            raise PermissionError("Check access key")
        for cmd in (0x44, 0x42, 0x43, 0x32):
            msg = await exchange(bytes([254, cmd, 0, 0, 0, 0, 0, 239]), bytes([254, cmd]))
            print(msg.hex(" "))
            if cmd == 0x43:
                print("Pump", bool(msg[2] & 2), "radiator target/applied", *msg[3:5],
                      "case target/applied", *msg[5:7], "simulation", bool(msg[2] & 64))
            if cmd == 0x32:
                print("Simulated flow:", msg[3])
        if version.endswith(": 1.0"):
            if args.wifi:
                raise RuntimeError("Update to CWC firmware 1.1.0 first")
            return

        async def request(cmd, en=0, param=0):
            return await exchange(bytes([254, cmd, en, param, 0, 0, 0, 239]), bytes([254, cmd]))

        fw = await request(0x48)
        print("Firmware", ".".join(map(str, fw[3:6])))
        if args.wifi:
            target = {"off": 0, "client": 1, "ap": 2}[args.wifi]
            await request(0x46, 1, target)
            await asyncio.sleep(1)
        # Discard earlier asynchronous reports before the explicit snapshot.
        while not queue.empty():
            queue.get_nowait()
        state = await request(0x46)
        ip = await asyncio.wait_for(queue.get(), 3)
        while not ip.startswith(b"\xfe\x47"):
            ip = await asyncio.wait_for(queue.get(), 3)
        print("Mode", state[2], "station", state[3], "AP", state[4], "profile", state[5], "testing", state[6])
        if ip[2]:
            print("http://" + ".".join(map(str, ip[3:7])) + "/settings")
        if args.wifi and state[2] != target:
            raise RuntimeError("Unexpected Wi-Fi mode")


if __name__ == "__main__":
    asyncio.run(main())

