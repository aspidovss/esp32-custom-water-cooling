"""Run with the PlatformIO Python interpreter after building the selected environments."""
from pathlib import Path
import subprocess
import sys
import hashlib

root = Path(__file__).resolve().parent
packages = Path.home()/".platformio/packages"
tool = packages/"tool-esptoolpy/esptool.py"
boot = packages/"framework-arduinoespressif32/tools/partitions/boot_app0.bin"

if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser()
    parser.add_argument("--legacy", action="store_true", help="Package only esp32-legacy")
    variants = [("esp32dev", "hardware"), ("esp32-emulation", "emulation")]
    if parser.parse_args().legacy:
        variants = [("esp32-legacy", "legacy")]
    for env, variant in variants:
        build = root/".pio/build"/env
        out = root/"firmware"
        out.mkdir(exist_ok=True)
        full = out/f"cooler-{variant}.bin"
        ota = out/f"cooler-{variant}-ota.bin"
        image = (build/"firmware.bin").read_bytes()
        assert image[0] == 233 and len(image) <= 0x1f0000
        assert f"CWC1.0/esp32/{variant}/ota-v1".encode() in image
        assert hashlib.sha256(image[:-32]).digest() == image[-32:]
        subprocess.run([sys.executable, tool, "--chip", "esp32", "merge_bin", "--output", full,
            "--flash_mode", "dio", "--flash_freq", "40m", "--flash_size", "4MB",
            "0x1000", build/"bootloader.bin", "0x8000", build/"partitions.bin",
            "0xe000", boot, "0x10000", build/"firmware.bin"], check=True)
        assert full.read_bytes()[65536:] == image
        ota.write_bytes(image)
        print(ota, len(image))
