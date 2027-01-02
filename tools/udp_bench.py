"""Compare normal and frozen Pocket Live redraws on one Wi-Fi board."""
import argparse
import csv
from contextlib import nullcontext
from datetime import datetime, timezone
import secrets
import socket
import struct
import sys
import time

PORT = 47169
MAX_PACKETS = 3000
INTERVAL_NS = 20_000_000
MISSING = 0xFFFFFFFF
REQUEST = struct.Struct("!4s4I")
READY = struct.Struct("!4s3I")
RESULT = struct.Struct("!4s9I")
DATA = struct.Struct("!4sII68x")


def read_exact(stream, size):
    data = bytearray()
    while len(data) < size:
        part = stream.recv(size - len(data))
        if not part:
            raise ValueError("Board ended the trial before returning a complete result.")
        data.extend(part)
    return data


def metrics(sent_us, arrived_us):
    # Differences of spacings need no synchronization between the two clocks.
    # Use adjacent sequence numbers only. A missing datagram breaks the pair.
    gaps = [b - a for a, b in zip(sent_us, sent_us[1:])]
    variation = [abs((b - a) - gap) for a, b, gap in zip(arrived_us, arrived_us[1:], gaps)
                 if a != MISSING and b != MISSING]
    missing = arrived_us.count(MISSING)
    return dict(sent=len(sent_us), received=len(sent_us) - missing, missing=missing,
                loss_pct=round(100 * missing / len(sent_us), 3),
                jitter_pairs=len(variation),
                mean_abs_jitter_ms=round(sum(variation) / len(variation) / 1000, 3) if variation else "",
                sender_max_gap_ms=round(max(gaps) / 1000, 3) if gaps else "")


def trial(host, port, mode, count, expect_mhz=None):
    token = secrets.randbits(32)
    with socket.create_connection((host, port), timeout=5) as control, \
            socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        # Use the same interface for data and control on multihomed computers.
        udp.bind((control.getsockname()[0], 0))
        control.sendall(REQUEST.pack(b"PLB1", token, count, int(mode == "normal"),
                                     udp.getsockname()[1]))
        magic, echo, data_port, mhz = READY.unpack(read_exact(control, READY.size))
        if magic != b"PLR1" or echo != token or not 1 <= data_port <= 65535 or mhz not in (40, 80):
            raise ValueError("Invalid benchmark handshake.")
        if expect_mhz is not None and expect_mhz != mhz:
            raise ValueError(f"Expected {expect_mhz} MHz PSRAM, board reported {mhz} MHz.")
        udp.connect((control.getpeername()[0], data_port))
        sent_us = []
        deadline = time.monotonic_ns()
        for seq in range(count):
            packet = DATA.pack(b"PLD1", token, seq)
            delay = deadline - time.monotonic_ns()
            if delay > 0:
                time.sleep(delay / 1e9)
            stamp = time.monotonic_ns()
            udp.send(packet)
            sent_us.append(stamp // 1000)
            deadline = stamp + INTERVAL_NS  # Never catch up with a burst after a host stall.
        control.sendall(b"F")
        (magic, echo, expected, duplicates, reordered, redraws,
         channel, weak, strong, samples) = RESULT.unpack(read_exact(control, RESULT.size))
        if (magic != b"PLS1" or echo != token or expected != count or
                (mode == "frozen" and redraws) or (mode == "normal" and not redraws)):
            raise ValueError("Invalid trial identity, packet count or display activity.")
        arrivals = struct.unpack(f"!{count}I", read_exact(control, count * 4))
    return dict(mode=mode, run_id=token, psram_mhz=mhz, channel=channel or "",
                rssi_min_dbm=-weak if samples else "", rssi_max_dbm=-strong if samples else "",
                rssi_samples=samples, redraws=redraws, duplicates=duplicates, reordered=reordered,
                **metrics(sent_us, arrivals))


def compare(host, port, count, pairs, first, expect_mhz, label, output):
    modes = (first, "frozen" if first == "normal" else "normal")
    writer = None
    for pair in range(1, pairs + 1):
        for order, mode in enumerate(modes, 1):
            stamp = datetime.now(timezone.utc).isoformat(timespec="seconds")
            result = trial(host, port, mode, count, expect_mhz)
            expect_mhz = result["psram_mhz"]
            row = dict(utc=stamp, label=label, pair=pair, order=order, **result)
            if writer is None:
                writer = csv.DictWriter(output, fieldnames=row)
                writer.writeheader()
            writer.writerow(row)
            output.flush()
        modes = modes[::-1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("board", help="IPv4 address shown on the UDP bench screen.")
    parser.add_argument("--packets", type=int, default=500, help="Datagrams per phase (1 to 3000).")
    parser.add_argument("--pairs", type=int, default=3, help="Paired trials, reversing order each pair.")
    parser.add_argument("--first", choices=("normal", "frozen"), default="normal")
    parser.add_argument("--expect-mhz", choices=(40, 80), type=int)
    parser.add_argument("--label", default="", help="Bench condition recorded with every row.")
    parser.add_argument("--output", help="New summary CSV file (default: standard output).")
    args = parser.parse_args()
    if not 1 <= args.packets <= MAX_PACKETS or args.pairs < 1:
        parser.error("choose 1–3000 packets per phase and at least one pair")
    try:
        destination = open(args.output, "x", newline="", encoding="utf-8") if args.output else nullcontext(sys.stdout)
        with destination as output:
            compare(args.board, PORT, args.packets, args.pairs, args.first, args.expect_mhz, args.label, output)
    except (OSError, ValueError) as exc:
        parser.exit(1, f"UDP bench: {exc}\n")


if __name__ == "__main__":
    main()
