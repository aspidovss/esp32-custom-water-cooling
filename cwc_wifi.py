"""Scan for CWC and securely provision a 2.4 GHz network. Requires bleak and cryptography."""
import argparse
import asyncio
import getpass
import hmac
import os

RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"


def encode_profile(key, nonce, ssid, password, mode):
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    name, secret = ssid.encode(), password.encode()
    if len(key) != 16 or len(nonce) != 12 or mode not in (1, 2):
        raise ValueError("Check BLE key, challenge and mode")
    if not 1 <= len(name) <= 32 or (secret and not 8 <= len(secret) <= 63) or b"\0" in name+secret:
        raise ValueError("SSID: 1-32 bytes. Password: 8-63 bytes or blank for open networks.")
    salt = os.urandom(16)
    cipher = AESGCM(hmac.digest(key, salt, "sha256"))
    return salt + cipher.encrypt(nonce, bytes([mode, len(name)])+name+secret, b"CWC-WIFI-1")


async def provision(client, key, ssid, password, mode):
    queue = asyncio.Queue()
    def notify(_, data):
        if data and data[0] in (0xb0, 0xb3):
            queue.put_nowait(bytes(data))
    await client.start_notify(TX, notify)

    async def exchange(data):
        await client.write_gatt_char(RX, data, response=True)
        msg = await asyncio.wait_for(queue.get(), 5)
        if msg[:1] == b"\xb3" and len(msg) > 1 and msg[1] in (2, 3, 4):
            raise RuntimeError({2:"Invalid or expired transfer", 3:"Check BLE key", 4:"Device busy"}[msg[1]])
        return msg

    challenge = await exchange(b"\xb0")
    if len(challenge) != 13 or challenge[0] != 0xb0:
        raise RuntimeError("Bad challenge")
    blob = encode_profile(key, challenge[1:], ssid, password, mode)
    for offset in range(0, len(blob), 18):
        chunk = blob[offset:offset+18]
        ack = await exchange(bytes([0xb1, offset])+chunk)
        if ack != bytes([0xb3, 0, offset+len(chunk)]):
            raise RuntimeError("Fragment not acknowledged")
    if await exchange(b"\xb2") != bytes([0xb3, 1, 0]):
        raise RuntimeError("Profile not accepted")
    result = await asyncio.wait_for(queue.get(), 35)
    if len(result) != 7 or result[:2] != bytes([0xb3, 5]):
        raise RuntimeError("Connection failed or profile not saved. Check previous network.")
    return ".".join(map(str, result[3:]))


async def main():
    from bleak import BleakClient, BleakScanner
    parser = argparse.ArgumentParser()
    parser.add_argument("--scan", action="store_true", help="Only scan, never connect")
    parser.add_argument("--legacy", action="store_true", help="Select CoolingSystem LCT21001")
    parser.add_argument("--client-only", action="store_true", help="Disable the AP after successful join")
    parser.add_argument("--address", help="Select one BLE address when multiple boards are visible")
    args = parser.parse_args()
    name = "CoolingSystem LCT21001" if args.legacy else "CWC1.0"
    if not args.scan:
        key = getpass.getpass("BLE key (16 ASCII): ").encode("ascii")
        ssid = input("Wi-Fi SSID: ")
        password = getpass.getpass("Wi-Fi password (blank for open): ")
    found = {}
    def observe(device, adv):
        names = (adv.local_name, device.name)
        if name in names or (args.scan and ("CoolingSystem LCT21001" in names or "CWC1.0" in names)):
            if not args.address or device.address.lower() == args.address.lower():
                found[device.address] = device
                if args.scan and device.address not in shown:
                    print(device.address, adv.local_name or device.name, adv.rssi, "dBm")
                shown.add(device.address)
    shown = set()
    for _ in range(2):
        async with BleakScanner(detection_callback=observe, scanning_mode="active"):
            await asyncio.sleep(10)
        if found:
            break
    if not found:
        raise SystemExit("No matching advertisement. Close other BLE clients or use /settings.")
    if args.scan:
        return
    if len(found) != 1:
        raise SystemExit("Multiple devices. Run --scan, then specify --address.")
    async with BleakClient(next(iter(found.values()))) as client:
        ip = await provision(client, key, ssid, password, 1 if args.client_only else 2)
        print("Saved. http://" + ip + "/settings")


if __name__ == "__main__":
    try:
        asyncio.run(main())
    except asyncio.TimeoutError:
        raise SystemExit("Response timeout. Check firmware 1.2.0+ and verify status before retrying.")
