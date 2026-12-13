"""One-time USB migration from CWC factory partition layout to dual OTA."""
import argparse
import datetime
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
from package_firmware import root, tool


def layout(table):
    parts = {}
    for i in range(0, len(table)-31, 32):
        row = table[i:i+32]
        if row[:2] == b"\xeb\xeb":
            if hashlib.md5(table[:i]).digest() != row[16:]:
                raise ValueError("Invalid partition checksum")
            return parts
        magic, kind, subtype, offset, size, name, flags = struct.unpack("<HBBII16sI", row)
        if magic != 0x50AA or flags:
            raise ValueError("Unsupported partition table")
        parts[name.rstrip(b"\0")] = (kind, subtype, offset, size)
    raise ValueError("Incomplete partition table")


legacy = {b"app": (0,0,0x10000,0x300000), b"nvs": (1,2,0x310000,0x10000),
          b"otadata": (1,0,0xe000,0x2000)}
current = {b"ota_0": (0,16,0x10000,0x1f0000), b"ota_1": (0,17,0x200000,0x1f0000),
           b"nvs": (1,2,0x3f0000,0x10000), b"otadata": (1,0,0xe000,0x2000)}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port")
    parser.add_argument("variant", choices=["emulation", "hardware"])
    args = parser.parse_args()
    image = root/"firmware"/f"cooler-{args.variant}.bin"
    blob = image.read_bytes()
    if layout(blob[0x8000:0x9000]) != current or not 65536 < len(blob) <= 0x200000:
        raise ValueError("Unexpected target layout")
    if f"CWC1.0/esp32/{args.variant}/ota-v1".encode() not in blob[65536:] or hashlib.sha256(blob[65536:-32]).digest()!=blob[-32:]:
        raise ValueError("Invalid application")
    folder = root/"backups"/datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    folder.mkdir(parents=True)
    flash = folder/"flash.bin"
    nvs = folder/"nvs.bin"
    cmd = [sys.executable, tool, "--chip", "esp32", "--port", args.port, "--baud", "460800"]
    subprocess.run(cmd+["read_flash","0","0x400000",flash], check=True)
    data = flash.read_bytes()
    if len(data)!=0x400000 or layout(data[0x8000:0x9000]) != legacy:
        raise ValueError("Not the legacy CWC layout. No write performed.")
    if data[0x3f0000:] != b"\xff"*65536:
        raise ValueError("Destination is not empty. No write performed.")
    nvs.write_bytes(data[0x310000:0x320000])
    print("Private backup:", folder, flush=True)
    subprocess.run(cmd+["write_flash","0",image,"0x3f0000",nvs],check=True)


if __name__ == "__main__":
    main()
