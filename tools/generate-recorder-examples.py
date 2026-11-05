"""Generate labelled educational examples by running real recorder C code on an SDK model.

No board, microphone, physical timing measurement or human speech is represented.
Binary frames come from the real stream-task and platform output functions.
"""
import argparse
import ast
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT / "321-audio-recorder"
sys.path.insert(0, str(PROJECT))
import rec_audio as audio


def run(runtime, frames, mic=False):
    script = "".join("%d %s\n" % (round(t * 1e6), frame.encode("ascii").hex()) for t, frame in frames)
    with tempfile.TemporaryDirectory() as directory:
        raw = Path(directory) / "frames.raw"
        result = subprocess.run([str(runtime), "--raw", str(raw)] + (["--mic"] if mic else []),
                                input=script, text=True, capture_output=True, check=True)
        output = [(float(t), line) for t, line in (row.split("\t", 1) for row in result.stdout.splitlines())]
        return output, raw.read_bytes()


def steps(path):
    constants = {}
    for node in ast.parse(path.read_text(encoding="utf-8")).body:
        if isinstance(node, ast.Assign) and all(isinstance(t, ast.Name) and t.id.isupper() for t in node.targets):
            exec(compile(ast.Module(body=[node], type_ignores=[]), str(path), "exec"), {"__builtins__": {}}, constants)
    return constants["STEPS"]


def device_log(runtime, number):
    frames, events, moment = [], [], 0.0
    for frame, delay in steps(PROJECT / ("check-3-2-%d.py" % number)):
        if frame is None:
            events.append((moment, 0, "---", "ждём перезапуска платы"))
            moment += 2.5
            events.append((moment, 0, "---", "плата снова на связи"))
        else:
            frames.append((moment, frame))
            events.append((moment, 0, "-->", frame.replace("\r", "")))
            moment += delay
    output, _ = run(runtime, frames + [(moment, "\r")], mic=number == 7)
    events += [(t, 1, "<--", line) for t, line in output]
    header = ["источник: учебная модель, без платы и физических измерений",
              "модель: настоящий C-код; синтетические АЦП, DMA, таймеры, watchdog и USB",
              "задание: 3.2.%d" % number, "проект: 321-audio-recorder",
              "устройство: 2e8a:000a", "серийный номер: 0000000000000000", "порт: SIMULATED",
              "начало: условная эпоха воспроизводимого примера"]
    lines = header + [("%8.3f %s %s" % (t, direction, line)).rstrip()
                      for t, _, direction, line in sorted(events, key=lambda e: e[:2])]
    (PROJECT / ("device-3-2-%d.log" % number)).write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("device-3-2-%d.log: %d C response lines" % (number, len(output)))


def recording(runtime, name, seconds, bits=16, melody=False, mic=False):
    frames = [(1, "stream_start%s\r" % (" 8" if bits == 8 else ""))]
    commands = 0
    if melody:
        tones, duration = audio.melody_events()
        seconds = duration + 2 * audio.MELODY_MARGIN_S
        frames += [(1 + audio.MELODY_MARGIN_S + t, "generate_tone %d\r" % hz) for t, hz in tones]
        commands = len(tones)
    frames += [(1 + seconds, "stream_stop\r")]
    output, data = run(runtime, frames, mic)
    receiver = audio.Receiver(bits)
    try:
        for offset in range(0, len(data), 271):
            receiver.feed(data[offset:offset + 271])
        start = next(line for _, line in output if line.startswith("stream: started"))
        stop = next(line for _, line in output if line.startswith("stream: stopped"))
        exchange = [("-->", frames[0][1].strip()), ("<--", start)]
        wav = None if name == "stream" else name + ".wav"
        bias = audio.save_wav(PROJECT / wav, receiver.samples, bits, melody) if wav else None
        if melody:
            exchange.append(("-->", "generate_tone: %d команд, мелодия %.1f с" % (commands, seconds)))
        exchange += [("-->", "stream_stop"), ("<--", stop)]
        task = "3.2.4" if name == "stream" else "3.2.5" if melody else "3.2.7д" if bits == 8 else "3.2.7"
        board = SimpleNamespace(vid=0x2e8a, pid=0xa, serial_number="0000000000000000", device="SIMULATED")
        audio.write_log(PROJECT / (name + ".log"), board, task, exchange, receiver, seconds, wav, bias, source="simulation")
        (PROJECT / (name + ".meta.json")).write_text(json.dumps({"source": "simulation",
            "description": "Учебная модель; WAV синтезирован, голос не записывался",
            "method": "production C platform/stream-task + model ADC/PWM/DMA + production Python Receiver/WAV writer"},
            ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        assert receiver.lost == 0 and "0 overruns" in stop
        print("%s: %d real C frames, %d model samples" % (name, receiver.frames, len(receiver.samples)))
    finally:
        receiver.samples.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path, required=True)
    args = parser.parse_args()
    runtime = args.runtime.resolve()
    for number in (1, 2, 3, 6, 7):
        device_log(runtime, number)
    recording(runtime, "stream", 5)
    recording(runtime, "melody", 0, melody=True)
    recording(runtime, "recording", 3, mic=True)
    recording(runtime, "recording-8bit", 3, bits=8, mic=True)


if __name__ == "__main__":
    main()
