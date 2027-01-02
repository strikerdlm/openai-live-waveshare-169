"""Check the generated firmware layout and export only public build artifacts."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct

FILES = {"0x0": "bootloader/bootloader.bin", "0x8000": "partition_table/partition-table.bin",
         "0x10000": "pocket_live.bin"}


def bundle(destination, profile="live"):
    root = Path("build" if profile == "live" else f"build-{profile}")
    metadata = json.loads((root / "flasher_args.json").read_text())
    if (metadata["flash_files"] != FILES or metadata["flash_settings"]["flash_size"] != "16MB"
            or metadata["extra_esptool_args"]["chip"] != "esp32s3"):
        raise ValueError("Unexpected target or flash files")
    table = (root / FILES["0x8000"]).read_bytes()
    entries = {}
    for offset in range(0, len(table), 32):
        magic, kind, subtype, addr, size, name = struct.unpack_from("<HBBII16s", table, offset)
        if magic != 0x50aa:
            break
        entries[name.rstrip(b"\0")] = (kind, subtype, addr, size)
    if (entries.get(b"credentials") != (1, 2, 0x810000, 0x6000)
            or entries.get(b"factory") != (0, 0, 0x10000, 0x800000)):
        raise ValueError("Wrong NVS or application partition")
    image = (root / "pocket_live.bin").read_bytes()
    if len(image) > 0x800000 or hashlib.sha256(image[:-32]).digest() != image[-32:]:
        raise ValueError("Invalid app size or SHA-256 trailer")
    config = (Path("sdkconfig") if profile == "live" else root / "sdkconfig").read_text()
    mhz = 40 if profile == "bench-40" else 80
    resolved = json.loads((root / "config" / "sdkconfig.json").read_text())
    if resolved["SPIRAM_SPEED"] != mhz or resolved["POCKET_UDP_BENCH"] != (profile != "live"):
        raise ValueError(f"Generated firmware configuration does not match {profile}")
    for expected in ('CONFIG_IDF_TARGET="esp32s3"', 'CONFIG_SPIRAM_MODE_OCT=y',
                     'CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y', 'CONFIG_ESP_CONSOLE_SECONDARY_NONE=y'):
        if expected not in config.splitlines():
            raise ValueError(f"Missing {expected}")
    destination.mkdir(parents=True, exist_ok=True)
    sums = []
    for name in [*FILES.values(), "flash_args", "flasher_args.json"]:
        path = destination / name
        path.parent.mkdir(exist_ok=True)
        shutil.copyfile(root / name, path)
        sums.append(hashlib.sha256(path.read_bytes()).hexdigest() + "  " + name)
    (destination / "SHA256SUMS").write_text("\n".join(sums)+"\n", encoding="ascii")
    print(f"Verified {profile} ESP32-S3 image, {mhz} MHz PSRAM, {len(image)} bytes")
    print("\n".join(sums))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--profile", choices=("live", "bench-80", "bench-40"), default="live")
    args = parser.parse_args()
    bundle(args.destination, args.profile)
