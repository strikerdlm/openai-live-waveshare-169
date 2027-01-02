import contextlib
import io
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import bridge
import provision

# Deliberately synthetic. Never read environment credentials or a local device.
KEY = "sk-" + "fixture-only-169"
SSID = 'Lab, "á"'
PASS = 'sample-"with,comma"'


class Audio(unittest.TestCase):
    def test_cpp_python_framing(self):
        data = bytes(i % 256 for i in range(960))
        fixture = (ROOT / "build-host" / "packet.bin").read_bytes()
        self.assertEqual(bridge.packet(b"M", 3, data), fixture)
        d = bridge.Decoder()
        self.assertEqual(list(d.feed(fixture)), [(b"M", 3, data)])

    def test_bad_frames_recover(self):
        decoder = bridge.Decoder()
        correct = bridge.packet(b"S", 42, b"\x00\xff"*480)
        bad = correct[:-1] + bytes([correct[-1] ^ 1])
        source = b"PL1X\xff\xff\xff"
        source += b"noise" + bad + correct[:20] + correct + bridge.packet(b"H", 0)
        data = []
        for i in range(0, len(source), 13):
            data.extend(decoder.feed(source[i:i+13]))
            self.assertLess(len(decoder.buffer), 970)
        self.assertEqual(data, [(b"S", 42, b"\x00\xff"*480), (b"H", 0, b"")])
        for kind, n in [(b"H", 1), (b"S", 1), (b"S", 962), (b"M", 10), (b"X", 0)]:
            with self.assertRaises(ValueError):
                bridge.packet(kind, 0, b" " * n)

    def test_mic_lifecycle_and_playback(self):
        for rate in (24000, 48000):
            sound = Mock()
            b = bridge.Bridge(sound, rate)
            b.control(0, bridge.IDLE, 0)
            sound.RawInputStream.assert_not_called()
            b.control(10, bridge.CAPTURE, 1)
            sound.RawInputStream.return_value.start.assert_called_once()
            raw = struct.pack("<hh", -32768, 32767) * 240
            source = raw if rate == 24000 else bridge.upsample(raw)
            for _ in range(12):
                b.capture(source, rate//50)
            self.assertEqual(len(b.inputs), 4)
            self.assertEqual(b.read_mic(), bridge.packet(b"M", 10, raw))
            b.control(11, bridge.MUTED, 2)
            sound.RawInputStream.return_value.close.assert_called_once()
            b.capture(source, rate//50)
            self.assertEqual(b.read_mic(), b"")
            b.speaker_packet(10, raw)
            self.assertFalse(b.outputs)
            b.speaker_packet(11, raw)
            buf = bytearray(len(source))
            b.play(buf, rate//50)
            self.assertEqual(buf, source)
            b.play(buf, rate//50)
            self.assertEqual(buf, bytes(len(source)))
            b.control(12, bridge.CAPTURE, 3)
            self.assertFalse(b.inputs)
            b.expire(4.1)
            self.assertEqual(b.state, bridge.IDLE)
            self.assertIsNone(b.mic)
            self.assertIsNone(b.speaker)

    def test_host_stats_report_once_and_reset(self):
        for rate in (24000, 48000):
            output = io.StringIO()
            with self.subTest(rate=rate), contextlib.redirect_stdout(output):
                b = bridge.Bridge(Mock(), rate, stats=True)
                frames = rate // 50
                b.control(1, bridge.CAPTURE, 0)
                for i in range(7):
                    b.capture(bytes(frames * 2), frames, None, Mock(input_overflow=i == 2))
                b.read_mic()
                b.control(2, bridge.MUTED, .1)  # flush three, lose none on mute
                b.capture(bytes(frames * 2), frames, None, Mock(input_overflow=True))
                b.play(bytearray(frames * 2), frames)  # padded silence
                b.play(bytearray(frames * 2), frames, None, Mock(output_underflow=True))
                for _ in range(6):
                    b.speaker_packet(2, bytes(960))
                b.speaker_packet(1, bytes(960))  # stale
                b.speaker_packet(2, bytes(240))
                b.control(3, bridge.CAPTURE, .2)
                self.assertNotIn("Host audio", output.getvalue())
                b.expire(1.3)
                b.control(4, bridge.IDLE, 2)
                b.control(5, bridge.MUTED, 3)
                b.control(6, bridge.IDLE, 4)
                lines = [s for s in output.getvalue().splitlines() if s.startswith("Host audio")]
                self.assertEqual(lines, [
                    "Host audio | mic blocks dropped 3 | speaker trimmed 5.00 ms"
                    " | input overflow flags 1 | output underflow flags 1",
                    "Host audio | mic blocks dropped 0 | speaker trimmed 0.00 ms"
                    " | input overflow flags 0 | output underflow flags 0",
                ])

    def test_host_stats_are_opt_in(self):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            b = bridge.Bridge(Mock(), 48000)
            b.control(0, bridge.CAPTURE, 1)
            b.control(0, bridge.IDLE, 2)
        self.assertEqual(output.getvalue(), "Mic on\nMic off\n")

    def test_partial_audio_blocks(self):
        b = bridge.Bridge(Mock(), 24000)
        b.control(1, bridge.CAPTURE, 0)
        b.speaker_packet(1, b"a"*240)
        b.speaker_packet(1, b"b"*960)
        buf = bytearray(960)
        b.play(buf, 480)
        self.assertEqual(buf, b"a"*240+b"b"*720)
        b.play(buf, 480)
        self.assertEqual(buf, b"b"*240+bytes(720))
        for _ in range(10):
            b.speaker_packet(1, b"b"*960)
        self.assertEqual(len(b.outputs), 6*960)
        b.control(2, bridge.IDLE, 1)
        self.assertFalse(b.outputs)

    def test_attenuation_preserves_mic_and_frame_length(self):
        for rate in (24000, 48000):
            b = bridge.Bridge(Mock(), rate, stats=True, speaker_db=-20)
            b.control(5, bridge.CAPTURE, 0)
            raw = struct.pack("<6h", -32768, -10, 0, 4, 1000, 32767) * 80
            expected = struct.pack("<6h", -3277, -1, 0, 0, 100, 3277) * 80
            b.capture(raw if rate == 24000 else bridge.upsample(raw), rate//50)
            self.assertEqual(b.read_mic(), bridge.packet(b"M", 5, raw))
            b.speaker_packet(5, raw)
            self.assertEqual(b.outputs, expected if rate == 24000 else bridge.upsample(expected))
            self.assertEqual(b.stats.trimmed_samples, 0)

    def test_fade_tracks_accepted_samples_and_restarts_after_idle(self):
        for rate in (24000, 48000):
            b = bridge.Bridge(Mock(), rate, speaker_db=-20, soft_start=True)
            b.control(5, bridge.CAPTURE, 0)
            # At -20 dB the 480 samples should increase from 0 to 479.
            block = struct.pack("<h", 4790) * 480
            b.speaker_packet(4, block)
            b.speaker_packet(5, block[:64])
            b.speaker_packet(5, block[64:])
            ramp = struct.pack("<480h", *range(480))
            self.assertEqual(b.outputs, ramp if rate == 24000 else bridge.upsample(ramp))
            b.control(6, bridge.MUTED, 1)
            b.speaker_packet(6, block[:2])
            self.assertEqual(b.outputs, struct.pack("<h", 479) * (rate//24000))
            b.expire(2.1)
            b.speaker_packet(6, block)
            b.control(7, bridge.CAPTURE, 3)
            b.speaker_packet(7, block[:2])
            self.assertEqual(b.outputs, bytes(rate//12000))

    def test_playback_limits_and_default_fast_path(self):
        raw = struct.pack("<hh", -32768, 32767)
        self.assertIs(bridge.Playback(0, False).apply(raw), raw)
        self.assertEqual(bridge.Playback(-60, False).apply(raw), struct.pack("<hh", -33, 33))
        for bad in ("nan", "-inf", "inf", "-60.1", "0.01", "loud"):
            with self.assertRaises(ValueError):
                bridge.Playback(bad, False)

    def test_full_duplex_fixture(self):
        b = bridge.Bridge(Mock(), 48000)
        b.control(1, bridge.CAPTURE, 0)
        decoder = bridge.Decoder()
        for i in range(150):
            pcm = struct.pack("<h", i*100-5000) * 480
            b.capture(bridge.upsample(pcm), 960)
            (kind, epoch, data), = decoder.feed(b.read_mic())
            self.assertEqual((kind, epoch, data), (b"M", 1, pcm))
            b.speaker_packet(epoch, data)
            buf = bytearray(1920)
            b.play(buf, 960)
            self.assertEqual(bridge.downsample(buf), pcm)
        b.control(2, bridge.IDLE, 3)


class Provisioning(unittest.TestCase):
    def test_wifi_only_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wifi.bin"
            provision.generate(path, None, SSID, PASS, "usb")
            content = path.read_bytes()
            self.assertEqual(len(content), provision.SIZE)
            for value in ("ssid", "password", SSID, PASS):
                self.assertIn(value.encode() + b"\0", content)
            for value in (b"api_key\0", b"i2s\0", KEY.encode()):
                self.assertNotIn(value, content)

    def test_private_image(self):
        with tempfile.TemporaryDirectory() as tmp:
            for route in ("usb", "i2s"):
                path = Path(tmp)/f"{route}.bin"
                provision.generate(path, KEY, SSID, PASS, route)
                content = path.read_bytes()
                self.assertEqual(len(content), 0x6000)
                if os.name != "nt":
                    self.assertEqual(path.stat().st_mode & 0o777, 0o600)
                for value in ("pocket", "api_key", "ssid", "password", "i2s", KEY, SSID, PASS):
                    self.assertIn(value.encode()+b"\x00", content)
                self.assertEqual(content[content.index(b"i2s\x00")+16], int(route == "i2s"))
                if os.getenv("IDF_PATH"):
                    checker = (Path(os.environ["IDF_PATH"]) / "components/nvs_flash"
                               / "nvs_partition_tool/nvs_tool.py")
                    check = subprocess.run([sys.executable, str(checker), "-d", "none", "-i", str(path)],
                                           capture_output=True, text=True)
                    self.assertEqual(check.returncode, 0, check.stderr)
                    self.assertNotIn("error", check.stdout.lower())
                with self.assertRaises(FileExistsError):
                    provision.generate(path, KEY, SSID, PASS, route)
            self.assertEqual(len(list(Path(tmp).iterdir())), 2)

    def test_reject_invalid(self):
        with self.assertRaises(ValueError):
            provision.generate(ROOT/"local.bin", KEY, SSID, PASS, "usb")
        for args in [(KEY+"\r", SSID, PASS, "usb"), (KEY, "á"*17, PASS, "usb"),
                     (KEY, SSID, "short", "usb"), (KEY, SSID, PASS+"\x00", "i2s"),
                     (KEY, SSID, PASS, "bt"), ("", SSID, PASS, "usb")]:
            with self.assertRaises(ValueError):
                provision.validate(*args)

    def test_partition_bounds(self):
        rows = [row.split(",") for row in (ROOT/"partitions.csv").read_text().splitlines()
                if row and not row.startswith("#")]
        end = 0x9000
        for name, _, _, start, size in rows:
            self.assertEqual(int(start, 0), end)
            end += int(size, 0)
            self.assertLessEqual(end, 16*1024*1024)
        self.assertEqual((name, int(start, 0), int(size, 0)), ("credentials", 0x810000, provision.SIZE))


if __name__ == "__main__":
    unittest.main()
