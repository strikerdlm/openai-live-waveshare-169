"""Drive the production C++ receiver over localhost without board hardware."""
import csv
import io
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import udp_bench as bench


class Loopback(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = subprocess.Popen([FIXTURE], stdout=subprocess.PIPE, text=True)
        cls.port = int(cls.server.stdout.readline())

    @classmethod
    def tearDownClass(cls):
        cls.server.terminate()
        cls.server.wait(timeout=3)
        cls.server.stdout.close()

    def start(self, count, token=7):
        control = self.enterContext(socket.create_connection(("127.0.0.1", self.port), timeout=3))
        udp = self.enterContext(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        udp.bind(("127.0.0.1", 0))
        message = bench.REQUEST.pack(b"PLB1", token, count, 0, udp.getsockname()[1])
        control.sendall(message[:5])
        control.sendall(message[5:])
        head = bench.READY.unpack(bench.read_exact(control, bench.READY.size))
        self.assertEqual((head[0], head[1], head[3]), (b"PLR1", token, 80))
        udp.connect(("127.0.0.1", head[2]))
        return control, udp

    def test_loss_reordering_duplicates_and_drain(self):
        control, udp = self.start(7)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as wrong_sender:
            wrong_sender.sendto(bench.DATA.pack(b"PLD1", 7, 0), udp.getpeername())
        for seq in (1, 3, 2, 3, 7):
            udp.send(bench.DATA.pack(b"PLD1", 7, seq))
        udp.send(bench.DATA.pack(b"PLD1", 8, 0))
        udp.send(bench.DATA.pack(b"PLD1", 7, 0) + b"!")
        udp.send(b"short")
        control.sendall(b"F")
        time.sleep(.03)
        udp.send(bench.DATA.pack(b"PLD1", 7, 5))
        result = bench.RESULT.unpack(bench.read_exact(control, bench.RESULT.size))
        self.assertEqual(result[:9], (b"PLS1", 7, 7, 1, 1, 0, 1, 76, 76))
        stamps = struct.unpack("!7I", bench.read_exact(control, 28))
        self.assertEqual([i for i, t in enumerate(stamps) if t == bench.MISSING], [0, 4, 6])

    def test_zero_arrivals_and_aborted_client(self):
        control, _ = self.start(2)
        control.close()
        control, _ = self.start(2, token=8)
        control.sendall(b"F")
        self.assertEqual(bench.RESULT.unpack(bench.read_exact(control, bench.RESULT.size))[1:6],
                         (8, 2, 0, 0, 0))
        self.assertEqual(struct.unpack("!2I", bench.read_exact(control, 8)), (bench.MISSING,) * 2)

    def test_rejects_invalid_phase_before_starting_display(self):
        for count, mode in ((0, 0), (bench.MAX_PACKETS + 1, 1), (10, 2)):
            with socket.create_connection(("127.0.0.1", self.port), timeout=3) as control:
                control.sendall(bench.REQUEST.pack(b"PLB1", 1, count, mode, 12345))
                self.assertEqual(control.recv(1), b"")

    def test_sender_and_alternating_order(self):
        with self.assertRaisesRegex(ValueError, "Expected 40"):
            bench.trial("127.0.0.1", self.port, "normal", 2, 40)
        stream = io.StringIO()
        bench.compare("127.0.0.1", self.port, 4, 2, "normal", 80, "fixture", stream)
        rows = list(csv.DictReader(io.StringIO(stream.getvalue())))
        self.assertEqual([row["mode"] for row in rows], ["normal", "frozen", "frozen", "normal"])
        self.assertEqual([row["redraws"] for row in rows], ["8", "0", "0", "8"])
        for row in rows:
            self.assertEqual((row["received"], row["missing"], row["jitter_pairs"]), ("4", "0", "3"))

    def test_jitter_uses_both_clocks_and_skips_missing_pairs(self):
        m = bench.metrics([100, 20200, 40100, 60300, 80200], [50, 20150, bench.MISSING, 70450, 89350])
        self.assertEqual((m["missing"], m["jitter_pairs"], m["mean_abs_jitter_ms"]), (1, 2, .5))
        self.assertEqual(bench.metrics([0], [bench.MISSING])["mean_abs_jitter_ms"], "")


if __name__ == "__main__":
    FIXTURE = sys.argv.pop(1)
    unittest.main()
