"""Exercise the actual C API and binary Python receiver on broken/chunked streams."""
from contextlib import redirect_stdout
import io
import itertools
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import wave

RUNTIME = sys.argv.pop(1)
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "321-audio-recorder"))
import rec_audio as audio


def run(frames):
    script = "".join("%d %s\n" % (round(t * 1e6), text.encode().hex()) for t, text in frames)
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "frames.raw"
        result = subprocess.run([RUNTIME, "--raw", str(path)], input=script, text=True,
                                capture_output=True, check=True)
        return result.stdout, path.read_bytes()


class RecorderTests(unittest.TestCase):
    def test_receiver_resync_wrap_and_loss(self):
        for bits in (8, 16):
            receiver = audio.Receiver(bits)
            try:
                count = 512 if bits == 16 else 1024
                payload = struct.pack("<512H", *range(512)) if bits == 16 else bytes(range(256)) * 4
                def frame(number): return struct.pack("<HHH", 0x5aa5, number, count) + payload
                data = b"uptime: 123\r\n\xa5\x5a\0\0\x07\0junk" + frame(65535) + b"reply\r\n" + frame(0) + frame(2)
                for byte in data:
                    receiver.feed(bytes([byte]))
                self.assertEqual(receiver.frames, 3)
                self.assertEqual(receiver.lost, 1)
                self.assertEqual(len(receiver.samples), count * 3)
                self.assertEqual(receiver.samples[:3], (0, 1, 2))
                self.assertLess(len(receiver.buffer), 1030)
            finally:
                receiver.samples.close()

    def test_real_c_stream_stop_restart_and_adc_ownership(self):
        output, raw = run([(0, "stream_start\r"), (.03, "get_temp\r"),
                           (.04, "dma_cap 100\r"), (.05, "tm_start\r"),
                           (.06, "stream_start 8\r"), (.07, "cap_dump\r"), (.1, "stream_stop\r"),
                           (.11, "dma_cap 4410\r"), (.25, "get_voltage\r"),
                           (.3, "stream_start 8\r"), (.4, "stream_stop\r")])
        self.assertEqual(output.count("error: adc busy"), 5)
        self.assertIn("dma_cap: 4410 samples in 100000 us", output)
        self.assertIn("voltage:", output)
        headers = [struct.unpack_from("<HHH", raw, i) for i in range(0, len(raw), 1030)]
        self.assertEqual(len(headers), 12)  # Eight 16-bit, then four 8-bit frames.
        self.assertEqual([h[1] for h in headers[:8]], list(range(8)))
        self.assertEqual([h[1] for h in headers[8:]], list(range(4)))
        self.assertTrue(all(h[2] == 512 for h in headers[:8]))
        self.assertTrue(all(h[2] == 1024 for h in headers[8:]))
        self.assertEqual(output.count("0 overruns"), 2)

    def test_numeric_boundaries_and_statistics(self):
        commands = ["cap_dump", "cap_start 1", "cap_start 0 10", "dma_cap 0", "dma_cap 8193",
                    "dma_cap 4294967296", "stream_start 272", "stream_start -1", "stream_start 8 16",
                    "mic_level 4294967295", "mic_level 200", "mic_level 0", "mic_bias",
                    "mic_level 100", "generate_tone 19", "generate_tone 20001", "wdt_enable 8389"]
        output, _ = run([(i * .25, text + "\r") for i, text in enumerate(commands)] + [(5, "uptime\r")])
        self.assertIn("error: no capture", output)
        self.assertEqual(output.count("error: usage stream_start [8|16]"), 3)
        self.assertEqual(output.count("error: ms must be 1..185"), 3)
        self.assertEqual(output.count("error: N must be 1..8192"), 2)
        self.assertIn("error: usage dma_cap <N>", output)
        self.assertIn("mic: bias 0.010 V", output)
        self.assertIn("mic: level 0.0 mV rms, peak 0.0 mV, 100 ms", output)
        self.assertEqual(output.count("error: Hz must be 0 or 20..20000"), 2)
        self.assertIn("error: timeout_ms must be 1..8388", output)

    def test_wav_formats_and_disk_sample_store(self):
        for bits in (8, 16):
            store = audio.SampleStore(bits)
            try:
                center = 128 if bits == 8 else 2048
                store.extend([center - 10, center + 10] * 5000)
                self.assertEqual(store[-1], center + 10)
                with tempfile.TemporaryDirectory() as directory:
                    path = Path(directory) / "sample.wav"
                    bias = audio.save_wav(path, store, bits, False)
                    self.assertEqual(bias, center)
                    with wave.open(str(path)) as wav:
                        self.assertEqual(wav.getnchannels(), 1)
                        self.assertEqual(wav.getframerate(), 44100)
                        self.assertEqual(wav.getsampwidth(), bits // 8)
                        self.assertEqual(wav.getnframes(), 10000)
                        self.assertEqual(wav.readframes(1), bytes([118]) if bits == 8 else struct.pack("<h", -160))
            finally:
                store.close()
        self.assertEqual(audio.read_line_until_bytes(b"stream: stop", "stream: stopped")[0], None)
        self.assertEqual(audio.read_line_until_bytes(b"stream: stopped, 1 frames", "stream: stopped")[0], None)

    def test_interrupt_always_stops_stream_and_tone(self):
        class Port:
            in_waiting = 0
            def __init__(self): self.sent, self.reads = [], 0
            def __enter__(self): return self
            def __exit__(self, *args): pass
            def reset_input_buffer(self): pass
            def write(self, data): self.sent.append(data)
            def read(self, count):
                self.reads += 1
                if self.reads == 1: raise KeyboardInterrupt()
                return b"stream: stopped, 0 frames, 0 samples, 0 overruns\r\n"
        port = Port()
        timer = itertools.count(0, .01)
        with patch.object(audio.serial, "Serial", return_value=port), patch.object(audio.time, "sleep"), \
             patch.object(audio.time, "monotonic", side_effect=lambda: next(timer)), \
             patch.object(audio, "read_line_until", return_value=("stream: started, 44100 Hz, 16 bit", b"")), \
             redirect_stdout(io.StringIO()):
            receiver, _, _ = audio.record(SimpleNamespace(device="fake"), 10, 16, True)
        try:
            self.assertEqual(port.sent[-2:], [b"generate_tone 0\r", b"stream_stop\r"])
        finally:
            receiver.samples.close()


if __name__ == "__main__":
    unittest.main()
