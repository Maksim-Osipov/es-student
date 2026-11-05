"""Guided real-board capture. Initial simulation files are replaced only by fresh captures."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import time

from rec_audio import find_board

ROOT = Path(__file__).resolve().parent


def board_required():
    if find_board() is None:
        raise SystemExit("Pico не найдена. Загрузите 321_audio_recorder.uf2, подключите USB и закройте COM-терминалы.")


def check(number):
    board_required()
    log = ROOT / ("device-3-2-%d.log" % number)
    started = time.time()
    subprocess.run([sys.executable, "check-3-2-%d.py" % number], cwd=ROOT, check=True)
    if not log.exists() or log.stat().st_mtime < started - 1 or "SIMULATED" in log.read_text(encoding="utf-8"):
        raise SystemExit("Новый лог с платы не получен: " + log.name)
    text = log.read_text(encoding="utf-8")
    if "project: 321-audio-recorder" not in text:
        raise SystemExit("На плате другая прошивка: загрузите 321_audio_recorder.uf2.")
    if number == 6 and "reset: watchdog" not in text:
        raise SystemExit("Сброс по сторожевому таймеру не подтверждён. Проверьте device-3-2-6.log.")


def record(*args):
    board_required()
    subprocess.run([sys.executable, "rec_audio.py", *args], cwd=ROOT, check=True)


def main():
    parser = argparse.ArgumentParser(description="Записать реальные результаты занятия 3.2")
    parser.add_argument("--stage", choices=("all", "bench", "microphone"), default="all")
    args = parser.parse_args()
    if args.stage in ("all", "bench"):
        if args.stage == "all":
            input("Снимите RC-цепь 3.1 целиком. Соедините GP20–GP26, загрузите прошивку, закройте COM-терминалы. Enter: ")
        for number in (1, 2, 3):
            check(number)
        record("--seconds", "5")
        record("--wav", "melody.wav", "--melody")
        check(6)
        print("Стендовые задания 3.2.1–3.2.6 записаны.")
    if args.stage in ("all", "microphone"):
        if args.stage == "all":
            input("Отключите USB, снимите GP20–GP26 и подключите MAX9814 по README. Подключите USB. В комнате тихо. Enter: ")
            time.sleep(2)
        check(7)
        input("После Enter в течение 3 секунд говорите в микрофон: ")
        record("--seconds", "3", "--wav", "recording.wav")
        input("После Enter повторите те же слова для записи в 8 бит: ")
        record("--seconds", "3", "--wav", "recording-8bit.wav", "--bits", "8")
        print("Записи микрофона в 16 и 8 бит получены.")
    expected = ("stream", "melody") if args.stage == "bench" else ("recording", "recording-8bit") \
        if args.stage == "microphone" else ("stream", "melody", "recording", "recording-8bit")
    for name in expected:
        metadata = json.loads((ROOT / (name + ".meta.json")).read_text(encoding="utf-8"))
        if metadata.get("source") != "hardware":
            raise SystemExit("Остались модельные данные: " + name)
    print("Готово. Проверьте логи, прослушайте WAV и отправьте изменённые результаты в GitHub.")


if __name__ == "__main__":
    main()
