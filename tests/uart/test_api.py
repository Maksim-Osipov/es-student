"""Protocol-level regressions: active transfers, arguments and UART bit decoding."""
from pathlib import Path
import re
import subprocess
import sys
import unittest

RUNTIME = sys.argv.pop(1)


def run(frames, *args):
    script = "".join("%d %s\n" % (round(t * 1e6), frame.encode().hex()) for t, frame in frames)
    result = subprocess.run([RUNTIME, *args], input=script, text=True, capture_output=True, check=True)
    return [line for _, line in (row.split("\t", 1) for row in result.stdout.splitlines())]


def decode(samples, baud):
    start = next(i for i in range(1, len(samples)) if samples[i - 1] >= 2048 and samples[i] < 2048)
    bits = [samples[int(start + (k + .5) * 500000 / baud)] >= 2048 for k in range(10)]
    return sum(int(bits[k + 1]) << k for k in range(8)), bits[0], bits[9]


class UartApiTests(unittest.TestCase):
    def test_busy_commands_do_not_change_active_loop_or_interrupts(self):
        line = "0123456789ABCDEFGHIJKLMNOPQRSTUV"
        frames = [(0, "loop internal\r"), (.001, "echo " + line + "\r"),
                  (.0017, "baud_shift 2\r"), (.002, "parity even odd\r"),
                  (.0023, "block poll\r"), (.0026, "loop pins\r"),
                  (.01, "echo ping\r"), (.02, "uptime\r")]
        output = run(frames, "--wires", "none")
        self.assertEqual(output.count("error: uart is busy"), 4)
        self.assertIn("rx: " + line + " err: none", output)
        self.assertIn("rx: ping err: none", output)

    def test_speed_parity_and_real_overrun(self):
        commands = ["loop pins", "baud_shift 0", "text", "baud_shift 2", "text",
                    "baud_shift -2", "text", "baud_shift -10", "text", "baud_shift 0",
                    "parity even odd", "text", "parity none none", "block irq", "block poll"]
        output = run([(i * .02, c + "\r") for i, c in enumerate(commands)] + [(.4, "uptime\r")])
        clean = "text: 32 chars 0123456789ABCDEFGHIJKLMNOPQRSTUV err: none"
        self.assertEqual(output.count(clean), 3)
        self.assertTrue(any(s.startswith("text:") and "FE" in s and s != clean for s in output))
        self.assertTrue(any(s.startswith("text:") and "PE" in s for s in output))
        self.assertIn("block irq: 64/64 match, err: none", output)
        self.assertIn("block poll: 32/64 match, err: OE", output)
        self.assertIn("baud_shift: uart1 115207 baud", output)

    def test_scope_holds_configuration_until_both_operations_finish(self):
        frames = [(0, "scope 9600 U\r"), (.003, "edge pp\r"), (.004, "loop internal\r"),
                  (.005, "baud_shift 2\r"), (.006, "parity even odd\r"),
                  (.02, "scope 115200 U\r"), (.04, "text\r"), (.06, "uptime\r")]
        output = run(frames, "--scope")
        self.assertEqual(output.count("error: uart is busy"), 3)
        self.assertIn("error: edge is busy", output)
        for baud in (9600, 115200):
            header = "scope: 4096 samples, 500000 Hz, %d baud, uart1 U err: none" % baud
            first = output.index(header) + 1
            last = output.index("scope: end", first)
            samples = [int(s) for line in output[first:last] for s in line.split()]
            self.assertEqual(len(samples), 4096)
            self.assertEqual(decode(samples, baud), (85, False, True))
        self.assertIn("text: 32 chars 0123456789ABCDEFGHIJKLMNOPQRSTUV err: none", output)

    def test_malformed_and_boundary_arguments(self):
        commands = ["edge xx", "edge", "echo", "echo " + "x" * 33,
                    "baud_shift -51", "baud_shift 51", "baud_shift 2147483648",
                    "baud_shift -2147483649", "baud_shift +", "baud_shift 1x",
                    "scope 1200 U", "scope 115201 U", "scope 4294967296 U", "scope 9600 ABCDE",
                    "scope", "parity even", "parity xx odd", "block xx", "loop xx",
                    "baud_shift +50", "baud_shift -50"]
        output = run([(i * .01, c + "\r") for i, c in enumerate(commands)] + [(.3, "uptime\r")])
        self.assertEqual(output.count("error: usage edge pp|od"), 2)
        self.assertIn("error: text longer than 32", output)
        self.assertEqual(output.count("error: percent must be -50..50"), 2)
        self.assertEqual(output.count("error: usage baud_shift <percent>"), 4)
        self.assertEqual(output.count("error: usage scope <baud> <text>"), 5)
        self.assertEqual(output.count("error: usage parity none|even|odd none|even|odd"), 2)
        rates = [int(re.search(r"uart1 (\d+) baud", s)[1]) for s in output if s.startswith("baud_shift:")]
        self.assertEqual(len(rates), 2)
        self.assertAlmostEqual(rates[0], 172800, delta=100)
        self.assertAlmostEqual(rates[1], 57600, delta=100)


if __name__ == "__main__":
    unittest.main()
