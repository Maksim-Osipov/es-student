"""Run the course probes against the actual C firmware with a byte level bus model."""
import argparse
from collections import deque
from contextlib import redirect_stdout
import importlib.util
import io
from pathlib import Path
import subprocess

PROJECT = Path(__file__).resolve().parents[1] / "411-i2c-spi"


class ModelPort:
    def __init__(self, process):
        self.process = process
        self.pending = deque()

    def write(self, data):
        self.process.stdin.write(data.replace(b"\r", b"\n").decode("ascii"))
        self.process.stdin.flush()
        while True:
            line = self.process.stdout.readline()
            if not line:
                raise RuntimeError("Bus model exited before completing a command")
            if line.strip() == "@end":
                break
            self.pending.append(line.encode("ascii"))
        return len(data)

    def readline(self):
        return self.pending.popleft() if self.pending else b""

    def command(self, command):
        self.write((command + "\r").encode("ascii"))
        lines = [line.decode("ascii").strip() for line in self.pending]
        self.pending.clear()
        return lines


def probe(stage, port, log, address, without_sensor):
    path = PROJECT / f"check-4-1-{stage}.py"
    spec = importlib.util.spec_from_file_location("probe", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with redirect_stdout(io.StringIO()):
        if stage == 2:
            module.check(port, log, without_sensor)
        elif stage == 3:
            module.check(port)
        else:
            module.check(port, log, address)


def verify_registers(port):
    steps = {
        "spi_read 0x01 0x81 0x64": "spi: cs 0x01 command 0x81 value 0x00",
        "spi_read 0x01 0x80 0x64": "spi: cs 0x01 command 0x80 value 0xFF",
        "i2c_read_reg 0x42 0x7F": "i2c: addr 0x42 reg 0x7F value 0xFF",
        "i2c_write_reg 0x42 0x01 0x01": "i2c: addr 0x42 reg 0x01 sent 0x01",
        "spi_read 0x01 0x81 0xFF": "spi: cs 0x01 command 0x81 value 0x01",
        "spi_write 0x01 0x7F 0x00": "spi: cs 0x01 command 0x7F sent 0x00",
        "i2c_write_reg 0x42 0x00 0x00": "i2c: addr 0x42 reg 0x00 sent 0x00",
        "i2c_read_reg 0x42 0x01": "i2c: addr 0x42 reg 0x01 value 0x01",
        "i2c_read_reg 0x78 0xD0": "error: usage i2c_read_reg <address> <register>",
        "spi_write 0x02 0x00 0x64": "error: usage spi_write <cs> <command> <value>",
    }
    for command, expected in steps.items():
        lines = port.command(command)
        if lines != [command, expected]:
            raise AssertionError((command, expected, lines))


def scenario(runtime, stage, address="0x76", without_sensor=False):
    args = []
    if address == "0x77":
        args.append("--address-77")
    if stage == 2 and not without_sensor:
        args.append("--sensor-spi")
    if stage >= 4:
        args.append("--bridge-i2c")
    if stage == 5:
        args.append("--bridge-spi")

    log = io.StringIO()
    print("источник: учебная модель I²C/SPI, без физических измерений", file=log)
    print(f"задание: 4.1.{stage}", file=log)
    print("проект: 411-i2c-spi", file=log)
    # The course's log reader requires the Pico VID/PID fields. These are
    # format markers for the model, not an identity read from hardware.
    print("устройство: 2e8a:000a", file=log)
    print("серийный номер: 0000000000000000", file=log)
    print("порт: SIMULATED", file=log)
    print("начало: условная эпоха модели", file=log)
    if stage == 2:
        print("режим SPI: " + ("без датчика" if without_sensor else "BME280"), file=log)

    with subprocess.Popen([str(runtime), *args], stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE, text=True, encoding="ascii") as process:
        try:
            port = ModelPort(process)
            probe(stage, port, log, address, without_sensor)
            # The course probes check the exchanges; these cases also cover
            # unknown registers, SPI CS boundaries and rejected commands.
            port.pending.clear()
            if stage == 5:
                verify_registers(port)
        finally:
            process.stdin.close()
        if process.wait(timeout=5):
            raise RuntimeError("Bus model failed")
    return log.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--write-examples", action="store_true",
                        help="replace device logs with labelled simulation examples")
    args = parser.parse_args()
    runtime = args.runtime.resolve()
    for stage in range(1, 6):
        data = scenario(runtime, stage)
        if args.write_examples and stage != 3:
            (PROJECT / f"device-4-1-{stage}.log").write_text(data, encoding="utf-8", newline="\n")
    scenario(runtime, 2, without_sensor=True)
    for stage in (1, 4, 5):
        scenario(runtime, stage, address="0x77")
    print("PASS: course probe sequences, both BME280 addresses, empty MISO and register boundaries")


if __name__ == "__main__":
    main()
