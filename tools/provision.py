"""Prepare a private ESP-IDF NVS image. No serial port or flashing is involved."""
import argparse
import csv
import getpass
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import warnings

ROOT = Path(__file__).resolve().parents[1]
SIZE = 0x6000


def validate(key, ssid, password, route):
    if key is not None and not (key.startswith("sk-") and 16 <= len(key) <= 512
            and all(33 <= ord(ch) <= 126 for ch in key)):
        raise ValueError("Expected a single OpenAI API key without spaces.")
    if not (1 <= len(ssid.encode()) <= 32 and 8 <= len(password.encode()) <= 63):
        raise ValueError("SSID must be 1–32 bytes and WPA passphrase 8–63 bytes.")
    if any(ch in ssid+password for ch in "\x00\r\n") or route not in ("usb", "i2s"):
        raise ValueError("Invalid Wi-Fi data or audio route.")


def generate(output, key, ssid, password, route):
    validate(key, ssid, password, route)
    path = Path(output).expanduser().resolve()
    if path.is_relative_to(ROOT) or path.suffix.lower() != ".bin":
        raise ValueError("Choose a private .bin file outside this checkout.")
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    if path.exists():
        raise FileExistsError("Choose a new filename to preserve your previous image.")
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        with (Path(tmp) / "settings.csv").open("w", encoding="utf-8", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(("key", "type", "encoding", "value"))
            writer.writerow(("pocket", "namespace", "", ""))
            writer.writerow(("ssid", "data", "string", ssid))
            writer.writerow(("password", "data", "string", password))
            if key is not None:
                writer.writerow(("api_key", "data", "string", key))
                writer.writerow(("i2s", "data", "u8", int(route == "i2s")))
        result = subprocess.run([sys.executable, "-I", "-X", "utf8", "-m",
                                 "esp_idf_nvs_partition_gen", "generate",
                                 "settings.csv", "device.bin", hex(SIZE)],
                                cwd=tmp, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if result.returncode:
            raise RuntimeError("NVS generator failed. Install esp-idf-nvs-partition-gen==0.1.9.")
        data = (Path(tmp) / "device.bin").read_bytes()
        values = (ssid, password) if key is None else (key, ssid, password)
        if len(data) != SIZE or not all(s.encode() + b"\0" in data for s in values):
            raise RuntimeError("NVS validation failed. No image saved.")
        fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, "O_BINARY", 0), 0o600)
        with os.fdopen(fd, "wb") as image:
            image.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--wifi-only", action="store_true", help="Prepare only Wi-Fi settings for the UDP bench.")
    parser.add_argument("--audio", choices=("usb", "i2s"), default="usb")
    args = parser.parse_args()
    warnings.simplefilter("error", getpass.GetPassWarning)
    try:
        filename = "wifi-only.bin" if args.wifi_only else "credentials.bin"
        output = args.output or Path.home()/".pocket-live"/filename
        generate(output, None if args.wifi_only else getpass.getpass("Project API key: "),
                 getpass.getpass("Wi-Fi SSID: "), getpass.getpass("Wi-Fi password: "), args.audio)
    except (OSError, RuntimeError, ValueError, getpass.GetPassWarning) as exc:
        raise SystemExit(str(exc)) from None
    print("Prepared a private, unencrypted 24 KiB NVS image. Keep it offline. Nothing flashed.")
