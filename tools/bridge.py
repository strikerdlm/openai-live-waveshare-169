"""Local audio peripheral for Pocket Live. No network client, keys, or audio files."""
import argparse
import binascii
import collections
import struct
import threading
import time
from array import array
from dataclasses import dataclass

MAGIC = b"PL1"
SAMPLES = 480
PCM_BYTES = 2 * SAMPLES
IDLE, CAPTURE, MUTED = range(3)


def valid(kind, size):
    return ((kind == b"H" and size == 0) or (kind == b"C" and size == 1)
            or (kind == b"M" and size == PCM_BYTES)
            or (kind == b"S" and 0 < size <= PCM_BYTES and size % 2 == 0))


def packet(kind, epoch, data=b""):
    if not valid(kind, len(data)):
        raise ValueError("Invalid audio frame")
    payload = MAGIC + kind + struct.pack("<BH", epoch, len(data)) + data
    return payload + struct.pack("<H", binascii.crc_hqx(payload, 0))


class Decoder:
    def __init__(self):
        self.buffer = bytearray()

    def feed(self, data):
        buf = self.buffer
        buf.extend(data)
        while len(buf) >= 7:
            start = buf.find(MAGIC)
            if start < 0:
                del buf[:-2]
                break
            del buf[:start]
            if len(buf) < 7:
                break
            kind, epoch, size = struct.unpack_from("<cBH", buf, 3)
            if not valid(kind, size):
                del buf[0]
                continue
            if len(buf) < 9 + size:
                break
            crc, = struct.unpack_from("<H", buf, 7 + size)
            if binascii.crc_hqx(buf[:7 + size], 0) != crc:
                del buf[0]
                continue
            payload = bytes(buf[7:7 + size])
            del buf[:9 + size]
            yield kind, epoch, payload


