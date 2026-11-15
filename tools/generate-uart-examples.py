"""Labelled examples from actual 331-uart C code, virtual wiring, RC and UART bits.

Not physical measurements: a single bit-centre sample approximates a PL011 receiver.
The model includes fractional baud divisors, 32-byte FIFOs, RX IRQ and DMA sampling.
"""
import argparse
import ast
import importlib.util
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "331-uart"


def steps(path):
    values = {}
    for node in ast.parse(path.read_text(encoding="utf-8")).body:
        if isinstance(node, ast.Assign) and all(isinstance(t, ast.Name) and t.id.isupper() for t in node.targets):
            exec(compile(ast.Module(body=[node], type_ignores=[]), str(path), "exec"), {"__builtins__": {}}, values)
    return values["STEPS"]


def generate(runtime, number, capacitance):
    moment, frames = 0.0, []
    for frame, delay in steps(PROJECT / ("check-3-3-%d.py" % number)):
        frames.append((moment, frame))
        moment += delay
    script = "".join("%d %s\n" % (round(t * 1e6), frame.encode().hex()) for t, frame in frames + [(moment, "\r")])
    args = [str(runtime), "--wires", "loop" if number == 2 else "cross", "--cap", str(capacitance)]
    if number == 5:
        args += ["--scope"]
    run = subprocess.run(args, input=script, text=True, capture_output=True, check=True)
    output = [(float(t), line) for t, line in (row.split("\t", 1) for row in run.stdout.splitlines())]
    events = [(t, 0, "-->", frame.replace("\r", "")) for t, frame in frames]
    events += [(t, 1, "<--", line) for t, line in output]
    header = ["источник: учебная модель, без платы и физических измерений",
              "модель: настоящий C-код platform/API/задач; идеальная RC-цепь, модель битов UART, FIFO/IRQ/DMA",
              "задание: 3.3.%d" % number, "проект: 331-uart",
              "устройство: 2e8a:000a", "серийный номер: 0000000000000000", "порт: SIMULATED",
              "начало: условная эпоха воспроизводимого примера"]
    if number == 1:
        header.append("конденсатор, мкФ: %g" % capacitance)
    lines = header + [("%8.3f %s %s" % (t, direction, line)).rstrip()
                      for t, _, direction, line in sorted(events, key=lambda event: event[:2])]
    path = PROJECT / ("device-3-3-%d.log" % number)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(path.name + ": %d C response lines" % len(output))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--cap", type=float, default=4.7, help="model capacitance, uF")
    args = parser.parse_args()
    if not 2.2 <= args.cap <= 10:
        parser.error("cap must be 2.2..10 uF")
    for number in range(1, 6):
        generate(args.runtime.resolve(), number, args.cap)
    spec = importlib.util.spec_from_file_location("scope_check", PROJECT / "check-3-3-5.py")
    scope = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(scope)
    exchange = []
    for line in (PROJECT / "device-3-3-5.log").read_text(encoding="utf-8").splitlines():
        fields = line.split(maxsplit=2)
        if len(fields) == 3 and fields[1] in ("-->", "<--"):
            exchange.append((float(fields[0]), fields[1], fields[2]))
    import os
    os.chdir(PROJECT)
    scope.plot(scope.scopes(exchange), source="simulation")
    (PROJECT / "examples.meta.json").write_text(json.dumps({"source": "simulation",
        "description": "Учебные примеры без платы; физические измерения не проводились",
        "capacitance_uf": args.cap, "series_resistor_ohm": 1000, "pullup_ohm": 60000,
        "uart_model": "bit-centre sampling, start latency 1/16 bit, fractional baud divisor, FIFO32",
        "limitations": "Не моделирует тройную выборку PL011, электрический шум и задержки USB реальной платы"},
        ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    (PROJECT / "captures.meta.json").write_text(json.dumps({
        "description": "Источник текущих логов; исходные примеры созданы без платы",
        "tasks": {str(n): {"source": "simulation"} for n in range(1, 6)}},
        ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