def downsample(data):
    src = array("h", data)
    return array("h", ((a+b)//2 for a, b in zip(src[::2], src[1::2]))).tobytes()


def upsample(data):
    return array("h", (x for sample in array("h", data) for x in (sample, sample))).tobytes()


@dataclass
class AudioStats:
    captured: int = 0
    removed: int = 0
    input_overflows: int = 0
    output_underflows: int = 0
    trimmed_samples: int = 0

    def summary(self, rate):
        return (f"Host audio | mic blocks dropped {self.captured - self.removed}"
                f" | speaker trimmed {self.trimmed_samples * 1000 / rate:.2f} ms"
                f" | input overflow flags {self.input_overflows}"
                f" | output underflow flags {self.output_underflows}")


def playback_db(value):
    db = float(value)
    if not -60 <= db <= 0:
        raise ValueError("speaker level must be between -60 and 0 dB")
    return db


class Playback:
    """Attenuate board PCM before resampling, outside the audio callback."""

    def __init__(self, db, soft_start):
        self.gain = 10 ** (playback_db(db) / 20)
        self.soft_start = soft_start
        self.restart()

    def restart(self):
        self.remaining = SAMPLES if self.soft_start else 0

    def apply(self, data):
        if not self.remaining and self.gain == 1:
            return data
        samples = array("h", data)
        for i, value in enumerate(samples):
            gain = self.gain
            if self.remaining:
                # First 20 ms of accepted 24 kHz samples, across packet boundaries.
                gain *= (SAMPLES - self.remaining) / (SAMPLES - 1)
                self.remaining -= 1
            samples[i] = round(value * gain)
        return samples.tobytes()


class Bridge:
    """Only board control packets can open the local mic. Drop queued audio on state changes."""

    def __init__(self, sound, rate, stats=False, speaker_db=0, soft_start=False):
        self.playback = Playback(speaker_db, soft_start)
        self.stats = AudioStats() if stats else None
        self.sound = sound
        self.rate = rate
        self.epoch = self.state = self.last_control = 0
        self.mic = self.speaker = None
        self.inputs = collections.deque(maxlen=4)
        self.outputs = bytearray()
        self.lock = threading.Lock()

    def control(self, epoch, state, now):
        if state not in (IDLE, CAPTURE, MUTED):
            return
        self.last_control = now
        if (self.epoch, self.state) == (epoch, state):
            return
        self.epoch, self.state = epoch, state
        if self.mic is not None:
            self.mic.close()
            self.mic = None
        # The mic has stopped. Account for intentional flushes here, without
        # testing deque fullness concurrently with the audio callback.
        if self.stats is not None:
            self.stats.removed += len(self.inputs)
        self.inputs.clear()
        with self.lock:
            self.outputs.clear()
        if state == IDLE and self.speaker is not None:
            self.speaker.close()
            self.speaker = None
            if self.stats is not None:
                print(self.stats.summary(self.rate), flush=True)
                self.stats = AudioStats()
        params = dict(samplerate=self.rate, blocksize=self.rate//50, channels=1, dtype="int16")
        if state != IDLE and self.speaker is None:
            self.playback.restart()
            self.speaker = self.sound.RawOutputStream(callback=self.play, **params)
            self.speaker.start()
        if state == CAPTURE:
            self.mic = self.sound.RawInputStream(callback=self.capture, **params)
            self.mic.start()
        print(("Mic off", "Mic on", "Muted")[state], flush=True)

    def capture(self, data, frames, timing=None, status=None):
        if self.state == CAPTURE and frames == self.rate//50:
            self.inputs.append((self.epoch, bytes(data)))
            if self.stats is not None:
                self.stats.captured += 1
                if status and status.input_overflow:
                    self.stats.input_overflows += 1

    def play(self, out, frames, timing=None, status=None):
        if self.stats is not None and status and status.output_underflow:
            self.stats.output_underflows += 1
        # A decoded Opus packet need not end on a 20 ms host block boundary.
        with self.lock:
            data = bytes(self.outputs[:len(out)])
            del self.outputs[:len(out)]
        out[:] = data.ljust(len(out), b"\0")

    def speaker_packet(self, epoch, data):
        if self.state != IDLE and epoch == self.epoch:
            data = self.playback.apply(data)
            samples = upsample(data) if self.rate == 48000 else data
            with self.lock:
                self.outputs.extend(samples)
                limit = self.rate * 2 * 120 // 1000
                if len(self.outputs) > limit:
                    if self.stats is not None:
                        self.stats.trimmed_samples += (len(self.outputs) - limit) // 2
                    del self.outputs[:-limit]

    def read_mic(self):
        if self.state == CAPTURE and self.inputs:
            epoch, data = self.inputs.popleft()
            if self.stats is not None:
                self.stats.removed += 1
            if self.epoch == epoch:
                return packet(b"M", epoch, downsample(data) if self.rate == 48000 else data)
        return b""

    def expire(self, now):
        if self.state != IDLE and now - self.last_control > 1.0:
            self.control(0, IDLE, now)


def run(port, rate, stats=False, speaker_db=0, soft_start=False):
    import serial
    import sounddevice as sd
    import sys
    if sys.byteorder != "little":
        raise SystemExit("Use a little-endian audio host.")
    for check in (sd.check_input_settings, sd.check_output_settings):
        check(channels=1, samplerate=rate, dtype="int16")
    bridge = Bridge(sd, rate, stats, speaker_db, soft_start)
    decoder = Decoder()
    link = serial.Serial(port=None, baudrate=921600, timeout=0.004, write_timeout=0.2)
    link.dtr = link.rts = False
    link.port = port
    link.open()
    print("USB audio ready. Tap BOOT on the board to start. Ctrl+C quits.")
    if speaker_db or soft_start:
        print(f"USB playback {speaker_db:g} dB | 20 ms fade-in {'on' if soft_start else 'off'}")
    next_heartbeat = 0
    try:
        while True:
            now = time.monotonic()
            for kind, epoch, data in decoder.feed(link.read(min(link.in_waiting or 1, 4096))):
                if kind == b"C":
                    bridge.control(epoch, data[0], now)
                elif kind == b"S":
                    bridge.speaker_packet(epoch, data)
            bridge.expire(now)
            if now >= next_heartbeat:
                link.write(packet(b"H", 0))
                next_heartbeat = now + 0.25
            data = bridge.read_mic()
            if data:
                link.write(data)
    finally:
        bridge.control(0, IDLE, time.monotonic())
        link.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="Board USB Serial/JTAG port, e.g. COM7 or /dev/ttyACM0")
    parser.add_argument("--rate", type=int, choices=(24000, 48000), default=48000,
                        help="Host audio rate. The board always uses 24 kHz.")
    parser.add_argument("--stats", action="store_true",
                        help="Print host queue losses and audio flags when the board goes idle.")
    parser.add_argument("--speaker-db", type=playback_db, default=0, metavar="DB",
                        help="USB playback gain, -60 to 0 dB (default 0, unchanged).")
    parser.add_argument("--soft-start", action="store_true",
                        help="Fade in the first 20 ms of USB playback on each run.")
    args = parser.parse_args()
    try:
        run(args.port, args.rate, args.stats, args.speaker_db, args.soft_start)
    except KeyboardInterrupt:
        pass
